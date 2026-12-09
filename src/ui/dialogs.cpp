/*
 * OpenMix Studio - dialogs
 */
#include "dialogs.hpp"
#include "../engine.hpp"
#include "../functions.hpp"
#include "../outputs.hpp"
#include "../shortcuts.hpp"
#include "../api-server.hpp"
#include "../settings.hpp"

#include <obs-frontend-api.h>

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>

/* ------------------------------------------------------------------ */
/* helpers                                                            */

static bool typeAvailable(const QString &id)
{
	return obs_source_get_display_name(id.toUtf8().constData()) != nullptr;
}

static QString firstAvailable(const QStringList &ids)
{
	for (const QString &id : ids)
		if (typeAvailable(id))
			return id;
	return QString();
}

QComboBox *makeFunctionCombo(QWidget *parent, const QString &current)
{
	auto *c = new QComboBox(parent);
	c->setEditable(true);
	c->setInsertPolicy(QComboBox::NoInsert);
	for (const QString &cat : FUNCTIONS.categories()) {
		for (auto *f : FUNCTIONS.inCategory(cat)) {
			c->addItem(f->name, f->name);
			c->setItemData(c->count() - 1, QStringLiteral("[%1] %2").arg(cat, f->description), Qt::ToolTipRole);
		}
	}
	c->setCurrentText(current);
	return c;
}

QComboBox *makeInputCombo(QWidget *parent, const QString &currentKey, const QString &noneLabel)
{
	auto *c = new QComboBox(parent);
	c->addItem(noneLabel, QString());
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		c->addItem(QStringLiteral("%1  %2").arg(i + 1).arg(in->title), in->key);
	}
	int idx = c->findData(currentKey);
	c->setCurrentIndex(idx >= 0 ? idx : 0);
	return c;
}

/* editable input picker for actions: stores key, "$trigger" or free text */
static QComboBox *makeActionInputCombo(QWidget *parent, const QString &value)
{
	auto *c = new QComboBox(parent);
	c->setEditable(true);
	c->addItem("", QString());
	c->addItem("$trigger (input that fired)", QStringLiteral("$trigger"));
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		c->addItem(QStringLiteral("%1  %2").arg(i + 1).arg(in->title), in->key);
	}
	int idx = c->findData(value);
	if (idx >= 0)
		c->setCurrentIndex(idx);
	else
		c->setEditText(value);
	return c;
}

static QString comboValue(QComboBox *c)
{
	int idx = c->currentIndex();
	if (idx >= 0 && c->currentText() == c->itemText(idx))
		return c->itemData(idx).toString();
	return c->currentText();
}

/* ------------------------------------------------------------------ */
/* AddInputDialog                                                     */

AddInputDialog::AddInputDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Add Input");
	resize(720, 440);
	auto *root = new QVBoxLayout(this);
	auto *split = new QHBoxLayout();
	m_categories = new QListWidget(this);
	m_categories->setFixedWidth(180);
	m_pages = new QStackedWidget(this);
	split->addWidget(m_categories);
	split->addWidget(m_pages, 1);
	root->addLayout(split, 1);

	auto *titleRow = new QFormLayout();
	m_title = new QLineEdit(this);
	m_title->setPlaceholderText("Input title");
	titleRow->addRow("Title", m_title);
	m_hint = new QLabel(this);
	m_hint->setWordWrap(true);
	m_hint->setStyleSheet("color:#9aa1ab;");
	titleRow->addRow("", m_hint);
	root->addLayout(titleRow);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	buttons->button(QDialogButtonBox::Ok)->setText("Add");
	connect(buttons, &QDialogButtonBox::accepted, this, &AddInputDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);

	/* pages */
	auto page = [this](QWidget *w) {
		m_pages->addWidget(w);
		return m_pages->count() - 1;
	};

	/* 0: generic "configure after adding" page with type selection */
	auto *generic = new QWidget(this);
	auto *gl = new QFormLayout(generic);
	m_typeCombo = new QComboBox(generic);
	gl->addRow("Type", m_typeCombo);
	gl->addRow(new QLabel("The source's settings window opens after adding so you can pick the device.", generic));
	int pGeneric = page(generic);

	/* NDI */
	auto *ndi = new QWidget(this);
	auto *nl = new QFormLayout(ndi);
	m_ndiSource = new QComboBox(ndi);
	m_ndiSource->setEditable(true);
	auto *refresh = new QPushButton("Refresh", ndi);
	connect(refresh, &QPushButton::clicked, this, &AddInputDialog::refreshNdi);
	auto *nrow = new QHBoxLayout();
	nrow->addWidget(m_ndiSource, 1);
	nrow->addWidget(refresh);
	nl->addRow("NDI Source", nrow);
	nl->addRow(new QLabel("Sources on the network are discovered automatically (may take a few seconds).", ndi));
	int pNdi = page(ndi);

	/* file */
	auto *file = new QWidget(this);
	auto *fl = new QFormLayout(file);
	m_file = new QLineEdit(file);
	auto *browse = new QPushButton("Browse…", file);
	connect(browse, &QPushButton::clicked, this, [this]() {
		QString f = QFileDialog::getOpenFileName(this, "Choose file");
		if (!f.isEmpty()) {
			m_file->setText(f);
			if (m_title->text().isEmpty())
				m_title->setText(QFileInfo(f).completeBaseName());
		}
	});
	auto *frow = new QHBoxLayout();
	frow->addWidget(m_file, 1);
	frow->addWidget(browse);
	fl->addRow("File", frow);
	int pFile = page(file);

	/* web */
	auto *web = new QWidget(this);
	auto *wl = new QFormLayout(web);
	m_url = new QLineEdit("https://", web);
	wl->addRow("URL", m_url);
	int pWeb = page(web);

	/* stream (SRT / RTMP / HLS / RTSP) */
	auto *stream = new QWidget(this);
	auto *sl = new QFormLayout(stream);
	m_streamUrl = new QLineEdit("srt://0.0.0.0:9000?mode=listener", stream);
	sl->addRow("Stream URL", m_streamUrl);
	sl->addRow(new QLabel("SRT, RTMP, RTSP, HLS, UDP… anything FFmpeg can open.", stream));
	int pStream = page(stream);

	/* title */
	auto *title = new QWidget(this);
	auto *tl = new QFormLayout(title);
	m_text = new QPlainTextEdit(title);
	m_text->setPlainText("Lower third text");
	tl->addRow("Text", m_text);
	int pTitle = page(title);

	/* colour */
	auto *colour = new QWidget(this);
	auto *cl = new QFormLayout(colour);
	m_color = new QLineEdit("#000000", colour);
	auto *pick = new QPushButton("Pick…", colour);
	connect(pick, &QPushButton::clicked, this, [this]() {
		QColor c = QColorDialog::getColor(QColor(m_color->text()), this, "Colour",
						  QColorDialog::ShowAlphaChannel);
		if (c.isValid())
			m_color->setText(c.name(QColor::HexArgb));
	});
	auto *crow = new QHBoxLayout();
	crow->addWidget(m_color, 1);
	crow->addWidget(pick);
	cl->addRow("Colour", crow);
	int pColour = page(colour);

	/* other */
	auto *other = new QWidget(this);
	auto *ol = new QFormLayout(other);
	m_otherType = new QComboBox(other);
	const char *id;
	for (size_t i = 0; obs_enum_input_types(i, &id); i++) {
		uint32_t caps = obs_get_source_output_flags(id);
		if (caps & (OBS_SOURCE_CAP_DISABLED | OBS_SOURCE_DEPRECATED))
			continue;
		const char *name = obs_source_get_display_name(id);
		if (!name || !strcmp(id, "scene") || !strcmp(id, "group"))
			continue;
		m_otherType->addItem(QString::fromUtf8(name), QString::fromUtf8(id));
	}
	m_otherType->model()->sort(0);
	ol->addRow("Source type", m_otherType);
	int pOther = page(other);

	m_cats = {
		{"Camera", {"macos-avcapture", "av_capture_input_v2", "av_capture_input", "dshow_input", "v4l2_input"},
		 pGeneric},
		{"NDI®", {"ndi_source"}, pNdi},
		{"Blackmagic (SDI/HDMI in)", {"decklink-input"}, pGeneric},
		{"Video / Audio file", {"ffmpeg_source"}, pFile},
		{"Video playlist", {"vlc_source"}, pGeneric},
		{"Image", {"image_source"}, pFile},
		{"Image slideshow", {"slideshow_v2", "slideshow"}, pGeneric},
		{"Stream / SRT", {"ffmpeg_source"}, pStream},
		{"Web Browser", {"browser_source"}, pWeb},
		{"Title / Text",
		 {"text_ft2_source_v2", "text_gdiplus_v3", "text_gdiplus_v2", "text_gdiplus", "text_ft2_source"},
		 pTitle},
		{"Colour", {"color_source_v3", "color_source_v2", "color_source"}, pColour},
		{"Desktop capture",
		 {"screen_capture", "display_capture", "monitor_capture", "xshm_input_v2", "xshm_input",
		  "pipewire-desktop-capture-source", "pipewire-screen-capture-source"},
		 pGeneric},
		{"Window capture",
		 {"screen_capture", "window_capture", "xcomposite_input", "pipewire-window-capture-source"},
		 pGeneric},
		{"Audio input",
		 {"coreaudio_input_capture", "wasapi_input_capture", "pulse_input_capture", "alsa_input_capture"},
		 pGeneric},
		{"Audio output capture",
		 {"sck_audio_capture", "coreaudio_output_capture", "wasapi_output_capture", "pulse_output_capture"},
		 pGeneric},
		{"Other (any OBS source)…", {}, pOther},
	};
	for (const auto &c : m_cats) {
		auto *item = new QListWidgetItem(c.name, m_categories);
		bool available = c.types.isEmpty() || !firstAvailable(c.types).isEmpty();
		if (!available) {
			item->setFlags(item->flags() & ~Qt::ItemIsEnabled);
			item->setToolTip("Not available - install the required OBS plugin.");
		}
	}
	connect(m_categories, &QListWidget::currentRowChanged, this, &AddInputDialog::onCategory);
	m_categories->setCurrentRow(1);
	if (!(m_categories->item(1)->flags() & Qt::ItemIsEnabled))
		m_categories->setCurrentRow(0);
}

void AddInputDialog::onCategory(int row)
{
	if (row < 0 || row >= m_cats.size())
		return;
	const Category &c = m_cats[row];
	m_pages->setCurrentIndex(c.page);
	m_typeCombo->clear();
	for (const QString &t : c.types)
		if (typeAvailable(t))
			m_typeCombo->addItem(QString::fromUtf8(obs_source_get_display_name(t.toUtf8().constData())), t);
	m_hint->clear();
	if (c.types.contains("ndi_source")) {
		if (!typeAvailable("ndi_source"))
			m_hint->setText("Install the DistroAV plugin (and the NDI runtime) to receive NDI.");
		refreshNdi();
	}
	if (c.types.contains("decklink-input"))
		m_hint->setText("Requires Blackmagic Desktop Video drivers.");
	if (m_title->text().isEmpty() || m_title->property("auto").toBool()) {
		m_title->setText(c.name.section(' ', 0, 0).remove("…"));
		m_title->setProperty("auto", true);
	}
}

void AddInputDialog::refreshNdi()
{
	if (!typeAvailable("ndi_source"))
		return;
	QString cur = m_ndiSource->currentText();
	m_ndiSource->clear();
	obs_properties_t *props = obs_get_source_properties("ndi_source");
	if (!props)
		return;
	obs_property_t *p = obs_properties_get(props, "ndi_source_name");
	if (p) {
		for (size_t i = 0; i < obs_property_list_item_count(p); i++) {
			const char *val = obs_property_list_item_string(p, i);
			if (val && *val)
				m_ndiSource->addItem(QString::fromUtf8(val));
		}
	}
	obs_properties_destroy(props);
	if (!cur.isEmpty())
		m_ndiSource->setCurrentText(cur);
	/* discovery is asynchronous: look again shortly */
	if (m_ndiSource->count() == 0)
		QTimer::singleShot(1500, this, [this]() {
			if (m_ndiSource->count() == 0 && isVisible())
				refreshNdi();
		});
}

void AddInputDialog::accept()
{
	int row = m_categories->currentRow();
	if (row < 0)
		return;
	const Category &c = m_cats[row];
	QString type;
	if (c.page == m_pages->indexOf(m_otherType->parentWidget()))
		type = m_otherType->currentData().toString();
	else if (m_typeCombo->count() && c.page == 0)
		type = m_typeCombo->currentData().toString();
	else
		type = firstAvailable(c.types);
	if (type.isEmpty()) {
		QMessageBox::warning(this, "Add Input", "This input type is not available on this system.");
		return;
	}

	QString title = m_title->text().trimmed();
	if (title.isEmpty())
		title = c.name;
	OBSDataAutoRelease s = obs_data_create();
	bool openProps = c.page == 0 || c.page == m_pages->indexOf(m_otherType->parentWidget());

	if (type == "ndi_source") {
		obs_data_set_string(s, "ndi_source_name", m_ndiSource->currentText().toUtf8().constData());
		if (m_title->property("auto").toBool() && !m_ndiSource->currentText().isEmpty())
			title = m_ndiSource->currentText();
	} else if (c.name.startsWith("Stream")) {
		obs_data_set_bool(s, "is_local_file", false);
		obs_data_set_string(s, "input", m_streamUrl->text().toUtf8().constData());
		obs_data_set_bool(s, "restart_on_activate", false);
		obs_data_set_bool(s, "close_when_inactive", false);
		obs_data_set_int(s, "reconnect_delay_sec", 2);
	} else if (type == "ffmpeg_source") {
		obs_data_set_bool(s, "is_local_file", true);
		obs_data_set_string(s, "local_file", m_file->text().toUtf8().constData());
		obs_data_set_bool(s, "restart_on_activate", true);
		obs_data_set_bool(s, "close_when_inactive", false);
	} else if (type == "image_source") {
		obs_data_set_string(s, "file", m_file->text().toUtf8().constData());
	} else if (type == "browser_source") {
		obs_video_info ovi;
		obs_get_video_info(&ovi);
		obs_data_set_string(s, "url", m_url->text().toUtf8().constData());
		obs_data_set_int(s, "width", ovi.base_width);
		obs_data_set_int(s, "height", ovi.base_height);
		obs_data_set_bool(s, "reroute_audio", true);
	} else if (type.startsWith("text_")) {
		obs_data_set_string(s, "text", m_text->toPlainText().toUtf8().constData());
		OBSDataAutoRelease font = obs_data_create();
		obs_data_set_string(font, "face", "Arial");
		obs_data_set_int(font, "size", 72);
		obs_data_set_obj(s, "font", font);
		obs_data_set_bool(s, "outline", true);
	} else if (type.startsWith("color_source")) {
		QColor col(m_color->text());
		obs_video_info ovi;
		obs_get_video_info(&ovi);
		long long abgr = ((long long)col.alpha() << 24) | (col.blue() << 16) | (col.green() << 8) | col.red();
		obs_data_set_int(s, "color", abgr);
		obs_data_set_int(s, "width", ovi.base_width);
		obs_data_set_int(s, "height", ovi.base_height);
	}

	QString key = ENGINE->createInput(type, title, s);
	if (key.isEmpty()) {
		QMessageBox::warning(this, "Add Input", "Could not create the input.");
		return;
	}
	Input *in = ENGINE->inputByKey(key);
	if (openProps && in && obs_source_configurable(in->source))
		obs_frontend_open_source_properties(in->source);
	QDialog::accept();
}

/* ------------------------------------------------------------------ */
/* InputSettingsDialog                                                */

struct LayerPreset {
	const char *name;
	double x, y, w, h;
};
static const LayerPreset kPresets[] = {
	{"Custom", -1, -1, -1, -1},
	{"Full screen", 0, 0, 1, 1},
	{"PiP bottom right", 0.62, 0.62, 0.34, 0.34},
	{"PiP bottom left", 0.04, 0.62, 0.34, 0.34},
	{"PiP top right", 0.62, 0.04, 0.34, 0.34},
	{"PiP top left", 0.04, 0.04, 0.34, 0.34},
	{"Left half", 0, 0.25, 0.5, 0.5},
	{"Right half", 0.5, 0.25, 0.5, 0.5},
	{"Top left quarter", 0, 0, 0.5, 0.5},
	{"Top right quarter", 0.5, 0, 0.5, 0.5},
	{"Bottom left quarter", 0, 0.5, 0.5, 0.5},
	{"Bottom right quarter", 0.5, 0.5, 0.5, 0.5},
	{"Lower third band", 0, 0.66, 1, 0.34},
};

InputSettingsDialog::InputSettingsDialog(const QString &key, QWidget *parent) : QDialog(parent), m_key(key)
{
	Input *in = ENGINE->inputByKey(key);
	setWindowTitle(QStringLiteral("Input Settings - %1").arg(in ? in->title : key));
	resize(860, 520);
	auto *root = new QVBoxLayout(this);
	auto *tabs = new QTabWidget(this);
	root->addWidget(tabs, 1);

	/* general */
	auto *gen = new QWidget(tabs);
	auto *gl = new QFormLayout(gen);
	m_title = new QLineEdit(in ? in->title : QString(), gen);
	connect(m_title, &QLineEdit::editingFinished, this, [this]() { ENGINE->renameInput(m_key, m_title->text()); });
	gl->addRow("Title", m_title);
	m_alwaysOn = new QCheckBox("Audio always on (otherwise audio follows video)", gen);
	m_alwaysOn->setChecked(in && in->audioAlwaysOn);
	connect(m_alwaysOn, &QCheckBox::toggled, this, [this](bool on) { ENGINE->setAudioAlwaysOn(m_key, on); });
	gl->addRow("Audio", m_alwaysOn);
	auto mkSpin = [gen](double min, double max, double val) {
		auto *s = new QDoubleSpinBox(gen);
		s->setRange(min, max);
		s->setSingleStep(0.05);
		s->setDecimals(3);
		s->setValue(val);
		return s;
	};
	m_zoom = mkSpin(0, 5, in ? in->zoom : 1);
	m_panX = mkSpin(-2, 2, in ? in->panX : 0);
	m_panY = mkSpin(-2, 2, in ? in->panY : 0);
	auto applyZP = [this]() { ENGINE->setInputZoomPan(m_key, m_zoom->value(), m_panX->value(), m_panY->value()); };
	connect(m_zoom, &QDoubleSpinBox::valueChanged, this, applyZP);
	connect(m_panX, &QDoubleSpinBox::valueChanged, this, applyZP);
	connect(m_panY, &QDoubleSpinBox::valueChanged, this, applyZP);
	gl->addRow("Zoom", m_zoom);
	gl->addRow("Pan X", m_panX);
	gl->addRow("Pan Y", m_panY);
	auto *btnRow = new QHBoxLayout();
	auto *props = new QPushButton("Source Properties…", gen);
	auto *filters = new QPushButton("Colour Correction / Chroma Key / Filters…", gen);
	connect(props, &QPushButton::clicked, this, [this]() {
		if (Input *in = ENGINE->inputByKey(m_key))
			obs_frontend_open_source_properties(in->source);
	});
	connect(filters, &QPushButton::clicked, this, [this]() {
		if (Input *in = ENGINE->inputByKey(m_key))
			obs_frontend_open_source_filters(in->source);
	});
	btnRow->addWidget(props);
	btnRow->addWidget(filters);
	gl->addRow("", btnRow);
	tabs->addTab(gen, "General");

	/* layers */
	auto *lay = new QWidget(tabs);
	auto *ll = new QVBoxLayout(lay);
	ll->addWidget(new QLabel("Each layer places another input on top of this one (picture-in-picture, "
				 "logos, lower thirds…). Position and size are % of the canvas. Changes apply live.",
				 lay));
	m_layers = new QTableWidget(kMaxLayers, 7, lay);
	m_layers->setHorizontalHeaderLabels({"On", "Input", "Preset", "X %", "Y %", "Width %", "Height %"});
	m_layers->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_layers->verticalHeader()->setDefaultSectionSize(30);
	QStringList rowLabels;
	for (int i = 1; i <= kMaxLayers; i++)
		rowLabels << QString::number(i);
	m_layers->setVerticalHeaderLabels(rowLabels);
	ll->addWidget(m_layers, 1);
	tabs->addTab(lay, "Layers");

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);

	loadLayers();
}

void InputSettingsDialog::loadLayers()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	m_loading = true;
	for (int row = 0; row < kMaxLayers; row++) {
		const InputLayer &L = in->layers[row];
		auto *on = new QCheckBox(m_layers);
		on->setChecked(L.enabled);
		m_layers->setCellWidget(row, 0, on);
		QComboBox *inputCombo = makeInputCombo(m_layers, L.inputKey, "(none)");
		/* an input cannot be a layer of itself */
		int self = inputCombo->findData(m_key);
		if (self >= 0)
			inputCombo->removeItem(self);
		m_layers->setCellWidget(row, 1, inputCombo);
		auto *preset = new QComboBox(m_layers);
		for (const auto &p : kPresets)
			preset->addItem(p.name);
		m_layers->setCellWidget(row, 2, preset);
		double vals[4] = {L.x, L.y, L.w, L.h};
		QDoubleSpinBox *spins[4];
		for (int c = 0; c < 4; c++) {
			auto *s = new QDoubleSpinBox(m_layers);
			s->setRange(c < 2 ? -100 : 0.1, c < 2 ? 200 : 400);
			s->setDecimals(1);
			s->setValue(vals[c] * 100.0);
			m_layers->setCellWidget(row, 3 + c, s);
			spins[c] = s;
			connect(s, &QDoubleSpinBox::valueChanged, this, [this, row]() { applyLayer(row); });
		}
		connect(on, &QCheckBox::toggled, this, [this, row]() { applyLayer(row); });
		connect(inputCombo, &QComboBox::currentIndexChanged, this, [this, row]() {
			if (m_loading)
				return;
			auto *combo = static_cast<QComboBox *>(m_layers->cellWidget(row, 1));
			ENGINE->setLayer(m_key, row, combo->currentData().toString());
			applyLayer(row);
		});
		connect(preset, &QComboBox::currentIndexChanged, this, [this, row, spins](int idx) {
			if (idx <= 0)
				return;
			const LayerPreset &p = kPresets[idx];
			m_loading = true;
			spins[0]->setValue(p.x * 100);
			spins[1]->setValue(p.y * 100);
			spins[2]->setValue(p.w * 100);
			spins[3]->setValue(p.h * 100);
			m_loading = false;
			applyLayer(row);
		});
	}
	m_loading = false;
}

void InputSettingsDialog::applyLayer(int row)
{
	if (m_loading)
		return;
	auto *on = static_cast<QCheckBox *>(m_layers->cellWidget(row, 0));
	auto spin = [this, row](int c) { return static_cast<QDoubleSpinBox *>(m_layers->cellWidget(row, 3 + c))->value() / 100.0; };
	ENGINE->setLayerRect(m_key, row, spin(0), spin(1), spin(2), spin(3));
	ENGINE->setLayerEnabled(m_key, row, on->isChecked());
}

/* ------------------------------------------------------------------ */
/* OutputsDialog                                                      */

OutputsDialog::OutputsDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("External Outputs");
	resize(900, 420);
	auto *root = new QVBoxLayout(this);
	auto *info = new QLabel(
		"Add as many SDI (Blackmagic DeckLink), NDI and recorder/stream outputs as you like. Each output can carry its own "
		"feed: Program, clean Program, Preview, Multiview, Overlays-only (for external keying) or any single "
		"input (ISO). SDI outputs need a DeckLink mode whose frame rate matches OBS Settings > Video.",
		this);
	info->setWordWrap(true);
	root->addWidget(info);

	m_table = new QTableWidget(0, 6, this);
	m_table->setHorizontalHeaderLabels({"#", "Name", "Type", "Feed", "Auto-start", "Status"});
	m_table->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->verticalHeader()->hide();
	root->addWidget(m_table, 1);
	connect(m_table, &QTableWidget::cellDoubleClicked, this, [this]() { editOutput(selectedId()); });

	auto *row = new QHBoxLayout();
	auto mk = [&](const QString &t) {
		auto *b = new QPushButton(t, this);
		row->addWidget(b);
		return b;
	};
	QPushButton *addSdi = mk("Add SDI Output");
	QPushButton *addNdi = mk("Add NDI Output");
	QPushButton *addRec = mk("Add Recorder / Stream");
	addRec->setToolTip("ISO-record any feed to a file, or send it over SRT / RTMP / UDP");
	addRec->setEnabled(ExternalOutputManager::ffmpegAvailable());
	connect(addRec, &QPushButton::clicked, this, [this]() {
		QString id = OUTPUTS->add("ffmpeg", QStringLiteral("Recorder %1").arg(OUTPUTS->count() + 1));
		reload();
		editOutput(id);
	});
	QPushButton *edit = mk("Configure…");
	QPushButton *del = mk("Remove");
	row->addStretch(1);
	QPushButton *start = mk("Start");
	QPushButton *stop = mk("Stop");
	QPushButton *startAll = mk("Start All");
	QPushButton *stopAll = mk("Stop All");
	root->addLayout(row);
	addSdi->setEnabled(ExternalOutputManager::decklinkAvailable());
	if (!addSdi->isEnabled())
		addSdi->setToolTip("Install Blackmagic Desktop Video to enable SDI outputs.");
	addNdi->setEnabled(ExternalOutputManager::ndiAvailable());
	if (!addNdi->isEnabled())
		addNdi->setToolTip("Install the DistroAV plugin to enable NDI outputs.");

	connect(addSdi, &QPushButton::clicked, this, [this]() {
		QString id = OUTPUTS->add("decklink", QStringLiteral("SDI %1").arg(OUTPUTS->count() + 1));
		reload();
		editOutput(id);
	});
	connect(addNdi, &QPushButton::clicked, this, [this]() {
		QString id = OUTPUTS->add("ndi", QStringLiteral("OpenMix Output %1").arg(OUTPUTS->count() + 1));
		reload();
		editOutput(id);
	});
	connect(edit, &QPushButton::clicked, this, [this]() { editOutput(selectedId()); });
	connect(del, &QPushButton::clicked, this, [this]() {
		OUTPUTS->remove(selectedId());
		reload();
	});
	connect(start, &QPushButton::clicked, this, [this]() {
		QString id = selectedId();
		if (!OUTPUTS->start(id))
			if (ExternalOutput *o = OUTPUTS->byId(id))
				QMessageBox::warning(this, "Start output", o->lastError);
		reload();
	});
	connect(stop, &QPushButton::clicked, this, [this]() {
		OUTPUTS->stop(selectedId());
		reload();
	});
	connect(startAll, &QPushButton::clicked, this, [this]() {
		OUTPUTS->startAll();
		reload();
	});
	connect(stopAll, &QPushButton::clicked, this, [this]() {
		OUTPUTS->stopAll();
		reload();
	});

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
	reload();
}

QString OutputsDialog::selectedId() const
{
	int row = m_table->currentRow();
	if (row < 0)
		return QString();
	return m_table->item(row, 0)->data(Qt::UserRole).toString();
}

void OutputsDialog::reload()
{
	QString sel = selectedId();
	m_table->setRowCount(OUTPUTS->count());
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		auto *num = new QTableWidgetItem(QString::number(i + 1));
		num->setData(Qt::UserRole, o->id);
		m_table->setItem(i, 0, num);
		m_table->setItem(i, 1, new QTableWidgetItem(o->name));
		QString type = o->kind == "ndi" ? "NDI" : o->kind == "ffmpeg" ? "Record/Stream" : "SDI";
		if (o->kind == "ffmpeg")
			type += " - " + QString::fromUtf8(obs_data_get_string(o->settings, "target")).section('/', -1);
		if (o->kind == "decklink") {
			const char *dev = obs_data_get_string(o->settings, "device_name");
			const char *mode = obs_data_get_string(o->settings, "mode_name");
			if (dev && *dev)
				type += QStringLiteral(" - %1 %2").arg(dev, mode);
		}
		m_table->setItem(i, 2, new QTableWidgetItem(type));
		m_table->setItem(i, 3, new QTableWidgetItem(ExternalOutputManager::feedLabel(o->feed)));
		m_table->setItem(i, 4, new QTableWidgetItem(o->autoStart ? "Yes" : "No"));
		bool active = OUTPUTS->isActive(o->id);
		auto *status = new QTableWidgetItem(active ? "● Running" : (o->lastError.isEmpty() ? "Stopped" : o->lastError));
		status->setForeground(active ? QColor(80, 220, 120) : (o->lastError.isEmpty() ? QColor(160, 160, 160) : QColor(255, 110, 110)));
		m_table->setItem(i, 5, status);
		if (o->id == sel)
			m_table->selectRow(i);
	}
}

void OutputsDialog::editOutput(const QString &id)
{
	if (id.isEmpty())
		return;
	OutputEditDialog dlg(id, this);
	if (dlg.exec() == QDialog::Accepted)
		reload();
}

OutputEditDialog::OutputEditDialog(const QString &id, QWidget *parent) : QDialog(parent), m_id(id)
{
	ExternalOutput *o = OUTPUTS->byId(id);
	setWindowTitle("Configure Output");
	auto *root = new QVBoxLayout(this);
	auto *form = new QFormLayout();
	root->addLayout(form);
	m_name = new QLineEdit(o->name, this);
	form->addRow("Name", m_name);
	m_feed = new QComboBox(this);
	m_feed->addItem("Program (with overlays)", "program");
	m_feed->addItem("Program clean (no overlays)", "clean");
	m_feed->addItem("Overlays only (fill + key for external keyer)", "overlays");
	m_feed->addItem("Preview", "preview");
	m_feed->addItem("Multiview", "multiview");
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		m_feed->addItem(QStringLiteral("Input %1: %2 (ISO)").arg(i + 1).arg(in->title), "input:" + in->key);
	}
	m_feed->setCurrentIndex(std::max(0, m_feed->findData(o->feed)));
	form->addRow("Feed", m_feed);

	if (o->kind == "decklink") {
		m_device = new QComboBox(this);
		m_mode = new QComboBox(this);
		m_keyer = new QComboBox(this);
		obs_properties_t *props = obs_get_output_properties("decklink_output");
		if (props) {
			obs_property_t *dev = obs_properties_get(props, "device_hash");
			for (size_t i = 0; dev && i < obs_property_list_item_count(dev); i++)
				m_device->addItem(QString::fromUtf8(obs_property_list_item_name(dev, i)),
						  QString::fromUtf8(obs_property_list_item_string(dev, i)));
			obs_property_t *key = obs_properties_get(props, "keyer");
			for (size_t i = 0; key && i < obs_property_list_item_count(key); i++)
				m_keyer->addItem(QString::fromUtf8(obs_property_list_item_name(key, i)),
						 (qlonglong)obs_property_list_item_int(key, i));
			obs_properties_destroy(props);
		}
		if (m_keyer->count() == 0) {
			m_keyer->addItem("Disabled", 0LL);
			m_keyer->addItem("External (fill + key)", 1LL);
			m_keyer->addItem("Internal", 2LL);
		}
		int d = m_device->findData(QString::fromUtf8(obs_data_get_string(o->settings, "device_hash")));
		if (d >= 0)
			m_device->setCurrentIndex(d);
		int k = m_keyer->findData((qlonglong)obs_data_get_int(o->settings, "keyer"));
		if (k >= 0)
			m_keyer->setCurrentIndex(k);
		connect(m_device, &QComboBox::currentIndexChanged, this, &OutputEditDialog::fillDecklinkModes);
		form->addRow("Device", m_device);
		form->addRow("Mode", m_mode);
		form->addRow("Keyer", m_keyer);
		if (m_device->count() == 0)
			form->addRow("", new QLabel("No DeckLink devices found.", this));
		fillDecklinkModes();
		int m = m_mode->findData((qlonglong)obs_data_get_int(o->settings, "mode_id"));
		if (m >= 0)
			m_mode->setCurrentIndex(m);
	} else if (o->kind == "ffmpeg") {
		m_target = new QLineEdit(QString::fromUtf8(obs_data_get_string(o->settings, "target")), this);
		m_target->setToolTip("File path or URL. {name} {date} {time} are replaced when the output starts. "
				     "Examples: ~/Movies/{name} {date}.mkv   srt://host:9000   rtmp://server/app/key");
		auto *browse = new QPushButton("…", this);
		connect(browse, &QPushButton::clicked, this, [this]() {
			QString f = QFileDialog::getSaveFileName(this, "Record to", m_target->text(),
								 "Video (*.mkv *.mov *.mp4 *.ts)");
			if (!f.isEmpty())
				m_target->setText(f);
		});
		auto *trow = new QHBoxLayout();
		trow->addWidget(m_target, 1);
		trow->addWidget(browse);
		form->addRow("File / URL", trow);
		m_format = new QComboBox(this);
		m_format->addItem("Matroska (.mkv, crash-safe)", "matroska");
		m_format->addItem("QuickTime (.mov)", "mov");
		m_format->addItem("MP4", "mp4");
		m_format->addItem("MPEG-TS (SRT / UDP)", "mpegts");
		m_format->addItem("FLV (RTMP)", "flv");
		m_format->setCurrentIndex(
			std::max(0, m_format->findData(QString::fromUtf8(obs_data_get_string(o->settings, "format_name")))));
		form->addRow("Container", m_format);
		m_bitrate = new QSpinBox(this);
		m_bitrate->setRange(500, 200000);
		m_bitrate->setSuffix(" kbps");
		m_bitrate->setValue((int)obs_data_get_int(o->settings, "video_bitrate"));
		form->addRow("Video bitrate", m_bitrate);
	} else {
		m_ndiName = new QLineEdit(QString::fromUtf8(obs_data_get_string(o->settings, "ndi_name")), this);
		m_ndiGroups = new QLineEdit(QString::fromUtf8(obs_data_get_string(o->settings, "ndi_groups")), this);
		form->addRow("NDI name", m_ndiName);
		form->addRow("NDI groups", m_ndiGroups);
	}
	m_autoStart = new QCheckBox("Start automatically when OBS loads", this);
	m_autoStart->setChecked(o->autoStart);
	form->addRow("", m_autoStart);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &OutputEditDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}

void OutputEditDialog::fillDecklinkModes()
{
	if (!m_mode)
		return;
	m_mode->clear();
	obs_properties_t *props = obs_get_output_properties("decklink_output");
	if (!props)
		return;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "device_hash", m_device->currentData().toString().toUtf8().constData());
	obs_property_t *dev = obs_properties_get(props, "device_hash");
	if (dev)
		obs_property_modified(dev, s); /* populates the mode list for this device */
	obs_property_t *mode = obs_properties_get(props, "mode_id");
	for (size_t i = 0; mode && i < obs_property_list_item_count(mode); i++)
		m_mode->addItem(QString::fromUtf8(obs_property_list_item_name(mode, i)),
				(qlonglong)obs_property_list_item_int(mode, i));
	obs_properties_destroy(props);
}

void OutputEditDialog::accept()
{
	ExternalOutput *o = OUTPUTS->byId(m_id);
	if (!o)
		return QDialog::reject();
	o->name = m_name->text();
	o->autoStart = m_autoStart->isChecked();
	if (m_device) {
		obs_data_set_string(o->settings, "device_hash", m_device->currentData().toString().toUtf8().constData());
		obs_data_set_string(o->settings, "device_name", m_device->currentText().toUtf8().constData());
		obs_data_set_int(o->settings, "mode_id", m_mode->currentData().toLongLong());
		obs_data_set_string(o->settings, "mode_name", m_mode->currentText().toUtf8().constData());
		obs_data_set_int(o->settings, "keyer", m_keyer->currentData().toLongLong());
	} else if (m_target) {
		obs_data_set_string(o->settings, "target", m_target->text().toUtf8().constData());
		obs_data_set_string(o->settings, "format_name", m_format->currentData().toString().toUtf8().constData());
		obs_data_set_int(o->settings, "video_bitrate", m_bitrate->value());
	} else {
		obs_data_set_string(o->settings, "ndi_name", m_ndiName->text().toUtf8().constData());
		obs_data_set_string(o->settings, "ndi_groups", m_ndiGroups->text().toUtf8().constData());
		obs_data_set_bool(o->settings, "uses_video", true);
		obs_data_set_bool(o->settings, "uses_audio", true);
	}
	OUTPUTS->setFeed(m_id, m_feed->currentData().toString());
	OUTPUTS->applySettings(m_id);
	QDialog::accept();
}

/* ------------------------------------------------------------------ */
/* TriggersDialog                                                     */

TriggersDialog::TriggersDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Triggers");
	resize(1100, 640);
	auto *root = new QVBoxLayout(this);
	auto *split = new QSplitter(Qt::Horizontal, this);
	root->addWidget(split, 1);

	/* left: list */
	auto *left = new QWidget(split);
	auto *ll = new QVBoxLayout(left);
	ll->setContentsMargins(0, 0, 0, 0);
	m_list = new QListWidget(left);
	ll->addWidget(m_list, 1);
	auto *lb = new QHBoxLayout();
	auto *add = new QPushButton("New", left);
	auto *dup = new QPushButton("Duplicate", left);
	auto *del = new QPushButton("Delete", left);
	lb->addWidget(add);
	lb->addWidget(dup);
	lb->addWidget(del);
	ll->addLayout(lb);

	/* right: editor */
	auto *right = new QWidget(split);
	auto *rl = new QVBoxLayout(right);
	rl->setContentsMargins(0, 0, 0, 0);
	auto *when = new QGroupBox("WHEN", right);
	auto *wf = new QFormLayout(when);
	m_name = new QLineEdit(when);
	m_enabled = new QCheckBox("Enabled", when);
	auto *nameRow = new QHBoxLayout();
	nameRow->addWidget(m_name, 1);
	nameRow->addWidget(m_enabled);
	wf->addRow("Name", nameRow);
	m_event = new QComboBox(when);
	for (const auto &e : TriggerManager::eventTypes())
		m_event->addItem(e.label, e.id);
	wf->addRow("Event", m_event);
	m_input = makeInputCombo(when, QString(), "(any input)");
	wf->addRow("Input", m_input);
	m_paramLabel = new QLabel("Parameter", when);
	m_param = new QLineEdit(when);
	wf->addRow(m_paramLabel, m_param);
	m_param2Label = new QLabel("Parameter 2", when);
	m_param2 = new QLineEdit(when);
	wf->addRow(m_param2Label, m_param2);
	rl->addWidget(when);
	connect(m_event, &QComboBox::currentIndexChanged, this, &TriggersDialog::updateHints);

	auto *ifBox = new QGroupBox("IF (all must be true)", right);
	auto *il = new QVBoxLayout(ifBox);
	m_conditions = new QTableWidget(0, 3, ifBox);
	m_conditions->setHorizontalHeaderLabels({"Condition", "Input / variable / from (HH:mm)", "Value / to (HH:mm)"});
	m_conditions->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
	m_conditions->verticalHeader()->hide();
	m_conditions->setMaximumHeight(130);
	il->addWidget(m_conditions);
	auto *cb = new QHBoxLayout();
	auto *addC = new QPushButton("Add condition", ifBox);
	auto *delC = new QPushButton("Remove", ifBox);
	cb->addWidget(addC);
	cb->addWidget(delC);
	cb->addStretch(1);
	il->addLayout(cb);
	rl->addWidget(ifBox);
	connect(addC, &QPushButton::clicked, this, [this]() { addConditionRow({"ProgramIs", "", ""}); });
	connect(delC, &QPushButton::clicked, this, [this]() { m_conditions->removeRow(m_conditions->currentRow()); });

	auto *doBox = new QGroupBox("DO (in order)", right);
	auto *dl = new QVBoxLayout(doBox);
	m_actions = new QTableWidget(0, 5, doBox);
	m_actions->setHorizontalHeaderLabels({"Wait (ms)", "Function", "Input", "Value", "Duration"});
	m_actions->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_actions->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	m_actions->horizontalHeader()->setSectionResizeMode(3, QHeaderView::Stretch);
	m_actions->verticalHeader()->setDefaultSectionSize(30);
	dl->addWidget(m_actions, 1);
	m_functionHelp = new QLabel(doBox);
	m_functionHelp->setWordWrap(true);
	m_functionHelp->setStyleSheet("color:#9aa1ab;");
	dl->addWidget(m_functionHelp);
	auto *ab = new QHBoxLayout();
	auto *addA = new QPushButton("Add step", doBox);
	auto *delA = new QPushButton("Remove", doBox);
	auto *up = new QPushButton("▲", doBox);
	auto *down = new QPushButton("▼", doBox);
	ab->addWidget(addA);
	ab->addWidget(delA);
	ab->addWidget(up);
	ab->addWidget(down);
	ab->addStretch(1);
	ab->addWidget(new QLabel("Values may use {input} {inputnumber} {var:name} {time} {date} {preview} {program} $trigger", doBox));
	dl->addLayout(ab);
	rl->addWidget(doBox, 1);
	connect(addA, &QPushButton::clicked, this, [this]() { addActionRow({0, "Cut", "", "", ""}); });
	connect(delA, &QPushButton::clicked, this, [this]() { m_actions->removeRow(m_actions->currentRow()); });
	auto moveRow = [this](int delta) {
		int r = m_actions->currentRow();
		int t = r + delta;
		if (r < 0 || t < 0 || t >= m_actions->rowCount())
			return;
		Trigger tr = editorToTrigger();
		std::swap(tr.actions[r], tr.actions[t]);
		m_actions->setRowCount(0);
		for (auto &a : tr.actions)
			addActionRow(a);
		m_actions->setCurrentCell(t, 1);
	};
	connect(up, &QPushButton::clicked, this, [moveRow]() { moveRow(-1); });
	connect(down, &QPushButton::clicked, this, [moveRow]() { moveRow(1); });
	connect(m_actions, &QTableWidget::currentCellChanged, this, [this](int row) {
		if (row < 0)
			return;
		auto *fc = qobject_cast<QComboBox *>(m_actions->cellWidget(row, 1));
		const FunctionInfo *f = fc ? FUNCTIONS.find(fc->currentText()) : nullptr;
		m_functionHelp->setText(f ? QStringLiteral("%1 — %2%3")
						    .arg(f->name, f->description,
							 f->valueHint.isEmpty() ? QString() : "  (Value: " + f->valueHint + ")")
					  : QString());
	});

	split->addWidget(left);
	split->addWidget(right);
	split->setSizes({280, 820});

	auto *bottom = new QHBoxLayout();
	auto *test = new QPushButton("Test (fire now)", this);
	auto *apply = new QPushButton("Save Trigger", this);
	apply->setDefault(true);
	auto *close = new QPushButton("Close", this);
	bottom->addWidget(test);
	bottom->addStretch(1);
	bottom->addWidget(apply);
	bottom->addWidget(close);
	root->addLayout(bottom);

	connect(test, &QPushButton::clicked, this, [this]() {
		save();
		TRIGGERS->fire(m_currentId, ENGINE->previewKey());
	});
	connect(apply, &QPushButton::clicked, this, &TriggersDialog::save);
	connect(close, &QPushButton::clicked, this, [this]() {
		save();
		accept();
	});
	connect(add, &QPushButton::clicked, this, [this]() {
		save();
		Trigger t;
		t.name = QStringLiteral("Trigger %1").arg(TRIGGERS->count() + 1);
		t.actions.append({0, "Cut", "", "", ""});
		m_currentId = TRIGGERS->add(t);
		reloadList();
	});
	connect(dup, &QPushButton::clicked, this, [this]() {
		save();
		if (m_currentId.isEmpty())
			return;
		Trigger t = editorToTrigger();
		t.id.clear();
		t.name += " (copy)";
		m_currentId = TRIGGERS->add(t);
		reloadList();
	});
	connect(del, &QPushButton::clicked, this, [this]() {
		if (m_currentId.isEmpty())
			return;
		TRIGGERS->remove(m_currentId);
		m_currentId.clear();
		reloadList();
	});
	connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
		if (row < 0)
			return;
		QString id = m_list->item(row)->data(Qt::UserRole).toString();
		if (id == m_currentId)
			return;
		save();
		loadEditor(id);
	});
	connect(m_list, &QListWidget::itemChanged, this, [this](QListWidgetItem *item) {
		Trigger *t = TRIGGERS->byId(item->data(Qt::UserRole).toString());
		if (!t)
			return;
		bool on = item->checkState() == Qt::Checked;
		if (t->enabled != on) {
			Trigger copy = *t;
			copy.enabled = on;
			TRIGGERS->update(t->id, copy);
			if (t->id == m_currentId)
				m_enabled->setChecked(on);
		}
	});

	if (TRIGGERS->count())
		m_currentId = TRIGGERS->at(0)->id;
	reloadList();
}

void TriggersDialog::reloadList()
{
	m_list->blockSignals(true);
	m_list->clear();
	int sel = -1;
	for (int i = 0; i < TRIGGERS->count(); i++) {
		Trigger *t = TRIGGERS->at(i);
		auto *item = new QListWidgetItem(t->name, m_list);
		item->setData(Qt::UserRole, t->id);
		item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
		item->setCheckState(t->enabled ? Qt::Checked : Qt::Unchecked);
		item->setToolTip(t->event);
		if (t->id == m_currentId)
			sel = i;
	}
	m_list->blockSignals(false);
	if (sel >= 0) {
		m_list->blockSignals(true);
		m_list->setCurrentRow(sel);
		m_list->blockSignals(false);
		loadEditor(m_currentId);
	} else {
		loadEditor(QString());
	}
}

void TriggersDialog::addConditionRow(const TriggerCondition &c)
{
	int row = m_conditions->rowCount();
	m_conditions->insertRow(row);
	auto *type = new QComboBox(m_conditions);
	type->addItems(TriggerManager::conditionTypes());
	type->setCurrentText(c.type);
	m_conditions->setCellWidget(row, 0, type);
	m_conditions->setItem(row, 1, new QTableWidgetItem(c.arg1));
	m_conditions->setItem(row, 2, new QTableWidgetItem(c.arg2));
}

void TriggersDialog::addActionRow(const TriggerAction &a)
{
	int row = m_actions->rowCount();
	m_actions->insertRow(row);
	auto *delay = new QSpinBox(m_actions);
	delay->setRange(0, 3600000);
	delay->setSingleStep(100);
	delay->setValue(a.delayMs);
	m_actions->setCellWidget(row, 0, delay);
	QComboBox *fn = makeFunctionCombo(m_actions, a.function);
	m_actions->setCellWidget(row, 1, fn);
	m_actions->setCellWidget(row, 2, makeActionInputCombo(m_actions, a.input));
	m_actions->setItem(row, 3, new QTableWidgetItem(a.value));
	m_actions->setItem(row, 4, new QTableWidgetItem(a.duration));
	connect(fn, &QComboBox::currentTextChanged, this, [this, row](const QString &name) {
		const FunctionInfo *f = FUNCTIONS.find(name);
		if (m_actions->currentRow() == row || m_actions->currentRow() < 0)
			m_functionHelp->setText(f ? f->name + " — " + f->description : "Unknown function");
	});
}

void TriggersDialog::loadEditor(const QString &id)
{
	m_currentId = id;
	Trigger *t = TRIGGERS->byId(id);
	bool has = t != nullptr;
	for (QWidget *w : {(QWidget *)m_name, (QWidget *)m_enabled, (QWidget *)m_event, (QWidget *)m_input,
			   (QWidget *)m_param, (QWidget *)m_param2, (QWidget *)m_conditions, (QWidget *)m_actions})
		w->setEnabled(has);
	m_conditions->setRowCount(0);
	m_actions->setRowCount(0);
	if (!t) {
		m_name->clear();
		return;
	}
	m_name->setText(t->name);
	m_enabled->setChecked(t->enabled);
	m_event->setCurrentIndex(std::max(0, m_event->findData(t->event)));
	m_input->setCurrentIndex(std::max(0, m_input->findData(t->input)));
	m_param->setText(t->param);
	m_param2->setText(t->param2);
	for (auto &c : t->conditions)
		addConditionRow(c);
	for (auto &a : t->actions)
		addActionRow(a);
	updateHints();
}

void TriggersDialog::updateHints()
{
	QString id = m_event->currentData().toString();
	for (const auto &e : TriggerManager::eventTypes()) {
		if (e.id != id)
			continue;
		m_input->setEnabled(e.usesInput && !m_currentId.isEmpty());
		m_paramLabel->setText(e.paramHint.isEmpty() ? "Parameter" : e.paramHint);
		m_param->setEnabled(!e.paramHint.isEmpty());
		m_param2Label->setText(e.param2Hint.isEmpty() ? "Parameter 2" : e.param2Hint);
		m_param2->setEnabled(!e.param2Hint.isEmpty());
		if (e.id == "Hotkey")
			m_paramLabel->setText("Bind the key in OBS Settings > Hotkeys (\"OpenMix trigger: <name>\")");
	}
}

Trigger TriggersDialog::editorToTrigger() const
{
	Trigger t;
	t.id = m_currentId;
	t.name = m_name->text();
	t.enabled = m_enabled->isChecked();
	t.event = m_event->currentData().toString();
	t.input = m_input->currentData().toString();
	t.param = m_param->text();
	t.param2 = m_param2->text();
	for (int r = 0; r < m_conditions->rowCount(); r++) {
		auto *type = static_cast<QComboBox *>(m_conditions->cellWidget(r, 0));
		auto text = [this, r](int c) {
			QTableWidgetItem *i = m_conditions->item(r, c);
			return i ? i->text() : QString();
		};
		t.conditions.append({type->currentText(), text(1), text(2)});
	}
	for (int r = 0; r < m_actions->rowCount(); r++) {
		TriggerAction a;
		a.delayMs = static_cast<QSpinBox *>(m_actions->cellWidget(r, 0))->value();
		a.function = static_cast<QComboBox *>(m_actions->cellWidget(r, 1))->currentText();
		a.input = comboValue(static_cast<QComboBox *>(m_actions->cellWidget(r, 2)));
		QTableWidgetItem *v = m_actions->item(r, 3), *d = m_actions->item(r, 4);
		a.value = v ? v->text() : QString();
		a.duration = d ? d->text() : QString();
		t.actions.append(a);
	}
	return t;
}

void TriggersDialog::save()
{
	if (m_currentId.isEmpty() || !TRIGGERS->byId(m_currentId))
		return;
	TRIGGERS->update(m_currentId, editorToTrigger());
	for (int i = 0; i < m_list->count(); i++) {
		QListWidgetItem *item = m_list->item(i);
		if (item->data(Qt::UserRole).toString() == m_currentId) {
			m_list->blockSignals(true);
			item->setText(m_name->text());
			item->setCheckState(m_enabled->isChecked() ? Qt::Checked : Qt::Unchecked);
			m_list->blockSignals(false);
		}
	}
}

/* ------------------------------------------------------------------ */
/* ShortcutsDialog                                                    */

ShortcutsDialog::ShortcutsDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Shortcuts");
	resize(900, 520);
	auto *root = new QVBoxLayout(this);
	root->addWidget(new QLabel("Keys work while the OpenMix window is focused. For system-wide keys and "
				   "MIDI/Stream Deck use OBS Settings > Hotkeys (\"OpenMix: …\") or the Web API.",
				   this));
	m_table = new QTableWidget(0, 5, this);
	m_table->setHorizontalHeaderLabels({"Key", "Function", "Input", "Value", "Duration"});
	m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	m_table->verticalHeader()->setDefaultSectionSize(30);
	root->addWidget(m_table, 1);
	for (const Shortcut &s : SHORTCUTS->list())
		addRow(s);
	auto *row = new QHBoxLayout();
	auto *add = new QPushButton("Add", this);
	auto *del = new QPushButton("Remove", this);
	auto *defaults = new QPushButton("Restore Defaults", this);
	row->addWidget(add);
	row->addWidget(del);
	row->addWidget(defaults);
	row->addStretch(1);
	root->addLayout(row);
	connect(add, &QPushButton::clicked, this, [this]() { addRow({"", "Cut", "", "", ""}); });
	connect(del, &QPushButton::clicked, this, [this]() { m_table->removeRow(m_table->currentRow()); });
	connect(defaults, &QPushButton::clicked, this, [this]() {
		SHORTCUTS->loadDefaults();
		m_table->setRowCount(0);
		for (const Shortcut &s : SHORTCUTS->list())
			addRow(s);
	});
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &ShortcutsDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}

void ShortcutsDialog::addRow(const Shortcut &s)
{
	int row = m_table->rowCount();
	m_table->insertRow(row);
	auto *key = new QKeySequenceEdit(QKeySequence(s.keys, QKeySequence::PortableText), m_table);
	m_table->setCellWidget(row, 0, key);
	m_table->setCellWidget(row, 1, makeFunctionCombo(m_table, s.function));
	m_table->setCellWidget(row, 2, makeActionInputCombo(m_table, s.input));
	m_table->setItem(row, 3, new QTableWidgetItem(s.value));
	m_table->setItem(row, 4, new QTableWidgetItem(s.duration));
}

void ShortcutsDialog::accept()
{
	QVector<Shortcut> list;
	for (int r = 0; r < m_table->rowCount(); r++) {
		Shortcut s;
		s.keys = static_cast<QKeySequenceEdit *>(m_table->cellWidget(r, 0))
				 ->keySequence()
				 .toString(QKeySequence::PortableText);
		s.function = static_cast<QComboBox *>(m_table->cellWidget(r, 1))->currentText();
		s.input = comboValue(static_cast<QComboBox *>(m_table->cellWidget(r, 2)));
		QTableWidgetItem *v = m_table->item(r, 3), *d = m_table->item(r, 4);
		s.value = v ? v->text() : QString();
		s.duration = d ? d->text() : QString();
		if (!s.keys.isEmpty())
			list.append(s);
	}
	SHORTCUTS->setList(list);
	QDialog::accept();
}

/* ------------------------------------------------------------------ */
/* SettingsDialog                                                     */

SettingsDialog::SettingsDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("OpenMix Settings");
	resize(560, 520);
	auto *root = new QVBoxLayout(this);
	auto *tabs = new QTabWidget(this);
	root->addWidget(tabs, 1);

	auto *gen = new QWidget(tabs);
	auto *gf = new QFormLayout(gen);
	m_overlayCount = new QSpinBox(gen);
	m_overlayCount->setRange(1, kMaxOverlayChannels);
	m_overlayCount->setValue(ENGINE->overlayChannelCount());
	gf->addRow("Overlay channels", m_overlayCount);
	m_ftbDuration = new QSpinBox(gen);
	m_ftbDuration->setRange(0, 60000);
	m_ftbDuration->setSuffix(" ms");
	m_ftbDuration->setValue(ENGINE->ftbDurationMs());
	gf->addRow("Fade to black duration", m_ftbDuration);
	auto &st = OpenMixSettings::get();
	m_openOnStartup = new QCheckBox("Open the OpenMix window when OBS starts", gen);
	m_openOnStartup->setChecked(st.openOnStartup);
	m_takeOver = new QCheckBox("Make OBS stream/record/virtual-cam use the OpenMix output", gen);
	m_takeOver->setChecked(st.takeOverProgram);
	m_hideObs = new QCheckBox("Minimise the OBS window when OpenMix opens", gen);
	m_hideObs->setChecked(st.hideObsWindow);
	gf->addRow("", m_openOnStartup);
	gf->addRow("", m_takeOver);
	gf->addRow("", m_hideObs);
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	gf->addRow("Video format",
		   new QLabel(QStringLiteral("%1x%2 @ %3 fps (change in OBS Settings > Video)")
				      .arg(ovi.base_width)
				      .arg(ovi.base_height)
				      .arg(ovi.fps_den ? (double)ovi.fps_num / ovi.fps_den : 0.0, 0, 'f', 2),
			      gen));
	tabs->addTab(gen, "General");

	auto *api = new QWidget(tabs);
	auto *af = new QFormLayout(api);
	ApiServer::Settings s = API_SERVER->settings();
	m_httpEnabled = new QCheckBox("Enable Web API + Web Controller", api);
	m_httpEnabled->setChecked(s.httpEnabled);
	m_httpPort = new QSpinBox(api);
	m_httpPort->setRange(1, 65535);
	m_httpPort->setValue(s.httpPort);
	m_tcpEnabled = new QCheckBox("Enable TCP API", api);
	m_tcpEnabled->setChecked(s.tcpEnabled);
	m_tcpPort = new QSpinBox(api);
	m_tcpPort->setRange(1, 65535);
	m_tcpPort->setValue(s.tcpPort);
	m_localhostOnly = new QCheckBox("Only accept connections from this computer", api);
	m_localhostOnly->setChecked(s.localhostOnly);
	m_allowLocalOnly = new QCheckBox("Allow RunCommand from the network (dangerous)", api);
	m_allowLocalOnly->setChecked(s.allowLocalOnlyFunctions);
	af->addRow("", m_httpEnabled);
	af->addRow("HTTP port", m_httpPort);
	af->addRow("", m_tcpEnabled);
	af->addRow("TCP port", m_tcpPort);
	af->addRow("", m_localhostOnly);
	af->addRow("", m_allowLocalOnly);
	auto *status = new QLabel(api);
	status->setWordWrap(true);
	status->setText(QStringLiteral("HTTP: %1   TCP: %2%3\n\nWeb controller: http://<this computer>:%4/\n"
				       "API: http://<this computer>:%4/api/?Function=Cut&Input=1\n"
				       "Function list: http://<this computer>:%4/functions\n\n"
				       "The HTTP and TCP APIs follow vMix conventions, so Bitfocus Companion's vMix "
				       "module, Stream Deck vMix plugins and vMix tally lights can control OpenMix.")
				.arg(API_SERVER->httpRunning() ? "running" : "stopped")
				.arg(API_SERVER->tcpRunning() ? "running" : "stopped")
				.arg(API_SERVER->lastError().isEmpty() ? QString() : "  (" + API_SERVER->lastError() + ")")
				.arg(s.httpPort));
	af->addRow(status);
	tabs->addTab(api, "Web API");

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}

void SettingsDialog::accept()
{
	ENGINE->setOverlayChannelCount(m_overlayCount->value());
	ENGINE->setFtbDuration(m_ftbDuration->value());
	auto &st = OpenMixSettings::get();
	st.openOnStartup = m_openOnStartup->isChecked();
	st.takeOverProgram = m_takeOver->isChecked();
	st.hideObsWindow = m_hideObs->isChecked();
	st.save();
	if (st.takeOverProgram)
		ENGINE->takeOverProgram();

	ApiServer::Settings s;
	s.httpEnabled = m_httpEnabled->isChecked();
	s.httpPort = m_httpPort->value();
	s.tcpEnabled = m_tcpEnabled->isChecked();
	s.tcpPort = m_tcpPort->value();
	s.localhostOnly = m_localhostOnly->isChecked();
	s.allowLocalOnlyFunctions = m_allowLocalOnly->isChecked();
	API_SERVER->setSettings(s);
	QDialog::accept();
}

/* ------------------------------------------------------------------ */
/* FunctionReferenceDialog                                            */

FunctionReferenceDialog::FunctionReferenceDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Function Reference");
	resize(820, 640);
	auto *root = new QVBoxLayout(this);
	auto *view = new QTextBrowser(this);
	QString html = "<style>td{padding:2px 8px;vertical-align:top} h3{margin-top:14px}</style>";
	html += "<p>Use these from triggers, shortcuts, the Web API "
		"(<code>/api/?Function=Name&amp;Input=1&amp;Value=…</code>) or the TCP API "
		"(<code>FUNCTION Name Input=1&amp;Value=…</code>). Input accepts a number, title or key.</p>";
	for (const QString &cat : FUNCTIONS.categories()) {
		html += "<h3>" + cat.toHtmlEscaped() + "</h3><table>";
		for (auto *f : FUNCTIONS.inCategory(cat))
			html += QStringLiteral("<tr><td><b>%1</b></td><td>%2</td><td>%3</td><td>%4</td></tr>")
					.arg(f->name.toHtmlEscaped(), f->usesInput ? "Input" : "",
					     f->valueHint.isEmpty() ? "" : "Value: " + f->valueHint.toHtmlEscaped(),
					     f->description.toHtmlEscaped());
		html += "</table>";
	}
	view->setHtml(html);
	root->addWidget(view);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}
