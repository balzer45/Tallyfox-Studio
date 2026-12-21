/*
 * Tallyfox Studio - dialogs
 */
#include "../global-audio.hpp"
#include "displays-covered.hpp"
#include "dialogs.hpp"
#include "obs-display.hpp"
#include "box-canvas.hpp"
#include "../video-settings.hpp"
#include "../engine.hpp"
#include "../functions.hpp"
#include "../outputs.hpp"
#include "../shortcuts.hpp"
#include "../api-server.hpp"
#include "../settings.hpp"
#include "../updater.hpp"
#include "../media-files.hpp"
#include "../calls.hpp"
#include "../input-props.hpp"
#include "../playlist.hpp"
#include "list-editor.hpp"

#include <obs-frontend-api.h>

#include <QCheckBox>
#include <QFile>
#include <QUrl>
#include <QClipboard>
#include <QSysInfo>
#include <QColorDialog>
#include <QComboBox>
#include <QUuid>
#include <QDialogButtonBox>
#include <QMenu>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <deque>
#include <util/platform.h>
#include "qr-code.hpp"
#include "../midi.hpp"
#include "../replay.hpp"
#include "../motion.hpp"
#include "../scoreboard.hpp"
#include "../production-clock.hpp"
#include "prod-clock-window.hpp"
#include "../jingles.hpp"
#include "../device-audio.hpp"
#include "screen-mode.hpp"
#include "jingle-pad.hpp"
#include <QJsonObject>
#include <QJsonDocument>
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QDesktopServices>
#include <QTimer>
#include <QAbstractItemView>
#include <QGridLayout>
#include <QSplitter>
#include <QSpinBox>
#include <QGuiApplication>
#include <QGroupBox>
#include <QSlider>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QKeySequenceEdit>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QCompleter>
#include <QKeyEvent>
#include <QScreen>
#include <QFrame>
#include <QStandardItemModel>
#include <QScreen>
#include <QScrollArea>
#include <QSpinBox>
#include <QSplitter>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTableWidget>
#include <QTextBrowser>
#include <QTimer>
#include <QVBoxLayout>
#include "title-studio.hpp"
#include "../title-source.hpp"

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

/* function picker search: hide what doesn't match, open up the rest */
static bool filterFunctionTree(QTreeWidgetItem *it, const QStringList &words)
{
	if (it->data(0, Qt::UserRole).isValid()) {
		QString hay = it->text(0) + " " + it->text(1);
		bool ok = true;
		for (const QString &w : words)
			ok = ok && hay.contains(w, Qt::CaseInsensitive);
		it->setHidden(!ok);
		return ok;
	}
	/* a word naming the section or group shows all of it */
	QString title = it->data(0, Qt::UserRole + 1).toString();
	QStringList rest;
	for (const QString &w : words)
		if (!title.contains(w, Qt::CaseInsensitive))
			rest << w;
	bool any = false;
	for (int i = 0; i < it->childCount(); i++)
		any = filterFunctionTree(it->child(i), rest) || any;
	it->setHidden(!any);
	it->setExpanded(any && !words.isEmpty());
	return any;
}

/* A function picker: an editable combo (type to search, anywhere in the name) whose
 * drop-down is a searchable list in sections and groups instead of one long list. */
namespace {
class FunctionCombo : public QComboBox {
public:
	using QComboBox::QComboBox;

	void showPopup() override
	{
		auto *pop = new QFrame(this, Qt::Popup);
		pop->setAttribute(Qt::WA_DeleteOnClose);
		pop->setFrameShape(QFrame::StyledPanel);
		auto *l = new QVBoxLayout(pop);
		l->setContentsMargins(6, 6, 6, 6);
		l->setSpacing(4);
		auto *search = new QLineEdit(pop);
		search->setPlaceholderText("Search functions (name or what it does)…");
		search->setClearButtonEnabled(true);
		l->addWidget(search);
		auto *tree = new QTreeWidget(pop);
		tree->setColumnCount(2);
		tree->setHeaderHidden(true);
		tree->setRootIsDecorated(true);
		tree->setUniformRowHeights(true);
		tree->setExpandsOnDoubleClick(false);
		tree->setTextElideMode(Qt::ElideRight);
		l->addWidget(tree, 1);
		auto *hint = new QLabel(pop);
		hint->setWordWrap(true);
		hint->setStyleSheet("color: palette(placeholder-text);");
		l->addWidget(hint);

		/* build: section > group > function */
		QFont bold = tree->font();
		bold.setBold(true);
		QHash<QString, QTreeWidgetItem *> sections, groups;
		QTreeWidgetItem *currentLeaf = nullptr;
		const QString cur = currentText().trimmed();
		for (const FunctionInfo *f : FUNCTIONS.ordered()) {
			auto place = FunctionRegistry::placeOf(*f);
			QTreeWidgetItem *sec = sections.value(place.section);
			if (!sec) {
				sec = new QTreeWidgetItem(tree, {place.section});
				sec->setFont(0, bold);
				sec->setFlags(Qt::ItemIsEnabled);
				sec->setFirstColumnSpanned(true);
				sections.insert(place.section, sec);
			}
			QString gk = place.section + "/" + place.group;
			QTreeWidgetItem *grp = groups.value(gk);
			if (!grp) {
				/* a section with one group of the same name needs no extra level */
				grp = place.group == place.section ? sec : new QTreeWidgetItem(sec, {place.group});
				if (grp != sec) {
					grp->setFlags(Qt::ItemIsEnabled);
					grp->setFirstColumnSpanned(true);
				}
				groups.insert(gk, grp);
			}
			auto *leaf = new QTreeWidgetItem(grp, {f->name, f->description});
			leaf->setData(0, Qt::UserRole, f->name);
			leaf->setToolTip(0, f->name + " — " + f->description +
						    (f->valueHint.isEmpty() ? QString() : "\nValue: " + f->valueHint));
			leaf->setToolTip(1, leaf->toolTip(0));
			if (f->name.compare(cur, Qt::CaseInsensitive) == 0)
				currentLeaf = leaf;
		}
		/* counts on the headings */
		std::function<int(QTreeWidgetItem *)> count = [&](QTreeWidgetItem *it) {
			if (it->data(0, Qt::UserRole).isValid())
				return 1;
			int n = 0;
			for (int i = 0; i < it->childCount(); i++)
				n += count(it->child(i));
			return n;
		};
		std::function<void(QTreeWidgetItem *)> label = [&](QTreeWidgetItem *it) {
			if (it->data(0, Qt::UserRole).isValid())
				return;
			it->setData(0, Qt::UserRole + 1, it->text(0));
			it->setText(0, QStringLiteral("%1  (%2)").arg(it->text(0)).arg(count(it)));
			for (int i = 0; i < it->childCount(); i++)
				label(it->child(i));
		};
		for (int i = 0; i < tree->topLevelItemCount(); i++)
			label(tree->topLevelItem(i));

		auto showCurrent = [tree, currentLeaf]() {
			tree->collapseAll();
			if (!currentLeaf)
				return;
			for (QTreeWidgetItem *p = currentLeaf->parent(); p; p = p->parent())
				p->setExpanded(true);
			tree->setCurrentItem(currentLeaf);
			tree->scrollToItem(currentLeaf, QAbstractItemView::PositionAtCenter);
		};
		showCurrent();

		auto describe = [hint](QTreeWidgetItem *it) {
			const FunctionInfo *f = it ? FUNCTIONS.find(it->data(0, Qt::UserRole).toString()) : nullptr;
			hint->setText(f ? QStringLiteral("<b>%1</b>%2 — %3%4")
						  .arg(f->name.toHtmlEscaped(), f->usesInput ? " [Input]" : "",
						       f->description.toHtmlEscaped(),
						       f->valueHint.isEmpty()
							       ? QString()
							       : "<br>Value: " + f->valueHint.toHtmlEscaped())
					: QStringLiteral("Click a section to open it, or type to search all %1 functions.")
						  .arg(FUNCTIONS.names().size()));
		};
		describe(currentLeaf);
		connect(tree, &QTreeWidget::currentItemChanged, pop,
			[describe](QTreeWidgetItem *it, QTreeWidgetItem *) { describe(it); });

		connect(search, &QLineEdit::textChanged, pop, [tree, showCurrent](const QString &t) {
			QStringList words = t.split(' ', Qt::SkipEmptyParts);
			for (int i = 0; i < tree->topLevelItemCount(); i++)
				filterFunctionTree(tree->topLevelItem(i), words);
			if (words.isEmpty()) {
				showCurrent();
				return;
			}
			/* select the first match so Enter takes it */
			for (QTreeWidgetItemIterator it(tree, QTreeWidgetItemIterator::NotHidden); *it; ++it)
				if ((*it)->data(0, Qt::UserRole).isValid()) {
					tree->setCurrentItem(*it);
					break;
				}
		});

		auto pick = [this, pop](QTreeWidgetItem *it) {
			if (!it)
				return;
			if (!it->data(0, Qt::UserRole).isValid()) {
				it->setExpanded(!it->isExpanded());
				return;
			}
			QString name = it->data(0, Qt::UserRole).toString();
			int i = findText(name);
			if (i >= 0)
				setCurrentIndex(i);
			setCurrentText(name);
			pop->close();
		};
		connect(tree, &QTreeWidget::itemClicked, pop, [pick](QTreeWidgetItem *it, int) { pick(it); });
		connect(tree, &QTreeWidget::itemActivated, pop, [pick](QTreeWidgetItem *it, int) { pick(it); });
		connect(search, &QLineEdit::returnPressed, pop, [tree, pick]() { pick(tree->currentItem()); });
		/* arrow keys in the search field move through the list */
		search->installEventFilter(new ArrowForwarder(tree, search));

		QRect avail = screen() ? screen()->availableGeometry() : QRect(0, 0, 1920, 1080);
		QSize sz(std::max(width(), 640), std::min(520, avail.height() - 40));
		QPoint at = mapToGlobal(QPoint(0, height()));
		if (at.y() + sz.height() > avail.bottom())
			at.setY(std::max(avail.top(), mapToGlobal(QPoint(0, 0)).y() - sz.height()));
		at.setX(std::clamp(at.x(), avail.left(), std::max(avail.left(), avail.right() - sz.width())));
		pop->resize(sz);
		pop->move(at);
		tree->setColumnWidth(0, 230);
		pop->show();
		search->setFocus();
	}

private:
	/* Up/Down/PageUp/PageDown typed in the search box go to the list */
	struct ArrowForwarder : QObject {
		QTreeWidget *tree;
		ArrowForwarder(QTreeWidget *t, QObject *parent) : QObject(parent), tree(t) {}
		bool eventFilter(QObject *, QEvent *e) override
		{
			if (e->type() != QEvent::KeyPress)
				return false;
			int k = static_cast<QKeyEvent *>(e)->key();
			if (k != Qt::Key_Up && k != Qt::Key_Down && k != Qt::Key_PageUp && k != Qt::Key_PageDown)
				return false;
			QKeyEvent copy(QEvent::KeyPress, k, Qt::NoModifier);
			QCoreApplication::sendEvent(tree, &copy);
			return true;
		}
	};
};
} // namespace

/* a heading row in a combo's list: shown, not choosable */
static void addComboHeading(QComboBox *c, const QString &text)
{
	c->addItem(text);
	if (auto *m = qobject_cast<QStandardItemModel *>(c->model())) {
		QStandardItem *it = m->item(c->count() - 1);
		it->setFlags(Qt::NoItemFlags);
		QFont f = it->font();
		f.setBold(true);
		it->setFont(f);
	}
}

QComboBox *makeFunctionCombo(QWidget *parent, const QString &current)
{
	auto *c = new FunctionCombo(parent);
	c->setEditable(true);
	c->setInsertPolicy(QComboBox::NoInsert);
	for (const FunctionInfo *f : FUNCTIONS.ordered()) {
		auto place = FunctionRegistry::placeOf(*f);
		c->addItem(f->name, f->name);
		c->setItemData(c->count() - 1,
			       QStringLiteral("[%1 › %2] %3").arg(place.section, place.group, f->description),
			       Qt::ToolTipRole);
	}
	/* typing finds a function by any part of its name */
	c->completer()->setFilterMode(Qt::MatchContains);
	c->completer()->setCompletionMode(QCompleter::PopupCompletion);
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
	if (idx < 0 && !QUuid::fromString(value).isNull()) {
		/* the step points at an input that has been removed: say so instead of showing a key */
		c->addItem(QStringLiteral("⚠ Input removed"), value);
		idx = c->count() - 1;
		c->setItemData(idx, QColor(0xff, 0x6b, 0x6b), Qt::ForegroundRole);
		c->setToolTip("This step's input was removed from the project, so the step fails. Pick another input.");
	}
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

/* M A B C D E checkboxes */
static QWidget *makeBusChecks(QWidget *parent, uint32_t mask, std::vector<QCheckBox *> &out)
{
	auto *w = new QWidget(parent);
	auto *h = new QHBoxLayout(w);
	h->setContentsMargins(0, 0, 0, 0);
	for (int b = 0; b < kAudioBuses; b++) {
		auto *cb = new QCheckBox(OpenMixEngine::busName(b), w);
		cb->setToolTip(OpenMixEngine::busLongName(b) + (b == 0 ? " (OBS track 1)" : QStringLiteral(" (OBS track %1)").arg(b + 1)));
		cb->setChecked(mask & (1u << b));
		h->addWidget(cb);
		out.push_back(cb);
	}
	h->addStretch(1);
	return w;
}

static uint32_t busChecksMask(const std::vector<QCheckBox *> &checks)
{
	uint32_t m = 0;
	for (size_t b = 0; b < checks.size(); b++)
		if (checks[b]->isChecked())
			m |= 1u << b;
	return m;
}

/* ------------------------------------------------------------------ */
/* RecordFileWidget                                                   */

static const char *const kDateTimeSuffix = " - {date} - {time}";
static const char *const kTakeWord = " - Take";
enum AddToName { AddDateTime = 0, AddTake = 1, AddNothing = 2 };

RecordFileWidget::RecordFileWidget(obs_data_t *s, bool fixedName, std::function<QString()> previewName,
				   QWidget *parent)
	: QWidget(parent),
	  m_fixedName(fixedName),
	  m_previewName(std::move(previewName))
{
	auto *form = new QFormLayout(this);
	form->setContentsMargins(0, 0, 0, 0);

	m_folder = new QLineEdit(this);
	auto *browse = new QPushButton("Choose…", this);
	connect(browse, &QPushButton::clicked, this, [this]() {
		const QString d = QFileDialog::getExistingDirectory(this, "Save recordings in", m_folder->text());
		if (!d.isEmpty())
			m_folder->setText(QDir::toNativeSeparators(d));
	});
	auto *frow = new QHBoxLayout();
	frow->addWidget(m_folder, 1);
	frow->addWidget(browse);
	form->addRow("Folder", frow);

	if (!m_fixedName) {
		m_fileName = new QLineEdit(this);
		m_fileName->setPlaceholderText("the name of what it records (Program, Camera 1…)");
		m_fileName->setToolTip("The file name, without the folder or the format. Left empty, the file is named "
				       "after what it records.");
		form->addRow("File name", m_fileName);
	}

	m_addTo = new QComboBox(this);
	m_addTo->addItem(QStringLiteral("The date and time  (Name - %1)")
				 .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd - HH.mm.ss")),
			 AddDateTime);
	m_addTo->addItem("A take number that counts up  (Name - Take 1, Take 2…)", AddTake);
	m_addTo->addItem("Nothing  (the same name again gets (2), (3)…)", AddNothing);
	form->addRow("Add to the name", m_addTo);

	m_takeRow = new QWidget(this);
	auto *tl = new QHBoxLayout(m_takeRow);
	tl->setContentsMargins(0, 0, 0, 0);
	m_take = new QSpinBox(m_takeRow);
	m_take->setRange(1, 999999999);
	m_take->setToolTip("Goes up by one after each recording. Numbers already used by a file in the folder "
			   "are skipped, so nothing is ever recorded over.");
	tl->addWidget(m_take);
	tl->addStretch(1);
	form->addRow("Next take", m_takeRow);

	m_format = new QComboBox(this);
	m_format->addItem("MKV - survives a crash or power cut (recommended)", "mkv");
	m_format->addItem("MP4", "mp4");
	m_format->addItem("MOV (QuickTime)", "mov");
	m_format->addItem("MPEG-TS", "ts");
	m_format->addItem("FLV - keeps only the first audio track", "flv");
	m_format->setToolTip("MP4 and MOV files are unreadable if the recording is cut off (a crash, a power "
			     "cut, a full disk). MKV keeps everything recorded up to that moment; OBS's File > "
			     "Remux Recordings turns it into MP4 afterwards.");
	form->addRow("Format", m_format);

	m_next = new QLabel(this);
	m_next->setWordWrap(true);
	m_next->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_next->setStyleSheet("color:#9aa3ad;");
	form->addRow("Next file", m_next);

	connect(m_folder, &QLineEdit::textChanged, this, [this]() { refreshPreview(); });
	if (m_fileName)
		connect(m_fileName, &QLineEdit::textChanged, this, [this]() { refreshPreview(); });
	connect(m_addTo, &QComboBox::currentIndexChanged, this, [this]() { refreshPreview(); });
	connect(m_take, &QSpinBox::valueChanged, this, [this]() { refreshPreview(); });
	connect(m_format, &QComboBox::currentIndexChanged, this, [this]() { refreshPreview(); });
	load(s);
}

void RecordFileWidget::load(obs_data_t *s)
{
	/* read the template back as folder / name / what is added / format */
	QString t = QString::fromUtf8(obs_data_get_string(s, "target")).trimmed();
	if (t.isEmpty())
		t = ExternalOutputManager::defaultRecordTarget();
	if (t == "~")
		t = QDir::homePath() + "/";
	else if (t.startsWith("~/"))
		t = QDir::homePath() + t.mid(1);
	if (t.endsWith('/') || t.endsWith('\\') || QFileInfo(t).isDir())
		t = QDir(t).absolutePath() + "/" + QLatin1String(ExternalOutputManager::kDefaultFileName) + ".mkv";
	static const QStringList exts = {"mkv", "mov", "mp4", "ts", "flv"};
	QFileInfo fi(t);
	QString ext = fi.suffix().toLower();
	QString base = fi.fileName();
	if (exts.contains(ext))
		base.chop(ext.size() + 1);
	else
		ext = "mkv";
	QString folder = fi.path();
	if (folder.isEmpty() || folder == "." || QDir::isRelativePath(folder))
		folder = QDir::isRelativePath(folder) && folder != "." && !folder.isEmpty()
				 ? ExternalOutputManager::defaultRecordFolder() + "/" + folder
				 : ExternalOutputManager::defaultRecordFolder();
	int mode = AddNothing;
	qint64 take = 1;
	if (base.endsWith(QLatin1String(kDateTimeSuffix))) {
		mode = AddDateTime;
		base.chop((int)strlen(kDateTimeSuffix));
	} else if (base.contains("{date}") || base.contains("{time}")) {
		/* a template from before 0.35 ("{name} {date} {time}"): the same idea, said plainly */
		mode = AddDateTime;
		base.remove("{date}").remove("{time}");
		static const QRegularExpression edges(QStringLiteral("^[\\s_-]+|[\\s_-]+$"));
		base.remove(edges);
		if (base.isEmpty())
			base = QStringLiteral("{name}");
	} else if (obs_data_get_bool(s, "number")) {
		mode = AddTake;
		/* "Name - Take 3", or a name numbered before 0.35 ("Heat 3", "Interview #0") */
		static const QRegularExpression takeRe(QStringLiteral("^(.*) - Take (\\d{1,9})$"));
		static const QRegularExpression legacyRe(QStringLiteral("^(.*?)[\\s#_-]*(\\d{1,9})$"));
		QRegularExpressionMatch m = takeRe.match(base);
		if (!m.hasMatch())
			m = legacyRe.match(base);
		if (m.hasMatch() && !m.captured(1).trimmed().isEmpty()) {
			base = m.captured(1).trimmed();
			take = std::max<qint64>(1, m.captured(2).toLongLong());
		}
	}

	if (m_fileName) {
		/* the name written out, so this box is the one place it is set */
		if (base == "{name}" && m_previewName)
			base = m_previewName().trimmed();
		m_fileName->setText(base == "{name}" ? QString() : base);
	}
	m_folder->setText(QDir::toNativeSeparators(folder));
	m_addTo->setCurrentIndex(std::max(0, m_addTo->findData(mode)));
	m_take->setValue((int)std::clamp<qint64>(take, 1, 999999999));
	m_format->setCurrentIndex(std::max(0, m_format->findData(ext)));
	refreshPreview();
}

QString RecordFileWidget::composeTarget() const
{
	QString folder = QDir::fromNativeSeparators(m_folder->text().trimmed());
	if (folder.isEmpty())
		folder = ExternalOutputManager::defaultRecordFolder();
	while (folder.size() > 1 && folder.endsWith('/'))
		folder.chop(1);
	QString name = m_fileName ? m_fileName->text().trimmed() : QString();
	/* a name, not a path: no folder separators or characters files can't have */
	name.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
	if (name.isEmpty())
		name = QStringLiteral("{name}");
	const int mode = m_addTo->currentData().toInt();
	if (mode == AddDateTime)
		name += QLatin1String(kDateTimeSuffix);
	else if (mode == AddTake)
		name += QLatin1String(kTakeWord) + " " + QString::number(m_take->value());
	return folder + "/" + name + "." + m_format->currentData().toString();
}

void RecordFileWidget::save(obs_data_t *s) const
{
	obs_data_set_string(s, "target", composeTarget().toUtf8().constData());
	obs_data_set_bool(s, "number", m_addTo->currentData().toInt() == AddTake);
}

void RecordFileWidget::refreshPreview()
{
	if (QFormLayout *f = qobject_cast<QFormLayout *>(layout()))
		f->setRowVisible(m_takeRow, m_addTo->currentData().toInt() == AddTake);
	OBSDataAutoRelease tmp = obs_data_create();
	save(tmp);
	const QString name = m_previewName ? m_previewName() : QStringLiteral("Program");
	m_next->setText(QDir::toNativeSeparators(ExternalOutputManager::previewTarget(tmp, name)));
}

/* ------------------------------------------------------------------ */
/* Input Settings → Nanny cam                                          */

QWidget *InputSettingsDialog::buildNannyCamPage(QWidget *parent)
{
	Input *in = ENGINE->inputByKey(m_key);
	auto *page = new QWidget(parent);
	auto *v = new QVBoxLayout(page);
	auto *intro = new QLabel("Like a doorbell camera: when something moves in the picture, this input records a "
				 "clip, and keeps recording until nothing has moved for a while. Each clip is its own "
				 "file, named after the input with the date and time. It records whether or not the "
				 "input is on air.",
				 page);
	intro->setWordWrap(true);
	v->addWidget(intro);
	auto *on = new QCheckBox("Record when it sees motion", page);
	on->setChecked(in && in->motionRec);
	QFont bf = on->font();
	bf.setBold(true);
	on->setFont(bf);
	v->addWidget(on);

	auto *box = new QGroupBox(page);
	auto *form = new QFormLayout(box);
	auto *sensRow = new QWidget(box);
	auto *sh = new QHBoxLayout(sensRow);
	sh->setContentsMargins(0, 0, 0, 0);
	sh->addWidget(new QLabel("Big movements only", sensRow));
	auto *sens = new QSlider(Qt::Horizontal, sensRow);
	sens->setRange(1, 10);
	sens->setPageStep(1);
	sens->setTickPosition(QSlider::TicksBelow);
	sens->setValue(in ? in->motionSens : 6);
	sens->setToolTip("Higher: smaller movements start a clip (a hand, a pet far away). Lower: only bigger "
			 "movements do, so a flickering screen or leaves moving outside the window are left out.");
	sh->addWidget(sens, 1);
	sh->addWidget(new QLabel("Small movements too", sensRow));
	form->addRow("Sensitivity", sensRow);
	auto *after = new QSpinBox(box);
	after->setRange(2, 600);
	after->setSuffix(" s");
	after->setValue(in ? in->motionAfterSec : 10);
	after->setToolTip("A clip ends this long after the last movement. Movement before then carries on the same clip.");
	form->addRow("Keep recording after the motion stops", after);
	auto *folder = new QLabel(box);
	folder->setWordWrap(true);
	folder->setTextInteractionFlags(Qt::TextSelectableByMouse);
	auto *folderRow = new QHBoxLayout();
	folderRow->addWidget(folder, 1);
	auto *openDir = new QPushButton("Open the folder", box);
	auto *files = new QPushButton("File name, folder and quality…", box);
	files->setToolTip("Clips use the input recordings' settings (MultiCorder → Files and quality)");
	folderRow->addWidget(openDir);
	folderRow->addWidget(files);
	form->addRow("Clips go to", folderRow);
	auto *status = new QLabel(box);
	status->setWordWrap(true);
	form->addRow("Now", status);
	v->addWidget(box);
	auto *hint = new QLabel("Sound: the input's own sound is recorded with each clip. A trigger can react too: "
				"\"Nanny cam sees motion\" and \"Nanny cam: motion over\" (for example to show this "
				"camera, or put it on an overlay). Remote control: NannyCamOn, NannyCamOff, NannyCamToggle.",
				page);
	hint->setWordWrap(true);
	hint->setStyleSheet("color:#9aa1ab;");
	v->addWidget(hint);
	v->addStretch(1);

	auto refresh = [this, on, box, folder, status]() {
		Input *i = ENGINE->inputByKey(m_key);
		if (!i)
			return;
		if (on->isChecked() != i->motionRec) {
			QSignalBlocker b(on);
			on->setChecked(i->motionRec);
		}
		box->setEnabled(i->motionRec);
		folder->setText(QDir::toNativeSeparators(Motion::clipFolder(m_key)));
		const Motion::State s = Motion::state(m_key);
		QString t;
		if (!s.on)
			t = "Off";
		else if (s.recording)
			t = Motion::badge(m_key);
		else if (!s.picture)
			t = "No picture from the camera";
		else
			t = s.watching ? "Watching for motion" : "Starting (learning the scene)";
		if (s.clips)
			t += QStringLiteral(" · %1 clip(s) since Tallyfox started, the last: %2")
				     .arg(s.clips)
				     .arg(QFileInfo(s.lastClip).fileName());
		if (!s.problem.isEmpty() && !s.recording)
			t += QStringLiteral("\n⚠ The last clip could not be recorded: ") + s.problem;
		if (status->text() != t)
			status->setText(t);
	};
	connect(on, &QCheckBox::toggled, this, [this, refresh](bool b) {
		Motion::setOn(m_key, b);
		refresh();
	});
	connect(sens, &QSlider::valueChanged, this, [this](int x) { Motion::setSensitivity(m_key, x); });
	connect(after, &QSpinBox::valueChanged, this, [this](int x) { Motion::setAfterSeconds(m_key, x); });
	connect(openDir, &QPushButton::clicked, this, [this]() {
		const QString dir = Motion::clipFolder(m_key);
		QDir().mkpath(dir);
		QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
	});
	connect(files, &QPushButton::clicked, this, [this, refresh]() {
		MultiCorderDialog dlg(this);
		if (auto *tw = dlg.findChild<QTabWidget *>())
			for (int i = 0; i < tw->count(); i++)
				if (tw->tabText(i) == "Files and quality")
					tw->setCurrentIndex(i);
		dlg.exec();
		refresh();
	});
	auto *timer = new QTimer(page);
	timer->setInterval(500);
	connect(timer, &QTimer::timeout, page, refresh);
	timer->start();
	refresh();
	return page;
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

	/* list (playlist) */
	auto *list = new QWidget(this);
	auto *ll = new QVBoxLayout(list);
	ll->setContentsMargins(0, 0, 0, 0);
	ll->addWidget(new QLabel("Clips play one after another. You can tick, untick, add and reorder them at any "
				 "time, also while the list is on air.",
				 list));
	m_listFiles = new QListWidget(list);
	ll->addWidget(m_listFiles, 1);
	auto *lrow = new QHBoxLayout();
	auto *lAddFiles = new QPushButton("Add Files…", list);
	auto *lAddFolder = new QPushButton("Add Folder…", list);
	auto *lClear = new QPushButton("Clear", list);
	lrow->addWidget(lAddFiles);
	lrow->addWidget(lAddFolder);
	lrow->addWidget(lClear);
	lrow->addStretch(1);
	ll->addLayout(lrow);
	m_listFollow = new QCheckBox("Follow the folder (files added to it later join the list)", list);
	m_listFollow->setChecked(true);
	m_listFollow->setEnabled(false);
	m_listAutoNext = new QCheckBox("Auto Next: when a clip ends, play the next ticked clip", list);
	m_listAutoNext->setChecked(true);
	m_listAutoFirst = new QCheckBox("Auto First: start from the first ticked clip whenever it goes to output", list);
	ll->addWidget(m_listFollow);
	ll->addWidget(m_listAutoNext);
	ll->addWidget(m_listAutoFirst);
	auto addListPath = [this](const QString &p) {
		auto *it = new QListWidgetItem(QFileInfo(p).fileName(), m_listFiles);
		it->setData(Qt::UserRole, p);
		it->setToolTip(QDir::toNativeSeparators(p));
	};
	connect(lAddFiles, &QPushButton::clicked, this, [this, addListPath]() {
		const QString filter = QStringLiteral("Video and music (%1 %2);;All files (*)")
					       .arg(MediaFiles::videoPatterns(), MediaFiles::audioPatterns());
		const QStringList files = QFileDialog::getOpenFileNames(this, "Add to the list", QString(), filter);
		for (const QString &f : files)
			addListPath(f);
	});
	connect(lAddFolder, &QPushButton::clicked, this, [this, addListPath]() {
		const QString dir = QFileDialog::getExistingDirectory(this, "Add a folder");
		if (dir.isEmpty())
			return;
		const QFileInfoList files = QDir(dir).entryInfoList(QDir::Files | QDir::Readable,
								    QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);
		for (const QFileInfo &f : files) {
			const MediaFiles::Kind k = MediaFiles::kindOf(f.absoluteFilePath());
			if (k == MediaFiles::Kind::Video || k == MediaFiles::Kind::Audio)
				addListPath(f.absoluteFilePath());
		}
		if (m_listFolder.isEmpty()) {
			m_listFolder = dir;
			m_listFollow->setEnabled(true);
			m_listFollow->setText(QStringLiteral("Follow %1 (files added to it later join the list)")
						      .arg(QFileInfo(dir).fileName()));
			if (m_title->text().isEmpty() || m_title->property("auto").toBool())
				m_title->setText(QFileInfo(dir).fileName());
		}
	});
	connect(lClear, &QPushButton::clicked, this, [this]() {
		m_listFiles->clear();
		m_listFolder.clear();
		m_listFollow->setEnabled(false);
		m_listFollow->setText("Follow the folder (files added to it later join the list)");
	});
	m_listPage = page(list);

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

	/* designed title (Title Studio) */
	auto *gt = new QWidget(this);
	auto *gtl = new QFormLayout(gt);
	m_gtTemplate = new QComboBox(gt);
	m_gtTemplate->addItems(TitleDoc::presetNames());
	gtl->addRow("Start from", m_gtTemplate);
	auto *gtHelp = new QLabel("Designed titles: text, boxes, images, clocks, countdowns and tickers, with in and out "
				  "animations. Title Studio opens after Add.",
				  gt);
	gtHelp->setWordWrap(true);
	gtl->addRow(gtHelp);
	m_gtPage = page(gt);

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

	/* call: a remote guest through VDO.Ninja */
	auto *call = new QWidget(this);
	auto *cfl = new QFormLayout(call);
	auto *callHelp = new QLabel(
		"Bring in a remote guest. Tallyfox makes an invite link: the guest opens it in "
		"any browser (phone or computer, nothing to install), allows camera and microphone, and appears "
		"here as an input. Video and audio travel peer-to-peer over WebRTC through VDO.Ninja.",
		call);
	callHelp->setWordWrap(true);
	cfl->addRow(callHelp);
	m_callGuest = new QLineEdit(call);
	m_callGuest->setPlaceholderText("e.g. Sam (shown to the guest)");
	cfl->addRow("Guest name", m_callGuest);
	m_callPassword = new QCheckBox("Protect with a password (put in the link)", call);
	m_callPassword->setChecked(true);
	cfl->addRow("", m_callPassword);
	m_callReturn = new QCheckBox("Send a return feed to the guest (WHIP, needs OBS 30+)", call);
	m_callReturn->setChecked(true);
	cfl->addRow("", m_callReturn);
	m_callReturnFeed = new QComboBox(call);
	m_callReturnFeed->addItem("Program (with overlays)", "program");
	m_callReturnFeed->addItem("Clean program", "clean");
	m_callReturnFeed->addItem("Preview", "preview");
	m_callReturnFeed->addItem("Multiview", "multiview");
	cfl->addRow("Return video", m_callReturnFeed);
	m_callBus = new QComboBox(call);
	for (int b = 0; b < kAudioBuses; b++)
		m_callBus->addItem(OpenMixEngine::busLongName(b), b);
	cfl->addRow("Return audio", m_callBus);
	m_callMixMinus = new QCheckBox("Mix-minus: the guest hears that mix without their own voice", call);
	m_callMixMinus->setToolTip("Tallyfox makes a private mix for each guest, so any number of guests can hear "
				   "each other without hearing themselves. No bus is used up.");
	m_callMixMinus->setChecked(true);
	cfl->addRow("", m_callMixMinus);
	connect(m_callReturn, &QCheckBox::toggled, this, [this](bool on) {
		m_callReturnFeed->setEnabled(on);
		m_callBus->setEnabled(on);
		m_callMixMinus->setEnabled(on);
	});
	int pCall = page(call);

	/* phone camera: a phone as a wireless camera, through VDO.Ninja like a call */
	auto *phone = new QWidget(this);
	auto *pfl = new QFormLayout(phone);
	auto *phoneHelp = new QLabel(
		"Use a phone as a wireless camera. Tallyfox shows a QR code: scan it with the phone's camera app, "
		"allow the camera, and the phone appears here as an input (its microphone too). Nothing to install; "
		"works on iPhone (Safari) and Android (Chrome), over Wi-Fi or mobile data. Keep the phone's screen on "
		"and the page open.",
		phone);
	phoneHelp->setWordWrap(true);
	pfl->addRow(phoneHelp);
	m_phoneName = new QLineEdit(phone);
	m_phoneName->setPlaceholderText("e.g. Phone 1, Wide shot (shown on the phone)");
	pfl->addRow("Camera name", m_phoneName);
	m_phoneFront = new QCheckBox("Use the front (selfie) camera instead of the back one", phone);
	pfl->addRow("", m_phoneFront);
	m_phoneQuality = new QComboBox(phone);
	m_phoneQuality->addItem("1080p (best picture, needs good Wi-Fi)", 0);
	m_phoneQuality->addItem("720p (steadier on weak Wi-Fi or mobile data)", 1);
	pfl->addRow("Quality", m_phoneQuality);
	m_phonePassword = new QCheckBox("Protect with a password (in the QR code)", phone);
	m_phonePassword->setChecked(true);
	pfl->addRow("", m_phonePassword);
	int pPhone = page(phone);

	/* instant replay: a video input fed by its own replay buffer */
	auto *rp = new QWidget(this);
	auto *rpl = new QFormLayout(rp);
	auto *rpHelp = new QLabel(
		"Instant replay: Tallyfox keeps the last seconds of a picture in memory. Press Replay (button, "
		"hotkey, web controller or Companion) and it shows the last few seconds again, in slow motion if "
		"you like, then goes back to the shot that was on air. Each replay is also saved as a file in "
		"Movies/Tallyfox Replays.",
		rp);
	rpHelp->setWordWrap(true);
	rpl->addRow(rpHelp);
	m_replayFeed = new QComboBox(rp);
	m_replayFeed->addItem("Program", "program");
	m_replayFeed->addItem("Program (clean, no overlays)", "clean");
	for (int i = 0; i < ENGINE->inputCount(); i++)
		if (Input *in = ENGINE->inputAt(i))
			m_replayFeed->addItem(QStringLiteral("Input %1: %2").arg(i + 1).arg(in->title),
					      "input:" + in->key);
	rpl->addRow("Picture to keep", m_replayFeed);
	m_replayBuffer = new QSpinBox(rp);
	m_replayBuffer->setRange(5, 600);
	m_replayBuffer->setValue(30);
	m_replayBuffer->setSuffix(" s");
	m_replayBuffer->setToolTip("How far back it can go. Kept in memory: 30 s of 1080p is about 60 MB.");
	rpl->addRow("Keep the last", m_replayBuffer);
	m_replayLength = new QSpinBox(rp);
	m_replayLength->setRange(1, 600);
	m_replayLength->setValue(8);
	m_replayLength->setSuffix(" s");
	rpl->addRow("A replay shows the last", m_replayLength);
	m_replaySpeed = new QComboBox(rp);
	for (int v : {100, 75, 50, 33, 25})
		m_replaySpeed->addItem(v == 100 ? QStringLiteral("Real time (100%)") : QStringLiteral("Slow motion %1%").arg(v), v);
	m_replaySpeed->setCurrentIndex(2);
	rpl->addRow("Speed", m_replaySpeed);
	m_replayAir = new QCheckBox("Put it on air by itself", rp);
	m_replayAir->setChecked(true);
	rpl->addRow("", m_replayAir);
	m_replayBack = new QCheckBox("Go back to the previous shot when it ends", rp);
	m_replayBack->setChecked(true);
	rpl->addRow("", m_replayBack);
	m_replayPage = page(rp);

	/* scoreboard: a designed title with scores, period and game clock */
	auto *sb = new QWidget(this);
	auto *sbl = new QFormLayout(sb);
	auto *sbHelp = new QLabel(
		"A scoreboard title: team names, scores, period and a game clock. Change it from the input's "
		"right-click menu, the web controller (Replay & more tab), Companion or hotkeys (ScoreAdd, "
		"NextPeriod, StartCountdown...). Its look can be changed in Title Studio.",
		sb);
	sbHelp->setWordWrap(true);
	sbl->addRow(sbHelp);
	m_sbHome = new QLineEdit("HOME", sb);
	sbl->addRow("Home team", m_sbHome);
	m_sbAway = new QLineEdit("AWAY", sb);
	sbl->addRow("Away team", m_sbAway);
	m_sbClock = new QSpinBox(sb);
	m_sbClock->setRange(0, 120);
	m_sbClock->setValue(20);
	m_sbClock->setSuffix(" min");
	m_sbClock->setSpecialValueText("No clock");
	sbl->addRow("Game clock", m_sbClock);
	m_sbPeriod = new QLineEdit("1st", sb);
	m_sbPeriod->setPlaceholderText("1st, Q1, Half 1…");
	sbl->addRow("Period", m_sbPeriod);
	m_scorePage = page(sb);

	/* production clock: the show's clock as a picture to route anywhere */
	auto *pcw = new QWidget(this);
	auto *pcl = new QFormLayout(pcw);
	auto *pcHelp = new QLabel(
		"The production clock as an input: time of day, show timer, time to the target (Off air…) and "
		"segment timer. Put it on an output, an overlay, the multiview or NDI like any input, and change "
		"its look in Title Studio. Run the clock from Automation → Production Clock (or click the "
		"clock at the bottom right).",
		pcw);
	pcHelp->setWordWrap(true);
	pcl->addRow(pcHelp);
	m_clockLayout = new QComboBox(pcw);
	m_clockLayout->addItem("Full screen: time, show, target and segment", "Production clock");
	m_clockLayout->addItem("Corner: time and segment", "Production clock (corner)");
	pcl->addRow("Layout", m_clockLayout);
	m_clockPage = page(pcw);

	/* jingle pad: stings and sound effects on 16 pads */
	auto *jp = new QWidget(this);
	auto *jpl = new QFormLayout(jp);
	auto *jpHelp = new QLabel(
		"A jingle pad: 16 pads for stings, sound effects and short videos. Press a pad (in its window, the "
		"web controller, Companion or a hotkey) and it plays through this input's fader in the mixer, "
		"whether or not its picture is on air. Optional: fill the pads from a folder now.",
		jp);
	jpHelp->setWordWrap(true);
	jpl->addRow(jpHelp);
	m_jingleFolder = new QLineEdit(jp);
	m_jingleFolder->setPlaceholderText("a folder of sounds (optional)");
	auto *jb = new QPushButton("Browse…", jp);
	connect(jb, &QPushButton::clicked, this, [this]() {
		const QString d = QFileDialog::getExistingDirectory(this, "Jingles folder", m_jingleFolder->text());
		if (!d.isEmpty())
			m_jingleFolder->setText(d);
	});
	auto *jrow = new QHBoxLayout();
	jrow->addWidget(m_jingleFolder, 1);
	jrow->addWidget(jb);
	jpl->addRow("Fill from", jrow);
	m_jinglePage = page(jp);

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
		{"Video list (playlist)", {"ffmpeg_source"}, m_listPage},
		{"VLC playlist", {"vlc_source"}, pGeneric},
		{"Image", {"image_source"}, pFile},
		{"Image slideshow", {"slideshow_v2", "slideshow"}, pGeneric},
		{"Stream / SRT", {"ffmpeg_source"}, pStream},
		{"Web Browser", {"browser_source"}, pWeb},
		{"Call (remote guest)", {"browser_source"}, pCall},
		{"Phone camera (QR code)", {"browser_source"}, pPhone},
		{"Nanny cam (records on motion)",
		 {"macos-avcapture", "av_capture_input_v2", "av_capture_input", "dshow_input", "v4l2_input"}, pGeneric},
		{"Instant replay", {"ffmpeg_source"}, m_replayPage},
		{"Scoreboard", {TALLYFOX_TITLE_SOURCE_ID}, m_scorePage},
		{"Production clock", {TALLYFOX_TITLE_SOURCE_ID}, m_clockPage},
		{"Jingle pad", {"ffmpeg_source"}, m_jinglePage},
		{"Title (Title Studio)", {TALLYFOX_TITLE_SOURCE_ID}, m_gtPage},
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
		{"Program (layer the show)", {"tallyfox_program"}, pGeneric},
		{"Mix (extra program output)", {"tallyfox_mix"}, pGeneric},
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
	const bool nanny = c.name.startsWith(QLatin1String("Nanny cam"));
	if (nanny)
		m_hint->setText("A camera that records a clip whenever something moves in its picture, like a "
				"doorbell camera. Sensitivity, how long it keeps recording and where clips go: Input "
				"Settings → Nanny cam (any camera, NDI or phone camera input can do this too).");
	if (m_title->text().isEmpty() || m_title->property("auto").toBool()) {
		m_title->setText(c.page == m_listPage ? QStringLiteral("List")
				 : nanny		 ? QStringLiteral("Nanny cam")
							 : c.name.section(' ', 0, 0).remove("…"));
		m_title->setProperty("auto", true);
	}
}

/* NDI source discovery through DistroAV.
 *
 * DistroAV's ndi_source get_properties starts a background network scan. When the
 * scan finishes, its callback adds the names to the property list it returned and
 * calls obs_source_update_properties(s->obs_source) on the source it was asked for.
 * So asking without a source (obs_get_source_properties) crashes OBS (null source),
 * and so does destroying the property list before the scan ends (freed list).
 * Ask a hidden NDI source that is never connected (empty source name), and keep each
 * property list alive long after any scan could still be running. */
namespace {
struct NdiBrowser {
	obs_source_t *source = nullptr;
	std::deque<std::pair<uint64_t, obs_properties_t *>> lists;
};
NdiBrowser &ndiBrowser()
{
	static NdiBrowser b;
	return b;
}
constexpr uint64_t kNdiListLifetimeNs = 300ULL * 1000000000ULL; /* 5 min */
} // namespace

QStringList ndiSourceNames()
{
	QStringList names;
	if (!obs_source_get_display_name("ndi_source"))
		return names;
	NdiBrowser &b = ndiBrowser();
	if (!b.source) {
		OBSDataAutoRelease settings = obs_data_create();
		obs_data_set_string(settings, "ndi_source_name", "");
		b.source = obs_source_create_private("ndi_source", "Tallyfox NDI browser", settings);
		if (!b.source)
			return names;
	}
	uint64_t now = os_gettime_ns();
	while (b.lists.size() > 1 && now - b.lists.front().first > kNdiListLifetimeNs) {
		obs_properties_destroy(b.lists.front().second);
		b.lists.pop_front();
	}
	obs_properties_t *props = obs_source_properties(b.source);
	if (!props)
		return names;
	b.lists.emplace_back(now, props);
	if (obs_property_t *p = obs_properties_get(props, "ndi_source_name")) {
		for (size_t i = 0; i < obs_property_list_item_count(p); i++) {
			const char *val = obs_property_list_item_string(p, i);
			if (val && *val && !names.contains(QString::fromUtf8(val)))
				names << QString::fromUtf8(val);
		}
	}
	return names;
}

void releaseNdiBrowser()
{
	NdiBrowser &b = ndiBrowser();
	if (!b.source)
		return;
	/* if a scan may still be running, leave everything in place (OBS is exiting anyway) */
	if (!b.lists.empty() && os_gettime_ns() - b.lists.back().first < 60ULL * 1000000000ULL)
		return;
	for (auto &l : b.lists)
		obs_properties_destroy(l.second);
	b.lists.clear();
	obs_source_release(b.source);
	b.source = nullptr;
}

void AddInputDialog::refreshNdi()
{
	if (!typeAvailable("ndi_source"))
		return;
	QString cur = m_ndiSource->currentText();
	m_ndiSource->clear();
	m_ndiSource->addItems(ndiSourceNames());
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

	if (c.page == m_listPage) {
		QStringList files;
		for (int i = 0; i < m_listFiles->count(); i++)
			files << m_listFiles->item(i)->data(Qt::UserRole).toString();
		const QString key = PLAYLISTS->createList(
			title, files,
			m_listFollow->isEnabled() && m_listFollow->isChecked() ? m_listFolder : QString());
		if (key.isEmpty()) {
			QMessageBox::warning(this, "Add Input", "Could not create the list.");
			return;
		}
		PLAYLISTS->setAutoNext(key, m_listAutoNext->isChecked());
		PLAYLISTS->setAutoFirst(key, m_listAutoFirst->isChecked());
		QDialog::accept();
		if (files.isEmpty())
			ListEditor::openWindow(key, parentWidget());
		return;
	}

	if (c.page == m_jinglePage) {
		if (m_title->property("auto").toBool() || title.isEmpty())
			title = QStringLiteral("Jingles");
		const QString folder = m_jingleFolder->text().trimmed();
		const QString key = Jingles::create(title, folder.isEmpty() ? QStringList() : QStringList{folder});
		if (key.isEmpty()) {
			QMessageBox::warning(this, "Add Input", "Could not create the jingle pad.");
			return;
		}
		QDialog::accept();
		JinglePad::openWindow(key, parentWidget());
		return;
	}
	if (c.page == m_clockPage) {
		if (m_title->property("auto").toBool() || title.isEmpty())
			title = QStringLiteral("Production Clock");
		if (ProductionClock::createInput(m_clockLayout->currentData().toString(), title).isEmpty()) {
			QMessageBox::warning(this, "Add Input", "Could not create the production clock.");
			return;
		}
		QDialog::accept();
		return;
	}
	if (c.page == m_scorePage) {
		if (m_title->property("auto").toBool() || title.isEmpty())
			title = QStringLiteral("Scoreboard");
		if (Scoreboard::create(title, m_sbHome->text().trimmed(), m_sbAway->text().trimmed(), m_sbClock->value(),
				       m_sbPeriod->text().trimmed())
			    .isEmpty()) {
			QMessageBox::warning(this, "Add Input", "Could not create the scoreboard.");
			return;
		}
		QDialog::accept();
		return;
	}
	if (c.page == m_replayPage) {
		Replay::Options o;
		o.feed = m_replayFeed->currentData().toString();
		o.bufferSec = m_replayBuffer->value();
		o.lengthSec = m_replayLength->value();
		o.speed = m_replaySpeed->currentData().toInt();
		o.toAir = m_replayAir->isChecked();
		o.back = m_replayBack->isChecked();
		if (m_title->property("auto").toBool() || title.isEmpty())
			title = QStringLiteral("Replay");
		if (Replay::create(title, o).isEmpty()) {
			QMessageBox::warning(this, "Add Input", "Could not create the replay.");
			return;
		}
		QDialog::accept();
		return;
	}

	const bool isCall = c.page == m_pages->indexOf(m_callGuest->parentWidget());
	const bool isPhone = c.page == m_pages->indexOf(m_phoneName->parentWidget());
	Calls::Info callInfo;
	if (isPhone) {
		callInfo.id = Calls::newToken(10);
		callInfo.kind = "phone";
		callInfo.guestName = m_phoneName->text().trimmed();
		callInfo.frontCamera = m_phoneFront->isChecked();
		callInfo.quality = m_phoneQuality->currentData().toInt();
		if (m_phonePassword->isChecked())
			callInfo.password = Calls::newToken(8);
		Calls::applySourceSettings(s, callInfo);
		if (m_title->property("auto").toBool() || title.isEmpty())
			title = callInfo.guestName.isEmpty() ? QStringLiteral("Phone camera") : callInfo.guestName;
		openProps = false;
	} else if (isCall) {
		callInfo.id = Calls::newToken(10);
		callInfo.returnToken = Calls::newToken(16);
		callInfo.guestName = m_callGuest->text().trimmed();
		if (m_callPassword->isChecked())
			callInfo.password = Calls::newToken(8);
		Calls::applySourceSettings(s, callInfo);
		if (m_title->property("auto").toBool() || title.isEmpty())
			title = callInfo.guestName.isEmpty() ? QStringLiteral("Call") : "Call - " + callInfo.guestName;
		openProps = false;
	} else if (type == "ndi_source") {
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
		const QString file = m_file->text().trimmed();
		MediaFiles::applyMediaFileSettings(s, file, MediaFiles::kindOf(file) != MediaFiles::Kind::Audio);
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
	} else if (type == TALLYFOX_TITLE_SOURCE_ID) {
		obs_video_info ovi = {};
		obs_get_video_info(&ovi);
		const TitleDoc d = TitleDoc::preset(m_gtTemplate->currentText(), (int)ovi.base_width, (int)ovi.base_height);
		obs_data_set_string(s, "doc", d.toJson().toUtf8().constData());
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
	if (in && c.name.startsWith(QLatin1String("Nanny cam")))
		Motion::setOn(key, true);
	if (isPhone && in) {
		QDialog::accept();
		auto *dlg = new PhoneCameraDialog(key, parentWidget());
		dlg->setAttribute(Qt::WA_DeleteOnClose);
		dlg->show();
		return;
	}
	if (isCall && in) {
		/* the guest is only heard on Master (and wherever the user routes them later) */
		ENGINE->setAudioAlwaysOn(key, true);
		const int bus = m_callBus->currentData().toInt();
		if (m_callReturn->isChecked())
			Calls::createReturnFeed(key, m_callReturnFeed->currentData().toString(), bus, true,
						m_callMixMinus->isChecked());
		QDialog::accept();
		CallDialog dlg(key, parentWidget());
		dlg.exec();
		return;
	}
	if (in && type == TALLYFOX_TITLE_SOURCE_ID) {
		QDialog::accept();
		TitleStudio::open(key, parentWidget());
		return;
	}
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
	{"Full", 0, 0, 1, 1},
	{"PiP ↘", 0.62, 0.62, 0.34, 0.34},
	{"PiP ↙", 0.04, 0.62, 0.34, 0.34},
	{"PiP ↗", 0.62, 0.04, 0.34, 0.34},
	{"PiP ↖", 0.04, 0.04, 0.34, 0.34},
	{"Left ½", 0, 0.25, 0.5, 0.5},
	{"Right ½", 0.5, 0.25, 0.5, 0.5},
	{"Side by side L", 0, 0, 0.5, 1},
	{"Side by side R", 0.5, 0, 0.5, 1},
	{"Quarter ↖", 0, 0, 0.5, 0.5},
	{"Quarter ↗", 0.5, 0, 0.5, 0.5},
	{"Quarter ↙", 0, 0.5, 0.5, 0.5},
	{"Quarter ↘", 0.5, 0.5, 0.5, 0.5},
	{"Lower third", 0, 0.66, 1, 0.34},
	{"Centre ½", 0.25, 0.25, 0.5, 0.5},
	{"Small logo ↗", 0.84, 0.04, 0.12, 0.12},
};

InputSettingsDialog::InputSettingsDialog(const QString &key, QWidget *parent, int page) : QDialog(parent), m_key(key)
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
	m_overlayAudio = new QCheckBox("Audio follows on overlays (on Program and as a layer it is always heard)", gen);
	m_overlayAudio->setToolTip("Off: put on an overlay channel, this input shows but is not heard. "
				   "On: its audio comes with it, like on Program.");
	m_overlayAudio->setChecked(in && in->overlayAudio);
	connect(m_overlayAudio, &QCheckBox::toggled, this, [this](bool on) { ENGINE->setOverlayAudio(m_key, on); });
	gl->addRow(QString(), m_overlayAudio);
	{
		auto *hide = new QCheckBox("Hide from the audio mixer", gen);
		hide->setToolTip("For inputs whose sound you never touch (a still, a title, a muted camera). It is "
				 "still heard when it is live: the mixer's \"hidden\" button shows hidden inputs again.");
		hide->setChecked(in && in->hideInMixer);
		connect(hide, &QCheckBox::toggled, this, [this](bool on) { ENGINE->setHideInMixer(m_key, on); });
		gl->addRow(QString(), hide);
	}
	if (in && in->source && strcmp(obs_source_get_unversioned_id(in->source), "ffmpeg_source") == 0) {
		/* vMix's AutoPlay / AutoPause / AutoRestart */
		auto *row = new QWidget(gen);
		auto *h = new QHBoxLayout(row);
		h->setContentsMargins(0, 0, 0, 0);
		auto *play = new QCheckBox("Play when it goes live", row);
		auto *pause = new QCheckBox("Pause when it leaves", row);
		auto *restart = new QCheckBox("Start from the beginning each time", row);
		play->setChecked(in->airPlay);
		pause->setChecked(in->airPause);
		restart->setChecked(in->airRestart);
		play->setToolTip("Starts playing when it goes on Program, an overlay channel or a layer of one.");
		pause->setToolTip("Pauses when it is no longer live, so it doesn't run on in the background.");
		restart->setToolTip("Goes back to the start each time it goes live. Off: it carries on from where "
				    "it was paused.");
		h->addWidget(play);
		h->addWidget(pause);
		h->addWidget(restart);
		h->addStretch(1);
		auto apply = [this, play, pause, restart]() {
			ENGINE->setAirPlayback(m_key, play->isChecked(), pause->isChecked(), restart->isChecked());
		};
		connect(play, &QCheckBox::toggled, this, apply);
		connect(pause, &QCheckBox::toggled, this, apply);
		connect(restart, &QCheckBox::toggled, this, apply);
		gl->addRow("Playback", row);
	}
	{
		std::vector<QCheckBox *> checks;
		QWidget *w = makeBusChecks(gen, in ? in->audioBuses : 1u, checks);
		for (int b = 0; b < (int)checks.size(); b++)
			connect(checks[b], &QCheckBox::toggled, this, [this, b](bool on) { ENGINE->setAudioBus(m_key, b, on); });
		gl->addRow("Audio buses", w);
	}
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

	tabs->addTab(buildLayersPage(tabs), "Layers");

	/* this input's own triggers */
	auto *trig = new TriggersDialog(tabs, key, true);
	tabs->addTab(trig, "Triggers");
	connect(this, &QDialog::finished, trig, &TriggersDialog::save);
	if (Playlists::isList(in))
		tabs->addTab(new ListEditor(key, tabs), "List");
	QWidget *nanny = nullptr;
	/* inputs with a moving picture from outside: cameras, capture cards, NDI, streams, phones */
	if (in && in->source &&
	    (in->motionRec ||
	     (obs_source_get_output_flags(in->source) & OBS_SOURCE_ASYNC_VIDEO) == OBS_SOURCE_ASYNC_VIDEO ||
	     Calls::isPhone(in))) {
		nanny = buildNannyCamPage(tabs);
		tabs->addTab(nanny, "Nanny cam");
	}
	resize(1100, 680);
	if (page == NannyCam && nanny)
		tabs->setCurrentWidget(nanny);
	else
		tabs->setCurrentIndex(std::clamp(page, 0, tabs->count() - 1));

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);

	connect(ENGINE, &OpenMixEngine::inputUpdated, this, [this](const QString &k) {
		if (k == m_key && !m_loading) {
			refreshLayerList();
			refreshCanvas();
		}
	});
	refreshLayerList();
	selectLayer(0);
}

QWidget *InputSettingsDialog::buildLayersPage(QWidget *parent)
{
	auto *page = new QWidget(parent);
	auto *root = new QVBoxLayout(page);
	auto *help = new QLabel("Layers put other inputs on top of this one: picture-in-picture, side-by-side, logos, "
				"lower thirds. Pick a layer on the left, choose its input, then drag the box on the canvas "
				"(drag edges/corners to resize, Shift keeps the shape, Alt turns snapping off, arrow keys "
				"nudge). Layer 1 is at the bottom. Changes are live.",
				page);
	help->setWordWrap(true);
	root->addWidget(help);

	auto *split = new QSplitter(Qt::Horizontal, page);
	root->addWidget(split, 1);

	/* left: the ten layers */
	m_layerList = new QListWidget(split);
	m_layerList->setMinimumWidth(190);
	m_layerList->setMaximumWidth(260);
	connect(m_layerList, &QListWidget::currentRowChanged, this, [this](int row) {
		if (!m_loading && row >= 0)
			selectLayer(row);
	});
	connect(m_layerList, &QListWidget::itemChanged, this, [this](QListWidgetItem *it) {
		if (m_loading)
			return;
		int row = m_layerList->row(it);
		ENGINE->setLayerEnabled(m_key, row, it->checkState() == Qt::Checked);
	});

	/* centre: canvas editor + live result */
	auto *mid = new QWidget(split);
	auto *ml = new QVBoxLayout(mid);
	ml->setContentsMargins(0, 0, 0, 0);
	m_canvas = new BoxCanvas(mid);
	{
		uint32_t cx = 1920, cy = 1080;
		obs_video_info ovi;
		if (obs_get_video_info(&ovi)) {
			cx = ovi.base_width;
			cy = ovi.base_height;
		}
		m_canvas->setAspect((double)cx / (double)std::max<uint32_t>(cy, 1));
	}
	ml->addWidget(m_canvas, 3);
	connect(m_canvas, &BoxCanvas::selectionChanged, this, [this](int i) {
		if (i >= 0 && !m_loading)
			selectLayer(i);
	});
	auto pushRect = [this](int i, const QRectF &r) {
		if (i != m_layer)
			selectLayer(i);
		m_loading = true;
		m_rect[0]->setValue(r.x() * 100);
		m_rect[1]->setValue(r.y() * 100);
		m_rect[2]->setValue(r.width() * 100);
		m_rect[3]->setValue(r.height() * 100);
		m_loading = false;
		ENGINE->setLayerRect(m_key, i, r.x(), r.y(), r.width(), r.height());
	};
	connect(m_canvas, &BoxCanvas::rectChanging, this, pushRect);
	connect(m_canvas, &BoxCanvas::rectChanged, this, pushRect);

	auto *liveLabel = new QLabel("Result (live):", mid);
	ml->addWidget(liveLabel);
	auto *live = new OMDisplay(mid, OMDisplay::Role::Thumbnail);
	live->setMinimumHeight(150);
	if (Input *in = ENGINE->inputByKey(m_key))
		live->setSource(in->sceneSource());
	ml->addWidget(live, 2);

	/* right: selected layer settings */
	m_layerEditor = new QWidget(split);
	auto *rl = new QVBoxLayout(m_layerEditor);
	rl->setContentsMargins(6, 0, 0, 0);
	auto *form = new QFormLayout();
	m_layerInput = makeInputCombo(m_layerEditor, QString(), "(none)");
	int self = m_layerInput->findData(m_key);
	if (self >= 0)
		m_layerInput->removeItem(self);
	connect(m_layerInput, &QComboBox::currentIndexChanged, this, [this]() {
		if (m_loading)
			return;
		Input *in = ENGINE->inputByKey(m_key);
		const QString k = m_layerInput->currentData().toString();
		ENGINE->setLayer(m_key, m_layer, k);
		/* a fresh layer starts as a bottom-right picture-in-picture rather than covering everything */
		if (in && !k.isEmpty()) {
			const InputLayer &L = in->layers[m_layer];
			if (L.x == 0 && L.y == 0 && L.w == 1 && L.h == 1 && m_layer > 0)
				ENGINE->setLayerRect(m_key, m_layer, 0.62, 0.62, 0.34, 0.34);
		}
		loadLayerEditor();
	});
	form->addRow("Input", m_layerInput);
	m_layerOn = new QCheckBox("Visible", m_layerEditor);
	connect(m_layerOn, &QCheckBox::toggled, this, [this](bool on) {
		if (!m_loading)
			ENGINE->setLayerEnabled(m_key, m_layer, on);
	});
	form->addRow("", m_layerOn);
	rl->addLayout(form);

	auto *presetBox = new QGroupBox("Quick positions", m_layerEditor);
	auto *pg = new QGridLayout(presetBox);
	pg->setSpacing(3);
	int idx = 0;
	for (const auto &p : kPresets) {
		auto *b = new QPushButton(QString::fromUtf8(p.name), presetBox);
		b->setFocusPolicy(Qt::NoFocus);
		connect(b, &QPushButton::clicked, this, [this, p]() {
			ENGINE->setLayerRect(m_key, m_layer, p.x, p.y, p.w, p.h);
			loadLayerEditor();
		});
		pg->addWidget(b, idx / 2, idx % 2);
		idx++;
	}
	rl->addWidget(presetBox);

	auto *posBox = new QGroupBox("Position && size (% of canvas)", m_layerEditor);
	auto *pf = new QFormLayout(posBox);
	const char *names[4] = {"X", "Y", "Width", "Height"};
	for (int c = 0; c < 4; c++) {
		m_rect[c] = new QDoubleSpinBox(posBox);
		m_rect[c]->setRange(c < 2 ? -100 : 1, c < 2 ? 200 : 400);
		m_rect[c]->setDecimals(1);
		m_rect[c]->setSuffix(" %");
		connect(m_rect[c], &QDoubleSpinBox::valueChanged, this, [this]() { applyLayerRect(); });
		pf->addRow(names[c], m_rect[c]);
	}
	rl->addWidget(posBox);

	auto *cropBox = new QGroupBox("Crop (pixels of the layer input)", m_layerEditor);
	auto *cf = new QFormLayout(cropBox);
	const char *cn[4] = {"Left", "Top", "Right", "Bottom"};
	for (int c = 0; c < 4; c++) {
		m_crop[c] = new QSpinBox(cropBox);
		m_crop[c]->setRange(0, 8192);
		m_crop[c]->setSuffix(" px");
		connect(m_crop[c], &QSpinBox::valueChanged, this, [this]() { applyLayerCrop(); });
		cf->addRow(cn[c], m_crop[c]);
	}
	rl->addWidget(cropBox);

	auto *orderRow = new QHBoxLayout();
	auto *down = new QPushButton("▼ Lower", m_layerEditor);
	auto *up = new QPushButton("▲ Raise", m_layerEditor);
	auto *clear = new QPushButton("Clear", m_layerEditor);
	down->setToolTip("Swap with the layer below");
	up->setToolTip("Swap with the layer above");
	connect(down, &QPushButton::clicked, this, [this]() {
		if (m_layer > 0)
			swapLayers(m_layer, m_layer - 1);
	});
	connect(up, &QPushButton::clicked, this, [this]() {
		if (m_layer < kMaxLayers - 1)
			swapLayers(m_layer, m_layer + 1);
	});
	connect(clear, &QPushButton::clicked, this, [this]() {
		ENGINE->setLayer(m_key, m_layer, QString());
		ENGINE->setLayerRect(m_key, m_layer, 0, 0, 1, 1);
		ENGINE->setLayerCrop(m_key, m_layer, 0, 0, 0, 0);
		ENGINE->setLayerEnabled(m_key, m_layer, true);
		loadLayerEditor();
	});
	orderRow->addWidget(down);
	orderRow->addWidget(up);
	orderRow->addWidget(clear);
	rl->addLayout(orderRow);
	rl->addStretch(1);

	split->setStretchFactor(0, 0);
	split->setStretchFactor(1, 1);
	split->setStretchFactor(2, 0);
	return page;
}

void InputSettingsDialog::refreshLayerList()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in || !m_layerList)
		return;
	bool was = m_loading;
	m_loading = true;
	if (m_layerList->count() != kMaxLayers) {
		m_layerList->clear();
		for (int i = 0; i < kMaxLayers; i++)
			m_layerList->addItem(new QListWidgetItem());
	}
	for (int i = 0; i < kMaxLayers; i++) {
		const InputLayer &L = in->layers[i];
		Input *li = ENGINE->inputByKey(L.inputKey);
		QListWidgetItem *it = m_layerList->item(i);
		it->setText(QStringLiteral("%1   %2").arg(i + 1).arg(li ? li->title : QStringLiteral("(empty)")));
		it->setFlags(Qt::ItemIsSelectable | Qt::ItemIsEnabled | (li ? Qt::ItemIsUserCheckable : Qt::NoItemFlags));
		if (li)
			it->setCheckState(L.enabled ? Qt::Checked : Qt::Unchecked);
		else
			it->setData(Qt::CheckStateRole, QVariant());
		it->setForeground(li ? BoxCanvas::colorFor(i).lighter(130) : QColor(120, 120, 120));
	}
	m_layerList->setCurrentRow(m_layer);
	m_loading = was;
}

void InputSettingsDialog::refreshCanvas()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in || !m_canvas)
		return;
	std::vector<BoxCanvas::Box> boxes;
	for (int i = 0; i < kMaxLayers; i++) {
		const InputLayer &L = in->layers[i];
		Input *li = ENGINE->inputByKey(L.inputKey);
		BoxCanvas::Box b;
		b.used = li != nullptr;
		b.enabled = L.enabled;
		b.rect = QRectF(L.x, L.y, L.w, L.h);
		b.label = QStringLiteral("%1  %2").arg(i + 1).arg(li ? li->title : QString());
		b.color = BoxCanvas::colorFor(i);
		boxes.push_back(b);
	}
	m_canvas->setBoxes(boxes);
	m_canvas->setBackgroundLabel(in->title);
	bool was = m_loading;
	m_loading = true;
	m_canvas->setSelected(boxes[m_layer].used ? m_layer : -1);
	m_loading = was;
}

void InputSettingsDialog::selectLayer(int layer)
{
	m_layer = std::clamp(layer, 0, kMaxLayers - 1);
	bool was = m_loading;
	m_loading = true;
	m_layerList->setCurrentRow(m_layer);
	m_loading = was;
	loadLayerEditor();
}

void InputSettingsDialog::loadLayerEditor()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	const InputLayer &L = in->layers[m_layer];
	bool was = m_loading;
	m_loading = true;
	int idx = m_layerInput->findData(L.inputKey);
	m_layerInput->setCurrentIndex(idx >= 0 ? idx : 0);
	m_layerOn->setChecked(L.enabled);
	const double r[4] = {L.x, L.y, L.w, L.h};
	for (int c = 0; c < 4; c++)
		m_rect[c]->setValue(r[c] * 100);
	const double cr[4] = {L.cropL, L.cropT, L.cropR, L.cropB};
	for (int c = 0; c < 4; c++)
		m_crop[c]->setValue((int)cr[c]);
	const bool used = !L.inputKey.isEmpty();
	for (QWidget *w : m_layerEditor->findChildren<QGroupBox *>())
		w->setEnabled(used);
	m_layerOn->setEnabled(used);
	m_loading = was;
	refreshLayerList();
	refreshCanvas();
}

void InputSettingsDialog::applyLayerRect()
{
	if (m_loading)
		return;
	const double x = m_rect[0]->value() / 100.0, y = m_rect[1]->value() / 100.0, w = m_rect[2]->value() / 100.0,
		     h = m_rect[3]->value() / 100.0;
	m_loading = true;
	ENGINE->setLayerRect(m_key, m_layer, x, y, w, h);
	m_loading = false;
	m_canvas->setRect(m_layer, QRectF(x, y, w, h));
}

void InputSettingsDialog::applyLayerCrop()
{
	if (m_loading)
		return;
	m_loading = true;
	ENGINE->setLayerCrop(m_key, m_layer, m_crop[0]->value(), m_crop[1]->value(), m_crop[2]->value(),
			     m_crop[3]->value());
	m_loading = false;
}

void InputSettingsDialog::swapLayers(int a, int b)
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	const InputLayer la = in->layers[a], lb = in->layers[b]; /* copies */
	auto put = [this](int i, const InputLayer &L) {
		ENGINE->setLayer(m_key, i, L.inputKey);
		ENGINE->setLayerRect(m_key, i, L.x, L.y, L.w, L.h);
		ENGINE->setLayerCrop(m_key, i, L.cropL, L.cropT, L.cropR, L.cropB);
		ENGINE->setLayerEnabled(m_key, i, L.enabled);
	};
	m_loading = true;
	put(a, lb);
	put(b, la);
	m_loading = false;
	selectLayer(b);
}

/* ------------------------------------------------------------------ */
/* PhoneCameraDialog                                                  */

PhoneCameraDialog::PhoneCameraDialog(const QString &inputKey, QWidget *parent) : QDialog(parent), m_key(inputKey)
{
	Input *in = ENGINE->inputByKey(inputKey);
	setWindowTitle(QStringLiteral("Phone camera - %1").arg(in ? in->title : inputKey));
	auto *root = new QVBoxLayout(this);
	auto *how = new QLabel("<b>Scan with the phone's camera app</b>, open the link and allow the camera. "
			       "The picture appears on this input in a few seconds.",
			       this);
	how->setWordWrap(true);
	root->addWidget(how);
	m_qr = new QLabel(this);
	m_qr->setAlignment(Qt::AlignCenter);
	m_qr->setMinimumSize(360, 360);
	root->addWidget(m_qr, 1);
	auto *row = new QHBoxLayout();
	m_link = new QLineEdit(this);
	m_link->setReadOnly(true);
	auto *copy = new QPushButton("Copy link", this);
	connect(copy, &QPushButton::clicked, this, [this]() { QGuiApplication::clipboard()->setText(m_link->text()); });
	row->addWidget(m_link, 1);
	row->addWidget(copy);
	root->addLayout(row);

	auto *opts = new QHBoxLayout();
	auto *front = new QCheckBox("Front (selfie) camera", this);
	auto *quality = new QComboBox(this);
	quality->addItem("1080p", 0);
	quality->addItem("720p", 1);
	const Calls::Info c0 = Calls::info(in);
	front->setChecked(c0.frontCamera);
	quality->setCurrentIndex(c0.quality == 0 ? 0 : 1);
	opts->addWidget(front);
	opts->addWidget(new QLabel("Quality", this));
	opts->addWidget(quality);
	opts->addStretch(1);
	auto *reconnect = new QPushButton("Reconnect", this);
	reconnect->setToolTip("Reload the picture on this computer (if it froze or the phone reloaded)");
	opts->addWidget(reconnect);
	auto *newLink = new QPushButton("New link", this);
	newLink->setToolTip("A new QR code and link; the old one stops working");
	opts->addWidget(newLink);
	root->addLayout(opts);
	auto *tips = new QLabel("Tips: put the phone on a tripod in landscape, plug it in, and turn off auto-lock "
				"(or keep tapping the screen now and then). A change below needs the phone to "
				"scan the new code.",
				this);
	tips->setWordWrap(true);
	tips->setStyleSheet("color:#9aa3ad;");
	root->addWidget(tips);

	/* a changed camera / quality / id: new settings on the source, a new code */
	auto change = [this](std::function<void(Calls::Info &)> f) {
		Input *i = ENGINE->inputByKey(m_key);
		if (!i)
			return;
		Calls::Info c = Calls::info(i);
		f(c);
		OBSDataAutoRelease s = obs_source_get_settings(i->source);
		Calls::applySourceSettings(s, c);
		obs_source_update(i->source, s);
		rebuild();
	};
	connect(front, &QCheckBox::toggled, this, [change](bool on) { change([on](Calls::Info &c) { c.frontCamera = on; }); });
	connect(quality, &QComboBox::currentIndexChanged, this, [change, quality]() {
		const int q = quality->currentData().toInt();
		change([q](Calls::Info &c) { c.quality = q; });
	});
	connect(newLink, &QPushButton::clicked, this, [change]() {
		change([](Calls::Info &c) {
			c.id = Calls::newToken(10);
			if (!c.password.isEmpty())
				c.password = Calls::newToken(8);
		});
	});
	connect(reconnect, &QPushButton::clicked, this, [this]() { Calls::reconnect(m_key); });
	rebuild();
	resize(560, 620);
}

void PhoneCameraDialog::rebuild()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	const QString url = Calls::guestInviteUrl(Calls::info(in));
	m_link->setText(url);
	const QImage img = QrCode::image(url, 8);
	m_qr->setPixmap(QPixmap::fromImage(img).scaled(420, 420, Qt::KeepAspectRatio, Qt::FastTransformation));
}

/* ------------------------------------------------------------------ */
/* CallDialog                                                         */

CallDialog::CallDialog(const QString &inputKey, QWidget *parent) : QDialog(parent), m_key(inputKey)
{
	Input *in = ENGINE->inputByKey(inputKey);
	setWindowTitle(QStringLiteral("Call - %1").arg(in ? in->title : inputKey));
	resize(820, 420);
	auto *root = new QVBoxLayout(this);
	Calls::ensureReturnToken(in);
	const Calls::Info c = Calls::info(in);

	auto linkRow = [this](QLineEdit *&edit, const QString &value, const QString &tip) {
		auto *row = new QHBoxLayout();
		edit = new QLineEdit(value, this);
		edit->setReadOnly(true);
		edit->setToolTip(tip);
		auto *copy = new QPushButton("Copy", this);
		QLineEdit *e = edit;
		connect(copy, &QPushButton::clicked, this, [e]() { QGuiApplication::clipboard()->setText(e->text()); });
		auto *open = new QPushButton("Open", this);
		connect(open, &QPushButton::clicked, this, [e]() { QDesktopServices::openUrl(QUrl(e->text())); });
		row->addWidget(edit, 1);
		row->addWidget(copy);
		row->addWidget(open);
		return row;
	};

	auto *guest = new QGroupBox("Send this one link to the guest", this);
	auto *gl = new QVBoxLayout(guest);
	gl->addLayout(linkRow(m_invite, Calls::guestInviteUrl(c),
			      "The guest opens this in Chrome / Edge / Safari and allows camera + microphone."));
	auto *gh = new QLabel("One browser tab does everything: the guest's camera and microphone come in on this "
			      "input (audio on its mixer strip, always on - mute it there when needed), and the return "
			      "feed below plays full size in the same tab with their own camera small in the corner. "
			      "If you change the link (New invite link), send it again.",
			      guest);
	gh->setWordWrap(true);
	gl->addWidget(gh);
	root->addWidget(guest);

	auto *ret = new QGroupBox("Return feed - what the guest sees and hears", this);
	auto *rl = new QVBoxLayout(ret);
	auto *rh = new QLabel("Sent over WHIP (OBS 30 or newer; over the internet OBS 31+ is best). It connects by "
			      "itself once the guest's page is open, and reconnects if they reload. Optional: the link "
			      "below shows only the return feed (a second screen for the guest, or a producer).",
			      ret);
	rh->setWordWrap(true);
	rl->addWidget(rh);
	auto *rrow = new QHBoxLayout();
	m_feed = new QComboBox(this);
	m_feed->addItem("Program", "program");
	m_feed->addItem("Clean program", "clean");
	m_feed->addItem("Preview", "preview");
	m_feed->addItem("Multiview", "multiview");
	m_bus = new QComboBox(this);
	for (int b = 0; b < kAudioBuses; b++)
		m_bus->addItem(OpenMixEngine::busLongName(b), b);
	m_mixMinus = new QCheckBox("Mix-minus", this);
	m_mixMinus->setToolTip("The guest hears the chosen mix without their own voice (a private mix just for "
			       "them: any number of guests, no bus used up)");
	m_returnBtn = new QPushButton(this);
	m_returnStatus = new QLabel(this);
	rrow->addWidget(new QLabel("Video", this));
	rrow->addWidget(m_feed);
	rrow->addWidget(new QLabel("Audio", this));
	rrow->addWidget(m_bus);
	rrow->addWidget(m_mixMinus);
	rrow->addStretch(1);
	rrow->addWidget(m_returnBtn);
	rl->addLayout(rrow);
	m_returnStatus->setWordWrap(true);
	rl->addWidget(m_returnStatus);
	rl->addLayout(linkRow(m_returnLink, Calls::returnViewUrl(c), "Return feed only, without the guest's camera"));
	root->addWidget(ret);

	auto applyReturn = [this]() {
		Input *in = ENGINE->inputByKey(m_key);
		Calls::Info c = Calls::info(in);
		ExternalOutputManager *om = ExternalOutputManager::instance();
		if (c.returnOutput.isEmpty() || !om->byId(c.returnOutput))
			return;
		om->setFeed(c.returnOutput, m_feed->currentData().toString());
		obs_data_set_int(om->byId(c.returnOutput)->settings, "audio_bus", m_bus->currentData().toInt());
		obs_data_set_bool(om->byId(c.returnOutput)->settings, "mix_minus", m_mixMinus->isChecked());
		om->applySettings(c.returnOutput);
	};
	connect(m_feed, &QComboBox::activated, this, applyReturn);
	connect(m_bus, &QComboBox::activated, this, applyReturn);
	connect(m_mixMinus, &QCheckBox::clicked, this, applyReturn);
	connect(m_returnBtn, &QPushButton::clicked, this, [this]() {
		Input *in = ENGINE->inputByKey(m_key);
		Calls::Info c = Calls::info(in);
		ExternalOutputManager *om = ExternalOutputManager::instance();
		if (c.returnOutput.isEmpty() || !om->byId(c.returnOutput))
			Calls::createReturnFeed(m_key, m_feed->currentData().toString(), m_bus->currentData().toInt(), true,
						m_mixMinus->isChecked());
		else
			Calls::setReturnArmed(m_key, !Calls::isReturnArmed(m_key));
		refresh();
	});

	auto *bottom = new QHBoxLayout();
	auto *reconnect = new QPushButton("Reconnect guest", this);
	reconnect->setToolTip("Reload the guest's picture (if it froze or the guest rejoined)");
	auto *newLink = new QPushButton("New invite link", this);
	newLink->setToolTip("Make a fresh link (the old one stops working)");
	auto *hang = new QPushButton("Hang up", this);
	hang->setToolTip("Disconnect the guest and stop the return feed (Reconnect brings them back)");
	connect(reconnect, &QPushButton::clicked, this, [this]() {
		Calls::reconnect(m_key);
		refresh();
	});
	connect(newLink, &QPushButton::clicked, this, [this]() {
		Input *in = ENGINE->inputByKey(m_key);
		if (!in)
			return;
		Calls::Info c = Calls::info(in);
		c.id = Calls::newToken(10);
		if (!c.password.isEmpty())
			c.password = Calls::newToken(8);
		OBSDataAutoRelease s = obs_source_get_settings(in->source);
		Calls::applySourceSettings(s, c);
		obs_source_update(in->source, s);
		Calls::reconnect(m_key);
		refresh();
	});
	connect(hang, &QPushButton::clicked, this, [this]() {
		Calls::hangUp(m_key);
		refresh();
	});
	bottom->addWidget(reconnect);
	bottom->addWidget(newLink);
	bottom->addWidget(hang);
	bottom->addStretch(1);
	auto *close = new QPushButton("Close", this);
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
	bottom->addWidget(close);
	root->addLayout(bottom);

	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &CallDialog::refresh);
	timer->start(1000);
	refresh();
}

void CallDialog::refresh()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in) {
		reject();
		return;
	}
	const Calls::Info c = Calls::info(in);
	if (m_invite->text() != Calls::guestInviteUrl(c))
		m_invite->setText(Calls::guestInviteUrl(c));
	m_returnLink->setText(Calls::returnViewUrl(c));
	ExternalOutputManager *om = ExternalOutputManager::instance();
	ExternalOutput *o = c.returnOutput.isEmpty() ? nullptr : om->byId(c.returnOutput);
	if (!o) {
		m_returnBtn->setText("Create return feed");
		m_returnStatus->setText("No return feed yet.");
		return;
	}
	m_returnBtn->setText(Calls::isReturnArmed(m_key) ? "Stop return feed" : "Start return feed");
	m_returnStatus->setText(QStringLiteral("Output \"%1\": %2").arg(o->name, Calls::returnStatus(m_key)));
	int fi = m_feed->findData(o->feed);
	if (fi >= 0 && !m_feed->view()->isVisible())
		m_feed->setCurrentIndex(fi);
	int bi = m_bus->findData((int)obs_data_get_int(o->settings, "audio_bus"));
	if (bi >= 0 && !m_bus->view()->isVisible())
		m_bus->setCurrentIndex(bi);
	m_mixMinus->setChecked(!obs_data_has_user_value(o->settings, "mix_minus") ||
			       obs_data_get_bool(o->settings, "mix_minus"));
}

/* ------------------------------------------------------------------ */
/* OverlayPositionDialog                                              */

OverlayPositionDialog::OverlayPositionDialog(int channel, QWidget *parent) : QDialog(parent), m_ch(channel)
{
	setWindowTitle(QStringLiteral("Overlay %1 - picture-in-picture box").arg(channel + 1));
	resize(760, 560);
	auto *root = new QVBoxLayout(this);
	auto *help = new QLabel("Drag the box to place overlay channel " + QString::number(channel + 1) +
					" on the output; drag the edges to resize (Shift keeps the shape, Alt turns "
					"snapping off). The input is fitted inside the box. Changes are live.",
				this);
	help->setWordWrap(true);
	root->addWidget(help);
	m_canvas = new BoxCanvas(this);
	{
		obs_video_info ovi;
		if (obs_get_video_info(&ovi) && ovi.base_height)
			m_canvas->setAspect((double)ovi.base_width / ovi.base_height);
	}
	m_canvas->setBackgroundLabel("Program");
	const OverlayChannel &o = ENGINE->overlay(channel);
	Input *in = ENGINE->inputByKey(o.inputKey);
	BoxCanvas::Box b;
	b.label = QStringLiteral("Overlay %1%2").arg(channel + 1).arg(in ? "  " + in->title : QString());
	b.rect = QRectF(o.x, o.y, o.w, o.h);
	b.color = QColor(217, 119, 6);
	m_canvas->setBoxes({b});
	m_canvas->setSelected(0);
	root->addWidget(m_canvas, 1);

	auto *row = new QHBoxLayout();
	const char *names[4] = {"X", "Y", "W", "H"};
	const double v[4] = {o.x, o.y, o.w, o.h};
	for (int c = 0; c < 4; c++) {
		row->addWidget(new QLabel(names[c], this));
		m_rect[c] = new QDoubleSpinBox(this);
		m_rect[c]->setRange(c < 2 ? -50 : 2, 100);
		m_rect[c]->setDecimals(1);
		m_rect[c]->setSuffix(" %");
		m_rect[c]->setValue(v[c] * 100);
		connect(m_rect[c], &QDoubleSpinBox::valueChanged, this, [this]() {
			if (m_loading)
				return;
			m_canvas->setRect(0, QRectF(m_rect[0]->value() / 100, m_rect[1]->value() / 100,
						    m_rect[2]->value() / 100, m_rect[3]->value() / 100));
			apply();
		});
		row->addWidget(m_rect[c]);
	}
	row->addStretch(1);
	root->addLayout(row);
	auto sync = [this](int, const QRectF &r) {
		m_loading = true;
		m_rect[0]->setValue(r.x() * 100);
		m_rect[1]->setValue(r.y() * 100);
		m_rect[2]->setValue(r.width() * 100);
		m_rect[3]->setValue(r.height() * 100);
		m_loading = false;
		apply();
	};
	connect(m_canvas, &BoxCanvas::rectChanging, this, sync);
	connect(m_canvas, &BoxCanvas::rectChanged, this, sync);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	auto *full = buttons->addButton("Back to Fullscreen", QDialogButtonBox::ResetRole);
	connect(full, &QPushButton::clicked, this, [this]() {
		ENGINE->setOverlayFullscreen(m_ch);
		accept();
	});
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::accept);
	root->addWidget(buttons);
	apply(); /* opening the editor switches the channel to PIP */
}

void OverlayPositionDialog::apply()
{
	const QRectF r = m_canvas->boxes()[0].rect;
	ENGINE->setOverlayPosition(m_ch, true, r.x(), r.y(), r.width(), r.height());
}

/* ------------------------------------------------------------------ */
/* OutputsDialog                                                      */

OutputsDialog::OutputsDialog(ExternalOutputManager::Group group, QWidget *parent) : QDialog(parent), m_group(group)
{
	const bool streams = group == ExternalOutputManager::Group::Stream;
	setWindowTitle(streams ? "Streams" : "External Outputs");
	resize(1440, 500);
	auto *root = new QVBoxLayout(this);
	auto *info = new QLabel(
		streams ? "The Stream button starts and stops these streams together: as many RTMP / RTMPS / SRT / RIST "
			  "destinations as you like (YouTube, Twitch, Facebook, a CDN, an SRT receiver…), each with its "
			  "own feed, overlays, audio and encoder settings. Untick \"Stream button\" to start one on its "
			  "own. The Record and MultiCorder buttons can record any stream's picture and sound."
			: "SDI / HDMI out of Blackmagic cards, any HDMI / DisplayPort screen or projector, and NDI. Each "
			  "output carries its own feed (Program, clean Program, Preview, Multiview, Overlays-only, any "
			  "input, or any OBS scene/source) and its own choice of overlay channels. Internet streams are "
			  "on the Stream button (right-click it). Recordings live on the Record and MultiCorder buttons; "
			  "each output can also record itself on its Recording tab.",
		this);
	info->setWordWrap(true);
	root->addWidget(info);

	if (streams) {
		auto *obsRow = new QHBoxLayout();
		auto *obsOn = new QCheckBox("The Stream button also starts OBS's own stream (OBS Settings → Stream)", this);
		obsOn->setChecked(OUTPUTS->streamUsesObs());
		connect(obsOn, &QCheckBox::toggled, this, [](bool on) { OUTPUTS->setStreamUsesObs(on); });
		auto *obsSettings = new QPushButton("OBS Stream Settings…", this);
		connect(obsSettings, &QPushButton::clicked, this, []() {
			auto *w = static_cast<QWidget *>(obs_frontend_get_main_window());
			if (auto *a = w ? w->findChild<QAction *>("action_Settings") : nullptr)
				a->trigger();
		});
		m_obsStatus = new QLabel(this);
		obsRow->addWidget(obsOn);
		obsRow->addWidget(obsSettings);
		obsRow->addWidget(m_obsStatus);
		obsRow->addStretch(1);
		root->addLayout(obsRow);
	}

	m_table = new QTableWidget(0, 9, this);
	m_table->setHorizontalHeaderLabels(
		{"#", "Name", "Type", "Feed", "Overlays", "Audio", streams ? "Stream button" : "Auto", "Status", "Recording"});
	for (int c : {0, 1, 3, 4, 5, 6})
		m_table->horizontalHeader()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(7, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(8, QHeaderView::Stretch);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	m_table->setSelectionMode(QAbstractItemView::SingleSelection);
	m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	m_table->verticalHeader()->hide();
	root->addWidget(m_table, 1);
	connect(m_table, &QTableWidget::cellDoubleClicked, this, [this](int, int col) {
		if (m_group == ExternalOutputManager::Group::Stream && col == 6)
			return; /* the tick box */
		editOutput(selectedId());
	});
	connect(m_table, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *it) {
		if (m_reloading || m_group != ExternalOutputManager::Group::Stream || it->column() != 6)
			return;
		QTableWidgetItem *num = m_table->item(it->row(), 0);
		if (num)
			OUTPUTS->setWithStreamButton(num->data(Qt::UserRole).toString(), it->checkState() == Qt::Checked);
	});

	auto *addRow = new QHBoxLayout();
	auto *addLabel = new QLabel("Add:", this);
	addRow->addWidget(addLabel);
	auto addButton = [&](const QString &text, const QString &kind, const QString &baseName, bool enabled,
			     const QString &tip) {
		auto *b = new QPushButton(text, this);
		b->setEnabled(enabled);
		b->setToolTip(tip);
		addRow->addWidget(b);
		connect(b, &QPushButton::clicked, this, [this, kind, baseName]() {
			QString id = OUTPUTS->add(kind, QStringLiteral("%1 %2").arg(baseName).arg(OUTPUTS->count() + 1));
			reload();
			editOutput(id);
		});
		return b;
	};
	if (!streams) {
		bool dl = ExternalOutputManager::decklinkAvailable();
		addButton("SDI / HDMI (Blackmagic)", "decklink", "Blackmagic", dl,
			  dl ? "DeckLink, UltraStudio, Intensity or Mini Monitor - SDI or HDMI depending on the device"
			     : "Install Blackmagic Desktop Video to enable Blackmagic SDI / HDMI outputs.");
		addButton("HDMI / Display", "display", "Display", true,
			  "Full-screen output on any screen the computer drives: the HDMI port, DisplayPort, USB-C, a "
			  "projector");
		bool ndi = ExternalOutputManager::ndiAvailable();
		addButton("NDI", "ndi", "Tallyfox Output", ndi,
			  ndi ? "NDI sender" : "Install the DistroAV plugin to enable NDI outputs.");
	} else {
		bool enc = ExternalOutputManager::outputTypeExists("rtmp_output") ||
			   ExternalOutputManager::outputTypeExists("ffmpeg_mpegts_muxer");
		addButton("Stream (RTMP / SRT / RIST)", "stream", "Stream", enc,
			  "YouTube, Twitch, Facebook, any RTMP / RTMPS server, SRT or RIST, with broadcast encoding "
			  "settings (CBR, GOP, profile...)");
	}
	addRow->addStretch(1);
	root->addLayout(addRow);

	auto *row = new QHBoxLayout();
	auto mk = [&](const QString &t) {
		auto *b = new QPushButton(t, this);
		row->addWidget(b);
		return b;
	};
	QPushButton *edit = mk("Configure…");
	QPushButton *del = mk("Remove");
	row->addStretch(1);
	QPushButton *start = mk("Start");
	QPushButton *stop = mk("Stop");
	QPushButton *startAll = mk("Start All");
	QPushButton *stopAll = mk("Stop All");
	row->addSpacing(16);
	QPushButton *rec = mk("● Record");
	rec->setToolTip("Record the selected output to its own file (settings on its Recording tab)");
	QPushButton *stopRec = mk("Stop Rec");
	root->addLayout(row);
	connect(rec, &QPushButton::clicked, this, [this]() {
		QString id = selectedId();
		if (!OUTPUTS->startRecording(id))
			if (ExternalOutput *o = OUTPUTS->byId(id))
				QMessageBox::warning(this, "Record output", o->recError.isEmpty() ? o->lastError : o->recError);
		reload();
	});
	connect(stopRec, &QPushButton::clicked, this, [this]() {
		OUTPUTS->stopRecording(selectedId());
		reload();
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
		OUTPUTS->startAll(m_group);
		reload();
	});
	connect(stopAll, &QPushButton::clicked, this, [this]() {
		OUTPUTS->stopAll(m_group);
		reload();
	});
	connect(OUTPUTS, &ExternalOutputManager::outputStateChanged, this, &OutputsDialog::reload);

	/* live status (bitrate, dropped frames, reconnects) */
	auto *timer = new QTimer(this);
	connect(timer, &QTimer::timeout, this, &OutputsDialog::reload);
	timer->start(1000);

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
	reload();
}

QString OutputsDialog::selectedId() const
{
	int row = m_table->currentRow();
	if (row < 0 || !m_table->item(row, 0))
		return QString();
	return m_table->item(row, 0)->data(Qt::UserRole).toString();
}

static QString overlayMaskLabel(uint32_t mask)
{
	QStringList on;
	for (int ch = 0; ch < ENGINE->overlayChannelCount(); ch++)
		if (mask & (1u << ch))
			on << QString::number(ch + 1);
	return on.isEmpty() ? QStringLiteral("none") : on.join(' ');
}

void OutputsDialog::reload()
{
	m_reloading = true;
	QString sel = selectedId();
	if (m_obsStatus)
		m_obsStatus->setText(obs_frontend_streaming_active() ? "<span style='color:#50dc78'>OBS stream: live</span>"
								     : "<span style='color:#a0a0a0'>OBS stream: off</span>");
	std::vector<int> rows; /* the External Outputs numbers (the API's) of this dialog's outputs */
	for (int i = 0; i < OUTPUTS->count(); i++)
		if (ExternalOutputManager::inGroup(OUTPUTS->at(i), m_group))
			rows.push_back(i);
	m_table->setRowCount((int)rows.size());
	for (int r = 0; r < (int)rows.size(); r++) {
		const int i = rows[(size_t)r];
		ExternalOutput *o = OUTPUTS->at(i);
		auto *num = new QTableWidgetItem(QString::number(i + 1));
		num->setData(Qt::UserRole, o->id);
		m_table->setItem(r, 0, num);
		m_table->setItem(r, 1, new QTableWidgetItem(o->name));
		QString type = ExternalOutputManager::kindLabel(o->kind);
		QString detail = ExternalOutputManager::describe(o);
		if (!detail.isEmpty())
			type += " - " + detail;
		m_table->setItem(r, 2, new QTableWidgetItem(type));
		m_table->setItem(r, 3, new QTableWidgetItem(ExternalOutputManager::feedLabel(o->feed)));
		m_table->setItem(r, 4,
				 new QTableWidgetItem(ExternalOutputManager::feedSupportsOverlays(o->feed)
							      ? overlayMaskLabel(OUTPUTS->effectiveOverlayMask(o))
							      : QStringLiteral("-")));
		QString audio = ExternalOutputManager::audioLabel(o);
		m_table->setItem(r, 5, new QTableWidgetItem(audio));
		if (m_group == ExternalOutputManager::Group::Stream) {
			auto *withBtn = new QTableWidgetItem("Starts with it");
			withBtn->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsUserCheckable);
			withBtn->setCheckState(ExternalOutputManager::withStreamButton(o) ? Qt::Checked : Qt::Unchecked);
			withBtn->setToolTip("Ticked: the Stream button starts and stops this stream");
			m_table->setItem(r, 6, withBtn);
		} else {
			m_table->setItem(r, 6, new QTableWidgetItem(o->autoStart ? "Yes" : "No"));
		}
		bool active = OUTPUTS->isActive(o->id);
		auto *status = new QTableWidgetItem(OUTPUTS->statusText(o->id));
		status->setForeground(active ? (OUTPUTS->isReconnecting(o->id) ? QColor(255, 190, 60) : QColor(80, 220, 120))
					     : (o->lastError.isEmpty() ? QColor(160, 160, 160) : QColor(255, 110, 110)));
		m_table->setItem(r, 7, status);
		auto *recItem = new QTableWidgetItem(OUTPUTS->recordingStatusText(o->id));
		recItem->setForeground(o->recOutput ? QColor(255, 80, 80)
						    : (o->recError.isEmpty() ? QColor(160, 160, 160) : QColor(255, 110, 110)));
		m_table->setItem(r, 8, recItem);
		if (o->id == sel)
			m_table->selectRow(r);
	}
	m_reloading = false;
}

void OutputsDialog::editOutput(const QString &id)
{
	if (id.isEmpty())
		return;
	OutputEditDialog dlg(id, this);
	if (dlg.exec() == QDialog::Accepted)
		reload();
}

/* ------------------------------------------------------------------ */
/* OutputEditDialog                                                   */

static QString settingStr(obs_data_t *s, const char *k)
{
	return QString::fromUtf8(obs_data_get_string(s, k));
}

static void selectData(QComboBox *c, const QVariant &v)
{
	int i = c->findData(v);
	if (i >= 0)
		c->setCurrentIndex(i);
}

OutputEditDialog::OutputEditDialog(const QString &id, QWidget *parent) : QDialog(parent), m_id(id)
{
	ExternalOutput *o = OUTPUTS->byId(id);
	m_kind = o->kind;
	setWindowTitle("Configure Output - " + ExternalOutputManager::kindLabel(o->kind));
	resize(720, 640);
	auto *root = new QVBoxLayout(this);
	auto *tabs = new QTabWidget(this);
	root->addWidget(tabs, 1);

	/* ---------------- General ---------------- */
	auto *general = new QWidget(tabs);
	auto *form = new QFormLayout(general);
	tabs->addTab(general, "General");
	m_name = new QLineEdit(o->name, this);
	form->addRow("Name", m_name);
	/* the Record button's recorder: its file name (File tab) is the only name it has */
	if (o->kind == "record" && ExternalOutputManager::recorderRole(o) == "button")
		form->setRowVisible(m_name, false);

	m_feed = new QComboBox(this);
	m_feed->addItem("Program", "program");
	m_feed->addItem("Program clean (no overlays)", "clean");
	m_feed->addItem("Overlays only (fill + key for an external keyer)", "overlays");
	m_feed->addItem("Preview", "preview");
	m_feed->addItem("Multiview", "multiview");
	m_feed->insertSeparator(m_feed->count());
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		m_feed->addItem(QStringLiteral("Input %1: %2 (ISO)").arg(i + 1).arg(in->title), "input:" + in->key);
	}
	/* a recorder can record exactly what an output sends */
	if (o->kind == "record") {
		bool outSep = false;
		for (int i = 0; i < OUTPUTS->count(); i++) {
			ExternalOutput *x = OUTPUTS->at(i);
			if (!x || x->kind == "record" || x->kind == "replay" || x->id == o->id)
				continue;
			if (!outSep) {
				m_feed->insertSeparator(m_feed->count());
				outSep = true;
			}
			m_feed->addItem(QStringLiteral("Output: %1 (what it sends)").arg(x->name), "output:" + x->id);
		}
	}
	/* any OBS scene or source, so existing OBS setups can be routed too */
	QString masterUuid = QString::fromUtf8(obs_source_get_uuid(ENGINE->masterSource()));
	QList<QPair<QString, QString>> obsScenes, obsSources;
	obs_enum_scenes(
		[](void *p, obs_source_t *src) {
			auto *list = static_cast<QList<QPair<QString, QString>> *>(p);
			list->append({QString::fromUtf8(obs_source_get_name(src)), QString::fromUtf8(obs_source_get_uuid(src))});
			return true;
		},
		&obsScenes);
	obs_enum_sources(
		[](void *p, obs_source_t *src) {
			if (obs_source_get_type(src) != OBS_SOURCE_TYPE_INPUT ||
			    !(obs_source_get_output_flags(src) & OBS_SOURCE_VIDEO))
				return true;
			auto *list = static_cast<QList<QPair<QString, QString>> *>(p);
			list->append({QString::fromUtf8(obs_source_get_name(src)), QString::fromUtf8(obs_source_get_uuid(src))});
			return true;
		},
		&obsSources);
	bool sep = false;
	for (auto &sc : obsScenes) {
		if (sc.second == masterUuid)
			continue;
		if (!sep) {
			m_feed->insertSeparator(m_feed->count());
			sep = true;
		}
		m_feed->addItem("OBS scene: " + sc.first, "obs:" + sc.second);
	}
	for (auto &src : obsSources)
		m_feed->addItem("OBS source: " + src.first, "obs:" + src.second);
	if (m_feed->findData(o->feed) < 0)
		m_feed->addItem(ExternalOutputManager::feedLabel(o->feed), o->feed);
	m_feed->setCurrentIndex(std::max(0, m_feed->findData(o->feed)));
	form->addRow("Feed", m_feed);

	/* overlay channels on this output */
	auto *ovWidget = new QWidget(this);
	auto *ovRow = new QHBoxLayout(ovWidget);
	ovRow->setContentsMargins(0, 0, 0, 0);
	uint32_t mask = OUTPUTS->effectiveOverlayMask(o);
	for (int ch = 0; ch < ENGINE->overlayChannelCount(); ch++) {
		auto *cb = new QCheckBox(QString::number(ch + 1), ovWidget);
		cb->setChecked(mask & (1u << ch));
		Input *in = ENGINE->inputByKey(ENGINE->overlay(ch).inputKey);
		cb->setToolTip(in ? QStringLiteral("Overlay %1 - currently showing %2").arg(ch + 1).arg(in->title)
				  : QStringLiteral("Overlay %1").arg(ch + 1));
		ovRow->addWidget(cb);
		m_ovChecks.push_back(cb);
	}
	auto *allBtn = new QPushButton("All", ovWidget);
	auto *noneBtn = new QPushButton("None", ovWidget);
	connect(allBtn, &QPushButton::clicked, this, [this]() {
		for (auto *c : m_ovChecks)
			c->setChecked(true);
	});
	connect(noneBtn, &QPushButton::clicked, this, [this]() {
		for (auto *c : m_ovChecks)
			c->setChecked(false);
	});
	ovRow->addWidget(allBtn);
	ovRow->addWidget(noneBtn);
	ovRow->addStretch(1);
	m_ovRowLabel = new QLabel("Overlays shown", this);
	form->addRow(m_ovRowLabel, ovWidget);
	m_ovWidget = ovWidget;
	auto *ovHint = new QLabel("Tick the overlay channels this output carries. Program normally carries all; tick "
				  "none for a clean feed; tick some on an input / OBS source to send that ISO with "
				  "selected graphics.",
				  this);
	ovHint->setWordWrap(true);
	ovHint->setStyleSheet("color:#9aa1ab;");
	form->addRow("", ovHint);
	auto updateOverlayDefaults = [this](bool resetChecks) {
		QString feed = m_feed->currentData().toString();
		bool ok = ExternalOutputManager::feedSupportsOverlays(feed);
		m_ovWidget->setEnabled(ok);
		m_ovRowLabel->setEnabled(ok);
		if (resetChecks) {
			uint32_t def = ExternalOutputManager::defaultOverlayMask(feed);
			for (int ch = 0; ch < (int)m_ovChecks.size(); ch++)
				m_ovChecks[ch]->setChecked(def & (1u << ch));
		}
	};
	connect(m_feed, &QComboBox::currentIndexChanged, this, [updateOverlayDefaults]() { updateOverlayDefaults(true); });
	updateOverlayDefaults(false);

	/* ---------------- kind specific ---------------- */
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
		selectData(m_device, settingStr(o->settings, "device_hash"));
		selectData(m_keyer, (qlonglong)obs_data_get_int(o->settings, "keyer"));
		connect(m_device, &QComboBox::currentIndexChanged, this, &OutputEditDialog::fillDecklinkModes);
		form->addRow("Device", m_device);
		form->addRow("Mode", m_mode);
		form->addRow("Keyer", m_keyer);
		auto *hint = new QLabel(m_device->count() == 0
						? "No Blackmagic devices found."
						: "Each port appears as its own device: SDI ports on DeckLink cards, HDMI on "
						  "UltraStudio / Intensity / Mini Monitor 4K. The mode's frame rate must match "
						  "OBS Settings > Video.",
					this);
		hint->setWordWrap(true);
		form->addRow("", hint);
		fillDecklinkModes();
		selectData(m_mode, (qlonglong)obs_data_get_int(o->settings, "mode_id"));
	} else if (o->kind == "display") {
		m_screen = new QComboBox(this);
		QList<QScreen *> screens = QGuiApplication::screens();
		QScreen *mine = screen();
		for (int i = 0; i < screens.size(); i++) {
			QScreen *s = screens[i];
			QString label = QStringLiteral("%1: %2  %3×%4 @ %5 Hz")
						.arg(i + 1)
						.arg(s->name())
						.arg(s->size().width() * s->devicePixelRatio())
						.arg(s->size().height() * s->devicePixelRatio())
						.arg(qRound(s->refreshRate()));
			if (s == QGuiApplication::primaryScreen())
				label += "  (primary)";
			if (s == mine)
				label += "  (this window)";
			m_screen->addItem(label, s->name());
		}
		selectData(m_screen, settingStr(o->settings, "screen_name"));
		form->addRow("Screen", m_screen);
		auto *hint = new QLabel("Any display connected to the computer: the HDMI port, DisplayPort / USB-C / "
					"Thunderbolt adapters, projectors, LED processors or a wireless HDMI sender. "
					"Set it to <b>Extended</b> (not Mirrored) in the system's display settings. The "
					"output is frameless and fills the screen; Shift+Esc on it closes it. If the "
					"screen is disconnected, the output waits for it and comes back by itself.",
					this);
		hint->setWordWrap(true);
		form->addRow("", hint);

		if (ScreenMode::supported()) {
			m_screenMode = new QComboBox(this);
			m_screenMode->setToolTip(
				"Broadcast gear and wireless HDMI links want one standard, steady format. Tallyfox "
				"switches the screen to it while the output runs and puts the system's setting "
				"back when it stops (and if OBS quits).");
			m_screenMode->setProperty("wanted", settingStr(o->settings, "screen_mode"));
			form->addRow("Screen format", m_screenMode);
			m_modeHint = new QLabel(this);
			m_modeHint->setWordWrap(true);
			m_modeHint->setStyleSheet("color:#9aa1ab;");
			form->addRow("", m_modeHint);
			connect(m_screen, &QComboBox::currentIndexChanged, this, &OutputEditDialog::fillScreenModes);
			connect(m_screenMode, &QComboBox::currentIndexChanged, this, [this]() {
				if (m_screenMode->currentIndex() >= 0)
					m_screenMode->setProperty("wanted", m_screenMode->currentData());
				fillScreenModes();
			});
			fillScreenModes();
		}

		/* the HDMI port's sound is a device of its own: OBS's monitoring device stays the headphones */
		m_soundDevice = new QComboBox(this);
		m_soundDevice->addItem("No sound", QString());
		const QString savedDev = settingStr(o->settings, "audio_device");
		const QString screenName = m_screen->currentData().toString();
		for (const DeviceAudioOut::Device &d : DeviceAudioOut::devices()) {
			QString label = d.name;
			if (!screenName.isEmpty() && d.name.compare(screenName, Qt::CaseInsensitive) == 0)
				label += "  (this screen's sound)";
			m_soundDevice->addItem(label, d.id);
		}
		if (!savedDev.isEmpty() && m_soundDevice->findData(savedDev) < 0)
			m_soundDevice->addItem(settingStr(o->settings, "audio_device_name") + "  (not connected)", savedDev);
		selectData(m_soundDevice, savedDev);
		m_soundDevice->setToolTip("Where this output's sound plays: usually the HDMI screen itself (or the "
					  "wireless sender's), which the computer lists as a sound device. Always stereo. "
					  "Your headphones stay on the headphone device.");
		form->addRow("Sound", m_soundDevice);
	} else if (o->kind == "ndi") {
		m_ndiName = new QLineEdit(settingStr(o->settings, "ndi_name"), this);
		m_ndiGroups = new QLineEdit(settingStr(o->settings, "ndi_groups"), this);
		form->addRow("NDI name", m_ndiName);
		form->addRow("NDI groups", m_ndiGroups);
	} else if (o->kind == "ffmpeg") {
		m_target = new QLineEdit(settingStr(o->settings, "target"), this);
		m_target->setToolTip("File path or URL. {name} {date} {time} are replaced when the output starts.");
		form->addRow("File / URL", m_target);
		m_format = new QComboBox(this);
		m_format->addItem("Matroska (.mkv)", "matroska");
		m_format->addItem("QuickTime (.mov)", "mov");
		m_format->addItem("MP4", "mp4");
		m_format->addItem("MPEG-TS", "mpegts");
		m_format->addItem("FLV", "flv");
		selectData(m_format, settingStr(o->settings, "format_name"));
		form->addRow("Container", m_format);
		m_ffBitrate = new QSpinBox(this);
		m_ffBitrate->setRange(500, 200000);
		m_ffBitrate->setSuffix(" kbps");
		m_ffBitrate->setValue((int)obs_data_get_int(o->settings, "video_bitrate"));
		form->addRow("Video bitrate", m_ffBitrate);
	} else if (o->kind == "stream") {
		buildStreamTab(tabs, o->settings);
	} else if (o->kind == "record") {
		buildRecordTab(tabs, o->settings);
	}
	if (o->kind == "stream" || o->kind == "record")
		buildEncodingTab(tabs, o->settings);
	if (o->kind != "record")
		buildRecordingTab(tabs, o);

	/* audio */
	ExternalOutputManager::ensureRecDefaults(o);
	if (o->kind == "record") {
		form->addRow("Audio tracks", makeBusChecks(this, (uint32_t)obs_data_get_int(o->settings, "audio_buses"),
							      m_busChecks));
		auto *h = new QLabel("Each ticked bus is recorded as its own audio track (track 1 = first ticked).", this);
		h->setStyleSheet("color:#9aa1ab;");
		form->addRow("", h);
	} else if (ExternalOutputManager::supportsAudio(o->kind)) {
		m_audioBus = new QComboBox(this);
		for (int b = 0; b < kAudioBuses; b++)
			m_audioBus->addItem(OpenMixEngine::busLongName(b), b);
		m_audioBus->insertSeparator(m_audioBus->count());
		for (int i = 0; i < ENGINE->inputCount(); i++) {
			Input *in = ENGINE->inputAt(i);
			if (obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO)
				m_audioBus->addItem(QStringLiteral("Only input %1: %2").arg(i + 1).arg(in->title),
						    QStringLiteral("input:") + in->key);
		}
		const QString audioKey = ExternalOutputManager::audioInputKey(o);
		if (audioKey.isEmpty() || m_audioBus->findData(QStringLiteral("input:") + audioKey) < 0)
			selectData(m_audioBus, (int)obs_data_get_int(o->settings, "audio_bus"));
		else
			m_audioBus->setCurrentIndex(m_audioBus->findData(QStringLiteral("input:") + audioKey));
		m_audioBus->setToolTip("Which audio this output carries: a bus (route inputs to buses in the mixer "
				       "with the M A B C D E buttons), or one input's audio on its own.");
		form->addRow("Audio", m_audioBus);
		m_audioFollow = new QCheckBox("Follow the input's fader, mute and audio-follows-video", this);
		m_audioFollow->setChecked(obs_data_get_bool(o->settings, "audio_input_follow"));
		m_audioFollow->setToolTip("Off: the input's audio is always sent, at full level after its filters "
					  "(like a pre-fader aux send). On: the input's fader and mute apply.");
		form->addRow("", m_audioFollow);
		auto syncFollow = [this]() {
			m_audioFollow->setVisible(m_audioBus->currentData().toString().startsWith("input:"));
		};
		connect(m_audioBus, &QComboBox::currentIndexChanged, this, syncFollow);
		syncFollow();
		if (m_soundDevice) { /* a display output: which audio, only once it has a device */
			auto syncSound = [this, form, syncFollow]() {
				const bool on = !m_soundDevice->currentData().toString().isEmpty();
				form->setRowVisible(m_audioBus, on);
				form->setRowVisible(m_audioFollow, on);
				if (on)
					syncFollow();
			};
			connect(m_soundDevice, &QComboBox::currentIndexChanged, this, syncSound);
			syncSound();
		}
	} else {
		form->addRow("Audio", new QLabel("Video only (record it with audio on the Recording tab)", this));
	}

	m_autoStart = new QCheckBox("Start automatically when OBS loads", this);
	m_autoStart->setChecked(o->autoStart);
	form->addRow("", m_autoStart);
	m_ownMix = new QCheckBox("Own render (switch this output's feed live without a restart)", this);
	m_ownMix->setChecked(obs_data_get_bool(o->settings, "own_mix"));
	m_ownMix->setToolTip("Outputs and recordings that show the same picture share one render and, with "
			     "the same encoding, one encoder, which saves a lot of GPU and CPU. An output on a "
			     "shared render restarts for a moment when you change its feed while it runs. Tick "
			     "this for an output you re-route during a show; it then renders on its own.");
	if (o->kind != "display")
		form->addRow("", m_ownMix);
	else
		m_ownMix->hide(); /* a screen always has its own render */

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &OutputEditDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
	m_buttons = buttons;

	/* recorders by their role (see ExternalOutputManager::recorderRole) */
	const QString role = ExternalOutputManager::recorderRole(o);
	if (role == "button") {
		setWindowTitle("Record button");
		tabs->setTabText(0, "What to record");
		if (auto *l = qobject_cast<QLabel *>(form->labelForField(m_feed)))
			l->setText("Picture");
		if (auto *l = qobject_cast<QLabel *>(form->labelForField(m_name)))
			l->setText("Name (for file names)");
	} else if (role == "iso_settings") {
		/* only how they record: each input recording's picture and sound are its input's */
		setWindowTitle("Input recordings");
		tabs->removeTab(tabs->indexOf(general));
		general->hide();
		/* "Next file" shows an input's name, as the recordings will have */
		m_name->setText(ENGINE->inputCount() ? ENGINE->inputAt(0)->title : QStringLiteral("Camera 1"));
	} else if (role == "extra") {
		setWindowTitle("Recording");
	}
}

void OutputEditDialog::buildStreamTab(QTabWidget *tabs, obs_data_t *s)
{
	auto *page = new QWidget(tabs);
	auto *form = new QFormLayout(page);
	tabs->addTab(page, "Destination");

	m_protocol = new QComboBox(page);
	m_protocol->addItem("RTMP", "rtmp");
	m_protocol->addItem("RTMPS (TLS)", "rtmps");
	m_protocol->addItem("SRT", "srt");
	m_protocol->addItem("RIST", "rist");
	m_protocol->addItem("WHIP (WebRTC, e.g. VDO.Ninja)", "whip");
	selectData(m_protocol, settingStr(s, "protocol"));
	form->addRow("Protocol", m_protocol);

	m_server = new QLineEdit(settingStr(s, "server"), page);
	form->addRow("Server URL", m_server);
	m_key = new QLineEdit(settingStr(s, "key"), page);
	m_key->setEchoMode(QLineEdit::Password);
	auto *show = new QCheckBox("Show", page);
	m_keyShow = show;
	connect(show, &QCheckBox::toggled, this,
		[this](bool on) { m_key->setEchoMode(on ? QLineEdit::Normal : QLineEdit::Password); });
	auto *keyRow = new QHBoxLayout();
	keyRow->addWidget(m_key, 1);
	keyRow->addWidget(show);
	m_keyLabel = new QLabel("Stream key", page);
	form->addRow(m_keyLabel, keyRow);

	m_srtBox = new QGroupBox("SRT", page);
	auto *srt = new QFormLayout(m_srtBox);
	m_srtMode = new QComboBox(m_srtBox);
	m_srtMode->addItem("Caller (push to a server / decoder)", "caller");
	m_srtMode->addItem("Listener (receiver connects to this computer)", "listener");
	m_srtMode->addItem("Rendezvous", "rendezvous");
	selectData(m_srtMode, settingStr(s, "srt_mode"));
	srt->addRow("Mode", m_srtMode);
	m_srtLatency = new QSpinBox(m_srtBox);
	m_srtLatency->setRange(20, 8000);
	m_srtLatency->setSuffix(" ms");
	m_srtLatency->setValue((int)obs_data_get_int(s, "srt_latency_ms"));
	m_srtLatency->setToolTip("Typically 4 × round-trip time. 120 ms LAN, 200-500 ms internet, 1000+ ms cellular.");
	srt->addRow("Latency", m_srtLatency);
	m_srtPass = new QLineEdit(settingStr(s, "srt_passphrase"), m_srtBox);
	m_srtPass->setEchoMode(QLineEdit::Password);
	m_srtPass->setPlaceholderText("none (10-79 characters for AES encryption)");
	srt->addRow("Passphrase", m_srtPass);
	m_srtKeyLen = new QComboBox(m_srtBox);
	m_srtKeyLen->addItem("AES-128", 16);
	m_srtKeyLen->addItem("AES-192", 24);
	m_srtKeyLen->addItem("AES-256", 32);
	selectData(m_srtKeyLen, (int)obs_data_get_int(s, "srt_pbkeylen"));
	srt->addRow("Key length", m_srtKeyLen);
	m_srtStreamId = new QLineEdit(settingStr(s, "srt_streamid"), m_srtBox);
	m_srtStreamId->setPlaceholderText("optional, e.g. #!::r=live/feed1,m=publish");
	srt->addRow("Stream ID", m_srtStreamId);
	form->addRow(m_srtBox);

	m_reconnect = new QCheckBox("Automatically reconnect", page);
	m_reconnect->setChecked(obs_data_get_bool(s, "reconnect"));
	form->addRow("", m_reconnect);
	m_retryDelay = new QSpinBox(page);
	m_retryDelay->setRange(1, 60);
	m_retryDelay->setSuffix(" s");
	m_retryDelay->setValue((int)std::max<int64_t>(1, obs_data_get_int(s, "retry_delay")));
	form->addRow("Retry delay", m_retryDelay);
	m_maxRetries = new QSpinBox(page);
	m_maxRetries->setRange(1, 10000);
	m_maxRetries->setValue((int)std::max<int64_t>(1, obs_data_get_int(s, "max_retries")));
	form->addRow("Maximum retries", m_maxRetries);

	m_urlPreview = new QLabel(page);
	m_urlPreview->setWordWrap(true);
	m_urlPreview->setTextInteractionFlags(Qt::TextSelectableByMouse);
	m_urlPreview->setStyleSheet("color:#9aa1ab;");
	form->addRow("Sends to", m_urlPreview);

	auto update = [this]() {
		QString proto = m_protocol->currentData().toString();
		bool isRtmp = proto.startsWith("rtmp") || proto == "whip";
		m_keyLabel->setText(proto == "whip" ? "Bearer token" : "Stream key");
		m_key->setVisible(isRtmp);
		m_keyLabel->setVisible(isRtmp);
		m_keyShow->setVisible(isRtmp);
		m_srtBox->setVisible(proto == "srt");
		m_server->setPlaceholderText(proto == "whip" ? "https://whip.vdo.ninja"
					     : isRtmp        ? "rtmp://live.example.com/app"
					     : proto == "srt" ? "srt://decoder.example.com:9000  (listener: srt://0.0.0.0:9000)"
							      : "rist://receiver.example.com:5000");
		OBSDataAutoRelease tmp = obs_data_create();
		writeStreamSettings(tmp);
		QString url = ExternalOutputManager::composeStreamUrl(tmp);
		url.replace(QRegularExpression("passphrase=[^&]*"), "passphrase=***");
		m_urlPreview->setText(url + (isRtmp && !m_key->text().isEmpty() ? "  + key" : ""));
	};
	connect(m_protocol, &QComboBox::currentIndexChanged, this, [this, update]() {
		/* swap the scheme in the URL to the newly chosen protocol */
		QString proto = m_protocol->currentData().toString();
		QString url = m_server->text().trimmed();
		qsizetype sch = url.indexOf("://");
		if (sch >= 0)
			m_server->setText(proto + url.mid(sch));
		update();
	});
	for (QLineEdit *e : {m_server, m_key, m_srtPass, m_srtStreamId})
		connect(e, &QLineEdit::textChanged, this, update);
	connect(m_srtMode, &QComboBox::currentIndexChanged, this, update);
	connect(m_srtKeyLen, &QComboBox::currentIndexChanged, this, update);
	connect(m_srtLatency, &QSpinBox::valueChanged, this, update);
	update();
}

void OutputEditDialog::writeStreamSettings(obs_data_t *s) const
{
	obs_data_set_string(s, "protocol", m_protocol->currentData().toString().toUtf8().constData());
	obs_data_set_string(s, "server", m_server->text().trimmed().toUtf8().constData());
	obs_data_set_string(s, "key", m_key->text().trimmed().toUtf8().constData());
	obs_data_set_string(s, "srt_mode", m_srtMode->currentData().toString().toUtf8().constData());
	obs_data_set_int(s, "srt_latency_ms", m_srtLatency->value());
	obs_data_set_string(s, "srt_passphrase", m_srtPass->text().toUtf8().constData());
	obs_data_set_int(s, "srt_pbkeylen", m_srtKeyLen->currentData().toInt());
	obs_data_set_string(s, "srt_streamid", m_srtStreamId->text().trimmed().toUtf8().constData());
}

void OutputEditDialog::buildRecordTab(QTabWidget *tabs, obs_data_t *s)
{
	auto *page = new QWidget(tabs);
	auto *v = new QVBoxLayout(page);
	tabs->addTab(page, "File");
	ExternalOutput *o = OUTPUTS->byId(m_id);
	const QString role = o ? ExternalOutputManager::recorderRole(o) : QString();
	/* MultiCorder's recordings are named after what they record, in its one folder */
	const bool multi = role == "iso" || role == "iso_settings" || role == "extra";
	QPointer<QLineEdit> nameEdit = m_name;
	m_file = new RecordFileWidget(s, multi,
				      [nameEdit]() { return nameEdit ? nameEdit->text() : QStringLiteral("Program"); },
				      page);
	v->addWidget(m_file);
	if (m_name)
		connect(m_name, &QLineEdit::textChanged, m_file, [this]() { m_file->refreshPreview(); });
	auto *form = new QFormLayout();
	m_muxer = new QLineEdit(settingStr(s, "muxer_settings"), page);
	m_muxer->setPlaceholderText("optional, for experts: FFmpeg muxer options, e.g. movflags=frag_keyframe+empty_moov");
	form->addRow("Muxer options", m_muxer);
	v->addLayout(form);
	auto *hint = new QLabel("Every recording gets its own file: a file that is already there is never recorded "
				"over.",
				page);
	hint->setWordWrap(true);
	hint->setStyleSheet("color:#9aa1ab;");
	v->addWidget(hint);
	v->addStretch(1);
}

static QStringList kResolutions = {"3840x2160", "2560x1440", "1920x1080", "1600x900",
				   "1280x720",  "1024x576",  "960x540",   "854x480",  "640x360"};

EncodingPanel::EncodingPanel(obs_data_t *s, QWidget *parent) : QWidget(parent)
{
	QWidget *page = this;
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(0, 0, 0, 0);

	auto *vbox = new QGroupBox("Video", page);
	auto *form = new QFormLayout(vbox);
	v->addWidget(vbox);

	m_venc = new QComboBox(vbox);
	const char *id;
	for (size_t i = 0; obs_enum_encoder_types(i, &id); i++) {
		if (obs_get_encoder_type(id) != OBS_ENCODER_VIDEO)
			continue;
		uint32_t caps = obs_get_encoder_caps(id);
		if (caps & (OBS_ENCODER_CAP_DEPRECATED | OBS_ENCODER_CAP_INTERNAL))
			continue;
		QString codec = QString::fromUtf8(obs_get_encoder_codec(id)).toUpper();
		QString name = QString::fromUtf8(obs_encoder_get_display_name(id));
		m_venc->addItem(QStringLiteral("%1  [%2]").arg(name, codec), QString::fromUtf8(id));
	}
	QString venc = settingStr(s, "venc");
	if (m_venc->findData(venc) < 0)
		venc = ExternalOutputManager::defaultVideoEncoder();
	selectData(m_venc, venc);
	form->addRow("Encoder", m_venc);

	m_rc = new QComboBox(vbox);
	m_rc->addItem("CBR - constant bitrate (broadcast / streaming standard)", "CBR");
	m_rc->addItem("VBR - variable bitrate with a maximum", "VBR");
	m_rc->addItem("ABR - average bitrate", "ABR");
	m_rc->addItem("CRF / CQ - constant quality (recording)", "CRF");
	m_rc->addItem("CQP - constant QP", "CQP");
	selectData(m_rc, settingStr(s, "rate_control"));
	form->addRow("Rate control", m_rc);

	m_vbitrate = new QSpinBox(vbox);
	m_vbitrate->setRange(100, 500000);
	m_vbitrate->setSingleStep(500);
	m_vbitrate->setSuffix(" kbps");
	m_vbitrate->setValue((int)obs_data_get_int(s, "bitrate"));
	form->addRow("Bitrate", m_vbitrate);
	m_vmax = new QSpinBox(vbox);
	m_vmax->setRange(0, 500000);
	m_vmax->setSingleStep(500);
	m_vmax->setSuffix(" kbps");
	m_vmax->setSpecialValueText("auto");
	m_vmax->setValue((int)obs_data_get_int(s, "max_bitrate"));
	form->addRow("Max bitrate (VBR)", m_vmax);
	m_vbuf = new QSpinBox(vbox);
	m_vbuf->setRange(0, 1000000);
	m_vbuf->setSingleStep(500);
	m_vbuf->setSuffix(" kbit");
	m_vbuf->setSpecialValueText("= bitrate (1 s, standard)");
	m_vbuf->setValue((int)obs_data_get_int(s, "buffer_size"));
	m_vbuf->setToolTip("VBV / HRD buffer size used for CBR (x264). Leave at bitrate for strict CBR.");
	form->addRow("Buffer size (VBV)", m_vbuf);
	m_cq = new QSpinBox(vbox);
	m_cq->setRange(0, 51);
	m_cq->setValue((int)obs_data_get_int(s, "cq_level"));
	m_cq->setToolTip("Lower = better quality. 18-23 is typical.");
	form->addRow("Quality (CRF / CQ)", m_cq);
	m_keyint = new QSpinBox(vbox);
	m_keyint->setRange(0, 20);
	m_keyint->setSuffix(" s");
	m_keyint->setSpecialValueText("auto");
	m_keyint->setValue((int)obs_data_get_int(s, "keyint_sec"));
	m_keyint->setToolTip("GOP length. 2 s is required by YouTube, Twitch, Facebook and most CDNs; 1 s for low "
			     "latency.");
	form->addRow("Keyframe interval", m_keyint);
	m_profile = new QComboBox(vbox);
	form->addRow("Profile", m_profile);
	m_preset = new QComboBox(vbox);
	form->addRow("Preset", m_preset);
	m_tune = new QComboBox(vbox);
	form->addRow("Tune", m_tune);
	m_bframes = new QSpinBox(vbox);
	m_bframes->setRange(0, 4);
	m_bframes->setValue((int)obs_data_get_int(s, "bframes"));
	m_bframes->setToolTip("2 is standard. 0 for the lowest latency / some hardware decoders.");
	form->addRow("B-frames", m_bframes);

	m_scale = new QComboBox(vbox);
	m_scale->addItem("Same as canvas", QString());
	for (const QString &r : kResolutions)
		m_scale->addItem(r, r);
	int64_t cx = obs_data_get_int(s, "scale_cx"), cy = obs_data_get_int(s, "scale_cy");
	if (cx > 0 && cy > 0) {
		QString r = QStringLiteral("%1x%2").arg(cx).arg(cy);
		if (m_scale->findData(r) < 0)
			m_scale->addItem(r, r);
		selectData(m_scale, r);
	}
	form->addRow("Output resolution", m_scale);
	m_vopts = new QLineEdit(settingStr(s, "venc_opts"), vbox);
	m_vopts->setPlaceholderText("extra encoder settings, key=value separated by spaces");
	m_vopts->setToolTip("Any OBS encoder setting, e.g. x264opts=nal-hrd=cbr:force-cfr=1  lookahead=false  "
			    "spatial_aq_mode=1");
	form->addRow("Custom options", m_vopts);

	auto *abox = new QGroupBox("Audio", page);
	auto *aform = new QFormLayout(abox);
	v->addWidget(abox);
	m_aenc = new QComboBox(abox);
	for (size_t i = 0; obs_enum_encoder_types(i, &id); i++) {
		if (obs_get_encoder_type(id) != OBS_ENCODER_AUDIO)
			continue;
		if (obs_get_encoder_caps(id) & (OBS_ENCODER_CAP_DEPRECATED | OBS_ENCODER_CAP_INTERNAL))
			continue;
		m_aenc->addItem(QString::fromUtf8(obs_encoder_get_display_name(id)), QString::fromUtf8(id));
	}
	QString aenc = settingStr(s, "aenc");
	if (m_aenc->findData(aenc) < 0)
		aenc = ExternalOutputManager::defaultAudioEncoder();
	selectData(m_aenc, aenc);
	aform->addRow("Encoder", m_aenc);
	m_abitrate = new QComboBox(abox);
	for (int b : {64, 96, 128, 160, 192, 256, 320, 384, 512})
		m_abitrate->addItem(QStringLiteral("%1 kbps").arg(b), b);
	selectData(m_abitrate, (int)obs_data_get_int(s, "abitrate"));
	aform->addRow("Bitrate", m_abitrate);
	auto *ahint = new QLabel("Audio is the OBS program mix (track 1) at the OBS sample rate (48 kHz recommended).",
				 abox);
	ahint->setWordWrap(true);
	aform->addRow("", ahint);
	v->addStretch(1);

	auto *presets = new QHBoxLayout();
	presets->addWidget(new QLabel("Quick presets:", page));
	auto addPreset = [&](const QString &label, int bitrate, int keyint, int bf, const QString &rc,
			     const QString &res) {
		auto *b = new QPushButton(label, page);
		presets->addWidget(b);
		connect(b, &QPushButton::clicked, this, [=]() {
			selectData(m_rc, rc);
			m_vbitrate->setValue(bitrate);
			m_keyint->setValue(keyint);
			m_bframes->setValue(bf);
			selectData(m_scale, res);
			int hi = m_profile->findData("high");
			if (hi >= 0)
				m_profile->setCurrentIndex(hi);
		});
	};
	addPreset("1080p CDN (6 Mbps)", 6000, 2, 2, "CBR", "1920x1080");
	addPreset("1080p contribution (12 Mbps)", 12000, 1, 0, "CBR", "1920x1080");
	addPreset("720p (4 Mbps)", 4000, 2, 2, "CBR", "1280x720");
	addPreset("4K (25 Mbps)", 25000, 2, 2, "CBR", "3840x2160");
	presets->addStretch(1);
	v->addLayout(presets);

	m_savedProfile = settingStr(s, "profile");
	m_savedPreset = settingStr(s, "preset");
	m_savedTune = settingStr(s, "tune");
	connect(m_venc, &QComboBox::currentIndexChanged, this, &EncodingPanel::refreshEncoderOptions);
	connect(m_rc, &QComboBox::currentIndexChanged, this, &EncodingPanel::refreshRateControl);
	refreshEncoderOptions();
}

/* fill profile / preset / tune from what the selected encoder actually offers */
void EncodingPanel::refreshEncoderOptions()
{
	if (m_profile->count())
		m_savedProfile = m_profile->currentData().toString();
	if (m_preset->count())
		m_savedPreset = m_preset->currentData().toString();
	if (m_tune->count())
		m_savedTune = m_tune->currentData().toString();
	m_profile->clear();
	m_preset->clear();
	m_tune->clear();

	QByteArray id = m_venc->currentData().toString().toUtf8();
	obs_properties_t *props = obs_get_encoder_properties(id.constData());
	auto fill = [props](QComboBox *c, std::initializer_list<const char *> keys, bool allowDefault) {
		if (allowDefault)
			c->addItem("(encoder default)", QString());
		for (const char *k : keys) {
			obs_property_t *p = props ? obs_properties_get(props, k) : nullptr;
			if (!p || obs_property_get_type(p) != OBS_PROPERTY_LIST)
				continue;
			for (size_t i = 0; i < obs_property_list_item_count(p); i++) {
				if (obs_property_list_item_disabled(p, i))
					continue;
				QString val;
				switch (obs_property_list_format(p)) {
				case OBS_COMBO_FORMAT_INT:
					val = QString::number(obs_property_list_item_int(p, i));
					break;
				case OBS_COMBO_FORMAT_STRING:
					val = QString::fromUtf8(obs_property_list_item_string(p, i));
					break;
				default:
					continue;
				}
				c->addItem(QString::fromUtf8(obs_property_list_item_name(p, i)), val);
			}
			break;
		}
		c->setEnabled(c->count() > (allowDefault ? 1 : 0));
	};
	fill(m_profile, {"profile"}, true);
	fill(m_preset, {"preset2", "preset"}, true);
	fill(m_tune, {"tune"}, true);
	if (props)
		obs_properties_destroy(props);

	selectData(m_profile, m_savedProfile);
	selectData(m_preset, m_savedPreset);
	selectData(m_tune, m_savedTune);
	refreshRateControl();
}

void EncodingPanel::refreshRateControl()
{
	QString rc = m_rc->currentData().toString();
	bool quality = rc == "CRF" || rc == "CQP";
	m_vbitrate->setEnabled(!quality);
	m_vmax->setEnabled(rc == "VBR" || rc == "ABR");
	m_vbuf->setEnabled(rc == "CBR" || rc == "VBR");
	m_cq->setEnabled(quality);
}

void EncodingPanel::save(obs_data_t *s) const
{
		obs_data_set_string(s, "venc", m_venc->currentData().toString().toUtf8().constData());
		obs_data_set_string(s, "rate_control", m_rc->currentData().toString().toUtf8().constData());
		obs_data_set_int(s, "bitrate", m_vbitrate->value());
		obs_data_set_int(s, "max_bitrate", m_vmax->value());
		obs_data_set_int(s, "buffer_size", m_vbuf->value());
		obs_data_set_int(s, "cq_level", m_cq->value());
		obs_data_set_int(s, "keyint_sec", m_keyint->value());
		obs_data_set_string(s, "profile", m_profile->currentData().toString().toUtf8().constData());
		obs_data_set_string(s, "preset", m_preset->currentData().toString().toUtf8().constData());
		obs_data_set_string(s, "tune", m_tune->currentData().toString().toUtf8().constData());
		obs_data_set_int(s, "bframes", m_bframes->value());
		QString res = m_scale->currentData().toString();
		obs_data_set_int(s, "scale_cx", res.isEmpty() ? 0 : res.section('x', 0, 0).toInt());
		obs_data_set_int(s, "scale_cy", res.isEmpty() ? 0 : res.section('x', 1, 1).toInt());
		obs_data_set_string(s, "venc_opts", m_vopts->text().trimmed().toUtf8().constData());
		obs_data_set_string(s, "aenc", m_aenc->currentData().toString().toUtf8().constData());
		obs_data_set_int(s, "abitrate", m_abitrate->currentData().toInt());
	}

void OutputEditDialog::buildRecordingTab(QTabWidget *tabs, ExternalOutput *o)
{
	ExternalOutputManager::ensureRecDefaults(o);
	obs_data_t *r = o->rec();
	auto *scroll = new QScrollArea(tabs);
	scroll->setWidgetResizable(true);
	scroll->setFrameShape(QFrame::NoFrame);
	auto *page = new QWidget(scroll);
	scroll->setWidget(page);
	tabs->addTab(scroll, "Recording");
	auto *v = new QVBoxLayout(page);

	auto *intro = new QLabel("This output's own recording: exactly what it sends, to its own file. Start it with "
				 "● Record in the Outputs window, automatically below, or choose it for the Record "
				 "button. To record it together with other things, tick it in MultiCorder instead (that "
				 "uses MultiCorder's folder and quality).",
				 page);
	intro->setWordWrap(true);
	v->addWidget(intro);

	auto *form = new QFormLayout();
	v->addLayout(form);
	m_recAuto = new QCheckBox("Record automatically whenever this output is running", page);
	m_recAuto->setChecked(obs_data_get_bool(r, "auto"));
	form->addRow("", m_recAuto);
	if (o->kind == "stream") {
		m_recShared = new QCheckBox("Use the stream's encoding (no extra CPU / GPU; same quality as the stream)",
					    page);
		m_recShared->setChecked(obs_data_get_bool(r, "shared"));
		m_recShared->setToolTip("Records the stream's own encoded video and audio (the stream's audio bus). "
					"If the stream is not running when recording starts, the settings below are used.");
		form->addRow("", m_recShared);
	}
	QPointer<QLineEdit> nameEdit = m_name;
	m_recFile = new RecordFileWidget(
		r, false, [nameEdit]() { return nameEdit ? nameEdit->text() : QString(); }, page);
	form->addRow(m_recFile);
	connect(m_name, &QLineEdit::textChanged, m_recFile, [this]() { m_recFile->refreshPreview(); });
	m_recMuxer = new QLineEdit(settingStr(r, "muxer_settings"), page);
	m_recMuxer->setPlaceholderText("optional FFmpeg muxer options");
	form->addRow("Muxer options", m_recMuxer);
	form->addRow("Audio tracks", makeBusChecks(page, (uint32_t)obs_data_get_int(r, "audio_buses"), m_recBusChecks));

	m_recEnc = new EncodingPanel(r, page);
	v->addWidget(m_recEnc);
	if (m_recShared) {
		auto *note = new QLabel("Shared: the file gets the stream's own video and its audio bus. The audio tracks "
					"and encoding below are used only if the stream is not running when recording starts.",
					page);
		note->setWordWrap(true);
		note->setStyleSheet("color:#e0b050;");
		v->insertWidget(v->indexOf(m_recEnc), note);
		auto sync = [this, note]() { note->setVisible(m_recShared->isChecked()); };
		connect(m_recShared, &QCheckBox::toggled, this, sync);
		sync();
	}
	v->addStretch(1);
}

void OutputEditDialog::buildEncodingTab(QTabWidget *tabs, obs_data_t *s)
{
	m_enc = new EncodingPanel(s, tabs);
	tabs->addTab(m_enc, "Encoding");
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

void OutputEditDialog::hideButtons()
{
	if (m_buttons)
		m_buttons->hide();
}

void OutputEditDialog::showRecordingTab()
{
	auto *tabs = findChild<QTabWidget *>();
	if (!tabs)
		return;
	for (int i = 0; i < tabs->count(); i++)
		if (tabs->tabText(i) == (m_kind == "record" ? QStringLiteral("File") : QStringLiteral("Recording")))
			tabs->setCurrentIndex(i);
}

/* ------------------------------------------------------------------ */
/* RecordSettingsDialog                                               */

RecordSettingsDialog::RecordSettingsDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Record button");
	resize(680, 720);
	auto *root = new QVBoxLayout(this);
	auto *help = new QLabel("The <b>Record</b> button records one picture with its sound to a file: Program, "
				"Preview, Multiview, one input… Choose what it records and how. To record several "
				"things at once (outputs, each input on its own), use <b>MultiCorder</b>.",
				this);
	help->setWordWrap(true);
	root->addWidget(help);
	auto *row = new QHBoxLayout();
	row->addWidget(new QLabel("Record with", this));
	m_target = new QComboBox(this);
	row->addWidget(m_target, 1);
	root->addLayout(row);
	m_note = new QLabel(this);
	m_note->setWordWrap(true);
	m_note->setStyleSheet("color: palette(placeholder-text);");
	root->addWidget(m_note);
	m_holder = new QWidget(this);
	auto *hl = new QVBoxLayout(m_holder);
	hl->setContentsMargins(0, 0, 0, 0);
	root->addWidget(m_holder, 1);
	m_obsButtons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(m_obsButtons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(m_obsButtons);

	connect(m_target, &QComboBox::activated, this, [this](int) {
		const QString t = m_target->currentData().toString();
		OUTPUTS->setRecordTarget(t);
		showTarget(OUTPUTS->resolveRecordTarget(true));
	});
	fillTargets();
}

void RecordSettingsDialog::fillTargets()
{
	const QString cur = OUTPUTS->resolveRecordTarget(true);
	ExternalOutput *co = OUTPUTS->byId(cur);
	m_target->blockSignals(true);
	m_target->clear();
	m_target->addItem("Tallyfox (choose the picture, sound, file and quality below)", QString());
	m_target->addItem("OBS's own recording (Program, with OBS's recording settings)",
			  QString::fromLatin1(ExternalOutputManager::kRecordObs));
	/* any external output or stream: its own recording (its picture and sound, as sent) */
	int curIndex = cur == ExternalOutputManager::kRecordObs ? 1 : 0;
	bool sep = false;
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		/* to record what an output sends, pick it as the picture; an output's own recording
		   (its Recording tab) is only listed when it is the one chosen (older projects, the API) */
		if (!o || o->kind == "record" || o->kind == "replay" || o != co)
			continue;
		if (!sep) {
			m_target->insertSeparator(m_target->count());
			sep = true;
		}
		m_target->addItem(QStringLiteral("%1's own recording (%2)")
					  .arg(o->name, ExternalOutputManager::isStreamKind(o->kind)
								? QStringLiteral("stream")
								: ExternalOutputManager::kindLabel(o->kind)),
				  o->id);
		if (co == o)
			curIndex = m_target->count() - 1;
	}
	m_target->setCurrentIndex(curIndex);
	m_target->blockSignals(false);
	/* changing it while it records would leave that recording running unseen */
	const bool busy = OUTPUTS->recordButtonActive();
	m_target->setEnabled(!busy);
	showTarget(cur);
	if (busy)
		m_note->setText("Recording now: stop it to switch to the other way of recording. " + m_note->text());
}

void RecordSettingsDialog::showTarget(const QString &target)
{
	if (m_editor) {
		m_editor->disconnect(this);
		m_editor->deleteLater();
	}
	ExternalOutput *o = target == ExternalOutputManager::kRecordObs ? nullptr : OUTPUTS->byId(target);
	m_obsButtons->setVisible(!o);
	if (target == ExternalOutputManager::kRecordObs)
		m_note->setText("OBS records Program to the folder, format and encoder set in OBS's own Settings → "
				"Output → Recording. Tallyfox's file naming and numbering don't apply there.");
	else if (o && o->kind != "record")
		m_note->setText("This output's own recording: its Recording tab (file name, numbering, format, "
				"encoder, audio tracks). OK saves them.");
	else
		m_note->setText("General: what to record (Program, an input, an output…) and its sound. File: the "
				"folder and file name. Encoding: the quality. OK saves them.");
	if (!o)
		return;
	m_editor = new OutputEditDialog(o->id, m_holder);
	m_editor->setWindowFlags(Qt::Widget);
	m_holder->layout()->addWidget(m_editor);
	if (o->kind != "record")
		m_editor->showRecordingTab();
	m_editor->show();
	/* the editor's OK / Cancel close this window */
	connect(m_editor, &QDialog::finished, this, [this](int r) { done(r); });
}

/* ------------------------------------------------------------------ */
/* MultiCorder                                                        */

MultiCorderDialog::MultiCorderDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("MultiCorder");
	resize(760, 680);
	auto *root = new QVBoxLayout(this);
	auto *help = new QLabel("<b>MultiCorder</b> records everything ticked here at the same time, each to its own "
				"file, all in one folder and named after what they record (Program, Camera 1, an "
				"output's name…).",
				this);
	help->setWordWrap(true);
	root->addWidget(help);
	auto *tabs = new QTabWidget(this);
	root->addWidget(tabs, 1);

	/* ---- What to record ---- */
	{
		auto *page = new QWidget(tabs);
		auto *v = new QVBoxLayout(page);
		m_tree = new QTreeWidget(page);
		m_tree->setColumnCount(3);
		m_tree->setHeaderLabels({"Record", "Sound", "Now"});
		m_tree->setRootIsDecorated(false);
		m_tree->setItemsExpandable(false);
		m_tree->setSelectionMode(QAbstractItemView::NoSelection);
		m_tree->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
		m_tree->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
		m_tree->header()->setStretchLastSection(true);
		/* a box you can see when it is empty, on every theme */
		m_tree->setStyleSheet("QTreeWidget::indicator { width: 13px; height: 13px; border: 1px solid #8a919b; "
				      "border-radius: 3px; background: #1d1f23; }"
				      "QTreeWidget::indicator:checked { background: #2f80ed; border-color: #5a9cf5; }");
		v->addWidget(m_tree, 1);
		connect(m_tree, &QTreeWidget::itemChanged, this, [this](QTreeWidgetItem *it, int col) {
			if (col == 0 && !m_filling)
				itemToggled(it);
		});
		auto *row = new QHBoxLayout();
		row->addWidget(new QLabel("Inputs:", page));
		auto *all = new QPushButton("All", page);
		auto *none = new QPushButton("None", page);
		connect(all, &QPushButton::clicked, this, [this]() { setAllInputs(true); });
		connect(none, &QPushButton::clicked, this, [this]() { setAllInputs(false); });
		row->addWidget(all);
		row->addWidget(none);
		row->addStretch(1);
		v->addLayout(row);
		auto *h = new QLabel("Ticking something while MultiCorder records starts its file straight away. "
				     "Every thing recorded is one more encoder: keep an eye on the CPU / GPU.",
				     page);
		h->setWordWrap(true);
		h->setStyleSheet("color:#9aa1ab;");
		v->addWidget(h);
		tabs->addTab(page, "What to record");
	}

	/* ---- Files and quality: one set for everything MultiCorder records ---- */
	{
		auto *scroll = new QScrollArea(tabs);
		scroll->setWidgetResizable(true);
		scroll->setFrameShape(QFrame::NoFrame);
		auto *page = new QWidget(scroll);
		scroll->setWidget(page);
		auto *v = new QVBoxLayout(page);
		ExternalOutput *t = OUTPUTS->byId(OUTPUTS->isoSettingsId());
		obs_data_t *st = t ? t->settings.Get() : nullptr;
		OBSDataAutoRelease empty = obs_data_create();
		if (!st)
			st = empty;
		auto *fbox = new QGroupBox("Files", page);
		auto *fl = new QVBoxLayout(fbox);
		m_files = new RecordFileWidget(st, true, []() { return QStringLiteral("Camera 1"); }, fbox);
		fl->addWidget(m_files);
		v->addWidget(fbox);
		m_enc = new EncodingPanel(st, page);
		v->addWidget(m_enc);
		auto *h = new QLabel("Sound: Program, Clean, Preview and Multiview record the Master bus; an output "
				     "records its own sound; an input records its own sound, isolated and taken before "
				     "its fader. Changes apply from the next start.",
				     page);
		h->setWordWrap(true);
		h->setStyleSheet("color:#9aa1ab;");
		v->addWidget(h);
		scroll->setMinimumHeight(200);
		tabs->addTab(scroll, "Files and quality");
	}

	auto *bottom = new QHBoxLayout();
	m_status = new QLabel(this);
	m_status->setWordWrap(true);
	bottom->addWidget(m_status, 1);
	m_startBtn = new QPushButton(this);
	connect(m_startBtn, &QPushButton::clicked, this, [this]() {
		saveFiles();
		FUNCTIONS.execute("StartStopMultiCorder");
		/* a take number has moved on */
		if (ExternalOutput *t = OUTPUTS->byId(OUTPUTS->isoSettingsId()))
			m_files->load(t->settings);
		refreshStatus();
	});
	bottom->addWidget(m_startBtn);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &MultiCorderDialog::reject);
	bottom->addWidget(buttons);
	root->addLayout(bottom);

	connect(OUTPUTS, &ExternalOutputManager::outputsChanged, this, &MultiCorderDialog::reload);
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &MultiCorderDialog::reload);
	/* the "Now" column, while this window is open */
	auto *timer = new QTimer(this);
	timer->setInterval(1000);
	connect(timer, &QTimer::timeout, this, &MultiCorderDialog::refreshStatus);
	timer->start();
	reload();
}

void MultiCorderDialog::saveFiles()
{
	ExternalOutput *t = OUTPUTS->byId(OUTPUTS->isoSettingsId());
	if (!t || !m_files || !m_enc)
		return;
	m_files->save(t->settings);
	m_enc->save(t->settings);
	obs_data_set_bool(t->settings, "files_set", true);
	OUTPUTS->syncMultiRecorders();
}

void MultiCorderDialog::reject()
{
	/* Close keeps the files and quality, like OK */
	saveFiles();
	QDialog::reject();
}

void MultiCorderDialog::setAllInputs(bool on)
{
	QStringList keys;
	for (int i = 0; i < ENGINE->inputCount(); i++)
		keys << ENGINE->inputAt(i)->key;
	for (const QString &k : keys)
		if ((OUTPUTS->isoRecorderFor(k) != nullptr) != on)
			OUTPUTS->setInputIso(k, on); /* with MultiCorder running, it starts / stops now */
	reload();
}

void MultiCorderDialog::itemToggled(QTreeWidgetItem *it)
{
	const QString key = it->data(0, Qt::UserRole).toString();
	if (key.isEmpty())
		return;
	const bool on = it->checkState(0) == Qt::Checked;
	/* after this slot: a change rebuilds parts of the list */
	QTimer::singleShot(0, this, [this, key, on]() {
		if (!OUTPUTS->multiCorderActive())
			saveFiles(); /* a new recorder starts from the settings shown here */
		if (key.startsWith("feed:")) {
			const QString feed = key.mid(5);
			OUTPUTS->setFeedInMultiCorder(feed, ExternalOutputManager::feedLabel(feed), on);
		} else if (key.startsWith("rec:") || key.startsWith("out:")) {
			OUTPUTS->setInMultiCorder(key.mid(4), on);
		} else if (key.startsWith("in:")) {
			if ((OUTPUTS->isoRecorderFor(key.mid(3)) != nullptr) != on)
				OUTPUTS->setInputIso(key.mid(3), on);
		}
		reload();
	});
}

static QString nowText(const QString &id)
{
	if (!OUTPUTS->isRecording(id)) {
		ExternalOutput *o = OUTPUTS->byId(id);
		const QString err = o ? (o->kind == "record" ? o->lastError : o->recError) : QString();
		return err.isEmpty() ? QString() : "⚠ " + err;
	}
	ExternalOutput *o = OUTPUTS->byId(id);
	const qint64 ms = o ? QDateTime::currentMSecsSinceEpoch() - o->recStartMs : 0;
	return QStringLiteral("● REC %1  %2")
		.arg(elapsedText(ms))
		.arg(o ? QFileInfo(o->recPath).fileName() : QString());
}

/* the recorder behind a row, if it has one yet */
static ExternalOutput *rowRecorder(const QString &key)
{
	if (key.startsWith("feed:"))
		return OUTPUTS->multiRecorderFor(key.mid(5));
	if (key.startsWith("rec:"))
		return OUTPUTS->byId(key.mid(4));
	if (key.startsWith("out:"))
		return OUTPUTS->multiRecorderFor("output:" + key.mid(4));
	if (key.startsWith("in:"))
		return OUTPUTS->isoRecorderFor(key.mid(3));
	return nullptr;
}

static bool rowTicked(const QString &key)
{
	if (key.startsWith("feed:"))
		return OUTPUTS->feedInMultiCorder(key.mid(5));
	if (key.startsWith("in:"))
		return OUTPUTS->isoRecorderFor(key.mid(3)) != nullptr;
	ExternalOutput *o = rowRecorder(key);
	return o && OUTPUTS->inMultiCorder(o);
}

void MultiCorderDialog::reload()
{
	struct Row {
		QString key, label, sound;
		bool header = false;
	};
	std::vector<Row> rows;
	rows.push_back({QString(), "Pictures", QString(), true});
	static const char *const pictures[] = {"program", "clean", "preview", "multiview"};
	for (const char *f : pictures) {
		const QString feed = QLatin1String(f);
		rows.push_back({"feed:" + feed, ExternalOutputManager::feedLabel(feed), "Master"});
	}
	/* recordings made before (an OBS scene, overlays only…) */
	for (ExternalOutput *o : OUTPUTS->recorders("extra")) {
		if (o->feed.startsWith("output:"))
			continue;
		bool standard = false;
		for (const char *f : pictures)
			standard = standard || o->feed == QLatin1String(f);
		if (!standard || OUTPUTS->multiRecorderFor(o->feed) != o)
			rows.push_back({"rec:" + o->id,
					o->name == ExternalOutputManager::feedLabel(o->feed)
						? QStringLiteral("%1 (another recording of it)").arg(o->name)
						: QStringLiteral("%1  (%2)").arg(o->name, ExternalOutputManager::feedLabel(o->feed)),
					"Master"});
	}
	bool anyOut = false;
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		if (!o || o->kind == "record" || o->kind == "replay")
			continue;
		if (!anyOut)
			rows.push_back({QString(), "Outputs (exactly what each sends)", QString(), true});
		anyOut = true;
		rows.push_back({"out:" + o->id,
				QStringLiteral("%1  (%2)").arg(o->name, ExternalOutputManager::isStreamKind(o->kind)
										? QStringLiteral("stream")
										: ExternalOutputManager::kindLabel(o->kind)),
				ExternalOutputManager::supportsAudio(o->kind) || ExternalOutputManager::isStreamKind(o->kind)
					? ExternalOutputManager::audioLabel(o)
					: QStringLiteral("Master")});
	}
	if (ENGINE->inputCount() > 0)
		rows.push_back({QString(), "Inputs on their own (clean picture, isolated sound)", QString(), true});
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		const bool audio = in->source && (obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO);
		rows.push_back({"in:" + in->key, QStringLiteral("%1  %2").arg(i + 1).arg(in->title),
				audio ? QStringLiteral("Its own") : QStringLiteral("None")});
	}

	QStringList keys;
	for (const Row &r : rows)
		keys << (r.header ? "#" + r.label : r.key) + "|" + r.label + "|" + r.sound;
	m_filling = true;
	if (keys != m_rowKeys) {
		/* rebuilt only when the rows change, so a click is never lost to a rebuild */
		m_rowKeys = keys;
		m_tree->clear();
		for (const Row &r : rows) {
			auto *it = new QTreeWidgetItem(m_tree);
			it->setText(0, r.label);
			if (r.header) {
				QFont f = it->font(0);
				f.setBold(true);
				it->setFont(0, f);
				it->setFlags(Qt::ItemIsEnabled);
				it->setFirstColumnSpanned(true);
				continue;
			}
			it->setData(0, Qt::UserRole, r.key);
			it->setText(1, r.sound);
			it->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
		}
	}
	for (int i = 0; i < m_tree->topLevelItemCount(); i++) {
		QTreeWidgetItem *it = m_tree->topLevelItem(i);
		const QString key = it->data(0, Qt::UserRole).toString();
		if (!key.isEmpty())
			it->setCheckState(0, rowTicked(key) ? Qt::Checked : Qt::Unchecked);
	}
	m_filling = false;
	refreshStatus();
}

void MultiCorderDialog::refreshStatus()
{
	int ticked = 0, recording = 0;
	for (int i = 0; i < m_tree->topLevelItemCount(); i++) {
		QTreeWidgetItem *it = m_tree->topLevelItem(i);
		const QString key = it->data(0, Qt::UserRole).toString();
		if (key.isEmpty())
			continue;
		ExternalOutput *o = rowRecorder(key);
		const QString now = o ? nowText(o->id) : QString();
		if (it->text(2) != now)
			it->setText(2, now);
		if (it->checkState(0) == Qt::Checked)
			ticked++;
		if (o && OUTPUTS->isRecording(o->id))
			recording++;
	}
	const bool active = OUTPUTS->multiCorderActive();
	m_startBtn->setText(active ? "■ Stop MultiCorder" : "● Start MultiCorder");
	m_startBtn->setEnabled(active || ticked > 0);
	if (active)
		m_status->setText(QStringLiteral("Recording %1 file(s).").arg(recording));
	else if (ticked == 0)
		m_status->setText("Nothing ticked yet.");
	else
		m_status->setText(QStringLiteral("%1 thing(s) ticked.").arg(ticked));
}

void OutputEditDialog::accept()
{
	ExternalOutput *o = OUTPUTS->byId(m_id);
	if (!o)
		return QDialog::reject();

	if (m_protocol) {
		QString proto = m_protocol->currentData().toString();
		QString server = m_server->text().trimmed();
		if (server.isEmpty() || server.endsWith("://")) {
			QMessageBox::warning(this, "Stream", "Enter the server URL.");
			return;
		}
		if (proto == "srt" && !m_srtPass->text().isEmpty() &&
		    (m_srtPass->text().size() < 10 || m_srtPass->text().size() > 79)) {
			QMessageBox::warning(this, "SRT", "The SRT passphrase must be 10 to 79 characters long.");
			return;
		}
	}

	/* what the running output depends on (feed / overlays / recording settings apply without a restart) */
	auto mainSettingsJson = [o]() {
		OBSDataAutoRelease copy = obs_data_create();
		obs_data_apply(copy, o->settings);
		obs_data_erase(copy, "rec");
		obs_data_erase(copy, "last_path");
		obs_data_erase(copy, "url");
		/* a key that is missing reads as "" / 0 / false, so treat those as equal (the editor writes
		   every field, outputs created from the API or the Add buttons only store some) */
		QJsonObject obj = QJsonDocument::fromJson(QByteArray(obs_data_get_json(copy))).object();
		for (const QString &k : obj.keys()) {
			const QJsonValue v = obj.value(k);
			if (v.isNull() || (v.isString() && v.toString().isEmpty()) || (v.isBool() && !v.toBool()) ||
			    (v.isDouble() && v.toDouble() == 0.0))
				obj.remove(k);
		}
		return QString::fromUtf8(QJsonDocument(obj).toJson(QJsonDocument::Compact));
	};
	QString before = mainSettingsJson();

	o->name = m_name->text();
	o->autoStart = m_autoStart->isChecked();
	obs_data_set_bool(o->settings, "own_mix", m_ownMix->isChecked());
	obs_data_t *s = o->settings;
	if (m_device) {
		obs_data_set_string(s, "device_hash", m_device->currentData().toString().toUtf8().constData());
		obs_data_set_string(s, "device_name", m_device->currentText().toUtf8().constData());
		obs_data_set_int(s, "mode_id", m_mode->currentData().toLongLong());
		obs_data_set_string(s, "mode_name", m_mode->currentText().toUtf8().constData());
		obs_data_set_int(s, "keyer", m_keyer->currentData().toLongLong());
	}
	if (m_screen) {
		obs_data_set_string(s, "screen_name", m_screen->currentData().toString().toUtf8().constData());
		obs_data_set_int(s, "screen_index", m_screen->currentIndex());
		if (m_screenMode)
			obs_data_set_string(s, "screen_mode", m_screenMode->currentData().toString().toUtf8().constData());
		if (m_soundDevice) {
			const QString dev = m_soundDevice->currentData().toString();
			obs_data_set_string(s, "audio_device", dev.toUtf8().constData());
			QString name = m_soundDevice->currentText();
			for (const char *tail : {"  (this screen's sound)", "  (not connected)"})
				if (name.endsWith(QLatin1String(tail)))
					name.chop((int)strlen(tail));
			obs_data_set_string(s, "audio_device_name", dev.isEmpty() ? "" : name.toUtf8().constData());
		}
	}
	if (m_ndiName) {
		obs_data_set_string(s, "ndi_name", m_ndiName->text().toUtf8().constData());
		obs_data_set_string(s, "ndi_groups", m_ndiGroups->text().toUtf8().constData());
		obs_data_set_bool(s, "uses_video", true);
		obs_data_set_bool(s, "uses_audio", true);
	}
	if (m_format) { /* legacy ffmpeg */
		obs_data_set_string(s, "target", m_target->text().toUtf8().constData());
		obs_data_set_string(s, "format_name", m_format->currentData().toString().toUtf8().constData());
		obs_data_set_int(s, "video_bitrate", m_ffBitrate->value());
	}
	if (m_protocol) {
		writeStreamSettings(s);
		obs_data_set_bool(s, "reconnect", m_reconnect->isChecked());
		obs_data_set_int(s, "retry_delay", m_retryDelay->value());
		obs_data_set_int(s, "max_retries", m_maxRetries->value());
	}
	if (m_file) {
		m_file->save(s);
		obs_data_set_string(s, "muxer_settings", m_muxer->text().trimmed().toUtf8().constData());
	}
	if (m_enc)
		m_enc->save(s);
	if (m_audioBus) {
		const QVariant v = m_audioBus->currentData();
		const QString str = v.toString();
		if (str.startsWith("input:")) {
			obs_data_set_string(s, "audio_input", str.mid(6).toUtf8().constData());
		} else {
			obs_data_set_string(s, "audio_input", "");
			obs_data_set_int(s, "audio_bus", v.toInt());
		}
		if (m_audioFollow)
			obs_data_set_bool(s, "audio_input_follow", m_audioFollow->isChecked());
	}
	if (!m_busChecks.empty()) {
		uint32_t m = busChecksMask(m_busChecks);
		obs_data_set_int(s, "audio_buses", m ? m : 1);
		for (int b = 0; b < kAudioBuses; b++)
			if (m & (1u << b)) {
				obs_data_set_int(s, "audio_bus", b);
				break;
			}
	}
	if (m_recFile) {
		ExternalOutputManager::ensureRecDefaults(o);
		obs_data_t *r = o->rec();
		obs_data_set_bool(r, "auto", m_recAuto->isChecked());
		obs_data_set_bool(r, "shared", m_recShared && m_recShared->isChecked());
		m_recFile->save(r);
		obs_data_set_string(r, "muxer_settings", m_recMuxer->text().trimmed().toUtf8().constData());
		uint32_t m = busChecksMask(m_recBusChecks);
		obs_data_set_int(r, "audio_buses", m ? m : 1);
		m_recEnc->save(r);
	}
	QString feed = m_feed->currentData().toString();
	uint32_t mask = 0;
	for (int ch = 0; ch < (int)m_ovChecks.size(); ch++)
		if (m_ovChecks[ch]->isChecked())
			mask |= 1u << ch;
	uint32_t def = ExternalOutputManager::defaultOverlayMask(feed) & ENGINE->allOverlaysMask();
	o->feed = feed;
	o->overlayMask = (mask == def) ? -1 : (int)mask;
	OUTPUTS->setFeed(m_id, feed); /* live, no restart */
	QString after = mainSettingsJson();
	if (after != before)
		OUTPUTS->applySettings(m_id); /* restarts the output if it is running */
	else
		emit OUTPUTS->outputsChanged();
	QDialog::accept();
}

/* ------------------------------------------------------------------ */
/* TriggersDialog                                                     */

TriggersDialog::TriggersDialog(QWidget *parent, const QString &inputKey, bool embedded)
	: QDialog(parent),
	  m_inputFilter(inputKey)
{
	if (embedded)
		setWindowFlags(Qt::Widget);
	Input *filterInput = inputKey.isEmpty() ? nullptr : ENGINE->inputByKey(inputKey);
	setWindowTitle(filterInput ? "Triggers - " + filterInput->title : QStringLiteral("Triggers"));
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
	{
		/* grouped under headings, in the order each group first appears */
		QStringList order;
		for (const auto &e : TriggerManager::eventTypes())
			if (!order.contains(TriggerManager::eventGroup(e.id)))
				order << TriggerManager::eventGroup(e.id);
		/* the catch-all group last */
		QString other = TriggerManager::eventGroup("Manual");
		order.removeAll(other);
		order << other;
		for (const QString &g : order) {
			addComboHeading(m_event, g);
			for (const auto &e : TriggerManager::eventTypes())
				if (TriggerManager::eventGroup(e.id) == g)
					m_event->addItem(e.label, e.id);
		}
		m_event->setMaxVisibleItems(30);
	}
	wf->addRow("Event", m_event);
	m_input = makeInputCombo(when, QString(), "(any input)");
	wf->addRow("Input", m_input);
	m_paramLabel = new QLabel("Parameter", when);
	m_param = new QLineEdit(when);
	wf->addRow(m_paramLabel, m_param);
	m_param2Label = new QLabel("Parameter 2", when);
	m_param2 = new QLineEdit(when);
	wf->addRow(m_param2Label, m_param2);
	m_yield = new QCheckBox("Step aside when I take over by hand", when);
	m_yield->setToolTip("On: a \"finished\" event (media ended, list ended) is ignored for an input you had already "
			    "taken off air, and steps still waiting on a delay are dropped if Program changes in the meantime.\n"
			    "Off: the trigger always runs.");
	wf->addRow(QString(), m_yield);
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
	auto *companion = new QPushButton("Companion / Stream Deck buttons…", this);
	companion->setToolTip("How to put every trigger on a Companion or Stream Deck button");
	connect(companion, &QPushButton::clicked, this, [this]() {
		save();
		CompanionDialog d(this);
		d.exec();
	});
	auto *apply = new QPushButton("Save Trigger", this);
	apply->setDefault(!embedded);
	auto *close = new QPushButton("Close", this);
	close->setVisible(!embedded);
	bottom->addWidget(test);
	bottom->addWidget(companion);
	bottom->addStretch(1);
	bottom->addWidget(apply);
	bottom->addWidget(close);
	root->addLayout(bottom);
	if (embedded)
		root->setContentsMargins(0, 0, 0, 0);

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
		if (Input *in = ENGINE->inputByKey(m_inputFilter)) {
			/* an input's own trigger: when it goes live, do something */
			t.input = m_inputFilter;
			t.event = "TransitionIn";
			int n = 1;
			for (int i = 0; i < TRIGGERS->count(); i++)
				if (TRIGGERS->at(i)->input == m_inputFilter)
					n++;
			t.name = QStringLiteral("%1 - trigger %2").arg(in->title).arg(n);
			t.actions.first().function = "OverlayInput1In";
			t.actions.first().input = QStringLiteral("$trigger");
		}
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

	for (int i = 0; i < TRIGGERS->count(); i++)
		if (m_inputFilter.isEmpty() || TRIGGERS->at(i)->input == m_inputFilter) {
			m_currentId = TRIGGERS->at(i)->id;
			break;
		}
	if (!m_inputFilter.isEmpty()) {
		auto *hint = new QLabel("These triggers belong to this input: they fire for its events (going live, "
					"overlay in/out, media ending…) and $trigger means this input.", this);
		hint->setWordWrap(true);
		hint->setStyleSheet("color:#9aa1ab;");
		root->insertWidget(0, hint);
	}
	reloadList();
}

void TriggersDialog::reloadList()
{
	m_list->blockSignals(true);
	m_list->clear();
	int sel = -1;
	for (int i = 0; i < TRIGGERS->count(); i++) {
		Trigger *t = TRIGGERS->at(i);
		if (!m_inputFilter.isEmpty() && t->input != m_inputFilter)
			continue;
		QString label = QStringLiteral("#%1  %2").arg(i + 1).arg(t->name);
		if (m_inputFilter.isEmpty() && !t->input.isEmpty()) {
			Input *tin = ENGINE->inputByKey(t->input);
			label += tin ? QStringLiteral("   [%1]").arg(tin->title) : QStringLiteral("   [missing input]");
		}
		auto *item = new QListWidgetItem(label, m_list);
		item->setData(Qt::UserRole, t->id);
		item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
		item->setCheckState(t->enabled ? Qt::Checked : Qt::Unchecked);
		item->setToolTip(t->event);
		if (t->id == m_currentId)
			sel = m_list->count() - 1;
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
	QString group;
	for (const auto &ct : TriggerManager::conditionTypes()) {
		if (ct.group != group)
			addComboHeading(type, group = ct.group);
		type->addItem(ct.label, ct.id);
	}
	type->setMaxVisibleItems(30);
	int at = type->findData(c.type);
	if (at < 0) /* a condition this version doesn't know: keep it */
		type->addItem(c.type, c.type), at = type->count() - 1;
	type->setCurrentIndex(at);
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
			   (QWidget *)m_param, (QWidget *)m_param2, (QWidget *)m_yield, (QWidget *)m_conditions, (QWidget *)m_actions})
		w->setEnabled(has);
	m_conditions->setRowCount(0);
	m_actions->setRowCount(0);
	if (!t) {
		m_name->clear();
		return;
	}
	m_name->setText(t->name);
	m_enabled->setChecked(t->enabled);
	{
		int ev = m_event->findData(t->event);
		m_event->setCurrentIndex(ev >= 0 ? ev : m_event->findData("Manual"));
	}
	m_input->setCurrentIndex(std::max(0, m_input->findData(t->input)));
	m_param->setText(t->param);
	m_param2->setText(t->param2);
	m_yield->setChecked(t->yieldToOperator);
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
			m_paramLabel->setText("Bind the key in OBS Settings > Hotkeys (\"Tallyfox trigger: <name>\")");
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
	t.yieldToOperator = m_yield->isChecked();
	for (int r = 0; r < m_conditions->rowCount(); r++) {
		auto *type = static_cast<QComboBox *>(m_conditions->cellWidget(r, 0));
		auto text = [this, r](int c) {
			QTableWidgetItem *i = m_conditions->item(r, c);
			return i ? i->text() : QString();
		};
		t.conditions.append({type->currentData().toString(), text(1), text(2)});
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
			QString label = item->text();
			qsizetype sp = label.indexOf("  ");
			item->setText((sp > 0 ? label.left(sp + 2) : QString()) + m_name->text());
			item->setCheckState(m_enabled->isChecked() ? Qt::Checked : Qt::Unchecked);
			m_list->blockSignals(false);
		}
	}
}

/* ------------------------------------------------------------------ */
/* CompanionDialog                                                    */

CompanionDialog::CompanionDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Triggers on Companion / Stream Deck buttons");
	resize(980, 560);
	auto *root = new QVBoxLayout(this);
	int port = API_SERVER->settings().httpPort;
	QString host = QSysInfo::machineHostName();
	if (host.isEmpty())
		host = "localhost";
	auto *help = new QLabel(
		QStringLiteral(
			"<b>Bitfocus Companion:</b> add a <b>vMix</b> connection pointing at this computer "
			"(<b>%1</b>, port <b>%2</b>; Settings → Web API must be on). On a button, add the vMix "
			"connection's action for running any vMix function by name, with the <b>Function</b> and "
			"<b>Value</b> below. Or use a <b>Generic HTTP</b> connection with the URL.<br>"
			"<b>Stream Deck:</b> any vMix plugin that runs a function by name, or a website / HTTP "
			"button with the URL. The built-in web controller (http://%1:%2/) also has a button for "
			"every trigger.<br>Numbers follow the Triggers list (#1, #2…); a trigger's name works too "
			"and does not change when triggers are reordered. TriggerOn / TriggerOff / TriggerToggle "
			"take the same Value to arm or disarm a trigger.<br>"
			"<b>Feedbacks:</b> the vMix module's own feedbacks work (tally, overlays 1–8, audio, "
			"FTB, recording, streaming, outputs). For per-output and per-overlay states, tick "
			"<b>Input Title Variables by name</b> in the vMix connection and check variables such as "
			"<tt>$(vmix:input_omstatus_layer_out1_titletext)</tt> = LIVE with Companion's "
			"<i>Variable: Check value</i> feedback. The README lists every field.")
			.arg(host.toHtmlEscaped())
			.arg(port),
		this);
	help->setWordWrap(true);
	help->setTextFormat(Qt::RichText);
	root->addWidget(help);

	auto *table = new QTableWidget(TRIGGERS->count(), 6, this);
	table->setHorizontalHeaderLabels({"#", "Trigger", "Input", "Function", "Value", "HTTP URL"});
	table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
	table->horizontalHeader()->setSectionResizeMode(5, QHeaderView::Stretch);
	table->verticalHeader()->hide();
	table->setEditTriggers(QAbstractItemView::NoEditTriggers);
	table->setSelectionBehavior(QAbstractItemView::SelectRows);
	QStringList csv{"number,trigger,input,function,value,url"};
	auto csvField = [](QString v) {
		v.replace('"', "\"\"");
		return "\"" + v + "\"";
	};
	for (int i = 0; i < TRIGGERS->count(); i++) {
		Trigger *t = TRIGGERS->at(i);
		Input *tin = t->input.isEmpty() ? nullptr : ENGINE->inputByKey(t->input);
		QString value = QString::number(i + 1);
		QString url = QStringLiteral("http://%1:%2/api/?Function=FireTrigger&Value=%3")
				      .arg(host)
				      .arg(port)
				      .arg(QString::fromUtf8(QUrl::toPercentEncoding(t->name)));
		QStringList cells{QString::number(i + 1), t->name + (t->enabled ? QString() : "  (disabled)"),
				  tin ? tin->title : QString(), "FireTrigger", t->name, url};
		for (int c = 0; c < cells.size(); c++)
			table->setItem(i, c, new QTableWidgetItem(cells[c]));
		table->item(i, 4)->setToolTip("The trigger's number (" + value + ") works too");
		csv << QStringList{QString::number(i + 1), csvField(t->name), csvField(tin ? tin->title : QString()),
				   "FireTrigger", csvField(t->name), csvField(url)}
				.join(',');
	}
	root->addWidget(table, 1);

	auto *buttons = new QHBoxLayout();
	auto *copyRow = new QPushButton("Copy URL", this);
	auto *copyAll = new QPushButton("Copy all URLs", this);
	auto *saveCsv = new QPushButton("Save as CSV…", this);
	auto *close = new QPushButton("Close", this);
	buttons->addWidget(copyRow);
	buttons->addWidget(copyAll);
	buttons->addWidget(saveCsv);
	buttons->addStretch(1);
	buttons->addWidget(close);
	root->addLayout(buttons);
	connect(copyRow, &QPushButton::clicked, this, [table]() {
		int r = table->currentRow();
		if (r >= 0)
			QGuiApplication::clipboard()->setText(table->item(r, 5)->text());
	});
	connect(copyAll, &QPushButton::clicked, this, [table]() {
		QStringList lines;
		for (int r = 0; r < table->rowCount(); r++)
			lines << table->item(r, 1)->text() + "\t" + table->item(r, 5)->text();
		QGuiApplication::clipboard()->setText(lines.join("\n"));
	});
	connect(saveCsv, &QPushButton::clicked, this, [this, csv]() {
		QString path = QFileDialog::getSaveFileName(this, "Save trigger buttons", "tallyfox-triggers.csv",
							    "CSV (*.csv)");
		if (path.isEmpty())
			return;
		QFile f(path);
		if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
			f.write(csv.join("\n").toUtf8());
	});
	connect(close, &QPushButton::clicked, this, &QDialog::accept);
}

/* ------------------------------------------------------------------ */
/* ShortcutsDialog                                                    */

ShortcutsDialog::ShortcutsDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Shortcuts");
	resize(900, 520);
	auto *root = new QVBoxLayout(this);
	root->addWidget(new QLabel("Keys work while the Tallyfox window is focused. For system-wide keys use OBS Settings > "
				   "Hotkeys (\"Tallyfox: …\"); for MIDI controllers, Automation > MIDI Controllers; "
				   "for Stream Deck, Companion or the Web API.",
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
/* MidiDialog                                                         */

namespace {
enum MidiCol { MCControl = 0, MCLearn, MCAction, MCInput, MCFunction, MCValue, MCCount };
/* the Action combo's data: target * 10 + bus */
int midiActionData(const MidiMapping &m)
{
	return (int)m.target * 10 + (m.target == MidiTarget::BusFader ? m.bus : 0);
}
} // namespace

MidiDialog::MidiDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("MIDI Controllers");
	resize(980, 600);
	auto *root = new QVBoxLayout(this);

	auto *devBox = new QGroupBox("Controllers", this);
	auto *dv = new QVBoxLayout(devBox);
	auto *devRow = new QHBoxLayout();
	m_devices = new QListWidget(devBox);
	m_devices->setMaximumHeight(96);
	m_devices->setToolTip("Tick the controllers Tallyfox listens to. They are used straight away.");
	devRow->addWidget(m_devices, 1);
	auto *devButtons = new QVBoxLayout();
	auto *refresh = new QPushButton("Refresh", devBox);
	refresh->setToolTip("Look again for controllers (one plugged in while this window was open)");
	devButtons->addWidget(refresh);
	devButtons->addStretch(1);
	devRow->addLayout(devButtons);
	dv->addLayout(devRow);
	const OpenMixSettings &st = OpenMixSettings::get();
	m_feedback = new QCheckBox("Send fader positions back to the controller (motorised faders, LED rings)", devBox);
	m_feedback->setChecked(st.midiFeedback);
	m_feedback->setToolTip("When a level changes in Tallyfox (mouse, API, a fade, a trigger), a motorised "
			       "fader moves to it and an LED ring shows it.");
	m_pickup = new QCheckBox("Pick up: a fader takes over only once it reaches Tallyfox's level", devBox);
	m_pickup->setChecked(st.midiPickup);
	m_pickup->setToolTip("For faders and knobs without motors: when Tallyfox's fader was moved with the mouse, "
			     "the hardware fader does nothing until it passes that level, so the sound never jumps.");
	dv->addWidget(m_feedback);
	dv->addWidget(m_pickup);
	root->addWidget(devBox);

	m_last = new QLabel("Move a fader or press a button on the controller: it shows here.", this);
	m_last->setStyleSheet("color:#9aa1ab;");
	root->addWidget(m_last);

	m_table = new QTableWidget(0, MCCount, this);
	m_table->setHorizontalHeaderLabels({"Control", "", "Action", "Input", "Function", "Value"});
	m_table->horizontalHeader()->setSectionResizeMode(MCAction, QHeaderView::ResizeToContents);
	m_table->horizontalHeader()->setSectionResizeMode(MCInput, QHeaderView::Stretch);
	m_table->horizontalHeader()->setSectionResizeMode(MCFunction, QHeaderView::Stretch);
	m_table->setColumnWidth(MCControl, 150);
	m_table->setColumnWidth(MCLearn, 110);
	m_table->setColumnWidth(MCValue, 110);
	m_table->verticalHeader()->setDefaultSectionSize(30);
	m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
	root->addWidget(m_table, 1);
	for (const MidiMapping &m : MIDI->mappings())
		addRow(m);

	auto *row = new QHBoxLayout();
	auto *add = new QPushButton("Add", this);
	add->setToolTip("A new row, learning: move the control it is for");
	auto *del = new QPushButton("Remove", this);
	row->addWidget(add);
	row->addWidget(del);
	auto *help = new QLabel("Faders and knobs: Input fader, Master / Bus fader or T-bar. Buttons and pads: "
				"Function (any function, like a shortcut).",
				this);
	help->setStyleSheet("color:#9aa1ab;");
	help->setWordWrap(true);
	row->addWidget(help, 1);
	root->addLayout(row);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &MidiDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);

	fillDevices();
	connect(refresh, &QPushButton::clicked, this, &MidiDialog::fillDevices);
	connect(m_devices, &QListWidget::itemChanged, this, [this]() {
		QStringList on;
		for (int i = 0; i < m_devices->count(); i++)
			if (m_devices->item(i)->checkState() == Qt::Checked)
				on << m_devices->item(i)->data(Qt::UserRole).toString();
		OpenMixSettings::get().midiDevices = on;
		OpenMixSettings::get().save();
		MIDI->applyDeviceSettings();
	});
	auto applyFlags = [this]() {
		OpenMixSettings::get().midiFeedback = m_feedback->isChecked();
		OpenMixSettings::get().midiPickup = m_pickup->isChecked();
		OpenMixSettings::get().save();
		MIDI->applyDeviceSettings();
	};
	connect(m_feedback, &QCheckBox::toggled, this, applyFlags);
	connect(m_pickup, &QCheckBox::toggled, this, applyFlags);
	connect(MIDI, &MidiManager::devicesChanged, this, [this]() {
		/* plugged in / out while open: the ticks stay, the "not connected" notes follow */
		const QStringList known = MIDI->devices();
		for (int i = 0; i < m_devices->count(); i++) {
			QListWidgetItem *it = m_devices->item(i);
			const QString name = it->data(Qt::UserRole).toString();
			const QString text = known.contains(name) ? name : name + "  (not connected)";
			if (it->text() != text) {
				QSignalBlocker b(m_devices);
				it->setText(text);
			}
		}
	});
	connect(MIDI, &MidiManager::received, this, [this](const MidiControl &c, double v, const QString &device) {
		const QString val = c.kind == MidiKind::PitchBend ? QString::number(std::lround(v * 16383))
								 : QString::number(std::lround(v * 127));
		m_last->setText(QStringLiteral("Last: %1 = %2   (%3)").arg(c.text(), val, device));
		for (int r = 0; r < m_table->rowCount(); r++) {
			QTableWidgetItem *it = m_table->item(r, MCControl);
			if (it && it->data(Qt::UserRole).toInt() == c.key() && !MIDI->learning()) {
				m_table->selectRow(r);
				break;
			}
		}
	});
	connect(add, &QPushButton::clicked, this, [this]() {
		MidiMapping m;
		m.target = MidiTarget::InputFader;
		/* the next input after the ones already on a fader */
		QSet<QString> used;
		for (int r = 0; r < m_table->rowCount(); r++)
			used << comboValue(static_cast<QComboBox *>(m_table->cellWidget(r, MCInput)));
		for (int i = 0; i < ENGINE->inputCount(); i++) {
			Input *in = ENGINE->inputAt(i);
			if ((obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO) && !used.contains(in->key)) {
				m.input = in->key;
				break;
			}
		}
		addRow(m);
		m_table->selectRow(m_table->rowCount() - 1);
		startLearn(static_cast<QPushButton *>(m_table->cellWidget(m_table->rowCount() - 1, MCLearn)));
	});
	connect(del, &QPushButton::clicked, this, [this]() {
		const int r = m_table->currentRow();
		if (r < 0)
			return;
		if (m_learning && m_table->cellWidget(r, MCLearn) == m_learning) {
			MIDI->learn(nullptr);
			m_learning = nullptr;
		}
		m_table->removeRow(r);
	});
}

MidiDialog::~MidiDialog()
{
	if (m_learning)
		MIDI->learn(nullptr);
}

void MidiDialog::fillDevices()
{
	const QStringList known = MIDI->devices();
	const QStringList on = OpenMixSettings::get().midiDevices;
	QSignalBlocker b(m_devices);
	m_devices->clear();
	QStringList all = known;
	for (const QString &n : on)
		if (!all.contains(n))
			all << n; /* ticked but unplugged: stays ticked for when it comes back */
	for (const QString &n : all) {
		auto *it = new QListWidgetItem(known.contains(n) ? n : n + "  (not connected)", m_devices);
		it->setData(Qt::UserRole, n);
		it->setFlags(it->flags() | Qt::ItemIsUserCheckable);
		it->setCheckState(on.contains(n) ? Qt::Checked : Qt::Unchecked);
	}
	if (all.isEmpty()) {
		auto *it = new QListWidgetItem("No MIDI controller found. Plug one in and press Refresh.", m_devices);
		it->setFlags(Qt::NoItemFlags);
	}
}

void MidiDialog::addRow(const MidiMapping &m)
{
	const int row = m_table->rowCount();
	m_table->insertRow(row);
	auto *ctl = new QTableWidgetItem(m.control.text());
	ctl->setFlags(ctl->flags() & ~Qt::ItemIsEditable);
	ctl->setData(Qt::UserRole, m.control.key());
	ctl->setData(Qt::UserRole + 1, (int)m.control.kind);
	ctl->setData(Qt::UserRole + 2, m.control.channel);
	ctl->setData(Qt::UserRole + 3, m.control.number);
	m_table->setItem(row, MCControl, ctl);

	auto *learn = new QPushButton("Learn", m_table);
	learn->setCheckable(true);
	learn->setToolTip("Press, then move the fader or press the button on the controller");
	connect(learn, &QPushButton::clicked, this, [this, learn]() { startLearn(learn); });
	m_table->setCellWidget(row, MCLearn, learn);

	auto *action = new QComboBox(m_table);
	action->addItem("Input fader", (int)MidiTarget::InputFader * 10);
	for (int b = 0; b < kAudioBuses; b++)
		action->addItem(OpenMixEngine::busLongName(b) + " fader", (int)MidiTarget::BusFader * 10 + b);
	action->addItem("T-bar", (int)MidiTarget::TBar * 10);
	action->addItem("Function (button / pad)", (int)MidiTarget::Function * 10);
	action->setCurrentIndex(std::max(0, action->findData(midiActionData(m))));
	m_table->setCellWidget(row, MCAction, action);
	m_table->setCellWidget(row, MCInput, makeActionInputCombo(m_table, m.input));
	m_table->setCellWidget(row, MCFunction, makeFunctionCombo(m_table, m.function.isEmpty() ? "Cut" : m.function));
	m_table->setItem(row, MCValue, new QTableWidgetItem(m.value));
	connect(action, &QComboBox::currentIndexChanged, this, [this, action]() {
		for (int r = 0; r < m_table->rowCount(); r++)
			if (m_table->cellWidget(r, MCAction) == action)
				updateRow(r);
	});
	updateRow(row);
}

/* only the columns that the action uses can be changed */
void MidiDialog::updateRow(int row)
{
	auto *action = static_cast<QComboBox *>(m_table->cellWidget(row, MCAction));
	const auto target = (MidiTarget)(action->currentData().toInt() / 10);
	m_table->cellWidget(row, MCInput)->setEnabled(target == MidiTarget::InputFader || target == MidiTarget::Function);
	m_table->cellWidget(row, MCFunction)->setEnabled(target == MidiTarget::Function);
	if (QTableWidgetItem *v = m_table->item(row, MCValue)) {
		const bool on = target == MidiTarget::Function;
		v->setFlags(on ? (v->flags() | Qt::ItemIsEditable | Qt::ItemIsEnabled)
			       : (v->flags() & ~(Qt::ItemIsEditable | Qt::ItemIsEnabled)));
	}
}

void MidiDialog::startLearn(QPushButton *btn)
{
	if (m_learning && m_learning != btn) {
		m_learning->setChecked(false);
		m_learning->setText("Learn");
	}
	if (m_learning == btn) { /* pressed again: stop */
		MIDI->learn(nullptr);
		btn->setChecked(false);
		btn->setText("Learn");
		m_learning = nullptr;
		return;
	}
	m_learning = btn;
	btn->setChecked(true);
	btn->setText("Move it…");
	if (MIDI->openDevices().isEmpty())
		m_last->setText("Tick a controller above first: none is being listened to.");
	QPointer<MidiDialog> self(this);
	MIDI->learn([self, btn](const MidiControl &c) {
		if (!self || self->m_learning != btn)
			return;
		self->m_learning = nullptr;
		btn->setChecked(false);
		btn->setText("Learn");
		for (int r = 0; r < self->m_table->rowCount(); r++) {
			if (self->m_table->cellWidget(r, MCLearn) != btn)
				continue;
			QTableWidgetItem *it = self->m_table->item(r, MCControl);
			it->setText(c.text());
			it->setData(Qt::UserRole, c.key());
			it->setData(Qt::UserRole + 1, (int)c.kind);
			it->setData(Qt::UserRole + 2, c.channel);
			it->setData(Qt::UserRole + 3, c.number);
			/* a pad or key is a button: it runs a function */
			auto *action = static_cast<QComboBox *>(self->m_table->cellWidget(r, MCAction));
			if (c.kind == MidiKind::Note)
				action->setCurrentIndex(action->findData((int)MidiTarget::Function * 10));
			/* the same control twice: say so */
			for (int o = 0; o < self->m_table->rowCount(); o++)
				if (o != r && self->m_table->item(o, MCControl)->data(Qt::UserRole).toInt() == c.key())
					self->m_last->setText(QStringLiteral("Note: %1 is also on row %2; both run.")
								      .arg(c.text())
								      .arg(o + 1));
		}
	});
}

void MidiDialog::accept()
{
	QVector<MidiMapping> maps;
	for (int r = 0; r < m_table->rowCount(); r++) {
		MidiMapping m;
		QTableWidgetItem *it = m_table->item(r, MCControl);
		m.control.valid = it->data(Qt::UserRole).toInt() >= 0;
		m.control.kind = (MidiKind)it->data(Qt::UserRole + 1).toInt();
		m.control.channel = it->data(Qt::UserRole + 2).toInt();
		m.control.number = it->data(Qt::UserRole + 3).toInt();
		const int a = static_cast<QComboBox *>(m_table->cellWidget(r, MCAction))->currentData().toInt();
		m.target = (MidiTarget)(a / 10);
		m.bus = m.target == MidiTarget::BusFader ? a % 10 : 0;
		if (m.target == MidiTarget::InputFader || m.target == MidiTarget::Function)
			m.input = comboValue(static_cast<QComboBox *>(m_table->cellWidget(r, MCInput)));
		if (m.target == MidiTarget::Function) {
			m.function = static_cast<QComboBox *>(m_table->cellWidget(r, MCFunction))->currentText().trimmed();
			if (QTableWidgetItem *v = m_table->item(r, MCValue))
				m.value = v->text();
		}
		if (m.control.valid)
			maps.push_back(m);
	}
	MIDI->setMappings(maps);
	obs_frontend_save(); /* the mappings live in the project */
	QDialog::accept();
}

/* ------------------------------------------------------------------ */
/* SettingsDialog                                                     */

SettingsDialog::SettingsDialog(QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Tallyfox Settings");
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
	m_openOnStartup = new QCheckBox("Open the Tallyfox window when OBS starts", gen);
	m_openOnStartup->setChecked(st.openOnStartup);
	m_takeOver = new QCheckBox("Make OBS stream/record/virtual-cam use the Tallyfox output", gen);
	m_takeOver->setChecked(st.takeOverProgram);
	m_hideObs = new QCheckBox("Run OBS in the background (hide its window; closing Tallyfox quits OBS)", gen);
	m_hideObs->setChecked(st.hideObsWindow);
	gf->addRow("", m_openOnStartup);
	gf->addRow("", m_takeOver);
	gf->addRow("", m_hideObs);
	tabs->addTab(gen, "General");
	tabs->addTab(buildVideoPage(tabs), "Video");

	/* audio: OBS's own devices (Desktop Audio, Mic/Aux) */
	auto *aud = new QWidget(tabs);
	auto *audf = new QFormLayout(aud);
	m_obsGlobalAudio = new QComboBox(aud);
	m_obsGlobalAudio->addItem("Master only (default)", (int)GlobalAudio::MasterOnly);
	m_obsGlobalAudio->addItem("Master and buses A-E (OBS's own setting)", (int)GlobalAudio::AllBuses);
	m_obsGlobalAudio->addItem("Off: not in Tallyfox mixes", (int)GlobalAudio::Off);
	m_obsGlobalAudio->setCurrentIndex(std::max(0, m_obsGlobalAudio->findData(st.obsGlobalAudio)));
	audf->addRow("OBS Desktop Audio", m_obsGlobalAudio);
	auto *audNote = new QLabel(
		"OBS's own Desktop Audio devices (OBS Settings → Audio) are not Tallyfox inputs, but OBS "
		"mixes them into every track, and Tallyfox's buses are those tracks. \"Master only\" "
		"keeps them out of buses A-E, so a caller's mix-minus carries only the inputs you send "
		"to it. OBS's Mic/Aux devices are left as they are (your own mic usually belongs in "
		"the callers' mix).\n\n"
		"If Desktop Audio records the same device your headphones play on (OBS Settings → Audio "
		"→ Advanced → Monitoring Device), everything you listen to is recorded again into the "
		"show. Choose a different monitoring device, disable Desktop Audio, or choose \"Off\" "
		"here and add the program audio you need as Tallyfox inputs.",
		aud);
	audNote->setWordWrap(true);
	audNote->setStyleSheet("color:#9aa1ab;");
	audf->addRow(audNote);

	/* automatic gain (the "Auto gain" box on each mixer strip) */
	m_lowLatencyAudio = new QCheckBox("Low-latency audio (keeps meters, headphones and outputs in step with the video)", aud);
	m_lowLatencyAudio->setChecked(GlobalAudio::lowLatencySaved());
	m_lowLatencyAudio->setToolTip(
		"OBS's \"Low latency audio buffering mode\". Off, OBS adds up to a second of delay to ALL audio "
		"(meters, headphones, stream) whenever one source delivers its audio late, and keeps it until OBS "
		"restarts. On, the late source's audio is restarted instead. Takes effect when OBS restarts.");
	audf->addRow(m_lowLatencyAudio);
	auto *agcBox = new QGroupBox("Auto gain", aud);
	auto *agcf = new QFormLayout(agcBox);
	auto spin = [agcBox](int lo, int hi, int val, const QString &suffix) {
		auto *sp = new QSpinBox(agcBox);
		sp->setRange(lo, hi);
		sp->setValue(val);
		sp->setSuffix(suffix);
		return sp;
	};
	m_agcTarget = spin(-40, -6, st.autoGainTarget, " dBFS");
	m_agcTarget->setToolTip("The level inputs with Auto gain on are brought to: their average (RMS) level "
				"after their filters, before the fader. -20 suits speech for streaming; "
				"-18 is a little louder, -24 quieter.");
	m_agcBoost = spin(0, 30, st.autoGainMaxBoost, " dB");
	m_agcBoost->setToolTip("The most a quiet input is turned up");
	m_agcCut = spin(0, 30, st.autoGainMaxCut, " dB");
	m_agcCut->setToolTip("The most a loud input is turned down");
	agcf->addRow("Target level", m_agcTarget);
	agcf->addRow("Turn up at most", m_agcBoost);
	agcf->addRow("Turn down at most", m_agcCut);
	auto *agcNote = new QLabel(
		"Tick Auto gain on an input's mixer strip and Tallyfox steers that input to the target "
		"level with a gain filter placed first in its filters (your compressor, limiter and "
		"other filters still come after it). It rises slowly, falls faster, pulls down at once "
		"when peaks get near 0 dBFS, and holds still in pauses so background noise isn't turned "
		"up. The fader still sets how loud the input is in the mix.",
		agcBox);
	agcNote->setWordWrap(true);
	agcNote->setStyleSheet("color:#9aa1ab;");
	agcf->addRow(agcNote);
	audf->addRow(agcBox);

	/* ducking (the Duck button on each mixer strip) */
	auto *duckBox = new QGroupBox("Ducking", aud);
	auto *duckf = new QFormLayout(duckBox);
	m_duckAmount = spin(1, 40, st.duckAmount, " dB");
	m_duckAmount->setToolTip("How far the Music inputs go down while a Voice input talks");
	m_duckThreshold = spin(-60, -10, st.duckThreshold, " dBFS");
	m_duckThreshold->setToolTip("A Voice input counts as talking when its level (after its fader, the strip's "
				    "meter) is above this and it is heard. Raise it if background noise sets it off.");
	m_duckAttack = spin(10, 2000, st.duckAttackMs, " ms");
	m_duckAttack->setToolTip("How long the music takes to go down");
	m_duckHold = spin(0, 5000, st.duckHoldMs, " ms");
	m_duckHold->setToolTip("How long the music stays down after the talking stops, so it doesn't pump "
			       "up between words");
	m_duckRelease = spin(50, 5000, st.duckReleaseMs, " ms");
	m_duckRelease->setToolTip("How long the music takes to come back up");
	for (QSpinBox *sp : {m_duckAttack, m_duckHold, m_duckRelease})
		sp->setSingleStep(50);
	duckf->addRow("Turn the music down by", m_duckAmount);
	duckf->addRow("Voice is talking above", m_duckThreshold);
	duckf->addRow("Go down in", m_duckAttack);
	duckf->addRow("Stay down for", m_duckHold);
	duckf->addRow("Come back up in", m_duckRelease);
	auto *duckNote = new QLabel(
		"Click the Duck button on a mixer strip and choose Music (a music bed, a playlist, a game) or "
		"Voice (a mic, a guest call). While a Voice input is heard and talking, every Music input "
		"glides down; it comes back up after the talking stops. The fader still sets how loud each "
		"input is.",
		duckBox);
	duckNote->setWordWrap(true);
	duckNote->setStyleSheet("color:#9aa1ab;");
	duckf->addRow(duckNote);
	audf->addRow(duckBox);
	/* the Audio tab is taller than the dialog: it scrolls */
	auto *audScroll = new QScrollArea(tabs);
	audScroll->setWidgetResizable(true);
	audScroll->setFrameShape(QFrame::NoFrame);
	audScroll->setWidget(aud);
	/* the wheel scrolls the page: a spin box or list under the mouse only takes it once clicked */
	struct WheelGuard : QObject {
		using QObject::QObject;
		bool eventFilter(QObject *o, QEvent *ev) override
		{
			auto *w = qobject_cast<QWidget *>(o);
			if (ev->type() == QEvent::Wheel && w && !w->hasFocus() && w->parentWidget()) {
				QCoreApplication::sendEvent(w->parentWidget(), ev);
				return true;
			}
			return false;
		}
	};
	auto *guard = new WheelGuard(audScroll);
	for (QWidget *w : aud->findChildren<QWidget *>())
		if (qobject_cast<QAbstractSpinBox *>(w) || qobject_cast<QComboBox *>(w)) {
			w->setFocusPolicy(Qt::StrongFocus);
			w->installEventFilter(guard);
		}
	tabs->addTab(audScroll, "Audio");

	/* performance: previews only */
	auto *perf = new QWidget(tabs);
	auto *pf = new QFormLayout(perf);
	m_thumbFps = new QComboBox(perf);
	const QList<QPair<QString, int>> rates = {{"Every frame", 0}, {"30 fps", 30}, {"20 fps (default)", 20},
						 {"15 fps", 15}, {"10 fps", 10}, {"5 fps", 5}};
	for (const auto &r : rates)
		m_thumbFps->addItem(r.first, r.second);
	int ri = m_thumbFps->findData(st.thumbnailFps);
	if (ri < 0) {
		m_thumbFps->addItem(QStringLiteral("%1 fps").arg(st.thumbnailFps), st.thumbnailFps);
		ri = m_thumbFps->count() - 1;
	}
	m_thumbFps->setCurrentIndex(ri);
	pf->addRow("Thumbnail frame rate", m_thumbFps);
	m_pauseHidden = new QCheckBox("Pause previews in minimised or hidden windows", perf);
	m_pauseHidden->setChecked(st.pauseHiddenPreviews);
	pf->addRow("", m_pauseHidden);
	m_pauseCovered = new QCheckBox("Pause previews on a screen covered by a fullscreen game or app", perf);
	m_pauseAllFullscreen = new QCheckBox("Pause every preview while a fullscreen game or app is in front", perf);
	if (!coveredScreenSupported()) {
		/* Wayland: apps cannot see other apps' windows */
		m_pauseCovered->setText(m_pauseCovered->text() + " (not available on Wayland)");
		m_pauseAllFullscreen->setText(m_pauseAllFullscreen->text() + " (not available on Wayland)");
		m_pauseCovered->setEnabled(false);
		m_pauseAllFullscreen->setEnabled(false);
	}
	m_pauseCovered->setChecked(st.pauseCoveredPreviews);
	m_pauseAllFullscreen->setChecked(st.pauseAllWhileFullscreen);
	pf->addRow("", m_pauseCovered);
	pf->addRow("", m_pauseAllFullscreen);
	auto *perfNote = new QLabel(
		"These settings change only the previews on your screens: thumbnails in the input bar "
		"and the monitor wall, Preview, Program and projectors. Outputs, streams, recordings, "
		"NDI, SDI and HDMI outputs always run at full frame rate and quality.\n\n"
		"Thumbnails are drawn at the rate above; Preview, Program, projectors and large or "
		"enlarged monitor tiles are drawn every frame. Paused previews resume as soon as you "
		"bring the window back.\n\n"
		"Gaming on the same PC: use a hardware encoder (NVENC on NVIDIA) for every output, and "
		"cap the game's frame rate a little below your monitor's refresh rate so the GPU never "
		"sits at 100% - that leaves headroom for OBS to render its frames on time.",
		perf);
	perfNote->setWordWrap(true);
	perfNote->setStyleSheet("color:#9aa1ab;");
	pf->addRow(perfNote);
	tabs->addTab(perf, "Performance");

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
				       "module, Stream Deck vMix plugins and vMix tally lights can control Tallyfox.")
				.arg(API_SERVER->httpRunning() ? "running" : "stopped")
				.arg(API_SERVER->tcpRunning() ? "running" : "stopped")
				.arg(API_SERVER->lastError().isEmpty() ? QString() : "  (" + API_SERVER->lastError() + ")")
				.arg(s.httpPort));
	af->addRow(status);
	tabs->addTab(api, "Web API");

	/* updates */
	auto *upd = new QWidget(tabs);
	auto *uf = new QFormLayout(upd);
	m_updateCheck = new QCheckBox("Check for updates when OBS starts and every 6 hours", upd);
	m_updateCheck->setChecked(st.updateCheck);
	m_updateAuto = new QCheckBox("Download updates by themselves (Tallyfox then asks to restart OBS to install them)", upd);
	m_updateAuto->setChecked(st.updateAutoInstall);
	m_updateAuto->setEnabled(UPDATER->canInstall());
	uf->addRow("Version", new QLabel(QStringLiteral("Tallyfox %1").arg(UPDATER->currentVersion()), upd));
	uf->addRow("", m_updateCheck);
	uf->addRow("", m_updateAuto);
	auto *updStatus = new QLabel(upd);
	updStatus->setWordWrap(true);
	auto showStatus = [updStatus]() {
		QString t;
		switch (UPDATER->state()) {
		case UpdateManager::State::Checking: t = "Checking…"; break;
		case UpdateManager::State::UpToDate: t = "Up to date. " + UPDATER->message(); break;
		case UpdateManager::State::Available: t = QStringLiteral("Version %1 is available.").arg(UPDATER->latestVersion()); break;
		case UpdateManager::State::Downloading:
			t = QStringLiteral("Downloading %1… %2%").arg(UPDATER->latestVersion()).arg(UPDATER->progress());
			break;
		case UpdateManager::State::Ready:
			t = UPDATER->installsAtStart()
				    ? QStringLiteral("Version %1 is downloaded. It installs, with a progress bar, the next "
						     "time OBS starts (use Help → Check for Updates… to restart now).")
					      .arg(UPDATER->latestVersion())
				    : QStringLiteral("Version %1 is downloaded and installs when OBS closes.")
					      .arg(UPDATER->latestVersion());
			break;
		case UpdateManager::State::Failed: t = UPDATER->message(); break;
		default: t = "Not checked yet."; break;
		}
		updStatus->setText(t);
	};
	connect(UPDATER, &UpdateManager::changed, updStatus, showStatus);
	showStatus();
	auto *checkBtn = new QPushButton("Check Now", upd);
	connect(checkBtn, &QPushButton::clicked, this, []() { UPDATER->checkNow(true); });
	uf->addRow("Status", updStatus);
	uf->addRow("", checkBtn);
	auto *updNote = new QLabel(UPDATER->kindText() +
					   "\n\nUpdates come from this project's GitHub releases and are checked "
					   "against their SHA-256 before installing. A running show is never "
					   "interrupted: the new version is used the next time OBS starts. Use the "
					   "update button at the top right to restart OBS right away instead.",
				   upd);
	updNote->setWordWrap(true);
	updNote->setStyleSheet("color:#9aa1ab;");
	uf->addRow(updNote);
	tabs->addTab(upd, "Updates");

	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	connect(buttons, &QDialogButtonBox::accepted, this, &SettingsDialog::accept);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}

/* ---- Video: OBS's own video settings (see video-settings.hpp) ---- */

static bool parseSize(const QString &text, uint32_t &w, uint32_t &h)
{
	static const QRegularExpression re(QStringLiteral("^\\s*(\\d+)\\s*[xX\u00d7*]\\s*(\\d+)"));
	const QRegularExpressionMatch m = re.match(text);
	if (!m.hasMatch())
		return false;
	w = m.captured(1).toUInt();
	h = m.captured(2).toUInt();
	return true;
}

static QString sizeText(uint32_t w, uint32_t h)
{
	return QStringLiteral("%1x%2").arg(w).arg(h);
}

QWidget *SettingsDialog::buildVideoPage(QWidget *parent)
{
	const VideoSettings::Format f = VideoSettings::current();
	auto *page = new QWidget(parent);
	auto *form = new QFormLayout(page);

	m_vidBase = new QComboBox(page);
	m_vidBase->setEditable(true);
	const QList<QPair<QString, QString>> bases = {{"3840x2160", "3840x2160 (4K UHD)"},
						      {"2560x1440", "2560x1440 (1440p)"},
						      {"1920x1080", "1920x1080 (1080p HD)"},
						      {"1280x720", "1280x720 (720p)"},
						      {"1080x1920", "1080x1920 (vertical)"},
						      {"1080x1080", "1080x1080 (square)"}};
	for (const auto &b : bases)
		m_vidBase->addItem(b.second, b.first);
	auto selectSize = [](QComboBox *c, uint32_t w, uint32_t h) {
		const int i = c->findData(sizeText(w, h));
		if (i >= 0)
			c->setCurrentIndex(i);
		else
			c->setEditText(sizeText(w, h));
	};
	selectSize(m_vidBase, f.baseW, f.baseH);
	m_vidBase->setToolTip("The size Tallyfox mixes at (OBS's base canvas). Type any size as WIDTHxHEIGHT.");
	form->addRow("Canvas resolution", m_vidBase);

	m_vidOut = new QComboBox(page);
	m_vidOut->setEditable(true);
	m_vidOut->setToolTip("The size OBS's own stream and recording are scaled to. Tallyfox's outputs "
			     "(Stream button streams, External outputs, Record, MultiCorder) have their own size in "
			     "their settings.");
	form->addRow("OBS output (scaled) resolution", m_vidOut);

	m_vidScale = new QComboBox(page);
	m_vidScale->addItem("Bilinear (fastest, softest)", "bilinear");
	m_vidScale->addItem("Area (sharp, for big reductions)", "area");
	m_vidScale->addItem("Bicubic (sharpened, 16 samples)", "bicubic");
	m_vidScale->addItem("Lanczos (sharpest, 36 samples)", "lanczos");
	m_vidScale->setCurrentIndex(std::max(0, m_vidScale->findData(f.scale)));
	form->addRow("Downscale filter", m_vidScale);

	/* the output sizes follow the canvas: same size, then common scaled-down ones */
	auto fillOut = [this](uint32_t bw, uint32_t bh, uint32_t keepW, uint32_t keepH) {
		const QSignalBlocker block(m_vidOut);
		m_vidOut->clear();
		m_vidOut->addItem(sizeText(bw, bh) + " (same as canvas)", sizeText(bw, bh));
		for (double k : {1.5, 2.0, 3.0}) {
			const uint32_t w = (uint32_t)(bw / k) & ~1u, h = (uint32_t)(bh / k) & ~1u;
			if (w >= 32 && h >= 32)
				m_vidOut->addItem(sizeText(w, h), sizeText(w, h));
		}
		const int i = m_vidOut->findData(sizeText(keepW, keepH));
		if (i >= 0)
			m_vidOut->setCurrentIndex(i);
		else
			m_vidOut->setEditText(sizeText(keepW, keepH));
	};
	fillOut(f.baseW, f.baseH, f.outW, f.outH);
	auto scaleEnabled = [this]() {
		uint32_t bw = 0, bh = 0, ow = 0, oh = 0;
		parseSize(m_vidBase->currentText(), bw, bh);
		parseSize(m_vidOut->currentText(), ow, oh);
		m_vidScale->setEnabled(bw != ow || bh != oh);
	};
	connect(m_vidBase, &QComboBox::currentTextChanged, this, [fillOut, scaleEnabled](const QString &t) {
		uint32_t w = 0, h = 0;
		if (parseSize(t, w, h) && w >= 32 && h >= 32)
			fillOut(w, h, w, h); /* a new canvas: OBS's output follows it */
		scaleEnabled();
	});
	connect(m_vidOut, &QComboBox::currentTextChanged, this, [scaleEnabled]() { scaleEnabled(); });
	scaleEnabled();

	m_vidFps = new QComboBox(page);
	const QList<QPair<QString, QPair<int, int>>> rates = {
		{"23.976", {24000, 1001}}, {"24", {24, 1}}, {"25 (PAL)", {25, 1}},      {"29.97 (NTSC)", {30000, 1001}},
		{"30", {30, 1}},           {"48", {48, 1}}, {"50 (PAL)", {50, 1}},      {"59.94 (NTSC)", {60000, 1001}},
		{"60", {60, 1}}};
	int fi = -1;
	for (const auto &r : rates) {
		m_vidFps->addItem(r.first + " fps", QStringLiteral("%1/%2").arg(r.second.first).arg(r.second.second));
		if ((uint64_t)r.second.first * f.fpsDen == (uint64_t)f.fpsNum * (uint64_t)r.second.second)
			fi = m_vidFps->count() - 1;
	}
	if (fi < 0) {
		m_vidFps->addItem(VideoSettings::fpsText(f.fpsNum, f.fpsDen) + " fps",
				  QStringLiteral("%1/%2").arg(f.fpsNum).arg(f.fpsDen));
		fi = m_vidFps->count() - 1;
	}
	m_vidFps->setCurrentIndex(fi);
	form->addRow("Frame rate", m_vidFps);

	m_vidBusy = new QLabel(page);
	m_vidBusy->setWordWrap(true);
	form->addRow(m_vidBusy);
	refreshVideoBusy();
	auto *busyTimer = new QTimer(page);
	connect(busyTimer, &QTimer::timeout, this, &SettingsDialog::refreshVideoBusy);
	busyTimer->start(1000);

	auto *note = new QLabel(
		"These are OBS's own video settings (the same as OBS Settings > Video), kept in the OBS "
		"profile, so they apply to every project you open in it. Tallyfox project files remember the "
		"format they were saved in and offer to switch to it when you open one.\n\n"
		"When the canvas changes size, inputs, layers, overlays and the multiview are fitted to it "
		"(their positions are kept as a share of the frame). Titles keep their design and are "
		"scaled to fit.",
		page);
	note->setWordWrap(true);
	note->setStyleSheet("color:#9aa1ab;");
	form->addRow(note);
	return page;
}

void SettingsDialog::refreshVideoBusy()
{
	if (!m_vidBusy)
		return;
	QStringList replays;
	const QStringList why = VideoSettings::busy(&replays);
	if (why.isEmpty()) {
		m_vidBusy->setText(replays.isEmpty()
					   ? QStringLiteral("Changes apply when you click OK.")
					   : QStringLiteral("Changes apply when you click OK. Instant replay buffers (%1) "
							    "restart, so the seconds they hold are cleared.")
						     .arg(replays.join(", ")));
		m_vidBusy->setStyleSheet("color:#8fd6a8;");
	} else {
		m_vidBusy->setText("Video settings can only change while nothing is using OBS's video. "
				   "Stop first: " +
				   why.join(", ") + ".");
		m_vidBusy->setStyleSheet("color:#f2cc3d;");
	}
}

bool SettingsDialog::applyVideo()
{
	VideoSettings::Format f = VideoSettings::current();
	const VideoSettings::Format was = f;
	uint32_t w = 0, h = 0;
	/* "1920x1080 (1080p HD)" or a typed size: the size comes first either way */
	if (!parseSize(m_vidBase->currentText(), w, h)) {
		QMessageBox::warning(this, "Video", "Type the canvas resolution as WIDTHxHEIGHT, e.g. 1920x1080.");
		return false;
	}
	f.baseW = w;
	f.baseH = h;
	if (!parseSize(m_vidOut->currentText(), w, h)) {
		QMessageBox::warning(this, "Video", "Type the output resolution as WIDTHxHEIGHT, e.g. 1280x720.");
		return false;
	}
	f.outW = w;
	f.outH = h;
	f.scale = m_vidScale->currentData().toString();
	const QStringList fps = m_vidFps->currentData().toString().split('/');
	f.fpsNum = fps.value(0).toUInt();
	f.fpsDen = std::max(1u, fps.value(1).toUInt());
	if (f == was)
		return true;
	QString err;
	if (!VideoSettings::apply(f, &err)) {
		QMessageBox::warning(this, "Video", err);
		return false;
	}
	return true;
}

void SettingsDialog::accept()
{
	if (!applyVideo())
		return; /* stay open: nothing else is applied either */
	ENGINE->setOverlayChannelCount(m_overlayCount->value());
	ENGINE->setFtbDuration(m_ftbDuration->value());
	auto &st = OpenMixSettings::get();
	st.openOnStartup = m_openOnStartup->isChecked();
	st.takeOverProgram = m_takeOver->isChecked();
	st.hideObsWindow = m_hideObs->isChecked();
	st.thumbnailFps = m_thumbFps->currentData().toInt();
	st.pauseHiddenPreviews = m_pauseHidden->isChecked();
	st.pauseCoveredPreviews = m_pauseCovered->isChecked();
	st.pauseAllWhileFullscreen = m_pauseAllFullscreen->isChecked();
	st.updateCheck = m_updateCheck->isChecked();
	st.updateAutoInstall = m_updateAuto->isChecked();
	st.autoGainTarget = m_agcTarget->value();
	if (m_lowLatencyAudio->isChecked() != GlobalAudio::lowLatencySaved()) {
		GlobalAudio::setLowLatencySaved(m_lowLatencyAudio->isChecked());
		if (m_lowLatencyAudio->isChecked() != GlobalAudio::lowLatencyRunning())
			QMessageBox::information(this, "Low-latency audio",
						 "Restart OBS for the audio change to take effect.");
	}
	st.autoGainMaxBoost = m_agcBoost->value();
	st.autoGainMaxCut = m_agcCut->value();
	st.duckAmount = m_duckAmount->value();
	st.duckThreshold = m_duckThreshold->value();
	st.duckAttackMs = m_duckAttack->value();
	st.duckHoldMs = m_duckHold->value();
	st.duckReleaseMs = m_duckRelease->value();
	const int globalAudioWas = st.obsGlobalAudio;
	st.obsGlobalAudio = m_obsGlobalAudio->currentData().toInt();
	st.save();
	GlobalAudio::apply(globalAudioWas != st.obsGlobalAudio);
	OMDisplay::applyPerformanceSettings();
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
	QString sec, grp;
	for (const FunctionInfo *f : FUNCTIONS.ordered()) {
		auto place = FunctionRegistry::placeOf(*f);
		if (place.section != sec || place.group != grp) {
			if (!sec.isEmpty())
				html += "</table>";
			if (place.section != sec)
				html += "<h2>" + place.section.toHtmlEscaped() + "</h2>";
			if (place.group != place.section)
				html += "<h3>" + place.group.toHtmlEscaped() + "</h3>";
			html += "<table>";
			sec = place.section;
			grp = place.group;
		}
		html += QStringLiteral("<tr><td><b>%1</b></td><td>%2</td><td>%3</td><td>%4</td></tr>")
				.arg(f->name.toHtmlEscaped(), f->usesInput ? "Input" : "",
				     f->valueHint.isEmpty() ? "" : "Value: " + f->valueHint.toHtmlEscaped(),
				     f->description.toHtmlEscaped());
	}
	if (!sec.isEmpty())
		html += "</table>";
	view->setHtml(html);
	root->addWidget(view);
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close, this);
	connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
	root->addWidget(buttons);
}

/* ------------------------------------------------------------------ */
/* PastePropertiesDialog                                              */

PastePropertiesDialog::PastePropertiesDialog(const QString &targetKey, QWidget *parent) : QDialog(parent)
{
	setWindowTitle("Paste Input Properties");
	auto *v = new QVBoxLayout(this);
	auto *head = new QLabel(QStringLiteral("Paste from <b>%1</b> — choose what to paste:")
					.arg(InputProps::copiedTitle().toHtmlEscaped()),
				this);
	v->addWidget(head);

	auto *grid = new QGridLayout();
	int count = 0;
	const InputProps::PartInfo *parts = InputProps::parts(count);
	for (int i = 0; i < count; i++) {
		auto *cb = new QCheckBox(QString::fromUtf8(parts[i].label), this);
		/* empty layers / filters / triggers start unticked, so pasting audio doesn't
		 * clear the target's layers by accident */
		cb->setChecked(parts[i].part != InputProps::Source && InputProps::hasContent(parts[i].part));
		auto *info = new QLabel(InputProps::summary(parts[i].part), this);
		info->setStyleSheet("color: #9aa1ab;");
		info->setWordWrap(true);
		info->setMaximumWidth(320);
		grid->addWidget(cb, i, 0);
		grid->addWidget(info, i, 1);
		m_parts.push_back({parts[i].part, cb});
	}
	v->addLayout(grid);

	m_replace = new QCheckBox("Replace the target's own filters and triggers (otherwise add after them)", this);
	m_replace->setChecked(true);
	v->addWidget(m_replace);

	v->addWidget(new QLabel("Paste onto:", this));
	m_targets = new QListWidget(this);
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!in)
			continue;
		auto *item = new QListWidgetItem(QStringLiteral("%1  %2").arg(i + 1).arg(in->title), m_targets);
		item->setData(Qt::UserRole, in->key);
		item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
		item->setCheckState(in->key == targetKey ? Qt::Checked : Qt::Unchecked);
		if (in->key == InputProps::copiedKey())
			item->setText(item->text() + "  (copied from)");
		if (in->key == targetKey)
			m_targets->scrollToItem(item);
	}
	m_targets->setMinimumHeight(160);
	v->addWidget(m_targets, 1);

	auto *note = new QLabel("Source settings only paste onto inputs of the same type, and include the file or "
				"text itself. Layers that would point an input at itself are left empty.",
				this);
	note->setWordWrap(true);
	note->setStyleSheet("color: #9aa1ab;");
	v->addWidget(note);

	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
	bb->button(QDialogButtonBox::Ok)->setText("Paste");
	connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
	connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
	v->addWidget(bb);
	resize(560, 560);
}

void PastePropertiesDialog::accept()
{
	unsigned parts = 0;
	for (auto &p : m_parts)
		if (p.second->isChecked())
			parts |= p.first;
	QStringList keys;
	for (int i = 0; i < m_targets->count(); i++)
		if (m_targets->item(i)->checkState() == Qt::Checked)
			keys << m_targets->item(i)->data(Qt::UserRole).toString();
	if (!parts || keys.isEmpty()) {
		QMessageBox::information(this, "Paste Input Properties",
					 !parts ? "Choose at least one property to paste."
						: "Choose at least one input to paste onto.");
		return;
	}
	for (const QString &k : keys)
		InputProps::paste(k, parts, m_replace->isChecked());
	QDialog::accept();
}

/* the screen format list for the chosen screen; keeps the choice when the screen changes */
void OutputEditDialog::fillScreenModes()
{
	if (!m_screenMode || !m_screen)
		return;
	QScreen *screen = nullptr;
	for (QScreen *sc : QGuiApplication::screens())
		if (sc->name() == m_screen->currentData().toString())
			screen = sc;
	const QString wanted = m_screenMode->property("wanted").toString();
	const ScreenMode::Mode proj = ScreenMode::project();
	{
		QSignalBlocker block(m_screenMode);
		m_screenMode->clear();
		m_screenMode->addItem("Keep the system's setting", QString());
		m_screenMode->addItem(QStringLiteral("Match the project (%1)").arg(proj.label()), QStringLiteral("project"));
		const QList<ScreenMode::Mode> list = ScreenMode::modes(screen);
		if (!list.isEmpty())
			m_screenMode->insertSeparator(m_screenMode->count());
		for (const ScreenMode::Mode &m : list)
			m_screenMode->addItem(m.label(), m.key());
		if (!wanted.isEmpty() && m_screenMode->findData(wanted) < 0) /* not on this screen */
			m_screenMode->addItem(ScreenMode::Mode::fromKey(wanted).label() + "  (not on this screen)", wanted);
		m_screenMode->setCurrentIndex(std::max(0, m_screenMode->findData(wanted)));
	}
	const ScreenMode::Mode now = ScreenMode::current(screen);
	ScreenMode::Mode mode;
	QString why;
	if (wanted.isEmpty())
		m_modeHint->setText(now.valid() ? QStringLiteral("Now %1, as set in the system's display settings.").arg(now.label())
						: QString());
	else if (!screen)
		m_modeHint->setText("This screen is not connected.");
	else if (ScreenMode::resolve(screen, wanted, mode, why))
		m_modeHint->setText(QStringLiteral("Switched to <b>%1</b> while the output runs (now %2).%3")
					    .arg(mode.label(), now.label(), why.isEmpty() ? QString() : "<br>" + why));
	else
		m_modeHint->setText(why + ": the screen keeps its own format.");
}
