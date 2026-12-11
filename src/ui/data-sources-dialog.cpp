/*
 * Tallyfox Studio - Data Sources window
 */
#include "data-sources-dialog.hpp"
#include "../data-sources.hpp"
#include "../engine.hpp"
#include "../title-source.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPointer>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QFileInfo>
#include <QUrl>

static QPointer<DataSourcesDialog> g_dialog;

/* tell the manager without rebuilding this window from its own signal */
#define notifyChanged(ds, reload)                       \
	do {                                             \
		const bool was_ = m_loading;             \
		m_loading = true;                        \
		DATASOURCES->changed((ds), (reload));    \
		m_loading = was_;                        \
	} while (0)

void DataSourcesDialog::open(QWidget *parent)
{
	if (!g_dialog) {
		g_dialog = new DataSourcesDialog(parent);
		g_dialog->setAttribute(Qt::WA_DeleteOnClose);
	}
	g_dialog->show();
	g_dialog->raise();
	g_dialog->activateWindow();
}

DataSourcesDialog::DataSourcesDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Data Sources");
	setWindowFlag(Qt::WindowMaximizeButtonHint);
	resize(1150, 720);
	auto *root = new QHBoxLayout(this);
	auto *split = new QSplitter(Qt::Horizontal, this);
	root->addWidget(split);

	/* sources */
	auto *left = new QWidget(split);
	auto *ll = new QVBoxLayout(left);
	ll->setContentsMargins(0, 0, 0, 0);
	m_list = new QListWidget(left);
	ll->addWidget(m_list, 1);
	auto *addFile = new QPushButton("Add File…", left);
	auto *addUrl = new QPushButton("Add Web / Google Sheet…", left);
	auto *remove = new QPushButton("Remove", left);
	ll->addWidget(addFile);
	ll->addWidget(addUrl);
	ll->addWidget(remove);
	connect(addFile, &QPushButton::clicked, this, [this]() {
		const QString f = QFileDialog::getOpenFileName(
			this, "Data file", {},
			"Data (*.xlsx *.csv *.tsv *.txt *.json *.xml *.rss);;All files (*)");
		if (f.isEmpty())
			return;
		DataSource *ds = DATASOURCES->add(QFileInfo(f).completeBaseName(), f);
		m_id = ds->id;
		refreshList();
	});
	connect(addUrl, &QPushButton::clicked, this, [this]() {
		bool ok = false;
		const QString url = QInputDialog::getText(
			this, "Web data source",
			"Address of a CSV, JSON, XML or RSS feed, or a Google Sheet link\n"
			"(share the sheet as \"Anyone with the link can view\"):",
			QLineEdit::Normal, {}, &ok);
		if (!ok || url.trimmed().isEmpty())
			return;
		DataSource *ds = DATASOURCES->add(url.contains("docs.google.com") ? "Google Sheet" : QUrl(url).host(),
						  url.trimmed());
		ds->refreshSec = 30;
		notifyChanged(ds, false);
		m_id = ds->id;
		refreshList();
	});
	connect(remove, &QPushButton::clicked, this, [this]() {
		if (current())
			DATASOURCES->remove(m_id);
		m_id.clear();
		refreshList();
	});
	connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
		if (m_loading)
			return;
		DataSource *ds = DATASOURCES->at(row);
		m_id = ds ? ds->id : QString();
		loadSource();
	});

	/* detail */
	m_detail = new QWidget(split);
	auto *dl = new QVBoxLayout(m_detail);
	dl->setContentsMargins(0, 0, 0, 0);
	auto *form = new QFormLayout();
	m_name = new QLineEdit(m_detail);
	form->addRow("Name", m_name);
	auto *locRow = new QHBoxLayout();
	m_location = new QLineEdit(m_detail);
	auto *browse = new QPushButton("Browse…", m_detail);
	locRow->addWidget(m_location, 1);
	locRow->addWidget(browse);
	form->addRow("File or address", locRow);
	connect(browse, &QPushButton::clicked, this, [this]() {
		const QString f = QFileDialog::getOpenFileName(this, "Data file", {}, "Data (*.xlsx *.csv *.tsv *.txt *.json *.xml *.rss);;All files (*)");
		if (!f.isEmpty()) {
			m_location->setText(f);
			storeSource(true);
		}
	});
	auto *kindRow = new QHBoxLayout();
	m_kind = new QComboBox(m_detail);
	m_kind->addItem("Automatic", "auto");
	m_kind->addItem("Excel (.xlsx)", "xlsx");
	m_kind->addItem("CSV", "csv");
	m_kind->addItem("Tab separated", "tsv");
	m_kind->addItem("JSON", "json");
	m_kind->addItem("XML / RSS", "xml");
	m_kind->addItem("Text (one row per line)", "text");
	m_header = new QCheckBox("First row names the columns", m_detail);
	kindRow->addWidget(m_kind);
	kindRow->addWidget(m_header);
	kindRow->addStretch(1);
	form->addRow("Type", kindRow);
	auto *tableRow = new QHBoxLayout();
	m_sheet = new QComboBox(m_detail);
	m_table = new QLineEdit(m_detail);
	m_table->setPlaceholderText("JSON: path to the list (data.items)   XML: the repeating element (item)");
	tableRow->addWidget(m_sheet);
	tableRow->addWidget(m_table, 1);
	form->addRow("Sheet / table", tableRow);
	auto *refRow = new QHBoxLayout();
	m_refresh = new QSpinBox(m_detail);
	m_refresh->setRange(0, 86400);
	m_refresh->setSuffix(" s");
	m_refresh->setSpecialValueText("only when the file changes");
	m_status = new QLabel(m_detail);
	auto *reloadBtn = new QPushButton("Reload now", m_detail);
	refRow->addWidget(m_refresh);
	refRow->addWidget(reloadBtn);
	refRow->addWidget(m_status, 1);
	form->addRow("Reload every", refRow);
	dl->addLayout(form);
	connect(reloadBtn, &QPushButton::clicked, this, [this]() {
		if (DataSource *ds = current()) {
			ds->lastData.clear();
			DATASOURCES->reload(ds);
		}
	});
	connect(m_name, &QLineEdit::editingFinished, this, [this]() { storeSource(false); });
	connect(m_location, &QLineEdit::editingFinished, this, [this]() { storeSource(true); });
	connect(m_table, &QLineEdit::editingFinished, this, [this]() { storeSource(true); });
	connect(m_kind, &QComboBox::currentIndexChanged, this, [this]() { storeSource(true); });
	connect(m_sheet, &QComboBox::currentIndexChanged, this, [this]() { storeSource(true); });
	connect(m_header, &QCheckBox::toggled, this, [this]() { storeSource(true); });
	connect(m_refresh, &QSpinBox::valueChanged, this, [this]() { storeSource(false); });

	/* rows */
	auto *rowBar = new QHBoxLayout();
	auto *prev = new QPushButton("◀ Previous row", m_detail);
	auto *next = new QPushButton("Next row ▶", m_detail);
	m_auto = new QCheckBox("Auto next every", m_detail);
	m_autoSec = new QSpinBox(m_detail);
	m_autoSec->setRange(1, 3600);
	m_autoSec->setSuffix(" s");
	rowBar->addWidget(prev);
	rowBar->addWidget(next);
	rowBar->addSpacing(16);
	rowBar->addWidget(m_auto);
	rowBar->addWidget(m_autoSec);
	rowBar->addStretch(1);
	dl->addLayout(rowBar);
	connect(prev, &QPushButton::clicked, this, [this]() { DATASOURCES->nextRow(current(), -1); });
	connect(next, &QPushButton::clicked, this, [this]() { DATASOURCES->nextRow(current(), 1); });
	connect(m_auto, &QCheckBox::toggled, this, [this](bool on) {
		if (m_loading || !current())
			return;
		current()->autoNextSec = m_autoSec->value();
		DATASOURCES->setAutoNext(current(), on);
	});
	connect(m_autoSec, &QSpinBox::valueChanged, this, [this](int v) {
		if (m_loading || !current())
			return;
		current()->autoNextSec = v;
		notifyChanged(current(), false);
	});
	m_rows = new QTableWidget(m_detail);
	m_rows->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_rows->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_rows->setSelectionMode(QAbstractItemView::SingleSelection);
	m_rows->verticalHeader()->setDefaultSectionSize(22);
	dl->addWidget(m_rows, 3);
	connect(m_rows, &QTableWidget::itemSelectionChanged, this, [this]() {
		if (m_loading || !current())
			return;
		const auto sel = m_rows->selectionModel()->selectedRows();
		if (!sel.isEmpty() && sel.first().row() != current()->row)
			DATASOURCES->selectRow(current(), sel.first().row());
	});

	/* bindings */
	auto *bl = new QHBoxLayout();
	bl->addWidget(new QLabel("<b>Fields</b>: which column goes into which input's field", m_detail));
	bl->addStretch(1);
	auto *addB = new QPushButton("Add Field", m_detail);
	auto *delB = new QPushButton("Remove Field", m_detail);
	bl->addWidget(addB);
	bl->addWidget(delB);
	dl->addLayout(bl);
	m_binds = new QTableWidget(0, 3, m_detail);
	m_binds->setHorizontalHeaderLabels({"Column", "Input", "Field"});
	m_binds->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	m_binds->verticalHeader()->setVisible(false);
	dl->addWidget(m_binds, 2);
	connect(addB, &QPushButton::clicked, this, [this]() {
		DataSource *ds = current();
		if (!ds)
			return;
		DataBinding b;
		b.column = ds->columns.value(std::min((int)ds->bindings.size(), (int)ds->columns.size() - 1));
		/* the input on preview if it is a title, else the first title */
		Input *pick = ENGINE->inputByKey(ENGINE->previewKey());
		if (!pick || !TitleSource::isTitle(pick->source)) {
			pick = nullptr;
			for (int i = 0; i < ENGINE->inputCount() && !pick; i++)
				if (TitleSource::isTitle(ENGINE->inputAt(i)->source))
					pick = ENGINE->inputAt(i);
		}
		if (pick) {
			b.inputKey = pick->key;
			const QStringList f = TitleSource::doc(pick->source).fieldNames();
			b.field = f.value(std::min((int)ds->bindings.size(), (int)f.size() - 1));
		}
		ds->bindings.push_back(b);
		notifyChanged(ds, false);
		refreshBindings();
	});
	connect(delB, &QPushButton::clicked, this, [this]() {
		DataSource *ds = current();
		const int r = m_binds->currentRow();
		if (!ds || r < 0 || r >= (int)ds->bindings.size())
			return;
		ds->bindings.erase(ds->bindings.begin() + r);
		notifyChanged(ds, false);
		refreshBindings();
	});

	split->addWidget(left);
	split->addWidget(m_detail);
	split->setSizes({240, 900});

	connect(DATASOURCES, &DataSourceManager::dataChanged, this, [this](const QString &id) {
		if (id == m_id)
			refreshData();
	});
	connect(DATASOURCES, &DataSourceManager::rowChanged, this, [this](const QString &id) {
		if (id == m_id)
			refreshRow();
	});
	connect(DATASOURCES, &DataSourceManager::sourcesChanged, this, [this]() {
		if (!m_loading)
			refreshList();
	});
	if (DATASOURCES->count())
		m_id = DATASOURCES->at(0)->id;
	refreshList();
}

DataSource *DataSourcesDialog::current()
{
	return m_id.isEmpty() ? nullptr : DATASOURCES->byId(m_id);
}

void DataSourcesDialog::refreshList()
{
	m_loading = true;
	m_list->clear();
	int sel = -1;
	for (int i = 0; i < DATASOURCES->count(); i++) {
		m_list->addItem(DATASOURCES->at(i)->name);
		if (DATASOURCES->at(i)->id == m_id)
			sel = i;
	}
	m_list->setCurrentRow(sel);
	m_loading = false;
	loadSource();
}

void DataSourcesDialog::loadSource()
{
	DataSource *ds = current();
	m_detail->setEnabled(ds != nullptr);
	m_loading = true;
	if (ds) {
		m_name->setText(ds->name);
		m_location->setText(ds->location);
		m_kind->setCurrentIndex(std::max(0, m_kind->findData(ds->kind)));
		m_table->setText(ds->table);
		m_header->setChecked(ds->headerRow);
		m_refresh->setValue(ds->refreshSec);
		m_auto->setChecked(ds->autoNext);
		m_autoSec->setValue(std::max(1, ds->autoNextSec ? ds->autoNextSec : 5));
	}
	m_loading = false;
	refreshData();
	refreshBindings();
}

void DataSourcesDialog::storeSource(bool reload)
{
	DataSource *ds = current();
	if (m_loading || !ds)
		return;
	const QString oldName = ds->name;
	ds->name = m_name->text().trimmed().isEmpty() ? ds->name : m_name->text().trimmed();
	const QString loc = m_location->text().trimmed();
	const bool locChanged = loc != ds->location;
	ds->location = loc;
	ds->kind = m_kind->currentData().toString();
	const bool isXlsx = ds->kind == "xlsx" || (!ds->tables.isEmpty() && ds->kind == "auto");
	ds->table = isXlsx ? m_sheet->currentText() : m_table->text().trimmed();
	if (locChanged)
		ds->table.clear();
	ds->headerRow = m_header->isChecked();
	ds->refreshSec = m_refresh->value();
	if (reload)
		ds->lastData.clear();
	m_loading = true; /* sourcesChanged would rebuild the list under us */
	notifyChanged(ds, reload);
	m_loading = false;
	if (oldName != ds->name && m_list->currentItem())
		m_list->currentItem()->setText(ds->name);
}

void DataSourcesDialog::refreshData()
{
	DataSource *ds = current();
	m_loading = true;
	m_rows->clear();
	m_rows->setRowCount(0);
	m_rows->setColumnCount(0);
	if (ds) {
		m_status->setText(ds->status);
		m_sheet->clear();
		m_sheet->addItems(ds->tables);
		m_sheet->setVisible(!ds->tables.isEmpty());
		m_table->setVisible(ds->tables.isEmpty());
		if (!ds->tables.isEmpty())
			m_sheet->setCurrentText(ds->tables.contains(ds->table) ? ds->table : ds->tables.first());
		m_rows->setColumnCount((int)ds->columns.size());
		m_rows->setHorizontalHeaderLabels(ds->columns);
		m_rows->setRowCount((int)ds->rows.size());
		for (int r = 0; r < (int)ds->rows.size(); r++)
			for (int c = 0; c < (int)ds->columns.size(); c++)
				m_rows->setItem(r, c, new QTableWidgetItem(ds->rows[r].value(c)));
		m_rows->resizeColumnsToContents();
		for (int c = 0; c < m_rows->columnCount(); c++)
			m_rows->setColumnWidth(c, std::min(m_rows->columnWidth(c), 320));
	}
	m_loading = false;
	refreshRow();
	refreshBindings(); /* column names may have changed */
}

void DataSourcesDialog::refreshRow()
{
	DataSource *ds = current();
	if (!ds)
		return;
	m_loading = true;
	if (ds->row >= 0 && ds->row < m_rows->rowCount()) {
		m_rows->selectRow(ds->row);
		m_rows->scrollToItem(m_rows->item(ds->row, 0));
	}
	m_auto->setChecked(ds->autoNext);
	m_loading = false;
}

void DataSourcesDialog::refreshBindings()
{
	DataSource *ds = current();
	m_binds->setRowCount(0);
	if (!ds)
		return;
	m_binds->setRowCount((int)ds->bindings.size());
	for (int r = 0; r < (int)ds->bindings.size(); r++) {
		const DataBinding &b = ds->bindings[(size_t)r];
		auto *col = new QComboBox(m_binds);
		col->addItems(ds->columns);
		if (!ds->columns.contains(b.column) && !b.column.isEmpty())
			col->addItem(b.column);
		col->setCurrentText(b.column);
		auto *inp = new QComboBox(m_binds);
		for (int i = 0; i < ENGINE->inputCount(); i++) {
			Input *in = ENGINE->inputAt(i);
			inp->addItem(QStringLiteral("%1  %2").arg(i + 1).arg(in->title), in->key);
		}
		inp->setCurrentIndex(inp->findData(b.inputKey));
		auto *fld = new QComboBox(m_binds);
		auto fillFields = [fld](const QString &key, const QString &want) {
			fld->clear();
			Input *in = ENGINE->inputByKey(key);
			if (in && TitleSource::isTitle(in->source)) {
				for (const QString &f : TitleSource::doc(in->source).fieldNames())
					fld->addItem(f, f);
			} else {
				fld->addItem("(text, image file or address)", QString());
			}
			const int i = fld->findData(want);
			fld->setCurrentIndex(i >= 0 ? i : 0);
		};
		fillFields(b.inputKey, b.field);
		m_binds->setCellWidget(r, 0, col);
		m_binds->setCellWidget(r, 1, inp);
		m_binds->setCellWidget(r, 2, fld);
		connect(col, &QComboBox::currentTextChanged, this, [this]() { storeBindings(); });
		connect(inp, &QComboBox::currentIndexChanged, this, [this, inp, fld, fillFields]() {
			fillFields(inp->currentData().toString(), fld->currentData().toString());
			storeBindings();
		});
		connect(fld, &QComboBox::currentIndexChanged, this, [this]() { storeBindings(); });
	}
}

void DataSourcesDialog::storeBindings()
{
	DataSource *ds = current();
	if (!ds)
		return;
	for (int r = 0; r < m_binds->rowCount() && r < (int)ds->bindings.size(); r++) {
		auto *col = qobject_cast<QComboBox *>(m_binds->cellWidget(r, 0));
		auto *inp = qobject_cast<QComboBox *>(m_binds->cellWidget(r, 1));
		auto *fld = qobject_cast<QComboBox *>(m_binds->cellWidget(r, 2));
		if (!col || !inp || !fld)
			continue;
		ds->bindings[(size_t)r] = {col->currentText(), inp->currentData().toString(), fld->currentData().toString()};
	}
	notifyChanged(ds, false);
}
