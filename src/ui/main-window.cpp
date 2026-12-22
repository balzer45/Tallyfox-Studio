/*
 * Tallyfox Studio - main switcher window
 */
#include "main-window.hpp"
#include "../undo.hpp"
#include "../global-audio.hpp"
#include "../input-delay.hpp"
#include "screen-cover.hpp"
#include "click-guard.hpp"
#include "../activity-log.hpp"
static void openDelayDialog(const QString &key, QWidget *parent);
#include "../ndi-setup.hpp"
#include "../media-files.hpp"
#include "../input-props.hpp"
#include "../playlist.hpp"
#include "list-editor.hpp"
#include <QDrag>
#include <QRegularExpression>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QScrollBar>
#include <QHash>
#include <QResizeEvent>
#include <QStatusBar>
#include <QApplication>
#include "monitor-window.hpp"
#include "../audio-monitor.hpp"
#include "obs-display.hpp"
#include "dialogs.hpp"
#include "flow-layout.hpp"
#include "../engine.hpp"
#include "../calls.hpp"
#include "../replay.hpp"
#include "../motion.hpp"
#include "../scoreboard.hpp"
#include "../jingles.hpp"
#include "jingle-pad.hpp"
#include <QIcon>
#include <QPixmap>
#include "../functions.hpp"
#include "text-scale.hpp"
#include "../outputs.hpp"
#include "../shortcuts.hpp"
#include "../triggers.hpp"
#include "../api-server.hpp"
#include "../settings.hpp"

#include <obs-frontend-api.h>
#include <util/platform.h>

#include <QApplication>
#include <QCloseEvent>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QVBoxLayout>
#include <QLabel>
#include <QToolTip>
#include <QCheckBox>
#include <QComboBox>
#include <QMenu>
#include <QWidgetAction>
#include <QMenuBar>
#include <QMessageBox>
#include <QDialogButtonBox>
#include <functional>
#include <QInputDialog>
#include <QPainter>
#include <QFormLayout>
#include <QScreen>
#include <QDialog>
#include <QPushButton>
#include <QToolButton>
#include "../debug-log.hpp"
#include "../projects.hpp"
#include "../updater.hpp"
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QSplitter>
#include <QScreen>
#include <QTime>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QStatusBar>
#include <QDesktopServices>
#include <QUrl>
#include <QTimer>
#include <QGraphicsOpacityEffect>
#include <QParallelAnimationGroup>
#include <QPropertyAnimation>
#include <QEasingCurve>
#include <QPainterPath>
#include "settings-gear.hpp"
#include "prod-clock-window.hpp"
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QLineEdit>
#include <QRegularExpressionValidator>
#include <algorithm>
#include <cmath>
#include "title-studio.hpp"
#include "data-sources-dialog.hpp"
#include "tsl-dialog.hpp"
#include "ptz-dialog.hpp"
#include "audio-tools-dialog.hpp"
#include "mix-window.hpp"
#include "../mix-source.hpp"
#include "../audio-tools.hpp"
#include "../title-source.hpp"

static QString containerCss(double k); /* kStyle's text sizes times k, for tiles and strips */

static const char *kStyle = R"CSS(
QMainWindow, QWidget#omRoot { background: #1e2024; }
QWidget { color: #e3e5e8; font-size: 12px; }
QMenuBar { background: #2a2d33; } QMenuBar::item:selected { background: #3b4048; }
QMenu { background: #2a2d33; border: 1px solid #3b4048; } QMenu::item:selected { background: #3b82f6; }
QLabel#paneTitle { font-weight: 600; font-size: 12px; padding: 4px 8px; background: #2a2d33; border-top-left-radius: 4px; border-top-right-radius: 4px; }
QLabel#paneTitle[tally="pgm"] { background: #b3261e; }
QLabel#paneTitle[tally="pvw"] { background: #1f7a35; }
QPushButton { background: #33373e; border: 1px solid #454a52; border-radius: 4px; padding: 6px 10px; }
QPushButton:hover { background: #3d424a; }
QPushButton:pressed { background: #2a2d33; }
QPushButton:checked { background: #3b82f6; border-color: #3b82f6; }
QPushButton#cutBtn { font-weight: 700; font-size: 14px; min-height: 36px; }
QPushButton#transBtn { font-weight: 600; min-height: 30px; background: #2f4f7a; border-color: #3b6aa8; }
QPushButton#quickPlay { font-weight: 600; min-height: 30px; background: #1f5e33; border-color: #2e8b4a; }
QPushButton#ftbBtn { font-weight: 700; min-height: 30px; }
QPushButton#ftbBtn:checked { background: #000; color: #ff4d4d; border-color: #ff4d4d; }
QPushButton#ovBtn { min-height: 18px; padding: 1px 4px; font-size: 11px; text-align: left; }
QScrollArea#switchScroll QScrollBar:vertical { background: #1b1d21; width: 10px; border-radius: 5px; }
QScrollArea#switchScroll QScrollBar::handle:vertical { background: #6b7280; min-height: 24px; border-radius: 5px; }
QScrollArea#switchScroll QScrollBar::add-line:vertical, QScrollArea#switchScroll QScrollBar::sub-line:vertical { height: 0; }
QToolButton#chooseBtns { background: transparent; border: none; color: #8b919a; font-size: 11px; }
QPushButton#ovBtn[active="true"] { background: #d97706; border-color: #f59e0b; color: #111; font-weight: 600; }
QPushButton#barBtn { min-width: 84px; font-weight: 600; }
QPushButton#barBtn[active="true"] { background: #b3261e; border-color: #e5484d; }
QPushButton#barBtn[warn="true"] { border: 2px solid #f59e0b; color: #fcd34d; }
QFrame#recNameBox { background: #24272c; border: 1px solid #b3261e; border-radius: 6px; }
QLabel#recNameCaption { color: #e5e7eb; font-size: 11px; font-weight: 600; }
QLabel#recNameExt { color: #8b919a; }
QLineEdit#recName[renamed="true"] { border-color: #f59e0b; }
QToolButton#recNameClose { background: transparent; border: none; color: #8b919a; padding: 0 2px; }
QToolButton#recNameClose:hover { color: #e5e7eb; }
QToolButton { background: #33373e; border: 1px solid #454a52; border-radius: 4px; padding: 3px; }
QSpinBox, QDoubleSpinBox, QLineEdit, QComboBox, QPlainTextEdit, QKeySequenceEdit { background: #15171a; border: 1px solid #454a52; border-radius: 3px; padding: 3px; }
QSpinBox:disabled, QDoubleSpinBox:disabled, QLineEdit:disabled, QComboBox:disabled, QCheckBox:disabled, QLabel:disabled { color: #5a5f68; border-color: #30343a; }
QSlider#tbar::groove:vertical { background: #15171a; width: 10px; border-radius: 5px; }
QSlider#tbar::handle:vertical { background: #c9ced6; height: 28px; margin: 0 -10px; border-radius: 4px; }
QFrame#tile { background: #2a2d33; border: 2px solid #2a2d33; border-radius: 5px; }
QFrame#tile[tally="pgm"] { border-color: #e5484d; }
QFrame#tile[tally="pvw"] { border-color: #30a46c; }
QFrame#tile[tally="ovl"] { border-color: #f59e0b; }
QLabel#tileTitle { font-weight: 600; padding: 2px 4px; }
QLabel#tileTitle[head="pgm"] { background: #b3261e; }
QLabel#tileTitle[head="pvw"] { background: #1f7a35; }
QLabel#tileTitle[head="ovl"] { background: #b45309; }
QLabel#tileTitle[head="pgmLayer"] { color: #ff9a9d; }
QLabel#tileTitle[head="pvwLayer"] { color: #7ee2a8; }
QPushButton#tileBtn { padding: 2px 4px; min-width: 18px; font-size: 11px; }
QPushButton#tileBtn[active="true"] { background: #d97706; border-color: #f59e0b; color: #111; }
QPushButton#tileBtn[muted="true"] { background: #7a1f1f; border-color: #b3261e; }
QPushButton#tileBtn[audio="on"] { background: #1f7a35; border-color: #30a46c; color: white; font-weight: 600; }
QPushButton#tileBtn[audio="standby"] { border-color: #30a46c; color: #8fd6a8; }
QPushButton#ovTileBtn { padding: 1px 0px; min-width: 19px; max-width: 24px; font-size: 10px; }
QPushButton#ovTileBtn[active="true"] { background: #d97706; border-color: #f59e0b; color: #111; }
QPushButton#mediaBtn { padding: 1px 0px; min-width: 22px; font-size: 11px; }
QPushButton#mediaBtn:checked { background: #3b82f6; border-color: #3b82f6; }
QPushButton#mediaBtn[auto="true"]:checked { background: #1f7a35; border-color: #30a46c; color: white; font-weight: 600; }
QPushButton#hpBtn { padding: 1px 0px; font-size: 11px; }
QPushButton#fxBtn { padding: 1px 0px; font-size: 10px; }
QPushButton#fxBtn[on="true"] { background: #1f7a4d; border-color: #34b37a; color: white; font-weight: 600; }
QPushButton#hpBtn:checked { background: #c98a12; border-color: #f0b43c; color: #111; font-weight: 600; }
QSlider#seek::groove:horizontal { background: #15171a; height: 4px; border-radius: 2px; }
QSlider#seek::sub-page:horizontal { background: #3b82f6; border-radius: 2px; }
QSlider#seek::handle:horizontal { background: #c9ced6; width: 8px; margin: -4px 0; border-radius: 3px; }
QFrame#strip { background: #25282e; border-radius: 4px; }
QLabel#stripName { font-size: 10px; font-weight: 600; }
QLabel#stripStatus { font-size: 9px; color: #f2c46d; }
QLabel#stripStatus[alert="true"] { background: #6b4a12; color: white; border-radius: 2px; }
QLabel#stripTime { font-size: 10px; color: #9aa1ab; font-family: monospace; }
QFrame#strip QPushButton { padding: 1px 0px; min-height: 18px; }
QPushButton#moreBtn { padding: 1px 0px; font-size: 11px; font-weight: 700; }
QPushButton#moreBtn[on="true"] { border-color: #b8892f; color: #f2c46d; }
QLabel#peakReadout, QLabel#faderReadout { font-family: monospace; font-size: 9px; color: #b8bec7; background: #15171a; border-radius: 2px; padding: 0px 1px; }
QLabel#peakReadout[clip="true"] { background: #b3261e; color: white; font-weight: 700; }
QCheckBox#autoGain { font-size: 10px; }
QLabel#trimLabel { font-size: 10px; color: #9aa1ab; }
QLabel#trimLabel[on="true"] { color: #f2c46d; font-weight: 600; }
QSlider#trimSlider { min-height: 14px; max-height: 14px; }
QSlider#trimSlider::groove:horizontal { height: 4px; background: #2b313a; border-radius: 2px; }
QSlider#trimSlider::sub-page:horizontal { background: #b8892f; border-radius: 2px; }
QSlider#trimSlider::handle:horizontal { width: 10px; margin: -4px 0; background: #d8dde5; border-radius: 3px; }
QLabel#chLabel { font-size: 9px; color: #9aa1ab; }
QCheckBox#chBox { font-size: 10px; spacing: 1px; }
QCheckBox#chBox::indicator { width: 11px; height: 11px; }
QCheckBox#chBox[off="true"]::indicator { border: 1px solid #b05050; }
QCheckBox#autoGain:checked { color: #8fd6a8; font-weight: 600; }
QWidget#pgMedia { background: #1f2227; border-bottom-left-radius: 4px; border-bottom-right-radius: 4px; }
QPushButton#muteBtn:checked { background: #33373e; border-color: #454a52; }
QPushButton#muteBtn:checked:hover { background: #3d424a; }
QPushButton#muteBtn[live="true"] { background: #1f7a4d; border-color: #34b37a; }
QPushButton#afvBtn:checked { background: #c9a20c; border-color: #f2cc3d; color: #15171a; font-weight: 700; }
QFrame#strip[hiddenStrip="true"] { background: #1b1d21; border: 1px dashed #4a505a; }
QLabel#mixerTitle { font-size: 10px; font-weight: 700; color: #8a919c; letter-spacing: 1px; }
QPushButton#hiddenChip { padding: 1px 8px; font-size: 10px; border-radius: 9px; color: #b8bec7; }
QPushButton#hiddenChip:checked { background: #3a3f48; color: white; }
QPushButton#hiddenChip[live="true"] { border-color: #30a46c; color: #8fd6a8; }
QToolButton#mixerPop { padding: 1px 6px; font-size: 11px; }
QPushButton#duckBtn { padding: 1px 0px; font-size: 10px; }
QPushButton#duckBtn[role="music"] { color: #f2c46d; border-color: #8a6a2a; }
QPushButton#duckBtn[role="voice"] { color: #8fd6a8; border-color: #2e8b4a; }
QPushButton#duckBtn[active="true"][role="music"] { background: #6b4a12; color: white; }
QPushButton#duckBtn[active="true"][role="voice"] { background: #1f5e33; color: white; }
QPushButton#duckBtn[off="true"] { color: #8a8f98; }
QPushButton#busBtn { padding: 1px 0px; min-width: 18px; font-size: 10px; }
QPushButton#busBtn:checked { background: #1d4f91; border-color: #3b82f6; color: white; }
QPushButton#busBtn[trim="true"] { text-decoration: underline; font-style: italic; }
QPushButton#busBtn[compact="true"] { min-width: 12px; }
QScrollArea { border: none; background: transparent; }
QTableWidget, QListWidget, QTreeWidget { background: #15171a; alternate-background-color: #1b1e22; gridline-color: #33373e; border: 1px solid #33373e; }
QHeaderView::section { background: #2a2d33; padding: 4px; border: none; border-right: 1px solid #3b4048; }
QTabWidget::pane { border: 1px solid #33373e; } QTabBar::tab { background: #2a2d33; padding: 6px 12px; } QTabBar::tab:selected { background: #3b82f6; }
QGroupBox { border: 1px solid #3b4048; border-radius: 4px; margin-top: 14px; padding-top: 6px; } QGroupBox::title { subcontrol-origin: margin; left: 8px; color: #9aa1ab; }
QStatusBar { background: #2a2d33; }
)CSS";

static QString containerCss(double k)
{
	static QHash<int, QString> cache;
	const int key = (int)std::lround(k * 100);
	auto it = cache.find(key);
	if (it == cache.end())
		it = cache.insert(key, TextScale::extractScaled(QString::fromUtf8(kStyle), k));
	return *it;
}

/* Input tiles and mixer strips are rebuilt whenever the inputs change (one added, removed or
 * moved, also from Companion or a trigger while a menu is open). A menu that stayed open
 * through that would act on a removed input, or be deleted with its tile mid-exec: close it
 * instead. */
static void closeOnInputsChange(QMenu &menu)
{
	QObject::connect(ENGINE, &OpenMixEngine::inputsChanged, &menu, &QMenu::close);
}

void attachHeadphoneMenu(QAbstractButton *button)
{
	button->setContextMenuPolicy(Qt::CustomContextMenu);
	const QString tip = button->toolTip();
	if (!tip.contains("Right-click"))
		button->setToolTip(tip + QStringLiteral(" Right-click: headphone device and level."));
	SettingsGear::attach(button);
	QObject::connect(button, &QWidget::customContextMenuRequested, button, [button](const QPoint &pos) {
		QMenu menu(button);
		auto *head = menu.addAction(QStringLiteral("Headphones: ") + AUDIOMON->describe());
		head->setEnabled(false);
		/* level */
		auto *box = new QWidget(&menu);
		auto *bl = new QVBoxLayout(box);
		bl->setContentsMargins(10, 4, 10, 4);
		auto *title = new QLabel(box);
		auto *slider = new QSlider(Qt::Horizontal, box);
		slider->setRange(0, 100);
		slider->setMinimumWidth(200);
		slider->setValue((int)std::lround(AUDIOMON->volume() * 100.0f));
		auto show = [title](int v) { title->setText(QStringLiteral("Headphone level: %1%").arg(v)); };
		show(slider->value());
		QObject::connect(slider, &QSlider::valueChanged, &menu, [show](int v) {
			show(v);
			AUDIOMON->setVolume((float)v / 100.0f);
		});
		bl->addWidget(title);
		bl->addWidget(slider);
		auto *wa = new QWidgetAction(&menu);
		wa->setDefaultWidget(box);
		menu.addAction(wa);
		/* device: shared by every input and bus */
		menu.addSeparator();
		menu.addAction(QStringLiteral("Headphone device (all inputs and buses):"))->setEnabled(false);
		const QString cur = AUDIOMON->deviceId();
		const auto devs = AudioMonitor::devices();
		if (devs.isEmpty())
			menu.addAction(QStringLiteral("(no monitoring devices)"))->setEnabled(false);
		bool found = false;
		for (const auto &d : devs) {
			QAction *a = menu.addAction(d.first);
			a->setCheckable(true);
			a->setChecked(d.second == cur);
			found = found || d.second == cur;
			const QString name = d.first, id = d.second;
			QObject::connect(a, &QAction::triggered, &menu, [name, id]() { AUDIOMON->setDevice(name, id); });
		}
		if (!found && !cur.isEmpty()) {
			QAction *a = menu.addAction(AUDIOMON->deviceName().isEmpty() ? cur : AUDIOMON->deviceName());
			a->setCheckable(true);
			a->setChecked(true);
		}
		menu.addSeparator();
		QAction *off = menu.addAction(QStringLiteral("Stop listening to everything"));
		off->setEnabled(AUDIOMON->any());
		QObject::connect(off, &QAction::triggered, &menu, []() { AUDIOMON->off(); });
		closeOnInputsChange(menu);
		menu.exec(button->mapToGlobal(pos));
	});
}

static void setProp(QWidget *w, const char *name, const QVariant &v)
{
	if (w->property(name) == v)
		return;
	w->setProperty(name, v);
	w->style()->unpolish(w);
	w->style()->polish(w);
}

/* inputs with a timeline: video and music files, playlists, slideshows */
/* media transport icons, drawn so they look the same with every font */
enum class MediaIcon { Play, Pause, Stop, Prev, Next };
static QIcon mediaIcon(MediaIcon kind)
{
	static QIcon cache[5];
	QIcon &icon = cache[(int)kind];
	if (!icon.isNull())
		return icon;
	const int sz = 32;
	QPixmap pm(sz, sz);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing, true);
	p.setPen(Qt::NoPen);
	p.setBrush(QColor(230, 232, 236));
	auto tri = [&p](double x0, double x1, double y0, double y1, bool right) {
		QPolygonF t;
		if (right)
			t << QPointF(x0, y0) << QPointF(x1, (y0 + y1) / 2) << QPointF(x0, y1);
		else
			t << QPointF(x1, y0) << QPointF(x0, (y0 + y1) / 2) << QPointF(x1, y1);
		p.drawPolygon(t);
	};
	switch (kind) {
	case MediaIcon::Play:
		tri(9, 25, 6, 26, true);
		break;
	case MediaIcon::Pause:
		p.drawRect(QRectF(8, 6, 6, 20));
		p.drawRect(QRectF(18, 6, 6, 20));
		break;
	case MediaIcon::Stop:
		p.drawRect(QRectF(8, 8, 16, 16));
		break;
	case MediaIcon::Prev:
		p.drawRect(QRectF(6, 7, 4, 18));
		tri(10, 26, 7, 25, false);
		break;
	case MediaIcon::Next:
		p.drawRect(QRectF(22, 7, 4, 18));
		tri(6, 22, 7, 25, true);
		break;
	}
	p.end();
	icon = QIcon(pm);
	return icon;
}

static void setPlayIcon(QPushButton *b, bool playing)
{
	const char *want = playing ? "pause" : "play";
	if (b->property("icon_kind").toString() == want)
		return;
	b->setProperty("icon_kind", want);
	b->setIcon(mediaIcon(playing ? MediaIcon::Pause : MediaIcon::Play));
}

static bool isMediaInput(const Input *in)
{
	if (!in)
		return false;
	QString t = in->typeId();
	return t == "ffmpeg_source" || t == "vlc_source" || t.startsWith("slideshow") ||
	       (obs_source_get_output_flags(in->source) & OBS_SOURCE_CONTROLLABLE_MEDIA);
}

static QString fmtTime(int64_t ms)
{
	if (ms < 0)
		ms = 0;
	int64_t s = ms / 1000;
	return QStringLiteral("%1:%2").arg(s / 60, 2, 10, QChar('0')).arg(s % 60, 2, 10, QChar('0'));
}

/* ------------------------------------------------------------------ */
/* LevelMeter                                                         */

LevelMeter::LevelMeter(QWidget *parent) : QWidget(parent)
{
	setMinimumWidth(10);
	setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
}

void LevelMeter::tick()
{
	if (!m_levels || !isVisible())
		return;
	const float oldL = m_l, oldR = m_r, oldHL = m_holdL, oldHR = m_holdR;
	auto decay = [](float cur, float target) { return target > cur ? target : std::max(target, cur - 1.5f); };
	m_l = decay(m_l, std::max(-60.0f, m_levels->peakL.load()));
	m_r = decay(m_r, std::max(-60.0f, m_levels->peakR.load()));
	/* numeric readout: the highest peak of the last 2 s; clip: 0 dBFS in the last 3 s */
	const float raw = std::max(m_levels->peakL.load(), m_levels->peakR.load());
	if (raw >= m_readout || ++m_readoutTicks > 60) {
		m_readout = std::max(-100.0f, raw);
		m_readoutTicks = 0;
	}
	if (raw >= -0.5f)
		m_clipTicks = 90;
	else if (m_clipTicks > 0)
		m_clipTicks--;
	if (m_l > m_holdL || m_r > m_holdR || ++m_holdTicks > 40) {
		m_holdL = std::max(m_l, m_holdTicks > 40 ? m_l : m_holdL);
		m_holdR = std::max(m_r, m_holdTicks > 40 ? m_r : m_holdR);
		m_holdTicks = 0;
	}
	/* repaint only when the bars moved (silence and steady tone cost nothing) */
	if (m_l != oldL || m_r != oldR || m_holdL != oldHL || m_holdR != oldHR)
		update();
}

void LevelMeter::paintEvent(QPaintEvent *)
{
	QPainter p(this);
	p.fillRect(rect(), QColor(16, 17, 19));
	const int scaleW = m_scale ? std::min(18, width() / 2) : 0;
	const int barsW = width() - scaleW;
	int w = (barsW - 1) / 2;
	auto yOf = [this](float db) { return height() - (int)(std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f) * height()); };
	auto bar = [&](int x, float db, float hold) {
		float f = std::clamp((db + 60.0f) / 60.0f, 0.0f, 1.0f);
		int h = (int)(f * height());
		QLinearGradient g(0, height(), 0, 0);
		g.setColorAt(0.0, QColor(48, 164, 108));
		g.setColorAt(0.75, QColor(48, 164, 108));
		g.setColorAt(0.85, QColor(245, 158, 11));
		g.setColorAt(1.0, QColor(229, 72, 77));
		p.fillRect(QRect(x, height() - h, w, h), g);
		float hf = std::clamp((hold + 60.0f) / 60.0f, 0.0f, 1.0f);
		int hy = height() - (int)(hf * height());
		p.fillRect(QRect(x, hy, w, 2), QColor(220, 220, 220));
	};
	bar(0, m_l, m_holdL);
	bar(w + 1, m_r, m_holdR);
	/* dB marks across the bars */
	static const float marks[] = {-6, -12, -18, -24, -30, -36, -42, -48, -54};
	for (float db : marks)
		p.fillRect(QRect(0, yOf(db), barsW, 1), QColor(0, 0, 0, 120));
	if (scaleW > 0) {
		QFont f = font();
		f.setPixelSize(8);
		p.setFont(f);
		p.setPen(QColor(125, 131, 140));
		static const int labels[] = {0, -6, -12, -20, -30, -40, -50};
		int lastBottom = -100;
		for (int db : labels) {
			const int y = yOf((float)db);
			p.fillRect(QRect(barsW + 1, y, 3, 1), QColor(125, 131, 140));
			QRect r(barsW + 4, y - 5, scaleW - 4, 10);
			if (db == 0)
				r.moveTop(0);
			if (r.top() < lastBottom)
				continue; /* a short meter: only the numbers that fit (the tick stays) */
			p.drawText(r, Qt::AlignLeft | Qt::AlignVCenter, QString::number(-db));
			lastBottom = r.bottom() + 1;
		}
	}
}

/* ------------------------------------------------------------------ */
/* MediaTransport                                                     */

MediaTransport::MediaTransport(const QString &key, bool wide, QWidget *parent)
	: QWidget(parent),
	  m_key(key),
	  m_wide(wide)
{
	m_elapsed = new QLabel("00:00", this);
	m_elapsed->setStyleSheet("color:#9aa1ab;font-size:10px;font-family:monospace;");
	m_seek = new QSlider(Qt::Horizontal, this);
	m_seek->setObjectName("seek");
	m_seek->setRange(0, 1000);
	m_seek->setFocusPolicy(Qt::NoFocus);
	m_seek->setToolTip("Drag to seek");
	m_seek->setMinimumWidth(60);

	auto *btns = new QHBoxLayout();
	btns->setSpacing(2);
	auto mkm = [this, btns](const QString &txt, const QString &tip) {
		auto *b = new QPushButton(txt, this);
		b->setObjectName("mediaBtn");
		b->setToolTip(tip);
		b->setFocusPolicy(Qt::NoFocus);
		btns->addWidget(b);
		return b;
	};
	m_prev = mkm("", "Previous item (playlists, slideshows)");
	m_prev->setIcon(mediaIcon(MediaIcon::Prev));
	m_play = mkm("", "Play / pause");
	setPlayIcon(m_play, false);
	QPushButton *stop = mkm("", "Stop");
	stop->setIcon(mediaIcon(MediaIcon::Stop));
	QPushButton *restart = mkm("⟲", "Restart from the beginning");
	m_next = mkm("", "Next item (playlists, slideshows)");
	m_next->setIcon(mediaIcon(MediaIcon::Next));
	m_loop = mkm("Loop", "Loop");
	m_loop->setCheckable(true);
	m_list = mkm("☰", "Edit the list: tick clips, reorder, Auto Next / Auto First");
	m_autoFirst = mkm("Auto First", "When the list goes to output, start from the first ticked clip");
	m_autoNext = mkm("Auto Next", "When a clip ends, play the next ticked clip");
	for (QPushButton *b : {m_autoFirst, m_autoNext}) {
		b->setCheckable(true);
		b->setProperty("auto", true);
		b->setVisible(false);
	}
	m_btns = btns;

	if (m_wide) {
		/* [name] [buttons] 00:12 [------seek------] -01:48 */
		auto *h = new QHBoxLayout(this);
		h->setContentsMargins(0, 0, 0, 0);
		h->setSpacing(6);
		m_title = new QLabel(this);
		m_title->setStyleSheet("color:#e6e8ec;font-size:11px;font-weight:600;");
		m_title->setMinimumWidth(40);
		m_title->setMaximumWidth(180);
		m_left = new QLabel(this);
		/* time left: big enough to read from across the room */
		m_left->setStyleSheet("color:#ffd166;font-size:26px;font-weight:700;font-family:monospace;");
		m_title->setMaximumWidth(260);
		for (QPushButton *b : findChildren<QPushButton *>())
			if (b->text() == "Loop")
				b->setMinimumWidth(48);
			else
				b->setFixedWidth(26);
		h->addWidget(m_title);
		h->addLayout(btns);
		h->addWidget(m_elapsed);
		h->addWidget(m_seek, 1);
		h->addWidget(m_left);
	} else {
		auto *tv = new QVBoxLayout(this);
		tv->setContentsMargins(0, 0, 0, 0);
		tv->setSpacing(1);
		m_item = new QLabel(this);
		m_item->setStyleSheet("color:#c9ced6;font-size:10px;");
		m_item->setVisible(false);
		tv->addWidget(m_item);
		auto *seekRow = new QHBoxLayout();
		seekRow->setSpacing(4);
		seekRow->addWidget(m_elapsed);
		seekRow->addWidget(m_seek, 1);
		tv->addLayout(seekRow);
		tv->addLayout(btns);
		/* a List tile has no room for three more buttons in one row: Loop and the two
		   Auto buttons get a row of their own (see refresh) */
		btns->removeWidget(m_autoFirst);
		btns->removeWidget(m_autoNext);
		m_modeRow = new QHBoxLayout();
		m_modeRow->setSpacing(2);
		m_modeRow->addWidget(m_autoFirst);
		m_modeRow->addWidget(m_autoNext);
		tv->addLayout(m_modeRow);
	}

	connect(m_prev, &QPushButton::clicked, this, [this]() { ENGINE->mediaPrevious(m_key); });
	connect(m_play, &QPushButton::clicked, this, [this]() {
		ENGINE->mediaPlayPause(m_key);
		QTimer::singleShot(80, this, &MediaTransport::tick);
	});
	connect(stop, &QPushButton::clicked, this, [this]() { ENGINE->mediaStop(m_key); });
	connect(restart, &QPushButton::clicked, this, [this]() { ENGINE->mediaRestart(m_key); });
	connect(m_next, &QPushButton::clicked, this, [this]() { ENGINE->mediaNext(m_key); });
	connect(m_loop, &QPushButton::clicked, this, [this](bool on) { ENGINE->mediaSetLoop(m_key, on); });
	connect(m_list, &QPushButton::clicked, this, [this]() { ListEditor::openWindow(m_key, window()); });
	connect(m_autoFirst, &QPushButton::clicked, this, [this](bool on) { PLAYLISTS->setAutoFirst(m_key, on); });
	connect(m_autoNext, &QPushButton::clicked, this, [this](bool on) { PLAYLISTS->setAutoNext(m_key, on); });
	connect(PLAYLISTS, &Playlists::listChanged, this, [this](const QString &k) {
		if (k == m_key)
			refresh();
	});
	connect(m_seek, &QSlider::sliderPressed, this, [this]() { m_seeking = true; });
	connect(m_seek, &QSlider::sliderMoved, this, [this](int v) {
		if (Input *in = ENGINE->inputByKey(m_key)) {
			int64_t dur = obs_source_media_get_duration(in->source);
			m_elapsed->setText(fmtTime(dur * v / 1000));
		}
	});
	connect(m_seek, &QSlider::sliderReleased, this, [this]() {
		m_seeking = false;
		if (Input *in = ENGINE->inputByKey(m_key)) {
			int64_t dur = obs_source_media_get_duration(in->source);
			if (dur > 0)
				ENGINE->mediaSeek(m_key, dur * m_seek->value() / 1000);
		}
	});
	refresh();
}

void MediaTransport::setKey(const QString &key)
{
	if (key == m_key)
		return;
	m_key = key;
	m_seeking = false;
	refresh();
}

void MediaTransport::refresh()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	QString t = in->typeId();
	m_isList = Playlists::isList(in);
	bool playlist = t == "vlc_source" || t.startsWith("slideshow") || m_isList;
	m_prev->setVisible(playlist);
	m_next->setVisible(playlist);
	m_list->setVisible(m_isList);
	m_loop->setChecked(in->loop);
	/* on the tile only: the wide Output transport has no room for them */
	m_autoFirst->setVisible(m_isList && m_modeRow);
	m_autoNext->setVisible(m_isList && m_modeRow);
	if (m_isList) {
		m_autoFirst->setChecked(PLAYLISTS->autoFirst(m_key));
		m_autoNext->setChecked(PLAYLISTS->autoNext(m_key));
	}
	/* under a List tile Loop joins the Auto buttons on their own row */
	if (m_modeRow) {
		QHBoxLayout *want = m_isList ? m_modeRow : m_btns;
		if (want->indexOf(m_loop) < 0) {
			(m_isList ? m_btns : m_modeRow)->removeWidget(m_loop);
			if (m_isList)
				m_modeRow->insertWidget(0, m_loop);
			else
				m_btns->insertWidget(m_btns->indexOf(m_list), m_loop);
		}
	}
	/* a List: which clip, of how many */
	QString item;
	if (m_isList) {
		const QVector<ListItem> items = PLAYLISTS->items(m_key);
		const int cur = PLAYLISTS->current(m_key);
		item = cur >= 0 && cur < items.size()
			       ? QStringLiteral("%1/%2  %3").arg(cur + 1).arg(items.size()).arg(items[cur].name())
			       : QStringLiteral("empty list");
	}
	if (m_title) {
		QString name = QStringLiteral("%1  %2").arg(ENGINE->indexOf(m_key) + 1).arg(in->title);
		if (!item.isEmpty())
			name += "  ·  " + item;
		m_title->setText(m_title->fontMetrics().elidedText(name, Qt::ElideRight, m_title->maximumWidth()));
		m_title->setToolTip(item.isEmpty() ? in->title : in->title + "\n" + item);
	}
	if (m_item) {
		m_item->setVisible(m_isList);
		m_item->setText(m_item->fontMetrics().elidedText(item, Qt::ElideRight, 210));
		m_item->setToolTip(item);
	}
	tick();
}

void MediaTransport::tick()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	obs_media_state st = obs_source_media_get_state(in->source);
	setPlayIcon(m_play, st == OBS_MEDIA_STATE_PLAYING);
	int64_t dur = obs_source_media_get_duration(in->source);
	int64_t pos = obs_source_media_get_time(in->source);
	m_remaining = dur > 0 ? "-" + fmtTime(dur - pos) : QString();
	if (m_left) {
		QString left = m_remaining;
		if (m_isList) {
			/* the whole list: this clip's rest plus every ticked item after it */
			const int64_t lr = PLAYLISTS->listRemaining(m_key);
			if (lr >= 0)
				left += (left.isEmpty() ? "" : "  ") + QStringLiteral("list -") + fmtTime(lr);
		}
		if (m_left->text() != left) {
			m_left->setText(left);
			m_left->setToolTip(m_isList ? "Time left in this clip, then in the whole list (ticked items "
						      "from here to the end)"
						    : QString());
		}
	}
	if (!m_seeking) {
		m_seek->setEnabled(dur > 0);
		int v = dur > 0 ? (int)std::clamp<int64_t>(pos * 1000 / dur, 0, 1000) : 0;
		if (m_seek->value() != v)
			m_seek->setValue(v);
		QString el = fmtTime(pos);
		if (m_elapsed->text() != el)
			m_elapsed->setText(el);
	}
}

/* ------------------------------------------------------------------ */
/* InputTile                                                          */

InputTile::InputTile(const QString &key, QWidget *parent) : QFrame(parent), m_key(key)
{
	if (Input *in = ENGINE->inputByKey(key))
		m_builtFor = OBSGetWeakRef(in->source);
	setObjectName("tile");
	setFixedWidth(220);
	/* its text follows the tile's size, not the window's */
	TextScale::setContainerScale(this, 1.0, containerCss(1.0));
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(2, 2, 2, 2);
	v->setSpacing(2);

	auto *headW = new QWidget(this);
	auto *head = new QHBoxLayout(headW);
	head->setContentsMargins(0, 0, 0, 0);
	auto *gear = new QToolButton(headW);
	gear->setObjectName("tileGear");
	gear->setIcon(SettingsGear::icon(16));
	gear->setIconSize(QSize(14, 14));
	gear->setFixedSize(18, 18);
	gear->setAutoRaise(true);
	gear->setCursor(Qt::PointingHandCursor);
	gear->setFocusPolicy(Qt::NoFocus);
	gear->setToolTip("Input settings (also: double-click the picture)");
	gear->setStyleSheet("QToolButton{border:none;background:transparent;padding:0;}"
			    "QToolButton:hover{background:rgba(255,255,255,0.18);border-radius:3px;}");
	connect(gear, &QToolButton::clicked, this, [this]() {
		emit settingsRequested(m_key, Playlists::isList(m_key) ? InputSettingsDialog::List
								       : InputSettingsDialog::General);
	});
	head->addWidget(gear);
	m_title = new QLabel(headW);
	m_title->setObjectName("tileTitle");
	m_media = new QLabel(headW);
	m_media->setStyleSheet("color:#ffd166;font-size:16px;font-weight:700;font-family:monospace;");
	head->addWidget(m_title, 1);
	head->addWidget(m_media);
	v->addWidget(headW);
	/* right-click the header to minimize the tile (hide its thumbnail) */
	headW->setToolTip("Right-click to minimize or expand this tile");
	headW->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(headW, &QWidget::customContextMenuRequested, this, [this, headW](const QPoint &p) {
		QMenu menu(this);
		QAction *a = menu.addAction(m_display->isVisible() ? "Minimize (hide thumbnail)"
								    : "Expand (show thumbnail)");
		QAction *all = menu.addAction(m_display->isVisible() ? "Minimize all tiles" : "Expand all tiles");
		closeOnInputsChange(menu);
		QAction *chosen = menu.exec(headW->mapToGlobal(p));
		if (chosen == a) {
			setCollapsed(m_display->isVisible());
		} else if (chosen == all) {
			const bool c = m_display->isVisible();
			if (QWidget *bar = parentWidget())
				for (auto *t : bar->findChildren<InputTile *>(Qt::FindDirectChildrenOnly))
					t->setCollapsed(c);
		}
	});

	m_display = new OMDisplay(this, OMDisplay::Role::Thumbnail);
	m_display->setFixedHeight(118);
	v->addWidget(m_display);
	connect(m_display, &OMDisplay::clicked, this, [this]() { ENGINE->setPreview(m_key); });
	connect(m_display, &OMDisplay::doubleClicked, this, [this]() {
		emit settingsRequested(m_key, Playlists::isList(m_key) ? InputSettingsDialog::List
								       : InputSettingsDialog::General);
	});
	connect(m_display, &OMDisplay::rightClicked, this, [this](const QPoint &p) { contextMenu(p); });
	connect(m_display, &OMDisplay::dragRequested, this, &InputTile::startDrag);

	auto *row = new QHBoxLayout();
	row->setSpacing(2);
	auto *row2 = new QHBoxLayout();
	row2->setSpacing(2);
	auto mk = [this](QHBoxLayout *r, const QString &txt, const QString &tip) {
		auto *b = new QPushButton(txt, this);
		b->setObjectName("tileBtn");
		b->setToolTip(tip);
		b->setFocusPolicy(Qt::NoFocus);
		r->addWidget(b);
		return b;
	};
	QPushButton *close = mk(row, "✕", "Remove input");
	close->setFixedWidth(22);
	connect(close, &QPushButton::clicked, this, [this]() {
		Input *in = ENGINE->inputByKey(m_key);
		if (!in)
			return;
		/* the window owns the question: this tile is rebuilt if the inputs change meanwhile */
		const QString key = m_key;
		if (QMessageBox::question(window(), "Remove input", "Remove input \"" + in->title + "\"?") ==
			    QMessageBox::Yes &&
		    ENGINE->inputByKey(key))
			ENGINE->removeInput(key);
	});
	QPushButton *cut = mk(row, "Cut", "Cut this input straight to program");
	connect(cut, &QPushButton::clicked, this, [this]() { ENGINE->cutDirect(m_key); });
	m_audio = mk(row, "Audio", "Mute / unmute. Green: the audio is on air. Green outline: unmuted, "
				   "and comes on when the input goes live (audio follows video).");
	connect(m_audio, &QPushButton::clicked, this,
		[this]() { ENGINE->setMuted(m_key, !ENGINE->isMuted(m_key)); });

	/* media transport: video and music files, playlists, slideshows */
	m_transport = new MediaTransport(key, false, this);
	auto *ovLabel = new QLabel("OV", this);
	ovLabel->setToolTip("Overlay channels");
	ovLabel->setStyleSheet("color:#9aa1ab;font-size:10px;");
	row2->addWidget(ovLabel);
	for (int i = 0; i < kMaxOverlayChannels; i++) {
		m_ov[i] = mk(row2, QString::number(i + 1), QStringLiteral("Toggle on overlay channel %1").arg(i + 1));
		m_ov[i]->setObjectName("ovTileBtn");
		connect(m_ov[i], &QPushButton::clicked, this, [this, i]() { ENGINE->overlayToggle(i, m_key); });
	}
	v->addLayout(row);
	v->addWidget(m_transport);
	v->addLayout(row2);

	Input *in = ENGINE->inputByKey(key);
	if (in)
		m_display->setSource(in->sceneSource());
	if (in && in->source) {
		OBSDataAutoRelease ps = obs_source_get_private_settings(in->source);
		if (obs_data_get_bool(ps, "tallyfoxTileCollapsed"))
			m_display->hide();
	}
	refresh();
}

void InputTile::setTileScale(double k)
{
	if (std::abs(TextScale::scaleOf(this) - k) < 0.001)
		return;
	setFixedWidth((int)std::lround(220 * k));
	TextScale::setContainerScale(this, k, containerCss(k));
}

void InputTile::setCollapsed(bool collapsed)
{
	if (m_display->isVisible() == !collapsed)
		return;
	m_display->setVisible(!collapsed);
	Input *in = ENGINE->inputByKey(m_key);
	if (in && in->source) {
		OBSDataAutoRelease ps = obs_source_get_private_settings(in->source);
		obs_data_set_bool(ps, "tallyfoxTileCollapsed", collapsed);
	}
	updateGeometry();
	if (parentWidget() && parentWidget()->layout())
		parentWidget()->layout()->invalidate();
	if (auto *w = qobject_cast<OpenMixWindow *>(window()))
		QTimer::singleShot(0, w, [w]() { w->layoutTiles(); });
}

void InputTile::refresh()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	int n = ENGINE->indexOf(m_key) + 1;
	m_title->setText(QStringLiteral("%1  %2").arg(n).arg(in->title));
	m_title->setToolTip(in->title);
	bool hasAudio = obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO;
	m_audio->setVisible(hasAudio);
	refreshAudio();
	m_isMedia = isMediaInput(in);
	m_transport->setVisible(m_isMedia);
	if (m_isMedia)
		m_transport->refresh();
	m_nanny = in->motionRec;
	m_media->setVisible(m_isMedia || m_nanny);
	refreshMedia();
	/* input-specific triggers */
	int trig = 0;
	for (int i = 0; i < TRIGGERS->count(); i++)
		if (TRIGGERS->at(i)->input == m_key)
			trig++;
	if (trig)
		m_title->setText(m_title->text() + QStringLiteral("  ⚡%1").arg(trig));
	if (Calls::isPhone(in))
		m_title->setText(QStringLiteral("📱 ") + m_title->text());
	else if (Calls::isCall(in))
		m_title->setText(QStringLiteral("📞 ") + m_title->text());
	else if (Replay::isReplay(in))
		m_title->setText(QStringLiteral("⟲ ") + m_title->text());
	else if (Jingles::isPad(in))
		m_title->setText(QStringLiteral("🎵 ") + m_title->text());
	m_title->setToolTip(trig ? QStringLiteral("%1\n%2 trigger(s) for this input").arg(in->title).arg(trig) : in->title);
	for (int i = 0; i < kMaxOverlayChannels; i++)
		m_ov[i]->setVisible(i < ENGINE->overlayChannelCount());
	refreshTally();
}

void InputTile::refreshAudio()
{
	QString state = ENGINE->isMuted(m_key) ? "muted" : ENGINE->isAudible(m_key) ? "on" : "standby";
	setProp(m_audio, "audio", state);
	setProp(m_audio, "muted", state == "muted");
	QString txt = state == "muted" ? "Muted" : "Audio";
	if (m_audio->text() != txt)
		m_audio->setText(txt);
}

void InputTile::refreshTally()
{
	Tally t = ENGINE->tallyOf(m_key);
	QString tally = t == Tally::Program ? "pgm" : t == Tally::Preview ? "pvw" : "";
	if (tally.isEmpty() && ENGINE->isOnOverlay(m_key))
		tally = "ovl";
	/* the input that IS in Program or Preview gets the filled header; one that is only seen
	 * there as another input's layer keeps a plain border and only its name is tinted (green
	 * in Preview, red in Program), so the source of each stands out */
	const bool isPgm = m_key == ENGINE->programKey(), isPvw = m_key == ENGINE->previewKey();
	const bool layerOnly = (tally == "pgm" && !isPgm) || (tally == "pvw" && !isPvw);
	const QString head = isPgm ? "pgm" : isPvw ? "pvw" : tally == "ovl" ? "ovl" : layerOnly ? tally + "Layer" : "";
	setProp(this, "tally", layerOnly ? QString() : tally);
	setProp(m_title, "head", head);
	for (int i = 0; i < kMaxOverlayChannels; i++)
		setProp(m_ov[i], "active", ENGINE->overlay(i).inputKey == m_key);
	refreshAudio();
}

void InputTile::refreshMedia()
{
	if (!m_isMedia && m_nanny) {
		/* a nanny cam: watching, or recording a clip and for how long */
		const QString b = Motion::badge(m_key);
		const QString css = b.startsWith(QStringLiteral("●")) ? QStringLiteral("color:#ff5a5a;")
				    : b.startsWith(QStringLiteral("⚠"))  ? QStringLiteral("color:#ffb347;")
									  : QStringLiteral("color:#9aa1ab;");
		if (css != m_mediaCss) {
			m_mediaCss = css;
			m_media->setStyleSheet(css + "font-size:13px;font-weight:700;");
			m_media->setToolTip("Nanny cam: records a clip whenever it sees motion (Input Settings → Nanny cam)");
		}
		if (m_media->text() != b)
			m_media->setText(b);
		return;
	}
	if (!m_isMedia)
		return;
	if (!m_mediaCss.isEmpty()) {
		m_mediaCss.clear();
		m_media->setStyleSheet("color:#ffd166;font-size:16px;font-weight:700;font-family:monospace;");
		m_media->setToolTip(QString());
	}
	m_transport->tick();
	if (m_media->text() != m_transport->remaining())
		m_media->setText(m_transport->remaining());
}

static const char *kInputMime = "application/x-tallyfox-input";

void InputTile::mousePressEvent(QMouseEvent *e)
{
	/* the picture's own window normally takes these; if the window system lost track of it
	 * (seen on macOS after a resize and scroll), the click lands here and still works */
	const bool onPicture = m_display->isVisible() && m_display->geometry().contains(e->position().toPoint());
	if (e->button() == Qt::LeftButton) {
		m_pressPos = e->position().toPoint();
		m_dragArmed = true;
		if (onPicture)
			ENGINE->setPreview(m_key);
	} else if (e->button() == Qt::RightButton && onPicture) {
		contextMenu(e->globalPosition().toPoint());
		return;
	}
	QFrame::mousePressEvent(e);
}

void InputTile::mouseMoveEvent(QMouseEvent *e)
{
	if (m_dragArmed && (e->buttons() & Qt::LeftButton) &&
	    (e->position().toPoint() - m_pressPos).manhattanLength() >= QApplication::startDragDistance()) {
		m_dragArmed = false;
		startDrag();
		return;
	}
	QFrame::mouseMoveEvent(e);
}

void InputTile::startDrag()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	/* a small card with the input's number and name (the live picture can't be grabbed) */
	const qreal dpr = devicePixelRatioF();
	QPixmap pm(QSize(180, 34) * dpr);
	pm.setDevicePixelRatio(dpr);
	pm.fill(Qt::transparent);
	{
		QPainter p(&pm);
		p.setRenderHint(QPainter::Antialiasing, true);
		p.setPen(QColor(59, 130, 246));
		p.setBrush(QColor(42, 45, 51, 235));
		p.drawRoundedRect(QRectF(0.5, 0.5, 179, 33), 5, 5);
		p.setPen(QColor(230, 232, 236));
		QFont f = font();
		f.setBold(true);
		p.setFont(f);
		const QString text = QStringLiteral("%1  %2").arg(ENGINE->indexOf(m_key) + 1).arg(in->title);
		p.drawText(QRect(10, 0, 162, 34), Qt::AlignVCenter | Qt::AlignLeft,
			   p.fontMetrics().elidedText(text, Qt::ElideRight, 162));
	}
	auto *mime = new QMimeData;
	mime->setData(kInputMime, m_key.toUtf8());
	auto *drag = new QDrag(this);
	drag->setMimeData(mime);
	drag->setPixmap(pm);
	drag->setHotSpot(QPoint(20, 17));
	/* the drop is applied after exec() returns (see OpenMixWindow::dropEvent), since moving the
	 * input rebuilds the input bar and deletes this tile */
	drag->exec(Qt::MoveAction);
	m_dragArmed = false;
	if (QWidget *g = QWidget::mouseGrabber())
		g->releaseMouse();
}

void InputTile::contextMenu(const QPoint &pos)
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	QMenu m;
	if (Calls::isPhone(in)) {
		m.addAction("Phone camera: QR code…", [this]() {
			auto *dlg = new PhoneCameraDialog(m_key, window());
			dlg->setAttribute(Qt::WA_DeleteOnClose);
			dlg->show();
		});
		m.addSeparator();
	} else if (Calls::isCall(ENGINE->inputByKey(m_key))) {
		m.addAction("Call: invite link && return feed…", [this]() {
			CallDialog dlg(m_key, window());
			dlg.exec();
		});
		m.addSeparator();
	}
	if (Jingles::isPad(in)) {
		m.addAction("Jingle pad…", [this]() { JinglePad::openWindow(m_key, window()); });
		m.addAction("Stop the jingle", [this]() { Jingles::stop(m_key); });
		m.addSeparator();
	}
	if (Scoreboard::isScoreboard(in)) {
		const Scoreboard::State st = Scoreboard::state(in);
		const QString t1 = st.team1.isEmpty() ? QStringLiteral("Home") : st.team1;
		const QString t2 = st.team2.isEmpty() ? QStringLiteral("Away") : st.team2;
		QMenu *sm = m.addMenu(QStringLiteral("Score: %1 %2 - %3 %4").arg(t1).arg(st.score1).arg(st.score2).arg(t2));
		for (int team : {1, 2}) {
			for (int pts : {1, 2, 3, -1})
				sm->addAction(QStringLiteral("%1 %2%3").arg(team == 1 ? t1 : t2).arg(pts > 0 ? "+" : "").arg(pts),
					      [this, team, pts]() { Scoreboard::addScore(ENGINE->inputByKey(m_key), team, pts); });
			sm->addSeparator();
		}
		sm->addAction("Rename the teams…", [key = m_key, win = window()]() {
			/* only the key after the dialogs: the tile may be rebuilt while they are open */
			const Scoreboard::State s0 = Scoreboard::state(ENGINE->inputByKey(key));
			bool ok = false;
			const QString a = QInputDialog::getText(win, "Scoreboard", "Home team", QLineEdit::Normal, s0.team1, &ok);
			if (!ok)
				return;
			const QString b = QInputDialog::getText(win, "Scoreboard", "Away team", QLineEdit::Normal, s0.team2, &ok);
			if (!ok)
				return;
			Scoreboard::setTeam(ENGINE->inputByKey(key), 1, a);
			Scoreboard::setTeam(ENGINE->inputByKey(key), 2, b);
		});
		if (st.hasPeriod) {
			m.addAction(QStringLiteral("Next period (now %1)").arg(st.period),
				    [this]() { Scoreboard::nextPeriod(ENGINE->inputByKey(m_key), 1); });
		}
		if (st.hasClock) {
			m.addAction(st.clockRunning ? QStringLiteral("Pause the clock (%1)").arg(st.clock)
						    : QStringLiteral("Start the clock (%1)").arg(st.clock),
				    [this, run = st.clockRunning]() {
					    Input *i = ENGINE->inputByKey(m_key);
					    if (i)
						    TitleSource::countdown(i->source, -1,
									   run ? TitleSource::Countdown::Pause
									       : TitleSource::Countdown::Start);
				    });
		}
		m.addAction("Reset the scoreboard (0 - 0, first period, clock)", [this]() {
			if (QMessageBox::question(window(), "Scoreboard", "Reset the scores, period and clock?") ==
			    QMessageBox::Yes)
				Scoreboard::reset(ENGINE->inputByKey(m_key));
		});
		m.addSeparator();
	}
	if (in->motionRec) {
		const Motion::State ms = Motion::state(m_key);
		if (!ms.lastClip.isEmpty())
			m.addAction("Nanny cam: play the last clip", [f = ms.lastClip]() {
				QDesktopServices::openUrl(QUrl::fromLocalFile(f));
			});
		m.addAction("Nanny cam: open the clips folder", [this]() {
			const QString dir = Motion::clipFolder(m_key);
			QDir().mkpath(dir);
			QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
		});
		m.addAction("Nanny cam settings…", [this]() { emit settingsRequested(m_key, InputSettingsDialog::NannyCam); });
		m.addAction("Stop recording on motion", [this]() { Motion::setOn(m_key, false); });
		m.addSeparator();
	}
	if (Replay::isReplay(in)) {
		const Replay::Options o = Replay::options(in);
		m.addAction(QStringLiteral("Replay the last %1 s now").arg(o.lengthSec), [this]() {
			QString err;
			if (!Replay::replay(m_key, -1, -1, &err))
				QMessageBox::information(window(), "Instant replay", err);
		});
		m.addAction("Play the last replay again", [this]() { Replay::again(m_key); });
		QMenu *len = m.addMenu("Replay length");
		for (int v : {3, 5, 8, 10, 15, 20, 30}) {
			QAction *a = len->addAction(QStringLiteral("%1 s").arg(v), [this, v]() {
				Input *i = ENGINE->inputByKey(m_key);
				Replay::Options n = Replay::options(i);
				n.lengthSec = v;
				Replay::setOptions(m_key, n);
			});
			a->setCheckable(true);
			a->setChecked(o.lengthSec == v);
		}
		QMenu *spd = m.addMenu("Speed");
		for (int v : {100, 75, 50, 33, 25}) {
			QAction *a = spd->addAction(v == 100 ? QStringLiteral("Real time") : QStringLiteral("%1%").arg(v),
						    [this, v]() {
							    Input *i = ENGINE->inputByKey(m_key);
							    Replay::Options n = Replay::options(i);
							    n.speed = v;
							    Replay::setOptions(m_key, n);
						    });
			a->setCheckable(true);
			a->setChecked(o.speed == v);
		}
		QAction *air = m.addAction("Put it on air by itself", [this](bool on) {
			Replay::Options n = Replay::options(ENGINE->inputByKey(m_key));
			n.toAir = on;
			Replay::setOptions(m_key, n);
		});
		air->setCheckable(true);
		air->setChecked(o.toAir);
		QAction *back = m.addAction("Go back to the previous shot when it ends", [this](bool on) {
			Replay::Options n = Replay::options(ENGINE->inputByKey(m_key));
			n.back = on;
			Replay::setOptions(m_key, n);
		});
		back->setCheckable(true);
		back->setChecked(o.back);
		const QString outId = Replay::bufferOutput(in);
		const bool running = OUTPUTS->isActive(outId);
		m.addAction(running ? "Stop the replay buffer (frees its memory)" : "Start the replay buffer",
			    [outId, running]() {
				    if (running)
					    OUTPUTS->stop(outId);
				    else
					    OUTPUTS->start(outId);
			    });
		m.addSeparator();
	}
	if (Playlists::isList(in)) {
		m.addAction("Edit List…", [this]() { ListEditor::openWindow(m_key, window()); });
		m.addSeparator();
	}
	if (Mixes::isMix(in->source)) {
		m.addAction("Mix Controls…", [this]() { MixWindow::open(m_key, window()); });
		m.addSeparator();
	}
	m.addAction("PTZ Camera…", [this]() { PtzDialog::open(m_key, window()); });
	if (TitleSource::isTitle(in->source)) {
		m.addAction("Edit in Title Studio…", [this]() { TitleStudio::open(m_key, window()); });
		QMenu *cd = nullptr;
		for (const auto &e : TitleSource::doc(in->source).elements)
			if (e.type == TitleElement::Type::Countdown) {
				cd = m.addMenu("Countdown");
				break;
			}
		if (cd) {
			obs_source_t *src = in->source;
			cd->addAction("Start", [src]() { TitleSource::countdown(src, -1, TitleSource::Countdown::Start); });
			cd->addAction("Pause / Resume",
				      [src]() { TitleSource::countdown(src, -1, TitleSource::Countdown::Pause); });
			cd->addAction("Reset", [src]() { TitleSource::countdown(src, -1, TitleSource::Countdown::Stop); });
		}
		m.addSeparator();
	}
	m.addAction("Input Settings…", [this]() { emit settingsRequested(m_key, InputSettingsDialog::General); });
	m.addAction("Layers…", [this]() { emit settingsRequested(m_key, InputSettingsDialog::Layers); });
	m.addAction("Triggers for this input…", [this]() { emit settingsRequested(m_key, InputSettingsDialog::Triggers); });
	m.addAction("Source Properties…", [in]() { obs_frontend_open_source_properties(in->source); });
	m.addAction("Filters (colour, chroma key, LUT…)…", [in]() { obs_frontend_open_source_filters(in->source); });
	{
		const int vd = InputDelay::videoMs(in->source), ad = InputDelay::audioMs(in->source);
		const QString label = vd || ad ? QStringLiteral("Delay (%1 ms picture, %2 ms sound)…").arg(vd).arg(ad)
					       : QStringLiteral("Delay…");
		m.addAction(label, [this]() { openDelayDialog(m_key, window()); });
	}
	if (!Playlists::isList(in)) {
		/* swap what the input shows; its number, name, layers, triggers, shortcuts and audio stay */
		QMenu *rep = m.addMenu("Replace with");
		rep->addAction("New source…", [key = m_key, parent = window()]() {
			/* only the key and the window after the dialog: the tile may be rebuilt meanwhile */
			Input *cur = ENGINE->inputByKey(key);
			if (!cur)
				return;
			const QString curTitle = cur->title;
			QStringList names;
			QStringList ids;
			const char *id;
			for (size_t i = 0; obs_enum_input_types(i, &id); i++) {
				uint32_t caps = obs_get_source_output_flags(id);
				const char *name = obs_source_get_display_name(id);
				if ((caps & (OBS_SOURCE_CAP_DISABLED | OBS_SOURCE_DEPRECATED)) || !name ||
				    !strcmp(id, "scene") || !strcmp(id, "group"))
					continue;
				names << QString::fromUtf8(name);
				ids << QString::fromUtf8(id);
			}
			QStringList sorted = names;
			sorted.sort(Qt::CaseInsensitive);
			const QString curName = QString::fromUtf8(obs_source_get_display_name(cur->typeId().toUtf8().constData()));
			bool ok = false;
			QString pick = QInputDialog::getItem(
				parent, "Replace input",
				QStringLiteral("Replace what \"%1\" shows with a new source.\nIts number, name, layers, "
					       "triggers, shortcuts, audio routing and filters stay.\n\nSource type:")
					.arg(curTitle),
				sorted, std::max<int>(0, (int)sorted.indexOf(curName)), false, &ok);
			if (!ok || pick.isEmpty() || !ENGINE->inputByKey(key))
				return;
			QByteArray typeId = ids[names.indexOf(pick)].toUtf8();
			OBSSourceAutoRelease src =
				obs_source_create_private(typeId.constData(), curTitle.toUtf8().constData(), nullptr);
			if (!src || !ENGINE->replaceInputSource(key, src, true)) {
				QMessageBox::warning(parent, "Replace input", "Could not create the new source.");
				return;
			}
			if (obs_source_configurable(src))
				obs_frontend_open_source_properties(src);
		});
		QMenu *take = rep->addMenu("Source of another input");
		for (int i = 0; i < ENGINE->inputCount(); i++) {
			Input *o = ENGINE->inputAt(i);
			if (!o || o->key == m_key || Playlists::isList(o))
				continue;
			const QString okey = o->key;
			take->addAction(QStringLiteral("%1. %2").arg(i + 1).arg(o->title), [this, okey]() {
				Input *cur = ENGINE->inputByKey(m_key);
				Input *from = ENGINE->inputByKey(okey);
				if (!cur || !from)
					return;
				if (QMessageBox::question(
					    this, "Replace input",
					    QStringLiteral("\"%1\" takes over the source of \"%2\" (with its settings and "
							   "filters), and \"%2\" is removed.\n\n\"%1\" keeps its number, name, "
							   "layers, triggers, shortcuts and audio routing.")
						    .arg(cur->title, from->title)) != QMessageBox::Yes)
					return;
				OBSSource src = from->source;
				const QString key = m_key; /* removing an input rebuilds the tiles (this one too) */
				ENGINE->removeInput(okey, true);
				ENGINE->replaceInputSource(key, src, false);
			});
		}
		take->setEnabled(!take->isEmpty());
	}
	m.addAction("Rename…", [key = m_key, title = in->title, win = window()]() {
		/* the main window, not this tile, owns the dialog: the tiles are rebuilt if the inputs
		 * change while it is open, and the input may be gone by the time it closes */
		bool ok = false;
		QString t = QInputDialog::getText(win, "Rename input", "Title:", QLineEdit::Normal, title, &ok);
		if (ok && !t.isEmpty() && ENGINE->inputByKey(key))
			ENGINE->renameInput(key, t);
	});
	m.addSeparator();
	m.addAction("Send to Preview", [this]() { ENGINE->setPreview(m_key); });
	m.addAction("Cut to Program", [this]() { ENGINE->cutDirect(m_key); });
	QMenu *ov = m.addMenu("Overlay");
	for (int ch = 0; ch < ENGINE->overlayChannelCount(); ch++)
		ov->addAction(QStringLiteral("Overlay %1").arg(ch + 1), [this, ch]() { ENGINE->overlayIn(ch, m_key); });
	QMenu *media = m.addMenu("Media");
	media->addAction("Play / Pause", [this]() { ENGINE->mediaPlayPause(m_key); });
	media->addAction("Restart", [this]() { ENGINE->mediaRestart(m_key); });
	media->addAction("Stop", [this]() { ENGINE->mediaStop(m_key); });
	QMenu *audio = m.addMenu("Audio");
	QAction *afv = audio->addAction("Audio follows video", [this]() { ENGINE->setAudioAlwaysOn(m_key, false); });
	afv->setCheckable(true);
	afv->setChecked(!in->audioAlwaysOn);
	QAction *on = audio->addAction("Audio always on", [this]() { ENGINE->setAudioAlwaysOn(m_key, true); });
	on->setCheckable(true);
	on->setChecked(in->audioAlwaysOn);
	m.addSeparator();
	int idx = ENGINE->indexOf(m_key);
	m.addAction("Move Left", [this, idx]() { ENGINE->moveInput(m_key, idx - 1); })->setEnabled(idx > 0);
	m.addAction("Move Right", [this, idx]() { ENGINE->moveInput(m_key, idx + 1); })
		->setEnabled(idx < ENGINE->inputCount() - 1);
	m.addAction("Duplicate", [this]() { ENGINE->duplicateInput(m_key); });
	if (in->typeId() == "ffmpeg_source" && !Playlists::isList(in)) {
		OBSDataAutoRelease s = obs_source_get_settings(in->source);
		if (obs_data_get_bool(s, "is_local_file"))
			m.addAction("Make a List from this File", [this]() {
				if (PLAYLISTS->makeList(m_key))
					ListEditor::openWindow(m_key, window());
			});
	}
	m.addAction("Copy Properties", [this]() { InputProps::copy(m_key); });
	QAction *paste = m.addAction(InputProps::hasCopy() ? QStringLiteral("Paste Properties from \"%1\"…")
								     .arg(InputProps::copiedTitle())
							   : QStringLiteral("Paste Properties…"),
				     [this]() {
					     PastePropertiesDialog dlg(m_key, window());
					     dlg.exec();
				     });
	paste->setEnabled(InputProps::hasCopy());
	m.addAction("Snapshot", [in]() { obs_frontend_take_source_screenshot(in->sceneSource()); });
	m.addSeparator();
	m.addAction("Remove", [this]() { ENGINE->removeInput(m_key); });
	closeOnInputsChange(m);
	m.exec(pos);
}

/* ------------------------------------------------------------------ */
/* MixerStrip                                                         */

/* "-12.3", "-∞"; whole numbers when `decimals` is 0 */
static QString dbText(double db, int decimals = 1)
{
	if (db <= -99.0)
		return QStringLiteral("-\u221E"); /* -∞ */
	return QString::number(db, 'f', decimals);
}

/* the fader's cubic taper (engine: percent^3) in dB */
static double faderDb(double percent)
{
	return percent <= 0.0 ? -100.0 : 60.0 * std::log10(std::min(percent, 100.0) / 100.0);
}

/* peak readout label: the value, red when it clipped */
static void showPeak(QLabel *l, const LevelMeter *m, int decimals = 1)
{
	const QString t = m->clipped() ? QStringLiteral("CLIP") : dbText(m->peakReadout(), decimals);
	if (l->text() != t)
		l->setText(t);
	setProp(l, "clip", m->clipped());
}

/* the mute button's speaker: 0 white (not heard), 1 white on a green button (heard, sound
 * playing), 2 red and crossed out (muted, on the plain grey button) */
static QIcon speakerIcon(int state)
{
	static QIcon cache[3];
	if (!cache[state].isNull())
		return cache[state];
	const int S = 36; /* 18 px, drawn at 2x */
	QPixmap pm(S, S);
	pm.fill(Qt::transparent);
	QPainter p(&pm);
	p.setRenderHint(QPainter::Antialiasing);
	/* the drawing below is on a 32-unit grid: centre it and let it fill the button's icon */
	p.translate(S / 2.0, S / 2.0);
	p.scale(S / 32.0 * 1.14, S / 32.0 * 1.14);
	p.translate(-16.5, -16.0);
	const QColor c = state == 2 ? QColor(240, 72, 72) : QColor(255, 255, 255);
	QPainterPath body;
	body.moveTo(4, 12);
	body.lineTo(10, 12);
	body.lineTo(17, 5);
	body.lineTo(17, 27);
	body.lineTo(10, 20);
	body.lineTo(4, 20);
	body.closeSubpath();
	p.setPen(Qt::NoPen);
	p.setBrush(c);
	p.drawPath(body);
	QPen pen(c, 2.6, Qt::SolidLine, Qt::RoundCap);
	p.setPen(pen);
	p.setBrush(Qt::NoBrush);
	if (state == 2) { /* crossed out */
		p.drawLine(QPointF(21, 11), QPointF(29, 21));
		p.drawLine(QPointF(29, 11), QPointF(21, 21));
	} else {
		p.drawArc(QRectF(13, 10, 10, 12), -55 * 16, 110 * 16);
		p.drawArc(QRectF(12, 5, 17, 22), -55 * 16, 110 * 16);
	}
	p.end();
	pm.setDevicePixelRatio(2.0);
	cache[state] = QIcon(pm);
	return cache[state];
}

static void setSpeaker(QPushButton *b, int state, int &shown)
{
	if (state == shown)
		return;
	shown = state;
	b->setIcon(speakerIcon(state));
	setProp(b, "live", state == 1); /* green button while heard */
}

MixerStrip::MixerStrip(const QString &key, QWidget *parent) : QFrame(parent), m_key(key)
{
	if (Input *in = ENGINE->inputByKey(key))
		m_builtFor = OBSGetWeakRef(in->source);
	setObjectName("strip");
	setFixedWidth(74);
	TextScale::setContainerScale(this, 1.0, containerCss(1.0) + TextScale::faderCss(20));
	/* top to bottom: name, what is on (gain, auto gain, ducking...), media buttons; the meter and
	 * fader take all the height left; then the level numbers, mute / AFV, buses, FX / 🎧 / ⋯.
	 * The head and foot have the same height on every strip (Master and the buses too), so all
	 * faders line up. */
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(3, 3, 3, 3);
	v->setSpacing(2);

	m_head = new QWidget(this);
	auto *hv = new QVBoxLayout(m_head);
	hv->setContentsMargins(0, 0, 0, 0);
	hv->setSpacing(1);
	m_name = new QLabel(m_head);
	m_name->setObjectName("stripName");
	m_name->setAlignment(Qt::AlignCenter);
	m_name->setMinimumWidth(1);
	hv->addWidget(m_name);
	m_status = new QLabel(m_head);
	m_status->setObjectName("stripStatus");
	m_status->setAlignment(Qt::AlignCenter);
	m_status->setMinimumWidth(1);
	m_status->setText(" ");
	hv->addWidget(m_status);

	/* media: play / pause, restart and time left */
	m_mediaRow = new QWidget(m_head);
	auto *mb = new QHBoxLayout(m_mediaRow);
	mb->setContentsMargins(0, 0, 0, 0);
	mb->setSpacing(2);
	m_play = new QPushButton(m_mediaRow);
	setPlayIcon(m_play, false);
	m_play->setObjectName("mediaBtn");
	m_play->setFocusPolicy(Qt::NoFocus);
	m_play->setToolTip("Play / pause");
	m_play->setToolTip("Play / pause (restart and more: the input's tile)");
	connect(m_play, &QPushButton::clicked, this, [this]() { ENGINE->mediaPlayPause(m_key); });
	m_time = new QLabel(m_mediaRow);
	m_time->setObjectName("stripTime");
	m_time->setAlignment(Qt::AlignCenter);
	m_time->setMinimumWidth(1);
	mb->addWidget(m_play);
	mb->addWidget(m_time, 1);
	hv->addWidget(m_mediaRow);
	v->addWidget(m_head);

	auto *h = new QHBoxLayout();
	h->setSpacing(2);
	m_meter = new LevelMeter(this);
	m_meter->setScale(true);
	m_meter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
	m_meter->setToolTip("Level after the fader (peak), with the dB scale. The number under it is the "
			    "highest peak of the last 2 seconds; CLIP means it reached 0 dBFS.");
	m_fader = new QSlider(Qt::Vertical, this);
	m_fader->setObjectName("fader");
	m_fader->setRange(0, 100);
	m_fader->setMinimumHeight(60); /* below this the mixer scrolls instead */
	h->addWidget(m_meter, 1);
	h->addWidget(m_fader);
	v->addLayout(h, 1);

	m_foot = new QWidget(this);
	auto *fv = new QVBoxLayout(m_foot);
	fv->setContentsMargins(0, 0, 0, 0);
	fv->setSpacing(2);
	/* peak | fader level */
	auto *readouts = new QHBoxLayout();
	readouts->setSpacing(2);
	m_peak = new QLabel(dbText(-100), m_foot);
	m_peak->setObjectName("peakReadout");
	m_peak->setToolTip("Highest peak of the last 2 seconds (dBFS, after the fader). Red: it clipped.");
	m_faderDb = new QLabel(m_foot);
	m_faderDb->setObjectName("faderReadout");
	m_faderDb->setToolTip("Fader level in dB (0 = unchanged)");
	m_peak->setMinimumWidth(1);
	m_faderDb->setMinimumWidth(1);
	m_peak->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	m_faderDb->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	readouts->addWidget(m_peak, 1);
	readouts->addWidget(m_faderDb, 1);
	fv->addLayout(readouts);

	m_mute = new QPushButton(m_foot);
	m_mute->setObjectName("muteBtn");
	m_mute->setCheckable(true);
	m_mute->setIconSize(QSize(16, 16));
	m_mute->setToolTip("Mute. The button turns green while this input is heard and playing sound, and "
			   "the speaker turns red and crossed out when muted.");
	m_afv = new QPushButton("AFV", m_foot);
	m_afv->setObjectName("afvBtn");
	m_afv->setCheckable(true);
	m_afv->setToolTip("Checked: audio follows video. Unchecked: audio always on.");
	auto *muteRow = new QHBoxLayout();
	muteRow->setSpacing(2);
	muteRow->addWidget(m_mute, 1);
	muteRow->addWidget(m_afv, 1);
	fv->addLayout(muteRow);
	/* bus routing: M A B / C D E */
	auto *busGrid = new QGridLayout();
	busGrid->setSpacing(2);
	for (int b = 0; b < kAudioBuses; b++) {
		m_bus[b] = new QPushButton(OpenMixEngine::busName(b), m_foot);
		m_bus[b]->setObjectName("busBtn");
		m_bus[b]->setCheckable(true);
		m_bus[b]->setFocusPolicy(Qt::NoFocus);
		m_bus[b]->setToolTip("Send this input to " + OpenMixEngine::busLongName(b));
		busGrid->addWidget(m_bus[b], b / 3, b % 3);
		connect(m_bus[b], &QPushButton::clicked, this, [this, b](bool on) { ENGINE->setAudioBus(m_key, b, on); });
		/* right-click: this input's own level to the bus */
		m_bus[b]->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(m_bus[b], &QPushButton::customContextMenuRequested, this, [this, b](const QPoint &pos) {
			QMenu menu(this);
			const QString bus = OpenMixEngine::busLongName(b);
			if (!ENGINE->hasSendLevels(m_key)) {
				menu.addAction("This input can't have its own level per bus")->setEnabled(false);
				closeOnInputsChange(menu);
				menu.exec(m_bus[b]->mapToGlobal(pos));
				return;
			}
			auto *box = new QWidget(&menu);
			auto *bl = new QVBoxLayout(box);
			bl->setContentsMargins(10, 6, 10, 6);
			auto *title = new QLabel(box);
			auto *slider = new QSlider(Qt::Horizontal, box);
			slider->setObjectName("sendLevel");
			slider->setRange(0, 100);
			slider->setMinimumWidth(180);
			slider->setValue((int)std::lround(ENGINE->sendLevel(m_key, b)));
			auto show = [title, bus](int v) {
				title->setText(QStringLiteral("Level to %1: %2 dB").arg(bus, dbText(faderDb(v))));
			};
			show(slider->value());
			connect(slider, &QSlider::valueChanged, &menu, [this, b, show](int v) {
				show(v);
				ENGINE->setSendLevel(m_key, b, v);
			});
			bl->addWidget(title);
			bl->addWidget(slider);
			auto *wa = new QWidgetAction(&menu);
			wa->setDefaultWidget(box);
			menu.addAction(wa);
			menu.addAction("Reset to 0 dB (same as the input fader)", this,
				       [this, b]() { ENGINE->setSendLevel(m_key, b, 100); });
			closeOnInputsChange(menu);
			menu.exec(m_bus[b]->mapToGlobal(pos));
		});
	}
	fv->addLayout(busGrid);

	/* headphones: hear this input pre-fader (even off air / muted), like routing to a bus */
	m_hp = new QPushButton("🎧", m_foot);
	m_hp->setObjectName("hpBtn");
	m_hp->setCheckable(true);
	m_hp->setFocusPolicy(Qt::NoFocus);
	m_hp->setToolTip("Headphones: listen to this input pre-fader (PFL), even when it's off air or muted. "
			 "Several inputs and buses can be on at once.");
	connect(m_hp, &QPushButton::clicked, this, [this](bool on) { AUDIOMON->setListening("input:" + m_key, on); });
	attachHeadphoneMenu(m_hp);
	/* audio tools: noise suppression, gate, EQ, compressor, limiter */
	m_fx = new QPushButton("FX", m_foot);
	m_fx->setObjectName("fxBtn");
	m_fx->setFocusPolicy(Qt::NoFocus);
	m_fx->setToolTip("Audio tools: noise suppression, gate, EQ, compressor and limiter. Lit when any is on.");
	connect(m_fx, &QPushButton::clicked, this, [this]() { AudioToolsDialog::open(m_key, window()); });
	connect(ENGINE, &OpenMixEngine::audioToolsChanged, this, &MixerStrip::refreshFx);
	/* gain, auto gain, ducking and channels: set now and then, so in a popup; the line under the
	 * name shows the ones that are on */
	m_more = new QPushButton("⋯", m_foot);
	m_more->setObjectName("moreBtn");
	m_more->setFocusPolicy(Qt::NoFocus);
	m_more->setToolTip("Gain, auto gain, ducking and channels (L / R)");
	connect(m_more, &QPushButton::clicked, this, [this]() { showOptions(m_more->mapToGlobal(QPoint(0, m_more->height()))); });
	auto *hpRow = new QHBoxLayout();
	hpRow->setSpacing(2);
	hpRow->addWidget(m_fx);
	hpRow->addWidget(m_hp);
	hpRow->addWidget(m_more);
	fv->addLayout(hpRow);
	v->addWidget(m_foot);
	connect(ENGINE, &OpenMixEngine::duckingChanged, this, &MixerStrip::refreshStatus);

	/* right-click the strip: hide it, or this input's settings */
	setContextMenuPolicy(Qt::CustomContextMenu);
	connect(this, &QWidget::customContextMenuRequested, this, [this](const QPoint &pos) {
		Input *in = ENGINE->inputByKey(m_key);
		if (!in)
			return;
		QMenu menu(this);
		menu.addAction(in->hideInMixer ? "Show in the mixer" : "Hide from the mixer",
			       [key = m_key, hide = !in->hideInMixer]() { ENGINE->setHideInMixer(key, hide); });
		menu.addAction("Audio tools (EQ, compressor…)…", [this]() { AudioToolsDialog::open(m_key, window()); });
		menu.addAction("Gain, auto gain, ducking, channels…",
			       [this]() { showOptions(m_more->mapToGlobal(QPoint(0, m_more->height()))); });
		menu.addAction("Input Settings…", [this]() { emit settingsRequested(m_key, 0); });
		closeOnInputsChange(menu);
		menu.exec(mapToGlobal(pos));
	});

	if (Input *in = ENGINE->inputByKey(key))
		m_meter->setLevels(in->levels);

	connect(m_fader, &QSlider::valueChanged, this, [this](int val) {
		const QString t = dbText(faderDb(val));
		if (m_faderDb->text() != t)
			m_faderDb->setText(t);
		if (!m_updating)
			ENGINE->setVolume(m_key, val);
	});
	connect(m_fader, &QSlider::sliderMoved, this, [this](int val) {
		QToolTip::showText(QCursor::pos(), dbText(faderDb(val)) + " dB", m_fader);
	});
	connect(m_mute, &QPushButton::clicked, this, [this](bool on) { ENGINE->setMuted(m_key, on); });
	connect(m_afv, &QPushButton::clicked, this, [this](bool on) { ENGINE->setAudioAlwaysOn(m_key, !on); });
	refresh();
}

void MixerStrip::refreshMute()
{
	int state = 0;
	if (ENGINE->isMuted(m_key))
		state = 2;
	else if (m_meter->peakReadout() > -60.0f && ENGINE->isAudible(m_key))
		state = 1; /* only asked while there is sound */
	if (m_mute->isChecked() != (state == 2))
		m_mute->setChecked(state == 2);
	setSpeaker(m_mute, state, m_muteState);
}

void MixerStrip::refreshFx()
{
	Input *in = ENGINE->inputByKey(m_key);
	setProp(m_fx, "on", in && AudioTools::anyOn(in->source));
}

void MixerStrip::setStripWidth(int w)
{
	if (width() == w && minimumWidth() == w)
		return;
	setFixedWidth(w);
	/* wider strip: bigger text and a bigger fader cap (never taller than the track allows) */
	const double k = std::floor(std::clamp(w / 90.0, 1.0, 1.4) * 10.0 + 0.001) / 10.0;
	const int handle = std::clamp((int)std::lround(w * 0.24), 18, 30);
	TextScale::setContainerScale(this, k, containerCss(k) + TextScale::faderCss(handle));
	/* narrow: only the peak readout, slimmer bus buttons */
	const bool compact = w < 70;
	m_compact = compact;
	m_faderDb->setVisible(!compact);
	for (auto *b : m_bus)
		setProp(b, "compact", compact);
	refreshName();
	refreshStatus();
}

void MixerStrip::setMediaRoom(bool room)
{
	QSizePolicy sp = m_mediaRow->sizePolicy();
	if (sp.retainSizeWhenHidden() == room)
		return;
	sp.setRetainSizeWhenHidden(room); /* every strip keeps the room, so all faders line up */
	m_mediaRow->setSizePolicy(sp);
	m_head->updateGeometry();
}

void MixerStrip::refreshName()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	const QString full = QStringLiteral("%1  %2").arg(ENGINE->indexOf(m_key) + 1).arg(in->title);
	const QString t = m_name->fontMetrics().elidedText(full, Qt::ElideRight, std::max(10, width() - 8));
	if (m_name->text() != t)
		m_name->setText(t);
	m_name->setToolTip(full);
}

/* the line under the name: what is changing this input's sound besides its fader */
void MixerStrip::refreshStatus()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	QStringList parts, tips;
	bool alert = false;
	if (in->trimDb > 0.01f) {
		parts << QStringLiteral("Gain +%1").arg(dbText(in->trimDb));
		tips << QStringLiteral("Gain +%1 dB").arg(dbText(in->trimDb));
	}
	if (in->autoGain) {
		const float g = ENGINE->autoGainDb(m_key);
		parts << QStringLiteral("Auto %1%2").arg(g >= 0 ? "+" : "").arg(dbText(g));
		tips << QStringLiteral("Auto gain on: %1%2 dB now").arg(g >= 0 ? "+" : "").arg(dbText(g));
	}
	const bool ducking = ENGINE->duckingEnabled();
	if (in->duckRole == DuckRole::Music) {
		const float db = ENGINE->duckDb(m_key);
		const bool down = ducking && db < -0.5f;
		alert |= down;
		parts << (down ? QStringLiteral("Music %1").arg(dbText(db, 0)) : QStringLiteral("Music"));
		tips << (ducking ? (down ? QStringLiteral("Music, turned down %1 dB while a Voice talks").arg(dbText(db, 0))
					 : QStringLiteral("Music: turned down while a Voice talks"))
				 : QStringLiteral("Music (ducking is off)"));
	} else if (in->duckRole == DuckRole::Voice) {
		alert |= ducking && ENGINE->voiceTalking();
		parts << QStringLiteral("Voice");
		tips << (ducking ? QStringLiteral("Voice: turns the Music down when it talks")
				 : QStringLiteral("Voice (ducking is off)"));
	}
	if (in->chIn != InputTrim::kBoth || in->chOut != InputTrim::kBoth) {
		const auto side = [](int m) { return m == 1 ? QStringLiteral("L") : m == 2 ? QStringLiteral("R") : QStringLiteral("LR"); };
		parts << side(in->chIn) + QStringLiteral("→") + side(in->chOut);
		tips << QStringLiteral("Channels: %1 in, to %2").arg(side(in->chIn), side(in->chOut));
	}
	QString t = parts.join(QStringLiteral(" · "));
	t = t.isEmpty() ? QStringLiteral(" ") : m_status->fontMetrics().elidedText(t, Qt::ElideRight, std::max(10, width() - 8));
	if (m_status->text() != t)
		m_status->setText(t);
	const QString tip = tips.isEmpty() ? QString() : tips.join(QLatin1Char('\n')) + QStringLiteral("\n(⋯ to change)");
	if (m_status->toolTip() != tip)
		m_status->setToolTip(tip);
	setProp(m_status, "alert", alert);
	setProp(m_more, "on", !tips.isEmpty());
	m_more->setToolTip(tips.isEmpty() ? QStringLiteral("Gain, auto gain, ducking and channels (L / R)")
					  : QStringLiteral("Gain, auto gain, ducking and channels (L / R)\nNow: ") +
						    tips.join(QStringLiteral(", ")));
}

/* gain, auto gain, ducking and channels in one popup */
void MixerStrip::showOptions(const QPoint &at)
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	QMenu menu(this);
	auto *box = new QWidget(&menu);
	auto *form = new QGridLayout(box);
	form->setContentsMargins(12, 8, 12, 8);
	form->setHorizontalSpacing(8);
	form->setVerticalSpacing(6);
	auto *title = new QLabel(QStringLiteral("<b>%1  %2</b>").arg(ENGINE->indexOf(m_key) + 1).arg(in->title.toHtmlEscaped()), box);
	form->addWidget(title, 0, 0, 1, 3);

	/* extra gain 0..+20 dB before the filters */
	auto *gainLabel = new QLabel(box);
	auto *gain = new QSlider(Qt::Horizontal, box);
	gain->setRange(0, 40); /* half-dB steps */
	gain->setPageStep(6);
	gain->setMinimumWidth(160);
	gain->setValue((int)std::lround(in->trimDb * 2.0));
	auto *zero = new QPushButton("0", box);
	zero->setToolTip("No extra gain");
	auto showGain = [gainLabel](int v) {
		gainLabel->setText(QStringLiteral("Gain +%1 dB").arg(v / 2.0, 0, 'f', v % 2 ? 1 : 0));
	};
	showGain(gain->value());
	connect(gain, &QSlider::valueChanged, &menu, [this, showGain](int v) {
		showGain(v);
		ENGINE->setInputTrim(m_key, v / 2.0);
	});
	connect(zero, &QPushButton::clicked, gain, [gain]() { gain->setValue(0); });
	gainLabel->setToolTip("Extra gain before the input's filters, for a quiet mic or source (0 to +20 dB)");
	form->addWidget(gainLabel, 1, 0);
	form->addWidget(gain, 1, 1);
	form->addWidget(zero, 1, 2);

	auto *autoGain = new QCheckBox("Auto gain (keeps it near the target in Settings → Audio)", box);
	autoGain->setChecked(in->autoGain);
	connect(autoGain, &QCheckBox::toggled, &menu, [this](bool on) { ENGINE->setAutoGain(m_key, on); });
	form->addWidget(autoGain, 2, 0, 1, 3);

	form->addWidget(new QLabel("Ducking", box), 3, 0);
	auto *duck = new QComboBox(box);
	duck->addItem("Off", (int)DuckRole::Off);
	duck->addItem("Music: turned down while a Voice talks", (int)DuckRole::Music);
	duck->addItem("Voice: turns the Music down when it talks", (int)DuckRole::Voice);
	duck->setCurrentIndex(duck->findData((int)in->duckRole));
	connect(duck, &QComboBox::currentIndexChanged, &menu, [this, duck](int) {
		ENGINE->setDuckRole(m_key, (DuckRole)duck->currentData().toInt());
	});
	form->addWidget(duck, 3, 1, 1, 2);
	auto *duckAll = new QCheckBox("Ducking on (every input; how far and how fast: Settings → Audio)", box);
	duckAll->setChecked(ENGINE->duckingEnabled());
	connect(duckAll, &QCheckBox::toggled, &menu, [](bool on) { ENGINE->setDuckingEnabled(on); });
	form->addWidget(duckAll, 4, 0, 1, 3);

	/* channels: which come in, and which side of the stereo output they go to */
	form->addWidget(new QLabel("Channels", box), 5, 0);
	auto *ch = new QGridLayout();
	ch->setHorizontalSpacing(10);
	QCheckBox *chk[2][2];
	const char *rows[2] = {"In", "Out"};
	for (int r = 0; r < 2; r++) {
		ch->addWidget(new QLabel(rows[r], box), r, 0);
		for (int c = 0; c < 2; c++) {
			chk[r][c] = new QCheckBox(c ? "R" : "L", box);
			chk[r][c]->setChecked((r ? in->chOut : in->chIn) & (1 << c));
			ch->addWidget(chk[r][c], r, c + 1);
		}
	}
	chk[0][0]->setToolTip("Use the input's left channel. Only L: a mic on the left input of a 2-channel "
			      "interface becomes one centred (mono) source.");
	chk[0][1]->setToolTip("Use the input's right channel");
	chk[1][0]->setToolTip("Send this input to the left side of the stereo output");
	chk[1][1]->setToolTip("Send this input to the right side of the stereo output");
	ch->setColumnStretch(3, 1);
	auto applyCh = [this, chk]() {
		ENGINE->setInputChannels(m_key, (chk[0][0]->isChecked() ? 1 : 0) | (chk[0][1]->isChecked() ? 2 : 0),
					 (chk[1][0]->isChecked() ? 1 : 0) | (chk[1][1]->isChecked() ? 2 : 0));
	};
	for (auto &row : chk)
		for (QCheckBox *b : row)
			connect(b, &QCheckBox::toggled, &menu, applyCh);
	form->addLayout(ch, 5, 1, 1, 2);

	auto *wa = new QWidgetAction(&menu);
	wa->setDefaultWidget(box);
	menu.addAction(wa);
	closeOnInputsChange(menu);
	menu.exec(at);
	refresh();
}

void MixerStrip::refresh()
{
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	m_updating = true;
	refreshName();
	m_fader->setValue((int)std::lround(ENGINE->volumePercent(m_key)));
	m_mute->setChecked(ENGINE->isMuted(m_key));
	refreshMute();
	setProp(this, "hiddenStrip", in->hideInMixer);
	m_afv->setChecked(!in->audioAlwaysOn);
	m_faderDb->setText(dbText(faderDb(m_fader->value())));
	for (int b = 0; b < kAudioBuses; b++) {
		m_bus[b]->setChecked(in->audioBuses & (1u << b));
		{
			const double lvl = ENGINE->sendLevel(m_key, b);
			const bool trim = ENGINE->hasSendLevels(m_key) && lvl < 99.5;
			setProp(m_bus[b], "trim", trim);
			m_bus[b]->setToolTip(QStringLiteral("Send this input to %1").arg(OpenMixEngine::busLongName(b)) +
					     (trim ? QStringLiteral(" at %1 dB").arg(dbText(faderDb(lvl))) : QString()) +
					     (ENGINE->hasSendLevels(m_key) ? QStringLiteral(". Right-click: its level to this bus.")
									   : QString()));
		}
	}
	m_mediaRow->setVisible(isMediaInput(in));
	refreshFx();
	refreshStatus();
	m_updating = false;
	refreshListen();
	refreshMedia();
}

void MixerStrip::refreshListen()
{
	m_hp->setChecked(AUDIOMON->isListening("input:" + m_key));
}

void MixerStrip::refreshMedia()
{
	if (m_mediaRow->isHidden())
		return;
	Input *in = ENGINE->inputByKey(m_key);
	if (!in)
		return;
	obs_media_state st = obs_source_media_get_state(in->source);
	setPlayIcon(m_play, st == OBS_MEDIA_STATE_PLAYING);
	int64_t dur = obs_source_media_get_duration(in->source);
	int64_t pos = obs_source_media_get_time(in->source);
	QString t = dur > 0 ? "-" + fmtTime(dur - pos) : QString();
	if (m_time->text() != t)
		m_time->setText(t);
	if (Playlists::isList(in)) {
		const int64_t lr = PLAYLISTS->listRemaining(m_key);
		const QString tip = lr >= 0 ? "List: -" + fmtTime(lr) + " left in the whole list" : QString();
		if (m_time->toolTip() != tip)
			m_time->setToolTip(tip);
	}
}

void MixerStrip::tick()
{
	m_meter->tick();
	if (++m_readoutTick % 3)
		return; /* numbers 10 times a second */
	showPeak(m_peak, m_meter);
	refreshMute();
	Input *in = ENGINE->inputByKey(m_key);
	if (in && (in->autoGain || in->duckRole != DuckRole::Off))
		refreshStatus(); /* the dB auto gain applies and ducking glide */
}

/* ------------------------------------------------------------------ */
/* ProjectorWindow                                                    */

ProjectorWindow::ProjectorWindow(const QString &feed, int screen, QWidget *parent)
	: QWidget(parent, Qt::Window), m_feed(feed)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle("Tallyfox - " + ExternalOutputManager::feedLabel(feed));
	auto *l = new QVBoxLayout(this);
	l->setContentsMargins(0, 0, 0, 0);
	m_display = new OMDisplay(this);
	m_display->setBackground(0x000000);
	l->addWidget(m_display);
	connect(m_display, &OMDisplay::doubleClicked, this, [this]() {
		if (ScreenCover::covering(this))
			ScreenCover::uncover(this);
		else
			ScreenCover::cover(this, QWidget::screen());
	});
	refreshSource();
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &ProjectorWindow::refreshSource);
	QList<QScreen *> screens = QGuiApplication::screens();
	if (screen >= 0 && screen < screens.size()) {
		ScreenCover::cover(this, screens[screen]);
	} else {
		resize(960, 540);
		show();
	}
}

void ProjectorWindow::refreshSource()
{
	obs_source_t *src = nullptr;
	if (m_feed == "program")
		src = ENGINE->masterSource();
	else if (m_feed == "clean")
		src = ENGINE->cleanSource();
	else if (m_feed == "preview")
		src = ENGINE->previewSource();
	else if (m_feed == "multiview")
		src = ENGINE->multiviewSource();
	else if (m_feed == "overlays")
		src = ENGINE->overlaysSource();
	else if (m_feed.startsWith("input:")) {
		Input *in = ENGINE->inputByKey(m_feed.mid(6));
		src = in ? in->sceneSource() : nullptr;
	}
	m_display->setSource(src);
}

void ProjectorWindow::keyPressEvent(QKeyEvent *e)
{
	if (e->key() == Qt::Key_Escape)
		close();
	else
		QWidget::keyPressEvent(e);
}

void ProjectorWindow::mouseDoubleClickEvent(QMouseEvent *)
{
	if (ScreenCover::covering(this))
		ScreenCover::uncover(this);
	else
		ScreenCover::cover(this, screen());
}

/* ------------------------------------------------------------------ */
/* OpenMixWindow                                                      */


/* ------------------------------------------------------------------ */
/* Responsive windows: every Tallyfox window and dialog, when shown,   */
/* gets forms whose fields stretch with the window (macOS keeps them   */
/* at their small default size and centres the form otherwise), long   */
/* help text that wraps instead of forcing a width, a size grip, and a */
/* size that fits on the screen.                                       */

static void openDelayDialog(const QString &key, QWidget *parent)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return;
	QDialog d(parent);
	d.setWindowTitle(QStringLiteral("Delay: %1").arg(in->title));
	auto *form = new QFormLayout(&d);
	auto *info = new QLabel("Hold this input back, for example to line graphics or a local camera up with a "
				"remote feed that arrives late. The delay follows the input everywhere: Preview, "
				"Program, layers, overlays and outputs.");
	info->setWordWrap(true);
	form->addRow(info);
	auto *video = new QSpinBox();
	video->setRange(0, InputDelay::kMaxVideoDelayMs);
	video->setSingleStep(10);
	video->setSuffix(" ms");
	video->setValue(InputDelay::videoMs(in->source));
	auto *frames = new QLabel();
	auto *videoRow = new QHBoxLayout();
	videoRow->addWidget(video, 1);
	videoRow->addWidget(frames);
	form->addRow("Picture delay", videoRow);
	auto *audio = new QSpinBox();
	audio->setRange(-950, InputDelay::kMaxAudioDelayMs);
	audio->setSingleStep(10);
	audio->setSuffix(" ms");
	audio->setValue(InputDelay::audioMs(in->source));
	form->addRow("Sound delay", audio);
	auto *same = new QCheckBox("Sound follows the picture delay");
	same->setChecked(audio->value() == video->value());
	form->addRow(QString(), same);
	auto *mem = new QLabel();
	mem->setWordWrap(true);
	form->addRow(mem);
	const bool hasVideo = obs_source_get_output_flags(in->source) & OBS_SOURCE_VIDEO;
	const bool hasAudio = obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO;
	video->setEnabled(hasVideo);
	auto refresh = [=]() {
		if (same->isChecked())
			audio->setValue(video->value());
		audio->setEnabled(!same->isChecked());
		frames->setText(QStringLiteral("= %1 frames").arg(InputDelay::msToFrames(video->value())));
		const int mb = InputDelay::estimateMB(in->source, video->value());
		mem->setText(!hasVideo ? QStringLiteral("This input has no picture.")
			     : mb ? QStringLiteral("Holds about %1 MB of video memory.%2")
					    .arg(mb)
					    .arg(mb > 1024 ? QStringLiteral(" That is a lot: check your graphics card has room.")
							   : QString())
				  : QString());
		if (!hasAudio)
			audio->setEnabled(false);
	};
	QObject::connect(video, qOverload<int>(&QSpinBox::valueChanged), &d, refresh);
	QObject::connect(same, &QCheckBox::toggled, &d, refresh);
	refresh();
	auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
	QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
	QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
	form->addRow(buttons);
	if (d.exec() != QDialog::Accepted)
		return;
	in = ENGINE->inputByKey(key); /* may have gone while the dialog was open */
	if (!in)
		return;
	InputDelay::setVideoMs(in->source, video->value());
	if (hasAudio)
		InputDelay::setAudioMs(in->source, audio->value());
}

namespace {

bool isTallyfoxWindow(QWidget *w)
{
	for (QWidget *p = w; p; p = p->parentWidget())
		if (p->inherits("OpenMixWindow") || p->inherits("MonitorWindow") || p->property("tallyfox").toBool())
			return true;
	return false;
}

void makeResponsive(QWidget *win)
{
	if (qobject_cast<QMessageBox *>(win) || qobject_cast<QInputDialog *>(win) || win->inherits("QFileDialog"))
		return;
	for (QFormLayout *f : win->findChildren<QFormLayout *>()) {
		f->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
		f->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);
		f->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
	}
	for (QLabel *l : qobject_cast<QDialog *>(win) ? win->findChildren<QLabel *>() : QList<QLabel *>()) {
		if (l->wordWrap() || l->textFormat() == Qt::RichText || l->pixmap().isNull() == false)
			continue;
		if (l->text().size() > 60 && !l->text().contains('\n'))
			l->setWordWrap(true);
	}
	if (auto *d = qobject_cast<QDialog *>(win)) {
		d->setSizeGripEnabled(true);
		if (d->layout() && d->layout()->sizeConstraint() == QLayout::SetFixedSize)
			d->layout()->setSizeConstraint(QLayout::SetDefaultConstraint);
	}
	/* never bigger than the screen it opens on */
	if (QScreen *scr = win->screen()) {
		const QRect avail = scr->availableGeometry();
		const QSize max = avail.size() * 0.95;
		if (win->width() > max.width() || win->height() > max.height())
			win->resize(win->size().boundedTo(max));
	}
}

class ResponsiveFilter : public QObject {
public:
	using QObject::QObject;
	bool eventFilter(QObject *o, QEvent *e) override
	{
		if (e->type() == QEvent::Show && o->isWidgetType()) {
			auto *w = static_cast<QWidget *>(o);
			if (w->isWindow() && w->windowType() != Qt::Popup && w->windowType() != Qt::ToolTip &&
			    isTallyfoxWindow(w))
				makeResponsive(w);
		}
		return false;
	}
};

} // namespace

void installResponsiveWindows()
{
	static ResponsiveFilter *f = nullptr;
	if (!f) {
		f = new ResponsiveFilter(qApp);
		qApp->installEventFilter(f);
	}
}

OpenMixWindow::OpenMixWindow(QWidget *parent) : QMainWindow(parent)
{
	installResponsiveWindows();
	setWindowTitle("Tallyfox Studio");
	setObjectName("OpenMixWindow");
	/* the project (OBS scene collection) in the title, like vMix */
	auto showProject = [this]() {
		const QString name = Projects::currentName();
		setWindowTitle(name.isEmpty() ? QStringLiteral("Tallyfox Studio")
					      : QStringLiteral("%1 - Tallyfox Studio").arg(name));
	};
	connect(ENGINE, &OpenMixEngine::stateLoaded, this, showProject);
	showProject();
	setWindowScale(1.0);
	resize(1600, 960);
	m_scaleTimer = new QTimer(this);
	m_scaleTimer->setSingleShot(true);
	m_scaleTimer->setInterval(150);
	connect(m_scaleTimer, &QTimer::timeout, this, &OpenMixWindow::applyWindowScale);

	auto *root = new QWidget(this);
	root->setObjectName("omRoot");
	setCentralWidget(root);
	setAcceptDrops(true);
	auto *rootLayout = new QVBoxLayout(root);
	rootLayout->setContentsMargins(6, 6, 6, 6);
	rootLayout->setSpacing(6);

	/* ---- top: preview | transitions | program ---- */
	auto *top = new QWidget(root);
	auto *topLayout = new QHBoxLayout(top);
	topLayout->setContentsMargins(0, 0, 0, 0);
	topLayout->setSpacing(6);

	auto paneWith = [&](const QString &title, OMDisplay *&disp, QLabel *&label) {
		auto *pane = new QWidget(top);
		auto *pl = new QVBoxLayout(pane);
		pl->setContentsMargins(0, 0, 0, 0);
		pl->setSpacing(0);
		label = new QLabel(title, pane);
		label->setObjectName("paneTitle");
		disp = new OMDisplay(pane);
		disp->setMinimumSize(96, 54);
		disp->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
		pl->addWidget(label);
		pl->addWidget(disp, 1);
		return pane;
	};
	QWidget *pvPane = paneWith("PREVIEW", m_preview, m_previewLabel);
	QWidget *pgPane = paneWith("OUTPUT", m_program, m_programLabel);
	setProp(m_previewLabel, "tally", "pvw");
	setProp(m_programLabel, "tally", "pgm");
	m_pgMedia = new QWidget(pgPane);
	m_pgMedia->setObjectName("pgMedia");
	m_pgMedia->setAttribute(Qt::WA_StyledBackground, true);
	auto *pgm = new QVBoxLayout(m_pgMedia);
	pgm->setContentsMargins(4, 3, 4, 2);
	pgm->setSpacing(2);
	m_pgMedia->setVisible(false);
	static_cast<QVBoxLayout *>(pgPane->layout())->addWidget(m_pgMedia, 0);
	connect(m_program, &OMDisplay::rightClicked, this, [this](const QPoint &p) {
		QMenu m;
		m.addAction("Snapshot", []() { FUNCTIONS.execute("Snapshot"); });
		QMenu *proj = m.addMenu("Fullscreen Output");
		QList<QScreen *> screens = QGuiApplication::screens();
		for (int i = 0; i < screens.size(); i++)
			proj->addAction(QStringLiteral("Screen %1 (%2)").arg(i + 1).arg(screens[i]->name()),
					[this, i]() { openProjector("program", i); });
		m.addAction("Windowed Output", [this]() { openProjector("program", -1); });
		m.exec(p);
	});
	connect(m_preview, &OMDisplay::doubleClicked, this, [this]() {
		if (!ENGINE->previewKey().isEmpty())
			showInputSettings(ENGINE->previewKey());
	});

	topLayout->addWidget(pvPane, 5);
	/* Quick Play, CUT, the transitions, FTB and the overlay channels: always reachable, the
	 * list scrolls when the row is short (the T-bar stays beside it) */
	topLayout->addWidget(buildTransitionPanel(), 0);
	topLayout->addWidget(pgPane, 5);

	/* ---- bottom: inputs | mixer ---- */
	auto *split = new QSplitter(Qt::Horizontal, root);
	m_inputScroll = new QScrollArea(split);
	m_inputScroll->setWidgetResizable(true);
	m_inputContainer = new QWidget();
	m_inputContainer->setObjectName("omRoot");
	auto *flow = new FlowLayout(m_inputContainer, 4, 6, 6);
	m_inputGrid = nullptr;
	m_inputContainer->setLayout(flow);
	m_inputScroll->setWidget(m_inputContainer);
	m_inputScroll->installEventFilter(this);

	/* the mixer pane: header | Master + buses (fixed) | input strips (scroll) */
	m_mixerSplit = split;
	m_mixerPane = new QWidget(split);
	m_mixerPane->setObjectName("omRoot");
	auto *paneLayout = new QVBoxLayout(m_mixerPane);
	paneLayout->setContentsMargins(0, 0, 0, 0);
	paneLayout->setSpacing(0);
	{
		auto *head = new QHBoxLayout();
		head->setContentsMargins(8, 4, 6, 2);
		head->setSpacing(6);
		auto *title = new QLabel("AUDIO MIXER", m_mixerPane);
		title->setObjectName("mixerTitle");
		head->addWidget(title);
		m_hiddenBtn = new QPushButton(m_mixerPane);
		m_hiddenBtn->setObjectName("hiddenChip");
		m_hiddenBtn->setCheckable(true);
		m_hiddenBtn->setFocusPolicy(Qt::NoFocus);
		connect(m_hiddenBtn, &QPushButton::toggled, this, [this](bool on) {
			m_showHiddenStrips = on;
			rebuildInputs();
		});
		head->addWidget(m_hiddenBtn);
		head->addStretch(1);
		m_mixerPopBtn = new QToolButton(m_mixerPane);
		m_mixerPopBtn->setObjectName("mixerPop");
		m_mixerPopBtn->setFocusPolicy(Qt::NoFocus);
		connect(m_mixerPopBtn, &QToolButton::clicked, this, [this]() { setMixerPoppedOut(!m_mixerWindow); });
		head->addWidget(m_mixerPopBtn);
		paneLayout->addLayout(head);
	}
	auto *paneBody = new QHBoxLayout();
	paneBody->setContentsMargins(4, 0, 0, 0);
	paneBody->setSpacing(4);
	paneLayout->addLayout(paneBody, 1);
	auto *fixedRow = new QHBoxLayout();
	fixedRow->setContentsMargins(0, 4, 0, 4);
	fixedRow->setSpacing(4);
	paneBody->addLayout(fixedRow);
	auto *mixerScroll = new QScrollArea(m_mixerPane);
	mixerScroll->setWidgetResizable(true);
	paneBody->addWidget(mixerScroll, 1);
	m_mixerContainer = new QWidget();
	m_mixerContainer->setObjectName("omRoot");
	m_mixerLayout = new QHBoxLayout(m_mixerContainer);
	m_mixerLayout->setContentsMargins(4, 4, 4, 4);
	m_mixerLayout->setSpacing(4);
	{
		auto *master = new QFrame(m_mixerContainer);
		master->setObjectName("strip");
		master->setFixedWidth(64);
		auto *mv = new QVBoxLayout(master);
		mv->setContentsMargins(4, 4, 4, 4);
		auto *ml = new QLabel("MASTER", master);
		ml->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
		ml->setStyleSheet("font-size:10px;font-weight:600;");
		m_masterMeter = new LevelMeter(master);
		m_masterMeter->setLevels(ENGINE->masterLevels());
		m_masterMeter->setScale(true);
		m_masterMeter->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
		m_busPeak[0] = new QLabel(dbText(-100), master);
		m_busPeak[0]->setAlignment(Qt::AlignCenter);
		m_busPeak[0]->setObjectName("peakReadout");
		m_busPeak[0]->setToolTip("Highest Master peak of the last 2 seconds (dBFS)");
		mv->setContentsMargins(3, 3, 3, 3);
		mv->setSpacing(2);
		/* head, meter and fader, foot: the heads and feet are as tall as the input strips', so
		 * every fader lines up (layoutMixerStrips) */
		m_masterHead = ml;
		mv->addWidget(ml);
		auto *mh = new QHBoxLayout();
		mh->setSpacing(2);
		mh->addWidget(m_masterMeter, 1);
		m_busFader[0] = new QSlider(Qt::Vertical, master);
		m_busFader[0]->setObjectName("fader");
		m_busFader[0]->setMinimumHeight(60);
		mh->addWidget(m_busFader[0]);
		mv->addLayout(mh, 1);
		m_busFoot[0] = new QWidget(master);
		auto *mf = new QVBoxLayout(m_busFoot[0]);
		mf->setContentsMargins(0, 0, 0, 0);
		mf->setSpacing(2);
		m_busPeak[0]->setParent(m_busFoot[0]);
		mf->addWidget(m_busPeak[0]);
		m_busMute[0] = new QPushButton(m_busFoot[0]);
		mf->addWidget(m_busMute[0]);
		m_busHp[0] = new QPushButton("🎧", m_busFoot[0]);
		mf->addWidget(m_busHp[0]);
		mf->addStretch(1);
		mv->addWidget(m_busFoot[0]);
		fixedRow->addWidget(master);
		m_busMeters[0] = m_masterMeter;

		/* buses A-E */
		auto *buses = new QFrame(m_mixerContainer);
		buses->setObjectName("strip");
		auto *bv = new QVBoxLayout(buses);
		bv->setContentsMargins(3, 3, 3, 3);
		bv->setSpacing(2);
		auto *bl = new QLabel("BUSES", buses);
		m_busHead = bl;
		bl->setAlignment(Qt::AlignHCenter | Qt::AlignTop);
		bl->setStyleSheet("font-size:10px;font-weight:600;");
		bv->addWidget(bl);
		auto *bh = new QHBoxLayout();
		bh->setSpacing(3);
		for (int b = 1; b < kAudioBuses; b++) {
			m_busCol[b] = new QWidget(buses);
			auto *col = new QVBoxLayout(m_busCol[b]);
			col->setContentsMargins(0, 0, 0, 0);
			m_busMeters[b] = new LevelMeter(buses);
			m_busMeters[b]->setLevels(ENGINE->busLevels(b));
			m_busMeters[b]->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Expanding);
			m_busMeters[b]->setToolTip(OpenMixEngine::busLongName(b) + QStringLiteral(" (OBS track %1)").arg(b + 1));
			m_busPeak[b] = new QLabel(dbText(-100), buses);
			m_busPeak[b]->setAlignment(Qt::AlignCenter);
			m_busPeak[b]->setObjectName("peakReadout");
			m_busPeak[b]->setFixedWidth(34);
			col->setSpacing(2);
			auto *mf = new QHBoxLayout();
			mf->setSpacing(1);
			mf->addWidget(m_busMeters[b]);
			m_busFader[b] = new QSlider(Qt::Vertical, buses);
			m_busFader[b]->setObjectName("fader");
			m_busFader[b]->setMinimumHeight(60);
			mf->addWidget(m_busFader[b]);
			col->addLayout(mf, 1);
			m_busFoot[b] = new QWidget(m_busCol[b]);
			auto *bf = new QVBoxLayout(m_busFoot[b]);
			bf->setContentsMargins(0, 0, 0, 0);
			bf->setSpacing(2);
			m_busPeak[b]->setParent(m_busFoot[b]);
			bf->addWidget(m_busPeak[b], 0, Qt::AlignHCenter);
			m_busMute[b] = new QPushButton(m_busFoot[b]);
			m_busMute[b]->setFixedWidth(34);
			bf->addWidget(m_busMute[b]);
			/* the bus letter is its headphone button */
			m_busHp[b] = new QPushButton(OpenMixEngine::busName(b), m_busFoot[b]);
			m_busHp[b]->setFixedWidth(34);
			bf->addWidget(m_busHp[b]);
			bf->addStretch(1);
			col->addWidget(m_busFoot[b]);
			bh->addWidget(m_busCol[b]);
		}
		bv->addLayout(bh, 1);
		fixedRow->addWidget(buses);
		m_busFrame = buses;
		for (int b = 0; b < kAudioBuses; b++) {
			QPushButton *hp = m_busHp[b];
			hp->setObjectName("hpBtn");
			hp->setCheckable(true);
			hp->setFocusPolicy(Qt::NoFocus);
			hp->setToolTip(QStringLiteral("Headphones: listen to %1 exactly as it is sent")
					       .arg(OpenMixEngine::busLongName(b)));
			connect(hp, &QPushButton::clicked, this,
				[b](bool on) { AUDIOMON->setListening(QStringLiteral("bus:%1").arg(b), on); });
			attachHeadphoneMenu(hp);
		}
		connect(AUDIOMON, &AudioMonitor::changed, this, &OpenMixWindow::refreshListen);
		for (int b = 0; b < kAudioBuses; b++) {
			QSlider *f = m_busFader[b];
			f->setRange(0, 100);
			f->setFocusPolicy(Qt::NoFocus);
			f->setToolTip(QStringLiteral("%1 fader (scales every input sent to it)")
					      .arg(OpenMixEngine::busLongName(b)));
			connect(f, &QSlider::valueChanged, this, [this, b](int v) {
				if (!m_busFader[b]->signalsBlocked())
					ENGINE->setBusVolume(b, v);
			});
			QPushButton *m = m_busMute[b];
			m->setObjectName("muteBtn");
			m->setCheckable(true);
			m->setFocusPolicy(Qt::NoFocus);
			m->setIconSize(QSize(18, 18));
			m->setToolTip(QStringLiteral("Mute %1. The button turns green while it carries sound.")
					      .arg(OpenMixEngine::busLongName(b)));
			connect(m, &QPushButton::clicked, this, [b](bool on) { ENGINE->setBusMuted(b, on); });
		}
		connect(ENGINE, &OpenMixEngine::busLevelsChanged, this, &OpenMixWindow::refreshBusLevels);
		connect(ENGINE, &OpenMixEngine::busLevelsChanged, this, &OpenMixWindow::refreshBusColumns);
		refreshBusLevels();
	}
	m_mixerLayout->addStretch(1);
	mixerScroll->setWidget(m_mixerContainer);
	m_mixerScroll = mixerScroll;
	mixerScroll->viewport()->installEventFilter(this);
	/* a bus shows when something uses it: re-check on changes, and now and then for OBS's own
	 * audio sources (Desktop Audio, Mic/Aux), whose tracks can change in OBS's mixer */
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &OpenMixWindow::refreshBusColumns);
	connect(ENGINE, &OpenMixEngine::inputUpdated, this, &OpenMixWindow::refreshBusColumns);
	connect(OUTPUTS, &ExternalOutputManager::outputsChanged, this, &OpenMixWindow::refreshBusColumns);
	connect(AUDIOMON, &AudioMonitor::changed, this, &OpenMixWindow::refreshBusColumns);
	{
		auto *busTimer = new QTimer(this);
		busTimer->setInterval(2000);
		connect(busTimer, &QTimer::timeout, this, &OpenMixWindow::refreshBusColumns);
		busTimer->start();
	}
	refreshBusColumns();
	split->addWidget(m_inputScroll);
	split->addWidget(m_mixerPane);
	connect(ENGINE, &OpenMixEngine::mixerHiddenChanged, this, &OpenMixWindow::rebuildInputs);
	refreshHiddenChip();
	m_mixerPopBtn->setText("⧉ Pop out");
	m_mixerPopBtn->setToolTip("Open the mixer in its own window (more room for the strips). Close that window "
				  "to put it back.");
	if (OpenMixSettings::get().mixerPoppedOut)
		QTimer::singleShot(0, this, [this]() { setMixerPoppedOut(true); });
	split->setStretchFactor(0, 4);
	split->setStretchFactor(1, 1);
	split->setSizes({1200, 400});

	/* drag the line under Preview/Program to give the pictures or the inputs more room */
	auto *vsplit = new QSplitter(Qt::Vertical, root);
	vsplit->setChildrenCollapsible(false);
	vsplit->setHandleWidth(6);
	auto *lower = new QWidget(vsplit);
	auto *lowerLayout = new QVBoxLayout(lower);
	lowerLayout->setContentsMargins(0, 0, 0, 0);
	lowerLayout->setSpacing(6);
	lowerLayout->addWidget(split, 1);
	vsplit->addWidget(top);
	vsplit->addWidget(lower);
	vsplit->setStretchFactor(0, 5);
	vsplit->setStretchFactor(1, 4);
	if (!OpenMixSettings::get().mainSplitter.isEmpty())
		vsplit->restoreState(OpenMixSettings::get().mainSplitter);
	connect(vsplit, &QSplitter::splitterMoved, this,
		[vsplit]() { OpenMixSettings::get().mainSplitter = vsplit->saveState(); });
	rootLayout->addWidget(vsplit, 1);
	rootLayout->addWidget(buildBottomBar(), 0);

	buildMenus();

	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &OpenMixWindow::rebuildInputs);
	connect(TRIGGERS, &TriggerManager::triggersChanged, this, [this]() { /* ⚡ badges */
		for (auto *t : m_tiles)
			t->refresh();
	});
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &OpenMixWindow::refreshTally);
	connect(ENGINE, &OpenMixEngine::transitionSettingsChanged, this, &OpenMixWindow::refreshTransitions);
	connect(ENGINE, &OpenMixEngine::inputUpdated, this, [this](const QString &key) {
		for (auto *t : m_tiles)
			if (t->key() == key)
				t->refresh();
		for (auto *s : m_strips)
			if (s->key() == key)
				s->refresh();
		refreshTally();
	});
	connect(ENGINE, &OpenMixEngine::ftbChanged, this, [this](bool on) {
		m_ftb->blockSignals(true);
		m_ftb->setChecked(on);
		m_ftb->blockSignals(false);
	});
	connect(ENGINE, &OpenMixEngine::tbarChanged, this, [this](double pos) {
		if (m_tbarUpdating)
			return;
		/* external T-bar moves (API SetFader) */
		m_tbarUpdating = true;
		int v = (int)(pos * 1000);
		m_tbar->setValue(m_tbarInverted ? 1000 - v : v);
		m_tbarUpdating = false;
	});
	connect(OUTPUTS, &ExternalOutputManager::outputStateChanged, this, &OpenMixWindow::refreshStatus);

	m_timer.setInterval(33);
	connect(&m_timer, &QTimer::timeout, this, &OpenMixWindow::tick);
	m_timer.start();

	SHORTCUTS->attach(this);
	rebuildInputs();
	refreshTransitions();
	refreshStatus();
}

OpenMixWindow::~OpenMixWindow()
{
	for (auto &p : m_projectors)
		if (p)
			p->close();
	SHORTCUTS->attach(nullptr);
}

void OpenMixWindow::showEvent(QShowEvent *e)
{
	QMainWindow::showEvent(e);
	if (m_mixerWindow && !m_mixerWindow->isVisible())
		m_mixerWindow->show();
}

void OpenMixWindow::closeEvent(QCloseEvent *e)
{
	/* closing just hides; Tallyfox keeps running inside OBS */
	OpenMixSettings::get().windowGeometry = saveGeometry();
	if (m_mixerWindow) { /* the popped-out mixer goes and comes back with the switcher */
		OpenMixSettings::get().mixerWindowGeometry = m_mixerWindow->saveGeometry();
		m_mixerWindow->hide();
	}
	OpenMixSettings::get().save();
	auto *obsMain = static_cast<QWidget *>(obs_frontend_get_main_window());
	if (OpenMixSettings::get().hideObsWindow && obsMain && !obsMain->isVisible()) {
		/* OBS is running in the background: closing Tallyfox quits OBS
		 * (OBS still asks first if it is streaming or recording; if that is
		 * cancelled Tallyfox stays open) */
		e->ignore();
		QTimer::singleShot(0, obsMain, [obsMain]() { obsMain->close(); });
		return;
	}
	e->accept();
}

void OpenMixWindow::buildMenus()
{
	Projects::buildFileMenu(menuBar()->addMenu("&File"), this);

	QMenu *file = menuBar()->addMenu("&Inputs");
	file->addAction("Add Input…", QKeySequence("Ctrl+I"), this, &OpenMixWindow::showAddInput);
	file->addAction("Input Settings (preview)…", this, [this]() {
		if (!ENGINE->previewKey().isEmpty())
			showInputSettings(ENGINE->previewKey());
	});
	file->addSeparator();
	file->addAction("Show OBS Window", []() {
		auto *w = static_cast<QWidget *>(obs_frontend_get_main_window());
		w->show();
		w->raise();
	});
	file->addAction("OBS Settings…", []() {
		auto *w = static_cast<QWidget *>(obs_frontend_get_main_window());
		if (auto *a = w ? w->findChild<QAction *>("action_Settings") : nullptr)
			a->trigger();
	});

	QMenu *out = menuBar()->addMenu("&Outputs");
	out->addAction("External Outputs (SDI / HDMI / NDI)…", this, &OpenMixWindow::showOutputs);
	out->addAction("Streams (RTMP / SRT / RIST)…", this, &OpenMixWindow::showStreams);
	QMenu *proj = out->addMenu("Fullscreen Multiview");
	QList<QScreen *> screens = QGuiApplication::screens();
	for (int i = 0; i < screens.size(); i++)
		proj->addAction(QStringLiteral("Screen %1 (%2)").arg(i + 1).arg(screens[i]->name()),
				[this, i]() { openProjector("multiview", i); });
	out->addAction("Windowed Multiview", [this]() { openProjector("multiview", -1); });
	out->addAction("Windowed Program", [this]() { openProjector("program", -1); });
	out->addSeparator();
	out->addAction("Monitor Wall (every source && mix)…", QKeySequence("Ctrl+M"), this, []() { MONITORS->open(-1); });
	out->addAction("Tally Lights (TSL UMD)…", this, [this]() { TslDialog::open(this); });
	QMenu *monFs = out->addMenu("Fullscreen Monitor Wall");
	for (int i = 0; i < screens.size(); i++)
		monFs->addAction(QStringLiteral("Screen %1 (%2)").arg(i + 1).arg(screens[i]->name()),
				 [i]() { MONITORS->open(i); });
	QMenu *hp = out->addMenu("Headphones");
	connect(hp, &QMenu::aboutToShow, hp, [hp]() {
		hp->clear();
		auto add = [hp](const QString &label, const QString &target) {
			QAction *a = hp->addAction(label, [target]() { AUDIOMON->toggle(target); });
			a->setCheckable(true);
			a->setChecked(AUDIOMON->isListening(target));
		};
		for (int b = 0; b < kAudioBuses; b++)
			add(OpenMixEngine::busLongName(b), QStringLiteral("bus:%1").arg(b));
		hp->addSeparator();
		for (int i = 0; i < ENGINE->inputCount(); i++)
			if (Input *in = ENGINE->inputAt(i))
				add(QStringLiteral("Solo input %1: %2").arg(i + 1).arg(in->title), "input:" + in->key);
		hp->addSeparator();
		hp->addAction("Off", []() { AUDIOMON->off(); });
	});
	out->addSeparator();
	out->addAction("Take Over OBS Program", []() { ENGINE->takeOverProgram(); });

	QMenu *tools = menuBar()->addMenu("&Automation");
	tools->addAction("Production Clock…", QKeySequence("Ctrl+Shift+C"), this,
			 [this]() { ProductionClockWindow::open(this); });
	tools->addAction("Triggers…", QKeySequence("Ctrl+T"), this, &OpenMixWindow::showTriggers);
	tools->addAction("Shortcuts…", QKeySequence("Ctrl+K"), this, &OpenMixWindow::showShortcuts);
	tools->addAction("MIDI Controllers…", this, [this]() {
		MidiDialog dlg(this);
		dlg.exec();
	});
	tools->addAction("Data Sources…", QKeySequence("Ctrl+Shift+S"), this, [this]() { DataSourcesDialog::open(this); });
	tools->addAction("Function Reference…", this, &OpenMixWindow::showFunctionReference);

	QMenu *settings = menuBar()->addMenu("&Settings");
	settings->addAction("Settings…", QKeySequence("Ctrl+,"), this, &OpenMixWindow::showSettings);

	QMenu *help = menuBar()->addMenu("&Help");
	help->addAction("Copy Debug Log to Clipboard", QKeySequence("Ctrl+Shift+D"), this,
			[this]() { DebugLog::copyToClipboard(this); });
	help->addAction("Save Debug Log…", this, [this]() { DebugLog::saveToFile(this); });
	{
		QAction *dm = help->addAction("Debug Mode: record the last 10 minutes for the debug log");
		dm->setCheckable(true);
		dm->setChecked(OpenMixSettings::get().debugMode);
		dm->setToolTip("While on, Tallyfox notes clicks, keys, windows and functions so the debug log "
			       "shows what led up to a problem. Leave it off for shows.");
		connect(dm, &QAction::toggled, this, [](bool on) {
			OpenMixSettings::get().debugMode = on;
			OpenMixSettings::get().save();
			ActivityLog::setEnabled(on);
		});
	}
	help->addSeparator();
	help->addAction("Check for Updates…", this, [this]() {
		UPDATER->checkNow(true);
		showUpdateDialog(this, true);
	});

	/* always visible, so a problem can be reported the moment it happens */
	auto *debug = new QToolButton(this);
	debug->setText("🐞 Copy Debug Log");
	debug->setToolButtonStyle(Qt::ToolButtonTextOnly);
	debug->setToolTip("Copy Tallyfox's state and the OBS log to the clipboard (keys and passwords masked), "
			  "ready to paste into a bug report. Ctrl+Shift+D");
	connect(debug, &QToolButton::clicked, this, [this]() { DebugLog::copyToClipboard(this); });

	/* shown only when there is an update to see or install */
	auto *update = new QToolButton(this);
	update->setToolButtonStyle(Qt::ToolButtonTextOnly);
	update->setVisible(false);
	connect(update, &QToolButton::clicked, this, [this]() { showUpdateDialog(this, false); });
	QMenuBar *mb = menuBar();
	auto refreshUpdate = [update, mb]() {
		const auto st = UPDATER->state();
		const QString v = UPDATER->latestVersion();
		QString text, style;
		switch (st) {
		case UpdateManager::State::Available:
			text = QStringLiteral("⬆ Update %1 available").arg(v);
			style = "QToolButton { background:#1d4ed8; color:white; }";
			break;
		case UpdateManager::State::Downloading:
			text = QStringLiteral("⬇ Downloading %1… %2%").arg(v).arg(UPDATER->progress());
			break;
		case UpdateManager::State::Ready:
			text = UPDATER->installsAtStart() ? QStringLiteral("✔ Update %1 ready: restart OBS to install").arg(v)
							   : QStringLiteral("✔ Update %1 ready").arg(v);
			style = "QToolButton { background:#15803d; color:white; }";
			break;
		default:
			break;
		}
		update->setText(text);
		update->setStyleSheet(style);
		update->setToolTip("Tallyfox update: click for options (restart now, skip, release notes)");
		update->setVisible(!text.isEmpty());
		/* the menu bar sizes its corner area only when it lays itself out */
		if (QWidget *c = update->parentWidget())
			c->adjustSize();
		QResizeEvent ev(mb->size(), mb->size());
		QCoreApplication::sendEvent(mb, &ev);
	};
	auto *corner = new QWidget(this);
	auto *ch = new QHBoxLayout(corner);
	ch->setContentsMargins(0, 0, 0, 0);
	ch->setSpacing(6);
	ch->addWidget(update);
	ch->addWidget(debug);
	/* the project needs NDI and OBS can't do it: stays up until NDI works (or Tallyfox restarts) */
	auto *ndi = new QToolButton(this);
	ndi->setToolButtonStyle(Qt::ToolButtonTextOnly);
	ndi->setText("⚠ NDI not installed: Install…");
	ndi->setStyleSheet("QToolButton { background:#b91c1c; color:white; }");
	ndi->setToolTip("This project uses NDI, but OBS has no NDI plugin (DistroAV) or NDI Runtime. "
			"Click to download and install them.");
	ndi->setVisible(false);
	connect(ndi, &QToolButton::clicked, this, [this]() {
		NdiSetup::offerInstall(this, "This project uses NDI, but NDI isn't working in this OBS, so its NDI "
					     "inputs and outputs are blank.");
	});
	ch->insertWidget(0, ndi);
	auto *ndiTimer = new QTimer(this);
	connect(ndiTimer, &QTimer::timeout, this, [ndi, corner, mb]() {
		const bool show = NdiSetup::needed();
		if (show == ndi->isVisible())
			return;
		ndi->setVisible(show);
		corner->adjustSize();
		QResizeEvent ev(mb->size(), mb->size());
		QCoreApplication::sendEvent(mb, &ev);
	});
	ndiTimer->start(2000);
	/* safety net: a widget left holding the mouse (e.g. after a drag whose release was lost)
	 * blocks every click in the window; let it go once no button is down */
	auto *grabTimer = new QTimer(this);
	connect(grabTimer, &QTimer::timeout, this, []() {
		QWidget *g = QWidget::mouseGrabber();
		if (g && QApplication::mouseButtons() == Qt::NoButton && !QApplication::activePopupWidget()) {
			blog(LOG_WARNING, "[tallyfox-studio] releasing stale mouse grab (%s)",
			     g->metaObject()->className());
			g->releaseMouse();
		}
	});
	grabTimer->start(1000);
	ClickGuard::install();
	ActivityLog::setEnabled(OpenMixSettings::get().debugMode);
	help->addSeparator();
	help->addAction("Install NDI (DistroAV + NDI Runtime)…", this, [this]() {
		if (NdiSetup::available())
			QMessageBox::information(this, "NDI", "NDI is already working in this OBS (DistroAV and the "
							     "NDI Runtime are installed).");
		else
			NdiSetup::offerInstall(this, "NDI isn't working in this OBS.");
	});
	menuBar()->setCornerWidget(corner, Qt::TopRightCorner);
	connect(UPDATER, &UpdateManager::changed, update, refreshUpdate);
	refreshUpdate();
}

/* the update's options; fromMenu = "Check for Updates…" (result shown when the check ends) */
void OpenMixWindow::showUpdateDialog(QWidget *parent, bool fromMenu)
{
	auto present = [parent]() {
		auto *u = UPDATER;
		const QString cur = u->currentVersion(), v = u->latestVersion();
		QMessageBox box(parent);
		box.setWindowTitle("Tallyfox Updates");
		QPushButton *restart = nullptr, *onClose = nullptr, *download = nullptr, *skip = nullptr,
			    *notes = nullptr, *discard = nullptr;
		QString text;
		switch (u->state()) {
		case UpdateManager::State::Ready:
			if (u->installsAtStart()) {
				text = QStringLiteral("Tallyfox %1 is downloaded and verified (you have %2).\n\n"
						      "Restart OBS to install it: as OBS starts again a progress bar "
						      "shows the install, then OBS carries on loading with the new "
						      "version. Nothing changes until then.")
					       .arg(v, cur);
				restart = box.addButton("Restart OBS Now", QMessageBox::AcceptRole);
				onClose = box.addButton("Next Time OBS Starts", QMessageBox::RejectRole);
			} else {
				text = QStringLiteral("Tallyfox %1 is downloaded and verified (you have %2).\n\n"
						      "It installs when OBS closes and is used from the next start, so "
						      "nothing changes during your show.")
					       .arg(v, cur);
				restart = box.addButton("Restart OBS Now", QMessageBox::AcceptRole);
				onClose = box.addButton("Install When OBS Closes", QMessageBox::RejectRole);
			}
			discard = box.addButton("Don't Install", QMessageBox::DestructiveRole);
			break;
		case UpdateManager::State::Available:
			text = QStringLiteral("Tallyfox %1 is available (you have %2).").arg(v, cur);
			if (u->canInstall()) {
				download = box.addButton("Download and Install When OBS Closes", QMessageBox::AcceptRole);
			}
			skip = box.addButton("Skip This Version", QMessageBox::DestructiveRole);
			box.addButton("Later", QMessageBox::RejectRole);
			break;
		case UpdateManager::State::Downloading:
			text = QStringLiteral("Downloading Tallyfox %1… %2%").arg(v).arg(u->progress());
			box.addButton(QMessageBox::Ok);
			break;
		case UpdateManager::State::UpToDate:
			text = QStringLiteral("Tallyfox %1 is the newest version.").arg(cur);
			if (!u->message().isEmpty())
				text += "\n" + u->message();
			box.addButton(QMessageBox::Ok);
			break;
		case UpdateManager::State::Failed:
			text = QStringLiteral("Checking for updates didn't work.\n\n%1").arg(u->message());
			box.addButton(QMessageBox::Ok);
			break;
		default:
			text = "Checking for updates…";
			box.addButton(QMessageBox::Ok);
			break;
		}
		if (!u->pageUrl().isEmpty() && u->state() != UpdateManager::State::UpToDate)
			notes = box.addButton("What's New…", QMessageBox::HelpRole);
		box.setText(text);
		box.setInformativeText(u->kindText());
		if (!u->releaseNotes().isEmpty() && u->state() != UpdateManager::State::UpToDate) {
			/* the release's patch notes, as plain text under "Show Details…" */
			QString notesText = u->releaseNotes();
			notesText.remove("**").remove('`');
			notesText.replace(QRegularExpression("(^|\\n)#+ *"), "\\1"); /* Markdown headings */
			box.setDetailedText(QStringLiteral("What's new in %1\n\n%2").arg(v, notesText.trimmed()));
		}
		box.exec();
		QAbstractButton *b = box.clickedButton();
		if (b && b == notes) {
			QDesktopServices::openUrl(QUrl(u->pageUrl()));
		} else if (b && b == restart) {
			QString why;
			if (!u->restartNow(&why))
				QMessageBox::information(parent, "Tallyfox Updates", why);
		} else if (b && b == download) {
			u->download();
		} else if (b && b == skip) {
			u->skipThisVersion();
		} else if (b && b == discard) {
			u->dontInstall();
		}
		Q_UNUSED(onClose);
	};
	if (!fromMenu || UPDATER->state() != UpdateManager::State::Checking) {
		present();
		return;
	}
	/* wait for the check to finish, then show what it found */
	auto *conn = new QMetaObject::Connection;
	*conn = connect(UPDATER, &UpdateManager::changed, parent, [conn, present]() {
		if (UPDATER->state() == UpdateManager::State::Checking)
			return;
		QObject::disconnect(*conn);
		delete conn;
		QTimer::singleShot(0, present);
	});
}

namespace {
/* the Tallyfox window if it is open, otherwise OBS's own */
QWidget *updatePromptParent()
{
	for (QWidget *w : QApplication::topLevelWidgets())
		if (qobject_cast<OpenMixWindow *>(w) && w->isVisible())
			return w;
	return static_cast<QWidget *>(obs_frontend_get_main_window());
}

QString plainNotes(const QString &markdown)
{
	QString t = markdown;
	t.remove("**").remove('`');
	t.replace(QRegularExpression("(^|\\n)#+ *"), "\\1");
	return t.trimmed();
}
} // namespace

void OpenMixWindow::connectUpdatePrompts()
{
	static bool connected = false;
	if (connected)
		return;
	connected = true;

	/* a download finished: offer to restart now (later if OBS is busy with a show) */
	static std::function<void()> askRestart;
	askRestart = []() {
		auto *u = UPDATER;
		if (u->state() != UpdateManager::State::Ready)
			return;
		if (UpdateManager::outputsActive() || QApplication::activeModalWidget()) {
			QTimer::singleShot(15000, u, []() { askRestart(); });
			return;
		}
		QMessageBox box(updatePromptParent());
		box.setIcon(QMessageBox::Information);
		box.setWindowTitle("Tallyfox Update Ready");
		box.setText(QStringLiteral("Tallyfox Studio %1 is downloaded and ready to install.").arg(u->latestVersion()));
		box.setInformativeText(
			u->installsAtStart()
				? "Restart OBS to install it. As OBS starts again, a progress bar shows the install, "
				  "then OBS carries on loading with the new version.\n\nChoose Later to keep working: "
				  "it installs the next time you start OBS."
				: "It installs when OBS closes. Restart OBS now to install it and start again.");
		if (!u->releaseNotes().isEmpty())
			box.setDetailedText(QStringLiteral("What's new in %1\n\n%2")
						    .arg(u->latestVersion(), plainNotes(u->releaseNotes())));
		QPushButton *restart = box.addButton("Restart OBS Now", QMessageBox::AcceptRole);
		box.addButton("Later", QMessageBox::RejectRole);
		box.setDefaultButton(restart);
		QTimer::singleShot(0, &box, [&box]() {
			box.raise();
			box.activateWindow();
		});
		box.exec();
		if (box.clickedButton() == restart) {
			QString why;
			if (!u->restartNow(&why))
				QMessageBox::information(updatePromptParent(), "Tallyfox Updates", why);
		}
	};
	QObject::connect(UPDATER, &UpdateManager::readyToInstall, UPDATER,
			 []() { QTimer::singleShot(0, UPDATER, []() { askRestart(); }); });

	/* after a restart: how the install went */
	QObject::connect(UPDATER, &UpdateManager::installReported, UPDATER, []() {
		auto *u = UPDATER;
		const UpdateManager::InstallResult r = u->takeInstallResult();
		if (!r.known)
			return;
		QMessageBox box(updatePromptParent());
		box.setWindowTitle("Tallyfox Updates");
		QPushButton *notes = nullptr, *again = nullptr, *onClose = nullptr, *discard = nullptr;
		const QString page = !r.page.isEmpty()
					     ? r.page
					     : QStringLiteral("https://github.com/balzer45/Tallyfox-Studio/releases/tag/%1")
						       .arg(r.version);
		if (r.ok) {
			box.setIconPixmap(QIcon::fromTheme("dialog-ok").pixmap(48, 48));
			if (box.iconPixmap().isNull())
				box.setIcon(QMessageBox::Information);
			box.setText(QStringLiteral("✓ Tallyfox Studio %1 was installed successfully.").arg(r.version));
			box.setInformativeText(r.from.isEmpty() ? QStringLiteral("It's running now.")
								: QStringLiteral("It's running now (updated from %1).").arg(r.from));
			if (!r.notes.isEmpty())
				box.setDetailedText(QStringLiteral("What's new in %1\n\n%2").arg(r.version, plainNotes(r.notes)));
			notes = box.addButton("What's New…", QMessageBox::HelpRole);
			box.addButton(QMessageBox::Ok);
		} else {
			box.setIcon(QMessageBox::Warning);
			box.setText(QStringLiteral("Tallyfox Studio %1 couldn't be installed.").arg(r.version));
			const bool staged = u->state() == UpdateManager::State::Ready && u->latestVersion() == r.version;
			box.setInformativeText(r.error + (staged ? "\n\nYou are still on " + u->currentVersion() +
										   ". The download is kept, so you can try again."
								 : QString()));
			if (staged) {
				again = box.addButton("Try Again (Restart OBS)", QMessageBox::AcceptRole);
				onClose = box.addButton("Install When OBS Closes", QMessageBox::RejectRole);
				discard = box.addButton("Don't Install", QMessageBox::DestructiveRole);
			} else {
				notes = box.addButton("Download Page…", QMessageBox::HelpRole);
				box.addButton(QMessageBox::Ok);
			}
		}
		/* on top of whatever window opened while OBS started */
		box.setWindowModality(Qt::ApplicationModal);
		QTimer::singleShot(0, &box, [&box]() {
			box.raise();
			box.activateWindow();
		});
		box.exec();
		QAbstractButton *b = box.clickedButton();
		if (b && b == notes) {
			QDesktopServices::openUrl(QUrl(page));
		} else if (b && b == again) {
			QString why;
			if (!u->tryAgainAtStart(&why))
				QMessageBox::information(updatePromptParent(), "Tallyfox Updates", why);
		} else if (b && b == onClose) {
			u->installWhenClosing();
		} else if (b && b == discard) {
			u->dontInstall();
		}
	});
}

QWidget *OpenMixWindow::buildTransitionPanel()
{
	auto *panel = new QWidget(this);
	auto *h = new QHBoxLayout(panel);
	h->setContentsMargins(0, 0, 0, 0);
	h->setSpacing(4);

	/* the buttons scroll when the row is short, so they never get cut off and don't stop
	 * the row shrinking */
	auto *scroll = new QScrollArea(panel);
	scroll->setObjectName("switchScroll");
	scroll->setFrameShape(QFrame::NoFrame);
	scroll->setWidgetResizable(true);
	scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
	scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
	scroll->setMinimumHeight(60);
	m_switchScroll = scroll;
	auto *list = new QWidget(scroll);
	list->setObjectName("switchList");
	list->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(list, &QWidget::customContextMenuRequested, this,
		[this, list](const QPoint &p) { showSwitcherButtonsMenu(list->mapToGlobal(p)); });
	auto *col = new QVBoxLayout(list);
	col->setContentsMargins(0, 0, 2, 0);
	col->setSpacing(4);

	auto *quick = new QPushButton("Quick Play", list);
	quick->setObjectName("quickPlay");
	quick->setToolTip("Transition 1 from the preview input");
	connect(quick, &QPushButton::clicked, this, []() { ENGINE->transition(0); });
	col->addWidget(quick);
	m_switchItem["quick"] = quick;

	auto *cut = new QPushButton("CUT", list);
	cut->setObjectName("cutBtn");
	connect(cut, &QPushButton::clicked, this, []() { ENGINE->cut(); });
	col->addWidget(cut);
	m_switchItem["cut"] = cut;

	for (int i = 0; i < kTransitionButtons; i++) {
		auto *rowW = new QWidget(list);
		auto *row = new QHBoxLayout(rowW);
		row->setContentsMargins(0, 0, 0, 0);
		row->setSpacing(2);
		m_transBtn[i] = new QPushButton(rowW);
		m_transBtn[i]->setObjectName("transBtn");
		m_transBtn[i]->setFocusPolicy(Qt::NoFocus);
		connect(m_transBtn[i], &QPushButton::clicked, this, [i]() { ENGINE->transition(i); });
		m_transMenuBtn[i] = new QToolButton(rowW);
		m_transMenuBtn[i]->setText("▾");
		m_transMenuBtn[i]->setPopupMode(QToolButton::InstantPopup);
		auto *menu = new QMenu(m_transMenuBtn[i]);
		connect(menu, &QMenu::aboutToShow, this, [menu, i]() {
			menu->clear();
			QString cur = ENGINE->transitionSlot(i).type;
			for (auto &t : OpenMixEngine::availableTransitions()) {
				QAction *a = menu->addAction(t.second, [i, id = t.first]() {
					ENGINE->setTransitionEffect(i, id);
				});
				a->setCheckable(true);
				a->setChecked(t.first == cur);
			}
			menu->addSeparator();
			menu->addAction("Effect Properties (stinger file, colour…)…",
					[i]() { ENGINE->openTransitionProperties(i); });
		});
		m_transMenuBtn[i]->setMenu(menu);
		m_transDur[i] = new QSpinBox(rowW);
		m_transDur[i]->setRange(0, 60000);
		m_transDur[i]->setSingleStep(100);
		m_transDur[i]->setSuffix(" ms");
		m_transDur[i]->setFixedWidth(78);
		/* the wheel scrolls the panel; it only changes the duration once the box has focus */
		m_transDur[i]->setFocusPolicy(Qt::StrongFocus);
		m_transDur[i]->installEventFilter(this);
		connect(m_transDur[i], &QSpinBox::valueChanged, this, [i](int ms) {
			if (ENGINE->transitionSlot(i).durationMs != ms)
				ENGINE->setTransitionDuration(i, ms);
		});
		row->addWidget(m_transBtn[i], 1);
		row->addWidget(m_transMenuBtn[i]);
		row->addWidget(m_transDur[i]);
		col->addWidget(rowW);
		m_switchItem[QStringLiteral("t%1").arg(i + 1)] = rowW;
	}

	m_ftb = new QPushButton("FTB", list);
	m_ftb->setObjectName("ftbBtn");
	m_ftb->setCheckable(true);
	m_ftb->setToolTip("Fade to black");
	connect(m_ftb, &QPushButton::clicked, this, [this]() {
		ENGINE->fadeToBlack();
		m_ftb->setChecked(ENGINE->isFadedToBlack());
	});
	col->addWidget(m_ftb);
	m_switchItem["ftb"] = m_ftb;

	/* the overlay channels: OVERLAY + All Off, then one button per channel */
	{
		auto *hdrW = new QWidget(list);
		auto *hdr = new QHBoxLayout(hdrW);
		hdr->setContentsMargins(0, 4, 0, 0);
		hdr->setSpacing(4);
		auto *ovLabel = new QLabel("OVERLAY", hdrW);
		ovLabel->setStyleSheet("color:#9aa1ab;font-weight:600;");
		auto *allOff = new QPushButton("All Off", hdrW);
		allOff->setObjectName("ovBtn");
		allOff->setFocusPolicy(Qt::NoFocus);
		allOff->setToolTip("Take every overlay channel out");
		connect(allOff, &QPushButton::clicked, this, []() { ENGINE->overlayAllOff(); });
		hdr->addWidget(ovLabel, 1);
		hdr->addWidget(allOff);
		col->addWidget(hdrW);
		m_switchItem["ovl"] = hdrW;
	}
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		m_ovBtn[ch] = new QPushButton(QString::number(ch + 1), list);
		m_ovBtn[ch]->setObjectName("ovBtn");
		m_ovBtn[ch]->setFocusPolicy(Qt::NoFocus);
		m_ovBtn[ch]->setMinimumWidth(1); /* long input names are shortened, not widening the panel */
		m_ovBtn[ch]->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
		m_ovBtn[ch]->setToolTip("Click: bring the last input used on this overlay back in (the preview input "
					"if it has none yet), or take it out. Right-click: put the preview input on it, "
					"and settings.");
		m_ovBtn[ch]->setContextMenuPolicy(Qt::CustomContextMenu);
		connect(m_ovBtn[ch], &QPushButton::clicked, this, [ch]() {
			ENGINE->overlayToggle(ch, QString()); /* on/off with the channel's own input */
		});
		connect(m_ovBtn[ch], &QPushButton::customContextMenuRequested, this,
			[this, ch](const QPoint &p) { showOverlayMenu(ch, m_ovBtn[ch]->mapToGlobal(p)); });
		SettingsGear::attach(m_ovBtn[ch]);
		col->addWidget(m_ovBtn[ch]);
		m_switchItem[QStringLiteral("ov%1").arg(ch + 1)] = m_ovBtn[ch];
	}

	auto *choose = new QToolButton(list);
	choose->setText("Choose buttons…");
	choose->setObjectName("chooseBtns");
	choose->setToolTip("Pick which buttons show here (also: right-click an empty spot)");
	choose->setFocusPolicy(Qt::NoFocus);
	connect(choose, &QToolButton::clicked, this,
		[this, choose]() { showSwitcherButtonsMenu(choose->mapToGlobal(QPoint(0, choose->height()))); });
	col->addWidget(choose, 0, Qt::AlignHCenter);
	col->addStretch(1);
	scroll->setWidget(list);

	m_tbar = new QSlider(Qt::Vertical, panel);
	m_tbar->setObjectName("tbar");
	m_tbar->setRange(0, 1000);
	m_tbar->setInvertedAppearance(true);
	m_tbar->setToolTip("T-bar (manual transition 1)");
	m_tbar->setMinimumHeight(40);
	connect(m_tbar, &QSlider::valueChanged, this, &OpenMixWindow::onTBar);
	m_switchItem["tbar"] = m_tbar;

	h->addWidget(scroll, 1);
	h->addWidget(m_tbar);
	panel->setFixedWidth(240 + scroll->verticalScrollBar()->sizeHint().width());
	applySwitcherButtons();
	return panel;
}

bool OpenMixWindow::switcherShows(const QString &id) const
{
	static const QRegularExpression sep(QStringLiteral("\\s*,\\s*"));
	return !OpenMixSettings::get().switcherHidden.split(sep, Qt::SkipEmptyParts).contains(id);
}

void OpenMixWindow::applySwitcherButtons()
{
	for (auto it = m_switchItem.cbegin(); it != m_switchItem.cend(); ++it) {
		bool show = switcherShows(it.key());
		if (it.key().startsWith("ov") && it.key() != "ovl")
			show = show && it.key().mid(2).toInt() <= ENGINE->overlayChannelCount();
		/* setVisible(true) on a widget whose parent isn't shown yet would make it a window */
		if (it.value()->isVisibleTo(it.value()->parentWidget()) != show)
			it.value()->setVisible(show);
	}
}

/* keeps a menu open while its checkable rows (and rows marked keepMenuOpen) are clicked or
 * chosen with Enter / Space, so several can be changed in one go; other rows close it as usual */
class StayOpenMenu : public QObject {
public:
	using QObject::QObject;

protected:
	bool eventFilter(QObject *obj, QEvent *e) override
	{
		auto *menu = qobject_cast<QMenu *>(obj);
		if (!menu)
			return false;
		QAction *a = nullptr;
		if (e->type() == QEvent::MouseButtonRelease)
			a = menu->actionAt(static_cast<QMouseEvent *>(e)->position().toPoint());
		else if (e->type() == QEvent::KeyPress) {
			const int k = static_cast<QKeyEvent *>(e)->key();
			if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Space)
				a = menu->activeAction();
		}
		if (a && a->isEnabled() && (a->isCheckable() || a->property("keepMenuOpen").toBool())) {
			a->trigger(); /* toggles a checkable row */
			return true;
		}
		return false;
	}
};

void OpenMixWindow::showSwitcherButtonsMenu(const QPoint &globalPos)
{
	QMenu m;
	m.installEventFilter(new StayOpenMenu(&m));
	m.addSection("Buttons between Preview and Output");
	auto add = [&](QMenu *menu, const QString &id, const QString &text) {
		QAction *a = menu->addAction(text);
		a->setCheckable(true);
		a->setChecked(switcherShows(id));
		connect(a, &QAction::toggled, this, [this, id](bool on) {
			static const QRegularExpression sep(QStringLiteral("\\s*,\\s*"));
			QStringList hidden = OpenMixSettings::get().switcherHidden.split(sep, Qt::SkipEmptyParts);
			hidden.removeAll(id);
			if (!on)
				hidden.append(id);
			OpenMixSettings::get().switcherHidden = hidden.join(',');
			OpenMixSettings::get().save();
			applySwitcherButtons();
		});
	};
	add(&m, "quick", "Quick Play");
	add(&m, "cut", "CUT");
	for (int i = 0; i < kTransitionButtons; i++)
		add(&m, QStringLiteral("t%1").arg(i + 1),
		    QStringLiteral("Transition %1 (%2)")
			    .arg(i + 1)
			    .arg(OpenMixEngine::transitionDisplayName(ENGINE->transitionSlot(i).type)));
	add(&m, "ftb", "FTB (fade to black)");
	add(&m, "tbar", "T-bar");
	m.addSeparator();
	add(&m, "ovl", "OVERLAY heading and All Off");
	for (int ch = 0; ch < ENGINE->overlayChannelCount(); ch++)
		add(&m, QStringLiteral("ov%1").arg(ch + 1), QStringLiteral("Overlay %1").arg(ch + 1));
	m.addSeparator();
	QAction *all = m.addAction("Show all");
	all->setProperty("keepMenuOpen", true);
	connect(all, &QAction::triggered, this, [&m]() {
		for (QAction *a : m.actions())
			if (a->isCheckable())
				a->setChecked(true); /* each row applies itself */
	});
	m.addAction("OK"); /* closes the menu: every change is already applied */
	m.exec(globalPos);
}

void OpenMixWindow::showOverlayMenu(int ch, const QPoint &globalPos)
{
	QMenu m;
	OverlayChannel &o = ENGINE->overlay(ch);
	if (Input *pv = ENGINE->inputByKey(ENGINE->previewKey())) {
		QAction *a = m.addAction(QStringLiteral("Put preview on it (%1  %2)")
						 .arg(ENGINE->indexOf(pv->key) + 1)
						 .arg(pv->title),
					 [ch, key = pv->key]() { ENGINE->overlayIn(ch, key); });
		a->setEnabled(o.inputKey != pv->key);
		m.addSeparator();
	}
	QMenu *eff = m.addMenu("Effect");
	for (auto &t : OpenMixEngine::availableTransitions()) {
		QAction *a = eff->addAction(t.second, [ch, id = t.first]() {
			ENGINE->setOverlayEffect(ch, id, ENGINE->overlay(ch).durationMs);
		});
		a->setCheckable(true);
		a->setChecked(t.first == o.type);
	}
	m.addAction(QStringLiteral("Duration (%1 ms)…").arg(o.durationMs), [this, ch]() {
		bool ok = false;
		int ms = QInputDialog::getInt(this, "Overlay duration", "Milliseconds:",
					      ENGINE->overlay(ch).durationMs, 0, 60000, 50, &ok);
		if (ok)
			ENGINE->setOverlayEffect(ch, ENGINE->overlay(ch).type, ms);
	});
	QMenu *pos = m.addMenu(o.pip ? "Position: PIP" : "Position: Fullscreen");
	{
		QAction *a = pos->addAction("Fullscreen", [ch]() { ENGINE->setOverlayFullscreen(ch); });
		a->setCheckable(true);
		a->setChecked(!o.pip);
		pos->addSeparator();
		for (int i = 0; i < kOverlayPresetCount; i++) {
			const OverlayPreset &pr = kOverlayPresets[i];
			QAction *b = pos->addAction(QString("PIP - ") + pr.name, [ch, i]() {
				const OverlayPreset &q = kOverlayPresets[i];
				ENGINE->setOverlayPosition(ch, true, q.x, q.y, q.w, q.h);
			});
			b->setCheckable(true);
			b->setChecked(o.pip && qFuzzyCompare(o.x + 1, pr.x + 1) && qFuzzyCompare(o.y + 1, pr.y + 1) &&
				      qFuzzyCompare(o.w + 1, pr.w + 1) && qFuzzyCompare(o.h + 1, pr.h + 1));
		}
		pos->addSeparator();
		pos->addAction("Custom PIP box…", [this, ch]() { editOverlayPosition(ch); });
	}
	m.addAction("Take out", [ch]() { ENGINE->overlayOut(ch); });
	m.exec(globalPos);
}

void OpenMixWindow::onTBar(int value)
{
	if (m_tbarUpdating)
		return;
	double pos = value / 1000.0;
	if (m_tbarInverted)
		pos = 1.0 - pos;
	m_tbarUpdating = true;
	ENGINE->setTBar(pos);
	if (pos >= 1.0) /* completed: the bar stays put, next move goes the other way */
		m_tbarInverted = !m_tbarInverted;
	m_tbarUpdating = false;
}

static QIcon recordedFileIcon();

QWidget *OpenMixWindow::buildBottomBar()
{
	auto *bar = new QWidget(this);
	auto *h = new QHBoxLayout(bar);
	h->setContentsMargins(0, 0, 0, 0);
	h->setSpacing(6);
	auto mk = [&](const QString &t) {
		auto *b = new QPushButton(t, bar);
		b->setObjectName("barBtn");
		b->setFocusPolicy(Qt::NoFocus);
		h->addWidget(b);
		return b;
	};
	/* undo / redo: edits to the show, never switching (see undo.hpp) */
	m_undoBtn = mk("↶");
	m_redoBtn = mk("↷");
	for (QPushButton *b : {m_undoBtn, m_redoBtn}) {
		b->setFixedWidth(30);
		b->setStyleSheet("font-size:15px;font-weight:700;padding:0;min-width:30px;max-width:30px;");
	}
	connect(m_undoBtn, &QPushButton::clicked, this, [this]() { runUndo(false); });
	connect(m_redoBtn, &QPushButton::clicked, this, [this]() { runUndo(true); });
	connect(Undo::notifier(), &Undo::Notifier::changed, this, &OpenMixWindow::refreshUndo);
	refreshUndo();
	QPushButton *add = mk("Add Input");
	connect(add, &QPushButton::clicked, this, &OpenMixWindow::showAddInput);
	m_recBtn = mk("Record");
	m_recBtn->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_recBtn, &QPushButton::clicked, this, [this]() {
		const FunctionResult r = FUNCTIONS.execute("StartStopRecording");
		if (!r.ok && !r.message.isEmpty())
			QMessageBox::warning(this, "Record", "Could not start the recording:\n" + r.message);
		refreshStatus();
	});
	connect(m_recBtn, &QPushButton::customContextMenuRequested, this, [this]() {
		RecordSettingsDialog dlg(this);
		dlg.exec();
		refreshStatus();
	});
	SettingsGear::attach(m_recBtn);
	m_recFileBtn = new QToolButton(m_recBtn);
	m_recFileBtn->setObjectName("recFileBtn");
	/* its own sheet: the gear pads the Record button's text with a padding-left that would
	 * otherwise reach this little button too and squeeze its icon out of sight */
	m_recFileBtn->setStyleSheet(QStringLiteral("QToolButton{background:transparent;border:none;padding:0;}"
						   "QToolButton:hover{background:rgba(255,255,255,40);"
						   "border-radius:3px;}"));
	m_recFileBtn->setFocusPolicy(Qt::NoFocus);
	m_recFileBtn->setCursor(Qt::PointingHandCursor);
	m_recFileBtn->setIcon(recordedFileIcon());
	m_recFileBtn->setIconSize(QSize(14, 16));
	m_recFileBtn->setFixedSize(20, 22);
	m_recFileBtn->setContextMenuPolicy(Qt::CustomContextMenu);
	m_recFileBtn->hide();
	connect(m_recFileBtn, &QToolButton::clicked, this, [this]() {
		const QString dir = QFileInfo(m_recLastFile).absolutePath();
		if (!QFileInfo(dir).isDir() || !QDesktopServices::openUrl(QUrl::fromLocalFile(dir)))
			QMessageBox::warning(this, "Recordings", "Could not open the folder:\n" + dir);
	});
	connect(m_recFileBtn, &QToolButton::customContextMenuRequested, this, [this](const QPoint &p) {
		QMenu m;
		m.addAction("Open the folder", m_recFileBtn, &QToolButton::click);
		QAction *play = m.addAction("Play the file", [this]() {
			QDesktopServices::openUrl(QUrl::fromLocalFile(m_recLastFile));
		});
		play->setEnabled(QFileInfo::exists(m_recLastFile));
		m.addAction("Copy the file's path",
			    [this]() { QGuiApplication::clipboard()->setText(QDir::toNativeSeparators(m_recLastFile)); });
		m.addSeparator();
		m.addAction("Hide this icon", [this]() { m_recFileBtn->hide(); });
		m.exec(m_recFileBtn->mapToGlobal(p));
	});
	m_recBtn->installEventFilter(this);
	buildRecNameBox();
	m_extBtn = mk("External");
	m_extBtn->setToolTip("Start/stop the external outputs: SDI / HDMI (Blackmagic), screens and NDI. "
			     "Right-click to configure. Streams are on the Stream button.");
	m_extBtn->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_extBtn, &QPushButton::clicked, this, []() { FUNCTIONS.execute("StartStopExternal"); });
	connect(m_extBtn, &QPushButton::customContextMenuRequested, this, &OpenMixWindow::showOutputs);
	SettingsGear::attach(m_extBtn);
	m_multiBtn = mk("MultiCorder");
	m_multiBtn->setToolTip("Record everything ticked in MultiCorder at once, each to its own file in one "
			       "folder: Program and other pictures, outputs, inputs on their own (isolated "
			       "audio). The gear chooses what it records, where and how.");
	m_multiBtn->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_multiBtn, &QPushButton::clicked, this, []() { FUNCTIONS.execute("StartStopMultiCorder"); });
	connect(m_multiBtn, &QPushButton::customContextMenuRequested, this, [this]() {
		MultiCorderDialog dlg(this);
		dlg.exec();
		refreshStatus();
	});
	SettingsGear::attach(m_multiBtn);
	m_streamBtn = mk("Stream");
	m_streamBtn->setToolTip("Start/stop every stream (RTMP / SRT / RIST, and OBS's own stream when ticked). "
				"Right-click to add and configure the streams.");
	m_streamBtn->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(m_streamBtn, &QPushButton::clicked, this, [this]() {
		const FunctionResult r = FUNCTIONS.execute("StartStopStreaming");
		if (!r.ok && !r.message.contains("already starting"))
			QMessageBox::warning(this, "Stream", r.message);
	});
	connect(m_streamBtn, &QPushButton::customContextMenuRequested, this, &OpenMixWindow::showStreams);
	SettingsGear::attach(m_streamBtn);
	m_vcamBtn = mk("Virtual Cam");
	connect(m_vcamBtn, &QPushButton::clicked, this, []() {
		obs_frontend_virtualcam_active() ? obs_frontend_stop_virtualcam() : obs_frontend_start_virtualcam();
	});
	QPushButton *mv = mk("Multiview");
	connect(mv, &QPushButton::clicked, this, [this]() { openProjector("multiview", -1); });
	QPushButton *mon = mk("Monitor");
	mon->setToolTip("Monitor wall: every mix, overlay channel, output and input at once, with "
			"audio meters and headphone listen. Right-click for more walls.");
	mon->setContextMenuPolicy(Qt::CustomContextMenu);
	connect(mon, &QPushButton::clicked, this, []() {
		FUNCTIONS.execute("OpenMonitor");
	});
	connect(mon, &QPushButton::customContextMenuRequested, this, [mon](const QPoint &p) {
		QMenu m;
		m.addAction("New monitor wall (window)", []() { MONITORS->open(-1); });
		QList<QScreen *> screens = QGuiApplication::screens();
		for (int i = 0; i < screens.size(); i++)
			m.addAction(QStringLiteral("New monitor wall, fullscreen on screen %1 (%2)")
					    .arg(i + 1)
					    .arg(screens[i]->name()),
				    [i]() { MONITORS->open(i); });
		m.addSeparator();
		m.addAction("Headphones off", []() { AUDIOMON->off(); });
		m.exec(mon->mapToGlobal(p));
	});
	SettingsGear::attach(mon);
	QPushButton *trig = mk("Triggers");
	connect(trig, &QPushButton::clicked, this, &OpenMixWindow::showTriggers);
	QPushButton *settings = mk("Settings");
	connect(settings, &QPushButton::clicked, this, &OpenMixWindow::showSettings);
	m_lateSound = new QPushButton(bar);
	m_lateSound->setObjectName("barBtn");
	m_lateSound->setFocusPolicy(Qt::NoFocus);
	m_lateSound->setStyleSheet("color:#1b1d21;background:#f2c46d;font-weight:700;padding:0 8px;");
	m_lateSound->hide();
	connect(m_lateSound, &QPushButton::clicked, this, &OpenMixWindow::explainLateSound);
	h->addWidget(m_lateSound);
	m_stats = new QLabel(bar);
	m_stats->setStyleSheet("color:#9aa1ab;font-family:monospace;");
	/* gives way to the clock when the production timers need the room */
	m_stats->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	m_stats->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
	h->addWidget(m_stats, 1);
	m_clock = new ClickLabel(bar);
	m_clock->setTextFormat(Qt::RichText);
	m_clock->setCursor(Qt::PointingHandCursor);
	m_clock->setToolTip("Production clock: click for the show timer, target and segment timer");
	m_clock->setStyleSheet("font-weight:600;font-size:14px;padding:0 6px;");
	connect(m_clock, &ClickLabel::clicked, this, [this]() { ProductionClockWindow::open(this); });
	h->addWidget(m_clock);
	return bar;
}

void OpenMixWindow::rebuildInputs()
{
	auto *flow = static_cast<FlowLayout *>(m_inputContainer->layout());
	/* keep the input bar where it was scrolled to (moving or adding inputs rebuilds it) */
	QScrollBar *sb = m_inputScroll->verticalScrollBar();
	const int scrollPos = sb->value();
	if (scrollPos > 0) {
		/* the bar shrinks while the tiles are replaced; put it back once it's long enough */
		auto conn = std::make_shared<QMetaObject::Connection>();
		*conn = connect(sb, &QScrollBar::rangeChanged, this, [sb, scrollPos, conn](int, int max) {
			if (max >= scrollPos) {
				sb->setValue(scrollPos);
				QObject::disconnect(*conn);
			}
		});
		QTimer::singleShot(250, this, [sb, scrollPos, conn]() {
			if (QObject::disconnect(*conn))
				sb->setValue(scrollPos);
		});
	}
	/* keep the tiles and strips of inputs that are still there (building them all again took
	 * seconds with many inputs, and froze the window each time one was added, removed or
	 * moved); only an input that is new, or shows another source now, gets a new one */
	QHash<QString, InputTile *> oldTiles;
	for (auto *t : m_tiles) {
		flow->removeWidget(t);
		oldTiles.insert(t->key(), t);
	}
	m_tiles.clear();
	QHash<QString, MixerStrip *> oldStrips;
	for (auto *st : m_strips) {
		m_mixerLayout->removeWidget(st);
		oldStrips.insert(st->key(), st);
	}
	m_strips.clear();
	auto retire = [](QWidget *w) {
		/* hidden now, deleted later (a tile may be mid-drag, or a dialog's event loop may be
		 * running, which holds the deletion back) */
		w->hide();
		w->deleteLater();
	};

	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		InputTile *tile = oldTiles.take(in->key);
		if (tile && !tile->builtFor(in->source)) {
			retire(tile);
			tile = nullptr;
		}
		if (tile) {
			tile->refresh(); /* its number may have changed */
		} else {
			tile = new InputTile(in->key, m_inputContainer);
			connect(tile, &InputTile::settingsRequested, this, &OpenMixWindow::showInputSettings);
		}
		flow->addWidget(tile);
		m_tiles.append(tile);
		MixerStrip *strip = oldStrips.take(in->key);
		const bool hasAudio = (obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO) &&
				      (!in->hideInMixer || m_showHiddenStrips);
		if (strip && (!hasAudio || !strip->builtFor(in->source))) {
			retire(strip);
			strip = nullptr;
		}
		if (hasAudio) {
			if (strip)
				strip->refresh();
			else {
				strip = new MixerStrip(in->key, m_mixerContainer);
				connect(strip, &MixerStrip::settingsRequested, this, &OpenMixWindow::showInputSettings);
			}
			m_mixerLayout->insertWidget(m_mixerLayout->count() - 1, strip);
			m_strips.append(strip);
		}
	}
	for (auto *t : std::as_const(oldTiles))
		retire(t);
	for (auto *st : std::as_const(oldStrips))
		retire(st);
	layoutMixerStrips();
	layoutTiles();
	refreshTally();
	refreshHiddenChip();
}

/* "3 hidden": inputs hidden from the mixer (still heard when live); click to show them */
void OpenMixWindow::refreshHiddenChip()
{
	if (!m_hiddenBtn)
		return;
	int hidden = 0, live = 0;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!in->hideInMixer || !(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
			continue;
		hidden++;
		if (ENGINE->isAudible(in->key))
			live++;
	}
	if (hidden == 0 && m_showHiddenStrips) {
		QSignalBlocker b(m_hiddenBtn);
		m_hiddenBtn->setChecked(false);
		m_showHiddenStrips = false;
	}
	m_hiddenBtn->setVisible(hidden > 0);
	const QString t = (m_showHiddenStrips ? QStringLiteral("%1 hidden: shown") : QStringLiteral("%1 hidden")).arg(hidden) +
			  (live ? QStringLiteral("  ·  %1 live").arg(live) : QString());
	if (m_hiddenBtn->text() != t)
		m_hiddenBtn->setText(t);
	m_hiddenBtn->setToolTip(
		QStringLiteral("Inputs hidden from the mixer (Input Settings, or right-click a strip). They are still "
			       "heard when live%1. Click to show them here (dashed) for a moment.")
			.arg(live ? QStringLiteral(": %1 is live now").arg(live) : QString()));
	setProp(m_hiddenBtn, "live", live > 0);
}

/* the mixer in its own window, or back beside the inputs */
void OpenMixWindow::setMixerPoppedOut(bool out)
{
	if (!m_mixerPane || out == (m_mixerWindow != nullptr))
		return;
	if (out) {
		auto *w = new QWidget(this, Qt::Window);
		w->setObjectName("omRoot");
		w->setWindowTitle("Audio Mixer - Tallyfox Studio");
		w->setAttribute(Qt::WA_DeleteOnClose);
		/* the main window's look (it is not a child of it now) */
		w->setStyleSheet(styleSheet());
		auto *l = new QVBoxLayout(w);
		l->setContentsMargins(0, 0, 0, 0);
		l->addWidget(m_mixerPane);
		m_mixerPane->show();
		m_mixerWindow = w;
		if (!OpenMixSettings::get().mixerWindowGeometry.isEmpty())
			w->restoreGeometry(OpenMixSettings::get().mixerWindowGeometry);
		else
			w->resize(std::max(900, m_mixerPane->width() * 2), std::max(520, m_mixerPane->height()));
		w->installEventFilter(this); /* closing it docks the mixer (before the window goes) */
		w->show();
		m_mixerPopBtn->setText("⧈ Dock");
		m_mixerPopBtn->setToolTip("Put the mixer back in the main window");
	} else {
		QWidget *w = m_mixerWindow;
		m_mixerWindow = nullptr;
		if (w) {
			OpenMixSettings::get().mixerWindowGeometry = w->saveGeometry();
			w->removeEventFilter(this);
		}
		m_mixerSplit->addWidget(m_mixerPane);
		m_mixerPane->show();
		if (w)
			w->close();
		m_mixerPopBtn->setText("⧉ Pop out");
		m_mixerPopBtn->setToolTip("Open the mixer in its own window (more room for the strips). Close that "
					  "window to put it back.");
		m_mixerSplit->setSizes({1200, 400});
	}
	OpenMixSettings::get().mixerPoppedOut = out;
	OpenMixSettings::get().save();
	QTimer::singleShot(0, this, [this]() { layoutMixerStrips(); });
}

void OpenMixWindow::refreshTally()
{
	m_preview->setSource(ENGINE->isInitialized() ? ENGINE->previewSource() : nullptr);
	m_program->setSource(ENGINE->isInitialized() ? ENGINE->masterSource() : nullptr);
	Input *pv = ENGINE->inputByKey(ENGINE->previewKey());
	Input *pg = ENGINE->inputByKey(ENGINE->programKey());
	m_previewLabel->setText(pv ? QStringLiteral("PREVIEW   %1  %2").arg(ENGINE->indexOf(pv->key) + 1).arg(pv->title)
				   : QStringLiteral("PREVIEW"));
	m_programLabel->setText(pg ? QStringLiteral("OUTPUT   %1  %2").arg(ENGINE->indexOf(pg->key) + 1).arg(pg->title)
				   : QStringLiteral("OUTPUT"));
	for (auto *t : m_tiles)
		t->refreshTally();
	refreshOutputMedia();
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		Input *in = ENGINE->inputByKey(ENGINE->overlay(ch).inputKey);
		Input *last = in ? nullptr : ENGINE->inputByKey(ENGINE->overlay(ch).lastInputKey);
		/* off: show which input a click brings back */
		const QString text = in     ? QStringLiteral("%1: %2").arg(ch + 1).arg(in->title)
				     : last ? QStringLiteral("%1 (%2)").arg(ch + 1).arg(last->title)
					    : QString::number(ch + 1);
		if (m_ovBtn[ch]->text() != text)
			m_ovBtn[ch]->setText(text);
		setProp(m_ovBtn[ch], "active", in != nullptr);
	}
	applySwitcherButtons(); /* the channel count can change */
	m_ftb->setChecked(ENGINE->isFadedToBlack());
}

void OpenMixWindow::editOverlayPosition(int ch)
{
	OverlayPositionDialog dlg(ch, this);
	dlg.exec();
}

void OpenMixWindow::refreshTransitions()
{
	for (int i = 0; i < kTransitionButtons; i++) {
		TransitionSlot &t = ENGINE->transitionSlot(i);
		m_transBtn[i]->setText(OpenMixEngine::transitionDisplayName(t.type));
		m_transDur[i]->blockSignals(true);
		m_transDur[i]->setValue(t.durationMs);
		m_transDur[i]->blockSignals(false);
	}
	for (auto *t : m_tiles)
		t->refresh();
	refreshTally();
}

/* a small page with a folded corner, drawn so it looks the same on every system */
static QIcon recordedFileIcon()
{
	QIcon icon;
	for (qreal dpr : {1.0, 2.0}) {
		QPixmap pm(QSize(14, 16) * dpr);
		pm.setDevicePixelRatio(dpr);
		pm.fill(Qt::transparent);
		QPainter p(&pm);
		p.setRenderHint(QPainter::Antialiasing);
		QPainterPath page;
		page.moveTo(2.5, 1.5);
		page.lineTo(8.5, 1.5);
		page.lineTo(12.5, 5.5);
		page.lineTo(12.5, 14.5);
		page.lineTo(2.5, 14.5);
		page.closeSubpath();
		p.setPen(QPen(QColor(0xc9, 0xce, 0xd6), 1.2));
		p.setBrush(QColor(0x3a, 0x3f, 0x47));
		p.drawPath(page);
		QPainterPath fold;
		fold.moveTo(8.5, 1.5);
		fold.lineTo(8.5, 5.5);
		fold.lineTo(12.5, 5.5);
		p.setBrush(Qt::NoBrush);
		p.drawPath(fold);
		p.setPen(QPen(QColor(0x9a, 0xa1, 0xab), 1.0));
		p.drawLine(QPointF(4.5, 8.5), QPointF(10.5, 8.5));
		p.drawLine(QPointF(4.5, 11), QPointF(10.5, 11));
		p.end();
		icon.addPixmap(pm);
	}
	return icon;
}

void OpenMixWindow::placeRecFileBtn()
{
	if (!m_recFileBtn)
		return;
	m_recFileBtn->move(m_recBtn->width() - m_recFileBtn->width() - 4,
			   (m_recBtn->height() - m_recFileBtn->height()) / 2);
}

/* the recording just ended: the file icon drops into the button (once, a short animation) */
void OpenMixWindow::showRecordedFile()
{
	if (!m_recFileBtn)
		return;
	m_recFileBtn->setToolTip(QStringLiteral("Recorded: %1\nClick to open the recordings folder. "
						"Right-click for more.")
					 .arg(QFileInfo(m_recLastFile).fileName()));
	placeRecFileBtn();
	const QPoint end = m_recFileBtn->pos();
	auto *effect = new QGraphicsOpacityEffect(m_recFileBtn);
	m_recFileBtn->setGraphicsEffect(effect);
	m_recFileBtn->move(end.x(), end.y() - 14);
	m_recFileBtn->show();
	auto *group = new QParallelAnimationGroup(m_recFileBtn);
	auto *move = new QPropertyAnimation(m_recFileBtn, "pos", group);
	move->setDuration(420);
	move->setStartValue(QPoint(end.x(), end.y() - 14));
	move->setEndValue(end);
	move->setEasingCurve(QEasingCurve::OutBack);
	auto *fade = new QPropertyAnimation(effect, "opacity", group);
	fade->setDuration(300);
	fade->setStartValue(0.0);
	fade->setEndValue(1.0);
	group->addAnimation(move);
	group->addAnimation(fade);
	/* the effect goes once the icon has landed: nothing extra stays in the button's drawing */
	connect(group, &QAbstractAnimation::finished, m_recFileBtn, [this]() {
		m_recFileBtn->setGraphicsEffect(nullptr);
		placeRecFileBtn();
	});
	group->start(QAbstractAnimation::DeleteWhenStopped);
}

void OpenMixWindow::buildRecNameBox()
{
	m_recNameBox = new QFrame(this);
	m_recNameBox->setObjectName("recNameBox");
	auto *v = new QVBoxLayout(m_recNameBox);
	v->setContentsMargins(8, 4, 4, 7);
	v->setSpacing(3);
	auto *top = new QHBoxLayout;
	top->setSpacing(6);
	/* "Recording to", or once a new name is typed, when that name is given */
	m_recNameHint = new QLabel(m_recNameBox);
	m_recNameHint->setObjectName("recNameCaption");
	auto *close = new QToolButton(m_recNameBox);
	close->setObjectName("recNameClose");
	close->setText(QStringLiteral("✕"));
	close->setFocusPolicy(Qt::NoFocus);
	close->setCursor(Qt::PointingHandCursor);
	close->setToolTip("Hide this box until the next recording (a name you typed is still used)");
	top->addWidget(m_recNameHint, 1);
	top->addWidget(close);
	auto *row = new QHBoxLayout;
	row->setSpacing(4);
	row->setContentsMargins(0, 0, 4, 0);
	m_recName = new QLineEdit(m_recNameBox);
	m_recName->setObjectName("recName");
	m_recName->setMaxLength(150);
	/* characters no file name may hold can't be typed */
	m_recName->setValidator(
		new QRegularExpressionValidator(QRegularExpression(QStringLiteral("[^\\\\/:*?\"<>|]*")), m_recName));
	m_recName->setToolTip("The file being recorded. Type a new name to rename it: the file gets the new "
			      "name the moment the recording stops (same folder and format; \" (2)\" is added if "
			      "that name is taken).\nEnter: done. Esc: back to the original name.");
	m_recNameExt = new QLabel(m_recNameBox);
	m_recNameExt->setObjectName("recNameExt");
	row->addWidget(m_recName, 1);
	row->addWidget(m_recNameExt);
	v->addLayout(top);
	v->addLayout(row);
	m_recNameBox->hide();
	m_recName->installEventFilter(this);

	connect(m_recName, &QLineEdit::textEdited, this, [this](const QString &text) {
		const QString t = text.trimmed();
		const QString base = QFileInfo(m_recNameFile).completeBaseName();
		OUTPUTS->setRecordButtonName(t.isEmpty() || t == base ? QString() : t);
		updateRecNameBox();
	});
	connect(m_recName, &QLineEdit::returnPressed, this, [this]() {
		if (m_recName->text().trimmed().isEmpty())
			revertRecName();
		m_recName->clearFocus();
	});
	connect(close, &QToolButton::clicked, this, [this]() {
		m_recNameDismissed = m_recNameFile;
		m_recName->clearFocus();
		m_recNameBox->hide();
	});
	/* the file icon in the Record button opens the file under its new name */
	connect(OUTPUTS, &ExternalOutputManager::recordingRenamed, this, [this](const QString &from, const QString &to) {
		if (m_recLastFile != from)
			return;
		m_recLastFile = to;
		if (m_recFileBtn)
			m_recFileBtn->setToolTip(QStringLiteral("Recorded: %1\nClick to open the recordings folder. "
								"Right-click for more.")
							 .arg(QFileInfo(to).fileName()));
	});
}

void OpenMixWindow::revertRecName()
{
	OUTPUTS->setRecordButtonName(QString());
	m_recName->setText(QFileInfo(m_recNameFile).completeBaseName());
	m_recName->clearFocus();
	updateRecNameBox();
}

void OpenMixWindow::placeRecNameBox()
{
	if (!m_recNameBox || !m_recBtn || !m_recNameBox->isVisible())
		return;
	const QPoint at = m_recBtn->mapTo(this, QPoint(0, 0));
	const int w = std::max(300, m_recBtn->width());
	m_recNameBox->setFixedWidth(w);
	m_recNameBox->adjustSize();
	const int x = std::clamp(at.x(), 4, std::max(4, width() - w - 4));
	const QPoint pos(x, at.y() - m_recNameBox->height() - 6);
	if (m_recNameBox->pos() != pos)
		m_recNameBox->move(pos);
	m_recNameBox->raise();
}

/* shown while the Record button records a file (not a stream URL, not after ✕ for this file) */
void OpenMixWindow::updateRecNameBox()
{
	if (!m_recNameBox)
		return;
	const QString file = OUTPUTS->recordButtonActive() ? OUTPUTS->recordButtonFile() : QString();
	if (file.isEmpty() || file.contains("://")) {
		if (m_recNameBox->isVisible()) {
			m_recName->clearFocus();
			m_recNameBox->hide();
		}
		m_recNameFile.clear();
		m_recNameDismissed.clear();
		return;
	}
	const QFileInfo fi(file);
	const QString base = fi.completeBaseName();
	if (file != m_recNameFile) { /* a new file (or the recording carried on in one after a problem) */
		m_recNameFile = file;
		m_recNameExt->setText(fi.suffix().isEmpty() ? QString() : "." + fi.suffix());
	}
	const QString pending = OUTPUTS->recordButtonName();
	if (!m_recName->hasFocus()) {
		const QString want = pending.isEmpty() ? base : pending;
		if (m_recName->text() != want)
			m_recName->setText(want);
	}
	const bool renamed = !pending.isEmpty() && pending != base;
	if (m_recName->property("renamed").toBool() != renamed) {
		m_recName->setProperty("renamed", renamed);
		m_recName->style()->unpolish(m_recName);
		m_recName->style()->polish(m_recName);
	}
	m_recNameHint->setText(renamed ? QStringLiteral("<span style='color:#e5484d'>●</span> "
							 "<span style='color:#fcd34d'>Gets this name when it stops</span>")
				       : QStringLiteral("<span style='color:#e5484d'>●</span> Recording to"));
	m_recNameHint->setToolTip(renamed ? QStringLiteral("Recording to %1 now; renamed to %2%3 when it stops")
						    .arg(fi.fileName(), pending, m_recNameExt->text())
					  : QString());
	if (m_recNameDismissed == file)
		return;
	if (m_recNameBox->isVisible()) {
		placeRecNameBox();
		return;
	}
	/* pops up out of the Record button */
	m_recNameBox->show();
	placeRecNameBox();
	const QPoint end = m_recNameBox->pos();
	auto *effect = new QGraphicsOpacityEffect(m_recNameBox);
	m_recNameBox->setGraphicsEffect(effect);
	auto *group = new QParallelAnimationGroup(m_recNameBox);
	auto *move = new QPropertyAnimation(m_recNameBox, "pos", group);
	move->setDuration(220);
	move->setStartValue(end + QPoint(0, 12));
	move->setEndValue(end);
	move->setEasingCurve(QEasingCurve::OutCubic);
	auto *fade = new QPropertyAnimation(effect, "opacity", group);
	fade->setDuration(180);
	fade->setStartValue(0.0);
	fade->setEndValue(1.0);
	group->addAnimation(move);
	group->addAnimation(fade);
	connect(group, &QAbstractAnimation::finished, m_recNameBox, [this]() {
		m_recNameBox->setGraphicsEffect(nullptr);
		placeRecNameBox();
	});
	group->start(QAbstractAnimation::DeleteWhenStopped);
}

void OpenMixWindow::refreshStatus()
{
	{
		const bool recActive = OUTPUTS->recordButtonActive();
		if (recActive) {
			const QString f = OUTPUTS->recordButtonFile();
			if (!f.isEmpty())
				m_recLastFile = f;
			if (!m_recWasActive && m_recFileBtn)
				m_recFileBtn->hide(); /* a new recording: the icon comes back when it ends */
		} else if (m_recWasActive && !m_recLastFile.isEmpty() && !m_recLastFile.contains("://")) {
			showRecordedFile();
		}
		m_recWasActive = recActive;
		updateRecNameBox();
	}
	setProp(m_recBtn, "active", OUTPUTS->recordButtonActive());
	{
		/* a recording that was cut off or stopped by itself shows on its button, not only in the log */
		const QString problem = OUTPUTS->recordButtonProblem();
		setProp(m_recBtn, "warn", !problem.isEmpty());
		const QString text = problem.isEmpty() ? QStringLiteral("Record") : QStringLiteral("⚠ Record");
		if (m_recBtn->text() != text)
			m_recBtn->setText(text);
		QString tip = QStringLiteral("Record: %1\nRight-click for the recording settings and to choose "
					     "the output it records")
				      .arg(OUTPUTS->recordTargetLabel());
		if (!problem.isEmpty())
			tip = "⚠ " + problem + "\n\n" + tip;
		if (m_recBtn->toolTip() != tip)
			m_recBtn->setToolTip(tip);
	}
	setProp(m_streamBtn, "active", OUTPUTS->streamButtonActive());
	setProp(m_vcamBtn, "active", obs_frontend_virtualcam_active());
	setProp(m_extBtn, "active", OUTPUTS->anyActive(ExternalOutputManager::Group::External));
	if (m_multiBtn) {
		setProp(m_multiBtn, "active", OUTPUTS->multiCorderActive());
		const QString problem = OUTPUTS->multiCorderProblem();
		setProp(m_multiBtn, "warn", !problem.isEmpty());
		const QString text = problem.isEmpty() ? QStringLiteral("MultiCorder") : QStringLiteral("⚠ MultiCorder");
		if (m_multiBtn->text() != text)
			m_multiBtn->setText(text);
		QString tip = QStringLiteral("Record everything ticked in MultiCorder at once, each to its own file in "
					     "one folder: Program and other pictures, outputs, inputs on their own "
					     "(isolated audio). The gear chooses what it records, where and how.");
		if (!problem.isEmpty())
			tip = "⚠ " + problem + "\n\n" + tip;
		if (m_multiBtn->toolTip() != tip)
			m_multiBtn->setToolTip(tip);
	}
	int n = 0, active = 0, sn = 0, sActive = 0;
	for (int i = 0; i < OUTPUTS->count(); i++) {
		ExternalOutput *o = OUTPUTS->at(i);
		const bool on = OUTPUTS->isActive(o->id);
		if (ExternalOutputManager::inGroup(o, ExternalOutputManager::Group::Stream)) {
			sn++;
			sActive += on;
		} else if (ExternalOutputManager::inGroup(o, ExternalOutputManager::Group::External)) {
			n++;
			active += on;
		}
	}
	if (OUTPUTS->streamUsesObs()) {
		sn++;
		sActive += obs_frontend_streaming_active();
	}
	m_extBtn->setText(n ? QStringLiteral("External %1/%2").arg(active).arg(n) : QStringLiteral("External"));
	const QString st = sn > 1 ? QStringLiteral("Stream %1/%2").arg(sActive).arg(sn) : QStringLiteral("Stream");
	if (m_streamBtn->text() != st)
		m_streamBtn->setText(st);
}

void OpenMixWindow::refreshListen()
{
	for (int b = 0; b < kAudioBuses; b++)
		if (m_busHp[b])
			m_busHp[b]->setChecked(AUDIOMON->isListening(QStringLiteral("bus:%1").arg(b)));
	for (auto *s : m_strips)
		s->refreshListen();
}

/* ------------------------------------------------------------------ */
/* drag and drop: move inputs in the input bar, drop files to add them */

static QStringList localFiles(const QMimeData *m)
{
	QStringList out;
	if (!m || !m->hasUrls())
		return out;
	for (const QUrl &u : m->urls())
		if (u.isLocalFile() && !u.toLocalFile().isEmpty())
			out << u.toLocalFile();
	return out;
}

int OpenMixWindow::dropIndexAt(const QPoint &windowPos, QRect *marker) const
{
	QWidget *vp = m_inputScroll->viewport();
	if (!vp->rect().contains(vp->mapFrom(this, windowPos)))
		return -1;
	const QPoint p = m_inputContainer->mapFrom(this, windowPos);
	const int n = (int)m_tiles.size();
	/* tiles flow left to right, top to bottom: the first tile this point is before */
	int idx = n;
	for (int i = 0; i < n; i++) {
		const QRect g = m_tiles[i]->geometry();
		if (p.y() < g.top() || (p.y() <= g.bottom() + 3 && p.x() < g.center().x())) {
			idx = i;
			break;
		}
	}
	if (marker) {
		if (n == 0) {
			*marker = QRect(6, 6, 4, 120);
		} else if (idx > 0 && (idx == n || p.y() <= m_tiles[idx - 1]->geometry().bottom() + 3)) {
			const QRect g = m_tiles[idx - 1]->geometry(); /* after the previous tile, same row */
			*marker = QRect(g.right() + 1, g.top(), 4, g.height());
		} else {
			const QRect g = m_tiles[idx]->geometry();
			*marker = QRect(g.left() - 5, g.top(), 4, g.height());
		}
	}
	return idx;
}

void OpenMixWindow::dragEnterEvent(QDragEnterEvent *e)
{
	if (e->mimeData()->hasFormat(kInputMime) || !localFiles(e->mimeData()).isEmpty())
		e->acceptProposedAction();
	else
		e->ignore();
}

void OpenMixWindow::dragMoveEvent(QDragMoveEvent *e)
{
	const QPoint pos = e->position().toPoint();
	const bool internal = e->mimeData()->hasFormat(kInputMime);
	QRect marker;
	const int idx = dropIndexAt(pos, &marker);
	if (!m_dropMarker) {
		m_dropMarker = new QWidget(m_inputContainer);
		m_dropMarker->setAttribute(Qt::WA_TransparentForMouseEvents);
		m_dropMarker->setStyleSheet("background:#3b82f6;border-radius:2px;");
	}
	if (m_dropMarker->parentWidget() != m_inputContainer)
		m_dropMarker->setParent(m_inputContainer);
	if (idx >= 0) {
		m_dropMarker->setGeometry(marker);
		m_dropMarker->show();
		m_dropMarker->raise();
		/* scroll the input bar when dragging near its top or bottom edge */
		QWidget *vp = m_inputScroll->viewport();
		const int y = vp->mapFrom(this, pos).y();
		QScrollBar *sb = m_inputScroll->verticalScrollBar();
		if (y < 30)
			sb->setValue(sb->value() - 20);
		else if (y > vp->height() - 30)
			sb->setValue(sb->value() + 20);
	} else {
		m_dropMarker->hide();
	}
	/* an input can only go somewhere in the input bar; files can be dropped anywhere */
	if (internal && idx < 0)
		e->ignore();
	else
		e->acceptProposedAction();
}

void OpenMixWindow::dragLeaveEvent(QDragLeaveEvent *e)
{
	if (m_dropMarker)
		m_dropMarker->hide();
	e->accept();
}

void OpenMixWindow::dropEvent(QDropEvent *e)
{
	if (m_dropMarker)
		m_dropMarker->hide();
	const int idx = dropIndexAt(e->position().toPoint());
	if (e->mimeData()->hasFormat(kInputMime)) {
		if (idx < 0) {
			e->ignore();
			return;
		}
		const QString key = QString::fromUtf8(e->mimeData()->data(kInputMime));
		e->acceptProposedAction();
		/* after the drag has finished: moving rebuilds the tiles, the dragged one included */
		QTimer::singleShot(0, this, [key, idx]() {
			const int from = ENGINE->indexOf(key);
			if (from < 0)
				return;
			ENGINE->moveInput(key, idx > from ? idx - 1 : idx);
		});
		return;
	}
	const QStringList files = localFiles(e->mimeData());
	if (files.isEmpty()) {
		e->ignore();
		return;
	}
	e->acceptProposedAction();
	QTimer::singleShot(0, this, [this, files, idx]() { addInputsFromFiles(files, idx); });
}

void OpenMixWindow::addInputsFromFiles(const QStringList &paths, int insertAt)
{
	if (paths.size() > 20 &&
	    QMessageBox::question(this, "Add Inputs",
				  QStringLiteral("Add %1 files as %1 inputs?").arg(paths.size())) != QMessageBox::Yes)
		return;
	const MediaFiles::Result r = MediaFiles::addPaths(paths, insertAt);
	if (!r.keys.isEmpty()) {
		statusBar()->showMessage(r.keys.size() == 1 ? QStringLiteral("Added 1 input")
							    : QStringLiteral("Added %1 inputs").arg(r.keys.size()),
					 5000);
	}
	if (!r.skipped.isEmpty()) {
		QMessageBox box(QMessageBox::Information, "Add Inputs",
				r.keys.isEmpty() ? "Nothing could be added." : "Some files weren't added.",
				QMessageBox::Ok, this);
		box.setInformativeText(
			"Inputs are made from pictures (PNG, JPEG, GIF, WebP, BMP, TGA, PSD), videos (MP4, MOV, "
			"MKV, WebM, AVI, MXF…), music (MP3, WAV, AAC, M4A, FLAC…), web pages (HTML), text files "
			"and folders (pictures become a slideshow).");
		box.setDetailedText(r.skipped.join('\n'));
		box.exec();
	}
	if (!r.projects.isEmpty())
		Projects::openProject(this, r.projects.first());
}

/* Media controls under the Output display, one row for each media input that is on
 * air: the program input, media in its layers, then media on the overlay channels. */
void OpenMixWindow::refreshOutputMedia()
{
	if (!m_pgMedia)
		return;
	QStringList keys;
	auto add = [&keys](const QString &key) {
		if (key.isEmpty() || keys.contains(key) || keys.size() >= 4)
			return;
		if (isMediaInput(ENGINE->inputByKey(key)))
			keys << key;
	};
	if (ENGINE->isInitialized()) {
		if (Input *pg = ENGINE->inputByKey(ENGINE->programKey())) {
			add(pg->key);
			for (const InputLayer &l : pg->layers)
				if (l.enabled)
					add(l.inputKey);
		}
		for (int ch = 0; ch < ENGINE->overlayChannelCount(); ch++)
			add(ENGINE->overlay(ch).inputKey);
	}
	auto *lay = static_cast<QVBoxLayout *>(m_pgMedia->layout());
	while (m_pgTransports.size() < keys.size()) {
		auto *t = new MediaTransport(keys[m_pgTransports.size()], true, m_pgMedia);
		lay->addWidget(t);
		m_pgTransports.append(t);
	}
	for (int i = 0; i < m_pgTransports.size(); i++) {
		MediaTransport *t = m_pgTransports[i];
		bool used = i < keys.size();
		if (used) {
			if (t->key() == keys[i])
				t->refresh(); /* name, loop or playlist may have changed */
			else
				t->setKey(keys[i]);
		}
		t->setVisible(used);
	}
	m_pgMedia->setVisible(!keys.isEmpty());
}

void OpenMixWindow::tick()
{
	for (auto *m : m_busMeters)
		if (m)
			m->tick();
	for (auto *s : m_strips)
		s->tick();
	++m_tickCount;
	if (m_tickCount % 3 == 0) { /* bus peak numbers, 10x a second */
		if (m_busPeak[0] && m_masterMeter)
			showPeak(m_busPeak[0], m_masterMeter);
		for (int b = 1; b < kAudioBuses; b++)
			if (m_busPeak[b] && m_busMeters[b])
				showPeak(m_busPeak[b], m_busMeters[b], 0);
		for (int b = 0; b < kAudioBuses; b++)
			if (m_busMute[b] && m_busMeters[b])
				setSpeaker(m_busMute[b],
					   ENGINE->busMuted(b) ? 2 : m_busMeters[b]->peakReadout() > -60.0f ? 1 : 0,
					   m_busMuteState[b]);
	}
	if (m_tickCount % 15 == 0)
		refreshHiddenChip(); /* "1 live" follows the switching */
	if (m_tickCount % 6 == 0) { /* media position / play state, 5x a second */
		for (auto *t : m_tiles)
			t->refreshMedia();
		for (auto *s : m_strips)
			s->refreshMedia();
		for (auto *t : m_pgTransports)
			if (t->isVisible())
				t->tick();
	}
	if (m_tickCount % 10 == 0) {
		refreshStatus();
		double fps = obs_get_active_fps();
		double renderMs = obs_get_average_frame_time_ns() / 1000000.0;
		uint32_t lagged = obs_get_lagged_frames(), total = obs_get_total_frames();
		m_stats->setText(QStringLiteral("FPS %1  Render %2 ms  Dropped %3/%4")
					 .arg(fps, 0, 'f', 2)
					 .arg(renderMs, 0, 'f', 2)
					 .arg(lagged)
					 .arg(total));
		/* OBS's audio buffering grew past what a live show can live with (and it stays until
		 * OBS restarts): say so, with the way out */
		const int lateMs = GlobalAudio::lowLatencyRunning() ? 0 : GlobalAudio::bufferingMs();
		if (lateMs >= 150) {
			const QString t = QStringLiteral("⚠ Sound %1 ms late").arg(lateMs);
			if (m_lateSound->text() != t) {
				m_lateSound->setText(t);
				m_lateSound->setToolTip("OBS is holding the sound back so a late source can catch up. "
							"Click for why, and the fix.");
			}
			m_lateSound->setVisible(true);
		} else if (m_lateSound->isVisible())
			m_lateSound->hide();
		const QString clk = ProductionClockWindow::statusText();
		if (m_clock->text() != clk)
			m_clock->setText(clk);
	}
}

void OpenMixWindow::explainLateSound()
{
	const int ms = GlobalAudio::bufferingMs();
	const QString src = GlobalAudio::bufferingSource();
	QMessageBox box(this);
	box.setIcon(QMessageBox::Warning);
	box.setWindowTitle("Sound is running late");
	box.setText(QStringLiteral("Everything heard after the mix is %1 ms behind the picture.").arg(ms));
	box.setInformativeText(
		QStringLiteral(
			"%1 was late with its sound, so OBS held all the sound back to wait for it. OBS keeps "
			"that delay until it restarts: the Master and bus meters, headphones listening to a bus, "
			"the stream and recordings all run %2 ms behind (the input meters don't, so they look "
			"early). Media sources do this most when they are cut to and away from quickly or start "
			"new files.\n\nLow-latency audio keeps OBS's sound buffer fixed and small, so a late "
			"source drops a moment of its own sound instead of delaying everything. It takes effect "
			"when OBS restarts.")
			.arg(src.isEmpty() ? QStringLiteral("A source") : QStringLiteral("'%1'").arg(src))
			.arg(ms));
	QPushButton *fix = GlobalAudio::lowLatencySaved()
				   ? nullptr
				   : box.addButton("Turn on low-latency audio", QMessageBox::AcceptRole);
	box.addButton(fix ? "Not now" : "Close", QMessageBox::RejectRole);
	if (!fix)
		box.setInformativeText(box.informativeText() +
				       "\n\nLow-latency audio is already on for the next start: restart OBS.");
	box.exec();
	if (fix && box.clickedButton() == fix) {
		GlobalAudio::setLowLatencySaved(true);
		QMessageBox::information(this, "Low-latency audio",
					 "Low-latency audio is on. Restart OBS (between shows) for it to take effect; "
					 "until then the sound stays this late.");
	}
}

void OpenMixWindow::openProjector(const QString &feed, int screen)
{
	auto *p = new ProjectorWindow(feed, screen, nullptr);
	m_projectors.append(p);
}

/* ---- dialogs ---- */

void OpenMixWindow::showAddInput()
{
	AddInputDialog dlg(this);
	dlg.exec();
}

void OpenMixWindow::showInputSettings(const QString &key, int page)
{
	auto *dlg = new InputSettingsDialog(key, this, page);
	dlg->setAttribute(Qt::WA_DeleteOnClose);
	dlg->show();
}

void OpenMixWindow::showOutputs()
{
	OutputsDialog dlg(ExternalOutputManager::Group::External, this);
	dlg.exec();
	refreshStatus();
}

void OpenMixWindow::showStreams()
{
	OutputsDialog dlg(ExternalOutputManager::Group::Stream, this);
	dlg.exec();
	refreshStatus();
}

void OpenMixWindow::showTriggers()
{
	TriggersDialog dlg(this);
	dlg.exec();
}

void OpenMixWindow::showShortcuts()
{
	ShortcutsDialog dlg(this);
	dlg.exec();
}

void OpenMixWindow::showSettings()
{
	SettingsDialog dlg(this);
	dlg.exec();
	refreshTally();
	for (auto *t : m_tiles)
		t->refresh();
}

void OpenMixWindow::showFunctionReference()
{
	FunctionReferenceDialog dlg(this);
	dlg.exec();
}

static constexpr int kStripMin = 72, kStripMax = 150;

void OpenMixWindow::resizeEvent(QResizeEvent *ev)
{
	QMainWindow::resizeEvent(ev);
	placeRecNameBox();
	if (m_scaleTimer)
		m_scaleTimer->start();
}

/* the main window's text grows once it is bigger than about 1440 x 860 (up to 1.6x) */
void OpenMixWindow::applyWindowScale()
{
	const QSize sz = size();
	double s = std::min(sz.width() / 1440.0, sz.height() / 860.0);
	s = std::floor(std::clamp(s, 1.0, 1.6) * 10.0 + 0.001) / 10.0;
	if (std::abs(s - m_scale) < 0.001)
		return;
	/* never let bigger text make the window grow: step back until it fits */
	for (;;) {
		setWindowScale(s);
		if (s <= 1.0)
			break;
		const QSize m = minimumSizeHint();
		if (m.width() <= sz.width() && m.height() <= sz.height())
			break;
		s = std::round((s - 0.1) * 10.0) / 10.0;
	}
	if (size() != sz && !(windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)))
		resize(sz);
}

void OpenMixWindow::setWindowScale(double s)
{
	if (std::abs(s - m_scale) < 0.001)
		return;
	m_scale = s;
	TextScale::setContainerScale(this, s,
				     TextScale::scaleCss(QString::fromUtf8(kStyle), s) +
					     TextScale::faderCss((int)std::lround(16 * s)));
	layoutMixerStrips();
}

/* tiles grow (text and all) while every input still fits in the input area, up to 2x */
void OpenMixWindow::layoutTiles()
{
	if (!m_inputScroll || m_tiles.isEmpty())
		return;
	const int frame = 2 * m_inputScroll->frameWidth();
	const int W = m_inputScroll->width() - frame - m_inputScroll->verticalScrollBar()->sizeHint().width() - 8;
	const int H = m_inputScroll->height() - frame - 8;
	constexpr int gap = 6;
	QVector<double> unitH; /* each tile's height at scale 1 */
	for (auto *t : m_tiles)
		unitH.append(t->sizeHint().height() / std::max(0.1, TextScale::scaleOf(t)));
	double best = 1.0;
	for (int step = 20; step > 10; step--) {
		const double k = step / 10.0;
		const int w = (int)std::lround(220 * k);
		const int cols = std::max(1, (W + gap) / (w + gap));
		double total = 0;
		for (int i = 0; i < unitH.size(); i += cols) {
			double row = 0;
			for (int j = i; j < std::min(i + cols, (int)unitH.size()); j++)
				row = std::max(row, unitH[j] * k);
			total += row + gap;
		}
		if (total - gap <= H) {
			best = k;
			break;
		}
	}
	for (auto *t : m_tiles)
		t->setTileScale(best);
}

/* Ctrl+Z here (Cmd+Z on a Mac) and in the popped-out mixer. A text box that has the focus
 * undoes its own typing first; a shortcut of the operator's own on these keys wins. */
bool OpenMixWindow::undoKey(QKeyEvent *ev)
{
	const QKeyCombination k = ev->keyCombination();
	const bool redoShift = k == QKeyCombination(Qt::ControlModifier | Qt::ShiftModifier, Qt::Key_Z);
	if (ev->matches(QKeySequence::Undo)) {
		runUndo(false);
		return true;
	}
	if (ev->matches(QKeySequence::Redo) || redoShift) {
		runUndo(true);
		return true;
	}
	return false;
}

void OpenMixWindow::keyPressEvent(QKeyEvent *ev)
{
	if (!undoKey(ev))
		QMainWindow::keyPressEvent(ev);
}

void OpenMixWindow::runUndo(bool redo)
{
	const QString what = redo ? Undo::redoText() : Undo::undoText();
	const bool done = redo ? Undo::redo() : Undo::undo();
	QPushButton *b = redo ? m_redoBtn : m_undoBtn;
	/* says what changed, by the button (the change may be in a part of the window not looked at) */
	if (b && b->isVisible())
		QToolTip::showText(b->mapToGlobal(QPoint(0, -b->height() - 8)),
				   done ? QStringLiteral("%1: %2").arg(redo ? "Redone" : "Undone", what)
					: QStringLiteral("Nothing to %1").arg(redo ? "redo" : "undo"),
				   b, QRect(), 2500);
}

void OpenMixWindow::refreshUndo()
{
	if (!m_undoBtn)
		return;
#ifdef __APPLE__
	const QString mod = QStringLiteral("⌘");
#else
	const QString mod = QStringLiteral("Ctrl+");
#endif
	m_undoBtn->setEnabled(Undo::canUndo());
	m_redoBtn->setEnabled(Undo::canRedo());
	m_undoBtn->setToolTip(Undo::canUndo() ? QStringLiteral("Undo %1 (%2Z)").arg(Undo::undoText(), mod)
					      : QStringLiteral("Undo (%1Z): edits to inputs, layers, the mixer and "
							       "triggers. Cuts and overlays are not undone.")
							.arg(mod));
	m_redoBtn->setToolTip(Undo::canRedo() ? QStringLiteral("Redo %1 (%2Shift+Z)").arg(Undo::redoText(), mod)
					      : QStringLiteral("Redo (%1Shift+Z)").arg(mod));
}

bool OpenMixWindow::eventFilter(QObject *obj, QEvent *ev)
{
	if (m_mixerScroll && obj == m_mixerScroll->viewport() && ev->type() == QEvent::Resize)
		layoutMixerStrips();
	else if (obj == m_mixerWindow && ev->type() == QEvent::KeyPress) {
		if (undoKey(static_cast<QKeyEvent *>(ev)))
			return true;
	}
	else if (obj == m_mixerWindow && ev->type() == QEvent::Close) {
		ev->ignore();
		QTimer::singleShot(0, this, [this]() { setMixerPoppedOut(false); });
		return true;
	}
	else if (obj == m_inputScroll && ev->type() == QEvent::Resize)
		layoutTiles();
	else if (obj == m_recBtn && ev->type() == QEvent::Resize) {
		placeRecFileBtn();
		placeRecNameBox();
	} else if (obj == m_recBtn && ev->type() == QEvent::Move)
		placeRecNameBox();
	else if (obj == m_recName && ev->type() == QEvent::ShortcutOverride) {
		/* Enter and Esc belong to the name box, not to a shortcut on those keys (a Cut on Enter) */
		const int k = static_cast<QKeyEvent *>(ev)->key();
		if (k == Qt::Key_Return || k == Qt::Key_Enter || k == Qt::Key_Escape) {
			ev->accept();
			return true;
		}
	} else if (obj == m_recName && ev->type() == QEvent::KeyPress &&
		   static_cast<QKeyEvent *>(ev)->key() == Qt::Key_Escape) {
		revertRecName();
		return true;
	} else if (obj == m_recName && ev->type() == QEvent::FocusOut) {
		if (m_recName->text().trimmed().isEmpty())
			revertRecName();
	}
	else if (ev->type() == QEvent::Wheel && m_switchScroll && qobject_cast<QSpinBox *>(obj) &&
		 !static_cast<QWidget *>(obj)->hasFocus()) {
		/* a transition's duration box under the pointer: scroll the panel instead */
		QCoreApplication::sendEvent(m_switchScroll->verticalScrollBar(), ev);
		return true;
	}
	return QMainWindow::eventFilter(obj, ev);
}

/* share the mixer's width among the input strips: wider strips when there's room, narrower
 * (down to kStripMin) to fit more inputs before it scrolls */
void OpenMixWindow::layoutMixerStrips()
{
	if (!m_mixerScroll || m_strips.isEmpty())
		return;
	const int spacing = m_mixerLayout->spacing();
	/* from the scroll area's own width (as if its scroll bar showed), so taller strips
	 * bringing up the scroll bar can't change the width they get */
	int avail = m_mixerScroll->width() - 2 * m_mixerScroll->frameWidth() -
		    m_mixerScroll->verticalScrollBar()->sizeHint().width() - 8; /* container margins */
	for (int i = 0; i < m_mixerLayout->count(); i++) {
		QWidget *w = m_mixerLayout->itemAt(i)->widget();
		if (w && !w->isHidden() && !qobject_cast<MixerStrip *>(w))
			avail -= w->sizeHint().width() + spacing;
	}
	const int n = (int)m_strips.size();
	const int w = std::clamp(avail / n - spacing, kStripMin, kStripMax);
	bool media = false;
	for (auto *s : m_strips)
		media |= s->isMedia();
	for (auto *s : m_strips) {
		s->setStripWidth(w);
		s->setMediaRoom(media);
	}
	alignMixerFaders();
}

/* Master's and the buses' heads and feet as tall as the input strips', so every fader and
 * meter starts and ends at the same height */
void OpenMixWindow::alignMixerFaders()
{
	if (m_alignQueued)
		return;
	m_alignQueued = true;
	QTimer::singleShot(0, this, [this]() { /* once the strips have their new size and text */
		m_alignQueued = false;
		int head = 0, foot = 0;
		for (auto *s : m_strips) {
			head = std::max(head, s->headHeight());
			foot = std::max(foot, s->footHeight());
		}
		if (m_masterHead)
			m_masterHead->setFixedHeight(head ? head : m_masterHead->sizeHint().height());
		if (m_busHead)
			m_busHead->setFixedHeight(head ? head : m_busHead->sizeHint().height());
		for (QWidget *f : m_busFoot)
			if (f)
				f->setMinimumHeight(foot);
	});
}

void OpenMixWindow::refreshBusColumns()
{
	if (!m_busFrame)
		return;
	uint32_t used = 0;
	for (int i = 0; i < ENGINE->inputCount(); i++)
		if (Input *in = ENGINE->inputAt(i))
			used |= in->audioBuses;
	for (uint32_t ch = 1; ch <= 6; ch++) { /* OBS's Desktop Audio and Mic/Aux */
		OBSSourceAutoRelease g = obs_get_output_source(ch);
		if (!g || !(obs_source_get_output_flags(g) & OBS_SOURCE_AUDIO) || obs_source_muted(g))
			continue;
		/* OBS puts these on all six tracks by default: count them only once their tracks
		 * were chosen */
		const uint32_t m = obs_source_get_audio_mixers(g) & kAllAudioBuses;
		if (m != kAllAudioBuses)
			used |= m;
	}
	used |= OUTPUTS->busesInUse();
	for (int b = 1; b < kAudioBuses; b++)
		if (AUDIOMON->isListening(QStringLiteral("bus:%1").arg(b)) || ENGINE->busMuted(b) ||
		    std::lround(ENGINE->busVolume(b)) != 100)
			used |= 1u << b; /* changed by hand: keep its controls in reach */
	used &= kAllAudioBuses & ~1u;
	if (used == m_shownBuses)
		return;
	m_shownBuses = used;
	for (int b = 1; b < kAudioBuses; b++)
		m_busCol[b]->setVisible(used & (1u << b));
	m_busFrame->setVisible(used != 0);
	/* the frame's new width is known once its layout has run */
	if (!m_layoutQueued) {
		m_layoutQueued = true;
		QTimer::singleShot(0, this, [this]() {
			m_layoutQueued = false;
			layoutMixerStrips();
		});
	}
}

void OpenMixWindow::refreshBusLevels()
{
	for (int b = 0; b < kAudioBuses; b++) {
		if (QSlider *f = m_busFader[b]) {
			const int v = (int)std::lround(ENGINE->busVolume(b));
			if (f->value() != v) {
				QSignalBlocker block(f);
				f->setValue(v);
			}
			f->setToolTip(QStringLiteral("%1 fader: %2 dB (scales every input sent to it)")
					      .arg(OpenMixEngine::busLongName(b), dbText(faderDb(v))));
		}
		if (QPushButton *m = m_busMute[b])
			if (m->isChecked() != ENGINE->busMuted(b))
				m->setChecked(ENGINE->busMuted(b));
	}
}
