/*
 * Tallyfox Studio - monitor wall (see monitor-window.hpp)
 */
#include "monitor-window.hpp"
#include "screen-cover.hpp"
#include "main-window.hpp"
#include "obs-display.hpp"
#include "../audio-monitor.hpp"
#include "../engine.hpp"
#include "../outputs.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>
#include <util/platform.h>

#include <QCheckBox>
#include <QCloseEvent>
#include <QComboBox>
#include <QFile>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QMenu>
#include <QPushButton>
#include <QScreen>
#include <QSet>
#include <QSlider>
#include <QToolButton>
#include <QVBoxLayout>
#include <algorithm>
#include <cmath>

static const char *kMonitorStyle = R"CSS(
QWidget { background:#17181b; color:#e6e8eb; font-size:12px; }
QFrame#monTile { background:#0d0e10; border:2px solid #2a2d33; border-radius:3px; }
QLabel#tileName { font-weight:600; padding:1px 4px; background:transparent; }
QLabel#tileStatus { padding:1px 4px; border-radius:2px; font-weight:700; font-size:11px; }
QToolButton { background:#24272c; border:1px solid #34373d; border-radius:3px; padding:2px 6px; }
QToolButton:hover { background:#2e3238; }
QToolButton:checked { background:#c98a12; color:#111; border-color:#e0a530; }
QPushButton { background:#24272c; border:1px solid #34373d; border-radius:3px; padding:3px 10px; }
QPushButton:hover { background:#2e3238; }
QComboBox { background:#24272c; border:1px solid #34373d; border-radius:3px; padding:2px 6px; }
QLabel#hearing { font-weight:600; color:#f0b43c; padding:0 6px; }
QWidget#monToolbar, QWidget#monAudio { background:#1d1f23; }
)CSS";

static QString monitorConfigPath()
{
	char *p = obs_module_config_path("monitors.json");
	QString s = QString::fromUtf8(p);
	bfree(p);
	return s;
}

/* ------------------------------------------------------------------ */
/* MonitorTile                                                        */

static void tileMeterCallback(void *param, const float magnitude[MAX_AUDIO_CHANNELS],
			      const float peak[MAX_AUDIO_CHANNELS], const float[MAX_AUDIO_CHANNELS])
{
	auto *lv = static_cast<AudioLevels *>(param);
	lv->peakL = peak[0];
	lv->peakR = peak[1];
	lv->magL = magnitude[0];
	lv->magR = magnitude[1];
}

MonitorTile::MonitorTile(const QString &mixId, QWidget *parent)
	: QFrame(parent),
	  m_mixId(mixId),
	  m_ownLevels(std::make_shared<AudioLevels>())
{
	setObjectName("monTile");
	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(2, 2, 2, 2);
	v->setSpacing(2);

	auto *head = new QHBoxLayout();
	head->setSpacing(4);
	m_name = new QLabel(this);
	m_name->setObjectName("tileName");
	m_name->setMinimumWidth(20);
	m_name->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
	m_status = new QLabel(this);
	m_status->setObjectName("tileStatus");
	m_status->hide();
	m_listen = new QToolButton(this);
	m_listen->setText("🎧");
	m_listen->setCheckable(true);
	m_listen->setFocusPolicy(Qt::NoFocus);
	head->addWidget(m_name, 1);
	head->addWidget(m_status);
	head->addWidget(m_listen);
	v->addLayout(head);

	auto *body = new QHBoxLayout();
	body->setSpacing(2);
	m_display = new OMDisplay(this, OMDisplay::Role::Thumbnail);
	m_display->setBackground(0x000000);
	m_display->setMinimumSize(64, 36);
	m_meter = new LevelMeter(this);
	m_meter->setFixedWidth(10);
	m_meter->setMinimumHeight(20);
	body->addWidget(m_display, 1);
	body->addWidget(m_meter);
	v->addLayout(body, 1);

	connect(m_display, &OMDisplay::rightClicked, this, &MonitorTile::pickRequested);
	connect(m_display, &OMDisplay::doubleClicked, this, &MonitorTile::zoomRequested);
	connect(m_listen, &QToolButton::clicked, this, [this]() {
		QString t = listenTargetFor(m_feed);
		if (!t.isEmpty())
			AUDIOMON->toggle(t);
		refreshListen();
	});
	attachHeadphoneMenu(m_listen);
	setContextMenuPolicy(Qt::CustomContextMenu);
	connect(this, &QWidget::customContextMenuRequested, this,
		[this](const QPoint &p) { emit pickRequested(mapToGlobal(p)); });
}

MonitorTile::~MonitorTile()
{
	setMeterSource(nullptr);
	m_display->setSource(nullptr);
	ENGINE->releaseCustomMix(m_mixId);
}

void MonitorTile::setMeterSource(obs_source_t *src)
{
	OBSSourceAutoRelease cur = m_meterSource ? obs_weak_source_get_source(m_meterSource) : nullptr;
	if (src && cur.Get() == src)
		return;
	if (m_volmeter) {
		obs_volmeter_remove_callback(m_volmeter, tileMeterCallback, m_ownLevels.get());
		obs_volmeter_detach_source(m_volmeter);
		obs_volmeter_destroy(m_volmeter);
		m_volmeter = nullptr;
	}
	m_meterSource = nullptr;
	m_ownLevels->peakL = m_ownLevels->peakR = m_ownLevels->magL = m_ownLevels->magR = -100.0f;
	if (!src)
		return;
	m_volmeter = obs_volmeter_create(OBS_FADER_LOG);
	obs_volmeter_attach_source(m_volmeter, src);
	obs_volmeter_add_callback(m_volmeter, tileMeterCallback, m_ownLevels.get());
	OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(src);
	m_meterSource = weak.Get();
}

void MonitorTile::setFeed(const QString &feed)
{
	if (feed == m_feed && !feed.isEmpty()) {
		refresh();
		return;
	}
	m_feed = feed;
	if (feed.isEmpty())
		ENGINE->releaseCustomMix(m_mixId);
	refresh();
}

static int outputBus(const ExternalOutput *o)
{
	if (!o || !ExternalOutputManager::supportsAudio(o->kind))
		return -1;
	if (o->kind == "record") {
		uint32_t mask = (uint32_t)obs_data_get_int(o->settings, "audio_buses");
		for (int b = 0; b < kAudioBuses; b++)
			if (mask & (1u << b))
				return b;
		return 0;
	}
	return std::clamp((int)obs_data_get_int(o->settings, "audio_bus"), 0, kAudioBuses - 1);
}

QString MonitorTile::listenTargetFor(const QString &feed)
{
	if (feed == "program" || feed == "clean")
		return QStringLiteral("bus:0");
	if (feed == "preview")
		return ENGINE->previewKey().isEmpty() ? QString() : "input:" + ENGINE->previewKey();
	if (feed.startsWith("input:"))
		return feed;
	if (feed.startsWith("obs:")) {
		OBSSourceAutoRelease s = obs_get_source_by_uuid(feed.mid(4).toUtf8().constData());
		return (s && (obs_source_get_output_flags(s) & OBS_SOURCE_AUDIO)) ? feed : QString();
	}
	if (feed.startsWith("output:")) {
		int bus = outputBus(OUTPUTS->byId(feed.mid(7)));
		return bus >= 0 ? QStringLiteral("bus:%1").arg(bus) : QString();
	}
	return QString(); /* overlays, multiview: no audio of their own */
}

void MonitorTile::refreshListen()
{
	QString t = listenTargetFor(m_feed);
	m_listen->setVisible(!t.isEmpty());
	m_listen->setChecked(AUDIOMON->isListening(t));
	m_listen->setToolTip(t.isEmpty() ? QString()
					 : QStringLiteral("Listen on headphones: %1").arg(AudioMonitor::describe(t)));
}

void MonitorTile::refresh()
{
	QString border = "#2a2d33";
	QString status, statusStyle;
	std::shared_ptr<AudioLevels> levels;
	obs_source_t *ownMeter = nullptr;

	if (m_feed.isEmpty() || !ENGINE->isInitialized()) {
		m_display->setSource(nullptr);
		m_name->setText(m_feed.isEmpty() ? QStringLiteral("(empty - right-click to choose)") : QString());
		m_status->hide();
		m_meter->setLevels(nullptr);
		setMeterSource(nullptr);
		if (!styleSheet().isEmpty())
			setStyleSheet(QString());
		refreshListen();
		return;
	}

	OBSSource src = OUTPUTS->resolveFeed(m_mixId, m_feed, -1);
	m_display->setSource(src);
	QString name = ExternalOutputManager::feedLabel(m_feed);
	QString tooltip;

	if (m_feed == "program" || m_feed == "clean") {
		border = "#e5484d";
		status = m_feed == "program" ? "PGM" : "CLEAN";
		statusStyle = "background:#e5484d;color:#fff;";
		levels = ENGINE->masterLevels();
	} else if (m_feed == "preview") {
		border = "#30a46c";
		status = "PVW";
		statusStyle = "background:#30a46c;color:#fff;";
		Input *in = ENGINE->inputByKey(ENGINE->previewKey());
		levels = in ? in->levels : nullptr;
	} else if (m_feed == "overlays" || m_feed.startsWith("overlay:")) {
		bool on = false;
		if (m_feed == "overlays") {
			for (int c = 0; c < ENGINE->overlayChannelCount(); c++)
				on = on || !ENGINE->overlay(c).inputKey.isEmpty();
		} else {
			int c = m_feed.mid(8).toInt();
			if (c >= 0 && c < ENGINE->overlayChannelCount()) {
				const QString &k = ENGINE->overlay(c).inputKey;
				on = !k.isEmpty();
				if (on) {
					Input *in = ENGINE->inputByKey(k);
					name += in ? " - " + in->title : QString();
				}
			}
		}
		if (on) {
			border = "#f59e0b";
			status = "ON AIR";
			statusStyle = "background:#f59e0b;color:#111;";
		}
	} else if (m_feed.startsWith("input:")) {
		QString key = m_feed.mid(6);
		Input *in = ENGINE->inputByKey(key);
		levels = in ? in->levels : nullptr;
		Tally t = ENGINE->tallyOf(key);
		if (t == Tally::Program) {
			border = "#e5484d";
			status = "PGM";
			statusStyle = "background:#e5484d;color:#fff;";
		} else if (t == Tally::Preview) {
			border = "#30a46c";
			status = "PVW";
			statusStyle = "background:#30a46c;color:#fff;";
		}
		if (ENGINE->isOnOverlay(key)) {
			if (status.isEmpty()) {
				border = "#f59e0b";
				statusStyle = "background:#f59e0b;color:#111;";
			}
			status += status.isEmpty() ? "OVL" : "+OVL";
		}
	} else if (m_feed.startsWith("output:")) {
		ExternalOutput *o = OUTPUTS->byId(m_feed.mid(7));
		if (o) {
			int bus = outputBus(o);
			levels = bus >= 0 ? ENGINE->busLevels(bus) : nullptr;
			bool live = OUTPUTS->isActive(o->id), rec = OUTPUTS->isRecording(o->id);
			if (live && rec)
				status = "LIVE+REC";
			else if (live)
				status = OUTPUTS->isReconnecting(o->id) ? "RECONNECTING" : "LIVE";
			else if (rec)
				status = "REC";
			if (!status.isEmpty()) {
				border = "#e5484d";
				statusStyle = "background:#e5484d;color:#fff;";
			}
			QString tip = OUTPUTS->statusText(o->id);
			QString rtip = OUTPUTS->recordingStatusText(o->id);
			tooltip = (ExternalOutputManager::describe(o) + "\n" + tip +
					   (rtip.isEmpty() ? QString() : "\n" + rtip));
			if (!o->lastError.isEmpty() && !live) {
				status = "ERROR";
				statusStyle = "background:#7f1d1d;color:#fff;";
			}
		}
	} else if (m_feed.startsWith("obs:")) {
		if (src && (obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO))
			ownMeter = src;
		if (src) {
			OBSSourceAutoRelease cur = obs_frontend_get_current_scene();
			if (cur.Get() == src.Get()) {
				border = "#e5484d";
				status = "OBS PGM";
				statusStyle = "background:#e5484d;color:#fff;";
			}
		}
	}
	if (!src && m_feed != "multiview")
		name += "  (unavailable)";
	if (tooltip.isEmpty())
		tooltip = name;
	if (m_name->text() != name)
		m_name->setText(name);
	if (m_name->toolTip() != tooltip)
		m_name->setToolTip(tooltip);

	setMeterSource(ownMeter);
	m_meter->setLevels(ownMeter ? m_ownLevels : levels);
	m_meter->setVisible(ownMeter || levels);
	/* only touch widgets when something changed: restyling repaints and re-polishes, and every
	 * tile is refreshed once a second */
	if (m_status->isVisible() != !status.isEmpty())
		m_status->setVisible(!status.isEmpty());
	if (m_status->text() != status)
		m_status->setText(status);
	if (m_status->styleSheet() != statusStyle)
		m_status->setStyleSheet(statusStyle);
	QString tileStyle = QStringLiteral("QFrame#monTile{border-color:%1;}").arg(border);
	if (styleSheet() != tileStyle)
		setStyleSheet(tileStyle);
	refreshListen();
}

void MonitorTile::setLarge(bool large)
{
	OMDisplay::Role r = large ? OMDisplay::Role::Main : OMDisplay::Role::Thumbnail;
	if (m_display->role() != r)
		m_display->setRole(r);
}

void MonitorTile::tick()
{
	if (m_meter->isVisible())
		m_meter->tick();
}

/* ------------------------------------------------------------------ */
/* MonitorWindow                                                      */

QStringList MonitorWindow::layoutIds()
{
	return {"auto", "1x1", "2x2", "3x3", "4x4", "5x5", "6x6", "1+5", "2+8", "1+12", "4x2", "8x4"};
}

QString MonitorWindow::layoutLabel(const QString &id)
{
	if (id == "auto")
		return "Everything (auto)";
	if (id == "1+5")
		return "1 large + 5";
	if (id == "2+8")
		return "2 large + 8";
	if (id == "1+12")
		return "1 large + 12";
	QStringList p = id.split('x');
	if (p.size() == 2)
		return QStringLiteral("Grid %1 × %2").arg(p[0], p[1]);
	return id;
}

QStringList MonitorWindow::allFeeds(int cats)
{
	QStringList f;
	if (!ENGINE->isInitialized())
		return f;
	if (cats & MonMixes)
		f << "program" << "preview" << "clean" << "overlays";
	if (cats & MonOverlays)
		for (int c = 0; c < ENGINE->overlayChannelCount(); c++)
			f << QStringLiteral("overlay:%1").arg(c);
	if (cats & MonOutputs)
		for (int i = 0; i < OUTPUTS->count(); i++)
			f << "output:" + OUTPUTS->at(i)->id;
	if (cats & MonInputs)
		for (int i = 0; i < ENGINE->inputCount(); i++)
			if (Input *in = ENGINE->inputAt(i))
				f << "input:" + in->key;
	if (cats & MonObsScenes) {
		obs_frontend_source_list scenes = {};
		obs_frontend_get_scenes(&scenes);
		for (size_t i = 0; i < scenes.sources.num; i++)
			f << "obs:" + QString::fromUtf8(obs_source_get_uuid(scenes.sources.array[i]));
		obs_frontend_source_list_free(&scenes);
	}
	if (cats & MonObsSources) {
		/* every OBS source with a picture that isn't already an Tallyfox input */
		QSet<QString> inputUuids;
		for (int i = 0; i < ENGINE->inputCount(); i++)
			if (Input *in = ENGINE->inputAt(i))
				inputUuids.insert(QString::fromUtf8(obs_source_get_uuid(in->source)));
		struct Ctx {
			QStringList *f;
			QSet<QString> *skip;
		} ctx{&f, &inputUuids};
		obs_enum_sources(
			[](void *p, obs_source_t *s) {
				auto *c = static_cast<Ctx *>(p);
				if (!(obs_source_get_output_flags(s) & OBS_SOURCE_VIDEO))
					return true;
				QString uuid = QString::fromUtf8(obs_source_get_uuid(s));
				if (!c->skip->contains(uuid))
					*c->f << "obs:" + uuid;
				return true;
			},
			&ctx);
	}
	return f;
}

MonitorWindow::MonitorWindow(int id, QWidget *parent) : QWidget(parent, Qt::Window), m_id(id)
{
	setAttribute(Qt::WA_DeleteOnClose);
	setWindowTitle(QStringLiteral("Tallyfox - Monitor %1").arg(id));
	setStyleSheet(kMonitorStyle);
	resize(1280, 800);

	auto *v = new QVBoxLayout(this);
	v->setContentsMargins(0, 0, 0, 0);
	v->setSpacing(0);

	/* toolbar */
	m_toolbar = new QWidget(this);
	m_toolbar->setObjectName("monToolbar");
	auto *tb = new QHBoxLayout(m_toolbar);
	tb->setContentsMargins(6, 4, 6, 4);
	tb->addWidget(new QLabel("Layout", m_toolbar));
	m_layoutCombo = new QComboBox(m_toolbar);
	for (const QString &l : layoutIds())
		m_layoutCombo->addItem(layoutLabel(l), l);
	tb->addWidget(m_layoutCombo);
	connect(m_layoutCombo, &QComboBox::activated, this,
		[this](int i) { setLayoutId(m_layoutCombo->itemData(i).toString()); });

	m_catBtn = new QPushButton("Show ▾", m_toolbar);
	m_catBtn->setToolTip("What 'Everything' shows");
	auto *catMenu = new QMenu(m_catBtn);
	const QList<QPair<QString, int>> cats = {{"Mixes (Program, Preview, Clean, Overlays)", MonMixes},
						 {"Each overlay channel", MonOverlays},
						 {"Every output", MonOutputs},
						 {"Every input", MonInputs},
						 {"OBS scenes", MonObsScenes},
						 {"Other OBS sources", MonObsSources}};
	for (const auto &c : cats) {
		QAction *a = catMenu->addAction(c.first);
		a->setCheckable(true);
		a->setData(c.second);
		connect(a, &QAction::toggled, this, [this, bit = c.second](bool on) {
			if (m_updatingUi)
				return;
			m_categories = on ? (m_categories | bit) : (m_categories & ~bit);
			if (m_layout != "auto")
				setLayoutId("auto");
			else
				rebuild();
			emit stateChanged();
		});
	}
	connect(catMenu, &QMenu::aboutToShow, this, [this, catMenu]() {
		m_updatingUi = true;
		for (QAction *a : catMenu->actions())
			a->setChecked(m_categories & a->data().toInt());
		m_updatingUi = false;
	});
	m_catBtn->setMenu(catMenu);
	tb->addWidget(m_catBtn);

	auto *fs = new QPushButton("Fullscreen ▾", m_toolbar);
	auto *fsMenu = new QMenu(fs);
	connect(fsMenu, &QMenu::aboutToShow, this, [this, fsMenu]() {
		fsMenu->clear();
		QList<QScreen *> screens = QGuiApplication::screens();
		for (int i = 0; i < screens.size(); i++)
			fsMenu->addAction(QStringLiteral("Screen %1 (%2)").arg(i + 1).arg(screens[i]->name()),
					  this, [this, i]() { showOnScreen(i); });
		fsMenu->addSeparator();
		fsMenu->addAction("Windowed", this, [this]() { showOnScreen(-1); });
	});
	fs->setMenu(fsMenu);
	tb->addWidget(fs);

	auto *newWall = new QPushButton("New Monitor", m_toolbar);
	newWall->setToolTip("Open another monitor wall (e.g. for another screen)");
	connect(newWall, &QPushButton::clicked, this, []() { MONITORS->open(); });
	tb->addWidget(newWall);
	tb->addStretch(1);
	auto *hint = new QLabel("Right-click a tile to choose its source · double-click to enlarge · Esc / F11",
				m_toolbar);
	hint->setStyleSheet("color:#7d838c;");
	tb->addWidget(hint);
	v->addWidget(m_toolbar);

	/* tiles */
	m_gridHost = new QWidget(this);
	m_grid = new QGridLayout(m_gridHost);
	m_grid->setContentsMargins(4, 4, 4, 4);
	m_grid->setSpacing(4);
	v->addWidget(m_gridHost, 1);

	/* audio */
	m_audio = new QWidget(this);
	m_audio->setObjectName("monAudio");
	auto *ah = new QHBoxLayout(m_audio);
	ah->setContentsMargins(6, 4, 6, 4);
	buildAudioStrip(ah);
	v->addWidget(m_audio);

	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &MonitorWindow::refreshAll);
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &MonitorWindow::rebuild);
	connect(ENGINE, &OpenMixEngine::inputUpdated, this, &MonitorWindow::refreshAll);
	connect(ENGINE, &OpenMixEngine::overlayChanged, this, &MonitorWindow::refreshAll);
	connect(ENGINE, &OpenMixEngine::stateLoaded, this, &MonitorWindow::rebuild);
	connect(OUTPUTS, &ExternalOutputManager::outputsChanged, this, &MonitorWindow::rebuild);
	connect(OUTPUTS, &ExternalOutputManager::outputStateChanged, this, &MonitorWindow::refreshAll);
	connect(AUDIOMON, &AudioMonitor::changed, this, &MonitorWindow::refreshHeadphones);

	m_meterTimer.setInterval(50);
	connect(&m_meterTimer, &QTimer::timeout, this, &MonitorWindow::tick);
	m_meterTimer.start();
	/* picks up OBS scene changes, output stats, renamed sources... */
	m_refreshTimer.setInterval(1000);
	connect(&m_refreshTimer, &QTimer::timeout, this, [this]() {
		if (m_layout == "auto" && allFeeds(m_categories) != m_shown)
			rebuild();
		else
			refreshAll();
	});
	m_refreshTimer.start();

	rebuild();
	refreshHeadphones();
}

MonitorWindow::~MonitorWindow()
{
	m_meterTimer.stop();
	m_refreshTimer.stop();
}

void MonitorWindow::buildAudioStrip(QHBoxLayout *h)
{
	h->setSpacing(6);
	auto *busLabel = new QLabel("Buses", m_audio);
	busLabel->setStyleSheet("color:#9aa1ab;");
	h->addWidget(busLabel);
	for (int b = 0; b < kAudioBuses; b++) {
		auto *btn = new QToolButton(m_audio);
		btn->setText(OpenMixEngine::busName(b) + " 🎧");
		btn->setCheckable(true);
		btn->setFocusPolicy(Qt::NoFocus);
		btn->setToolTip(QStringLiteral("Listen to %1 on headphones").arg(OpenMixEngine::busLongName(b)));
		connect(btn, &QToolButton::clicked, this, [b]() { AUDIOMON->toggle(QStringLiteral("bus:%1").arg(b)); });
		attachHeadphoneMenu(btn);
		auto *meter = new LevelMeter(m_audio);
		meter->setLevels(ENGINE->busLevels(b));
		meter->setFixedSize(10, 40);
		h->addWidget(btn);
		h->addWidget(meter);
		m_busListen << btn;
		m_busMeters << meter;
	}
	h->addSpacing(16);

	auto *hp = new QLabel("Headphones:", m_audio);
	hp->setStyleSheet("color:#9aa1ab;");
	h->addWidget(hp);
	m_hearing = new QLabel(m_audio);
	m_hearing->setObjectName("hearing");
	m_hearing->setMinimumWidth(160);
	h->addWidget(m_hearing);
	m_hpMeter = new LevelMeter(m_audio);
	m_hpMeter->setLevels(AUDIOMON->levels());
	m_hpMeter->setFixedSize(10, 40);
	h->addWidget(m_hpMeter);

	m_volume = new QSlider(Qt::Horizontal, m_audio);
	m_volume->setRange(0, 100);
	m_volume->setFixedWidth(110);
	m_volume->setToolTip("Headphone level");
	connect(m_volume, &QSlider::valueChanged, this, [this](int v) {
		if (!m_updatingUi)
			AUDIOMON->setVolume((float)v / 100.0f);
	});
	h->addWidget(m_volume);

	m_device = new QComboBox(m_audio);
	m_device->setToolTip("Headphone device (OBS audio monitoring device)");
	m_device->setMinimumWidth(180);
	m_device->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
	connect(m_device, &QComboBox::activated, this, [this](int i) {
		AUDIOMON->setDevice(m_device->itemText(i), m_device->itemData(i).toString());
	});
	h->addWidget(m_device);

	auto *off = new QPushButton("Off", m_audio);
	off->setToolTip("Stop listening");
	connect(off, &QPushButton::clicked, this, []() { AUDIOMON->off(); });
	h->addWidget(off);
	h->addStretch(1);
}

void MonitorWindow::refreshHeadphones()
{
	m_updatingUi = true;
	for (int b = 0; b < m_busListen.size(); b++)
		m_busListen[b]->setChecked(AUDIOMON->isListening(QStringLiteral("bus:%1").arg(b)));
	m_hearing->setText(AUDIOMON->describe());
	m_volume->setValue((int)std::lround(AUDIOMON->volume() * 100.0f));

	QString cur = AUDIOMON->deviceId();
	m_device->clear();
	auto devs = AudioMonitor::devices();
	if (devs.isEmpty())
		m_device->addItem("(no monitoring devices)", QString());
	for (const auto &d : devs)
		m_device->addItem(d.first, d.second);
	int idx = m_device->findData(cur);
	if (idx < 0 && !cur.isEmpty()) {
		m_device->addItem(AUDIOMON->deviceName().isEmpty() ? cur : AUDIOMON->deviceName(), cur);
		idx = m_device->count() - 1;
	}
	m_device->setCurrentIndex(std::max(0, idx));
	m_updatingUi = false;
	for (auto *t : m_tiles)
		t->refreshListen();
}

QList<MonitorWindow::Cell> MonitorWindow::cellsFor(const QString &layout, int count, int *rows, int *cols) const
{
	QList<Cell> cells;
	int c = 1, r = 1;
	QList<Cell> bigs;
	if (layout == "auto") {
		int n = std::max(1, count);
		c = (int)std::ceil(std::sqrt((double)n));
		r = (n + c - 1) / c;
	} else if (layout == "1+5") {
		c = r = 3;
		bigs << Cell{0, 0, 2, 2};
	} else if (layout == "2+8") {
		c = r = 4;
		bigs << Cell{0, 0, 2, 2} << Cell{0, 2, 2, 2};
	} else if (layout == "1+12") {
		c = r = 4;
		bigs << Cell{0, 0, 2, 2};
	} else {
		QStringList p = layout.split('x');
		if (p.size() == 2) {
			c = std::clamp(p[0].toInt(), 1, 12);
			r = std::clamp(p[1].toInt(), 1, 12);
		}
	}
	QVector<bool> used(r * c, false);
	for (const Cell &b : bigs) {
		cells << b;
		for (int y = b.row; y < b.row + b.rowSpan; y++)
			for (int x = b.col; x < b.col + b.colSpan; x++)
				used[y * c + x] = true;
	}
	for (int y = 0; y < r; y++)
		for (int x = 0; x < c; x++)
			if (!used[y * c + x])
				cells << Cell{y, x, 1, 1};
	if (layout == "auto")
		cells = cells.mid(0, std::max(1, count));
	*rows = r;
	*cols = c;
	return cells;
}

QStringList MonitorWindow::currentFeeds() const
{
	return m_layout == "auto" ? allFeeds(m_categories) : m_feeds;
}

void MonitorWindow::rebuild()
{
	if (MONITORS->suspended())
		return;
	QStringList feeds = currentFeeds();
	int rows = 1, cols = 1;
	QList<Cell> cells = cellsFor(m_layout, (int)feeds.size(), &rows, &cols);
	while (feeds.size() < cells.size())
		feeds << QString();
	if (m_layout != "auto") {
		m_feeds = feeds.mid(0, cells.size());
		feeds = m_feeds;
	}
	m_shown = m_layout == "auto" ? allFeeds(m_categories) : m_feeds;

	/* add / remove tiles */
	while (m_tiles.size() > cells.size()) {
		MonitorTile *t = m_tiles.takeLast();
		m_grid->removeWidget(t);
		delete t;
	}
	while (m_tiles.size() < cells.size()) {
		int idx = (int)m_tiles.size();
		auto *t = new MonitorTile(QStringLiteral("mon-%1-%2").arg(m_id).arg(idx), m_gridHost);
		connect(t, &MonitorTile::pickRequested, this, [this, t](const QPoint &p) {
			pick((int)m_tiles.indexOf(t), p);
		});
		connect(t, &MonitorTile::zoomRequested, this, [this, t]() { toggleZoom((int)m_tiles.indexOf(t)); });
		m_tiles << t;
	}

	/* place */
	for (auto *t : m_tiles)
		m_grid->removeWidget(t);
	for (int i = 0; i < 16; i++) {
		m_grid->setRowStretch(i, 0);
		m_grid->setColumnStretch(i, 0);
	}
	if (m_zoomed >= m_tiles.size())
		m_zoomed = -1;
	if (m_zoomed >= 0) {
		for (int i = 0; i < m_tiles.size(); i++) {
			m_tiles[i]->setVisible(i == m_zoomed);
			m_tiles[i]->setLarge(i == m_zoomed);
		}
		m_grid->addWidget(m_tiles[m_zoomed], 0, 0);
		m_grid->setRowStretch(0, 1);
		m_grid->setColumnStretch(0, 1);
	} else {
		for (int i = 0; i < m_tiles.size(); i++) {
			const Cell &c = cells[i];
			m_grid->addWidget(m_tiles[i], c.row, c.col, c.rowSpan, c.colSpan);
			m_tiles[i]->setVisible(true);
			/* the big tiles of "1 large + 5" etc., and a wall of 4 or fewer */
			m_tiles[i]->setLarge(c.rowSpan > 1 || m_tiles.size() <= 4);
		}
		for (int y = 0; y < rows; y++)
			m_grid->setRowStretch(y, 1);
		for (int x = 0; x < cols; x++)
			m_grid->setColumnStretch(x, 1);
	}
	for (int i = 0; i < m_tiles.size(); i++)
		m_tiles[i]->setFeed(feeds.value(i));

	m_updatingUi = true;
	int li = m_layoutCombo->findData(m_layout);
	if (li < 0) {
		m_layoutCombo->addItem(layoutLabel(m_layout), m_layout);
		li = m_layoutCombo->count() - 1;
	}
	m_layoutCombo->setCurrentIndex(li);
	m_updatingUi = false;
}

void MonitorWindow::refreshAll()
{
	for (auto *t : m_tiles)
		t->refresh();
}

void MonitorWindow::releaseAll()
{
	for (auto *t : m_tiles)
		t->setFeed(QString());
	m_shown.clear();
}

void MonitorWindow::setLayoutId(const QString &id)
{
	if (id == m_layout)
		return;
	if (m_layout == "auto" && id != "auto")
		m_feeds = allFeeds(m_categories); /* keep what was on screen, in order */
	m_layout = id;
	m_zoomed = -1;
	rebuild();
	emit stateChanged();
}

void MonitorWindow::toggleZoom(int index)
{
	m_zoomed = (m_zoomed == index) ? -1 : index;
	rebuild();
}

void MonitorWindow::pick(int index, const QPoint &globalPos)
{
	if (index < 0 || index >= m_tiles.size())
		return;
	QMenu menu(this);
	auto choose = [this, index](const QString &feed) {
		if (m_layout == "auto") {
			/* turn "everything" into a fixed grid of the same shape, then change this tile */
			QStringList feeds = allFeeds(m_categories);
			int rows = 1, cols = 1;
			cellsFor("auto", (int)feeds.size(), &rows, &cols);
			m_feeds = feeds;
			m_layout = QStringLiteral("%1x%2").arg(cols).arg(rows);
		}
		while (m_feeds.size() <= index)
			m_feeds << QString();
		m_feeds[index] = feed;
		rebuild();
		emit stateChanged();
	};

	QMenu *mixes = menu.addMenu("Mixes");
	const QList<QPair<QString, QString>> mixList = {{"Program", "program"},
						      {"Preview", "preview"},
						      {"Program (clean, no overlays)", "clean"},
						      {"Overlays only (key/fill)", "overlays"},
						      {"Multiview", "multiview"}};
	for (const auto &m : mixList)
		mixes->addAction(m.first, this, [choose, f = m.second]() { choose(f); });

	QMenu *ovl = menu.addMenu("Overlay channels");
	for (int c = 0; c < ENGINE->overlayChannelCount(); c++) {
		QString f = QStringLiteral("overlay:%1").arg(c);
		ovl->addAction(ExternalOutputManager::feedLabel(f), this, [choose, f]() { choose(f); });
	}

	QMenu *outs = menu.addMenu("Outputs");
	for (int i = 0; i < OUTPUTS->count(); i++) {
		QString f = "output:" + OUTPUTS->at(i)->id;
		outs->addAction(ExternalOutputManager::feedLabel(f), this, [choose, f]() { choose(f); });
	}
	outs->setEnabled(OUTPUTS->count() > 0);

	QMenu *ins = menu.addMenu("Inputs");
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!in)
			continue;
		QString f = "input:" + in->key;
		ins->addAction(ExternalOutputManager::feedLabel(f), this, [choose, f]() { choose(f); });
	}
	ins->setEnabled(ENGINE->inputCount() > 0);

	QMenu *scenes = menu.addMenu("OBS scenes");
	for (const QString &f : allFeeds(MonObsScenes)) {
		OBSSourceAutoRelease s = obs_get_source_by_uuid(f.mid(4).toUtf8().constData());
		if (s)
			scenes->addAction(QString::fromUtf8(obs_source_get_name(s)), this, [choose, f]() { choose(f); });
	}
	scenes->setEnabled(!scenes->isEmpty());

	QMenu *srcs = menu.addMenu("OBS sources");
	for (const QString &f : allFeeds(MonObsSources)) {
		OBSSourceAutoRelease s = obs_get_source_by_uuid(f.mid(4).toUtf8().constData());
		if (s)
			srcs->addAction(QString::fromUtf8(obs_source_get_name(s)), this, [choose, f]() { choose(f); });
	}
	srcs->setEnabled(!srcs->isEmpty());

	menu.addAction("Empty", this, [choose]() { choose(QString()); });
	menu.addSeparator();

	QString feed = m_tiles[index]->feed();
	QString target = MonitorTile::listenTargetFor(feed);
	QAction *listen = menu.addAction(
		target.isEmpty() ? QStringLiteral("Listen (no audio)")
				 : QStringLiteral("Listen: %1").arg(AudioMonitor::describe(target)),
		this, [target]() { AUDIOMON->toggle(target); });
	listen->setEnabled(!target.isEmpty());
	listen->setCheckable(true);
	listen->setChecked(AUDIOMON->isListening(target));
	menu.addAction(m_zoomed == index ? "Back to the wall" : "Enlarge", this, [this, index]() { toggleZoom(index); });
	menu.addAction("Show everything", this, [this]() { setLayoutId("auto"); });
	menu.exec(globalPos);
}

void MonitorWindow::tick()
{
	for (auto *t : m_tiles)
		if (t->isVisible())
			t->tick();
	for (auto *m : m_busMeters)
		m->tick();
	m_hpMeter->tick();
}

void MonitorWindow::showOnScreen(int screen)
{
	QList<QScreen *> screens = QGuiApplication::screens();
	if (screen >= 0 && screen < screens.size()) {
		m_screen = screen;
		ScreenCover::cover(this, screens[screen]);
	} else {
		m_screen = -1;
		ScreenCover::uncover(this);
	}
	m_toolbar->setVisible(!ScreenCover::covering(this));
	emit stateChanged();
}

void MonitorWindow::keyPressEvent(QKeyEvent *e)
{
	if (e->key() == Qt::Key_Escape) {
		if (m_zoomed >= 0)
			toggleZoom(m_zoomed);
		else if (ScreenCover::covering(this))
			showOnScreen(-1);
		return;
	}
	if (e->key() == Qt::Key_F11) {
		if (ScreenCover::covering(this)) {
			showOnScreen(-1);
		} else {
			QScreen *s = screen();
			showOnScreen(s ? (int)QGuiApplication::screens().indexOf(s) : 0);
		}
		return;
	}
	QWidget::keyPressEvent(e);
}

void MonitorWindow::closeEvent(QCloseEvent *e)
{
	releaseAll();
	QWidget::closeEvent(e);
}

void MonitorWindow::save(obs_data_t *d) const
{
	obs_data_set_int(d, "id", m_id);
	obs_data_set_string(d, "layout", m_layout.toUtf8().constData());
	obs_data_set_int(d, "categories", m_categories);
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const QString &f : m_feeds) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_string(item, "feed", f.toUtf8().constData());
		obs_data_array_push_back(arr, item);
	}
	obs_data_set_array(d, "feeds", arr);
	obs_data_set_string(d, "geometry", saveGeometry().toBase64().constData());
	obs_data_set_int(d, "screen", ScreenCover::covering(this) ? m_screen : -1);
}

void MonitorWindow::load(obs_data_t *d)
{
	m_layout = QString::fromUtf8(obs_data_get_string(d, "layout"));
	if (m_layout.isEmpty())
		m_layout = "auto";
	obs_data_set_default_int(d, "categories", MonDefaultCategories);
	m_categories = (int)obs_data_get_int(d, "categories");
	m_feeds.clear();
	OBSDataArrayAutoRelease arr = obs_data_get_array(d, "feeds");
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease item = obs_data_array_item(arr, i);
		m_feeds << QString::fromUtf8(obs_data_get_string(item, "feed"));
	}
	QByteArray geo = QByteArray::fromBase64(obs_data_get_string(d, "geometry"));
	if (!geo.isEmpty())
		restoreGeometry(geo);
	rebuild();
	obs_data_set_default_int(d, "screen", -1);
	int screen = (int)obs_data_get_int(d, "screen");
	if (screen >= 0 && screen < QGuiApplication::screens().size())
		showOnScreen(screen);
	else
		show();
}

/* ------------------------------------------------------------------ */
/* MonitorManager                                                     */

static MonitorManager *s_monitors = nullptr;

MonitorManager *MonitorManager::instance()
{
	if (!s_monitors)
		s_monitors = new MonitorManager();
	return s_monitors;
}

void MonitorManager::destroyInstance()
{
	delete s_monitors;
	s_monitors = nullptr;
}

void MonitorManager::adopt(MonitorWindow *w)
{
	m_windows << w;
	m_nextId = std::max(m_nextId, w->id() + 1);
	connect(w, &MonitorWindow::stateChanged, this, &MonitorManager::scheduleSave);
	connect(w, &QObject::destroyed, this, [this]() {
		/* deferred: the list may be being walked right now */
		QTimer::singleShot(0, this, [this]() {
			for (int i = (int)m_windows.size() - 1; i >= 0; i--)
				if (!m_windows[i])
					m_windows.removeAt(i);
			if (!m_closing)
				scheduleSave();
		});
	});
}

MonitorWindow *MonitorManager::open(int screen)
{
	auto *w = new MonitorWindow(m_nextId++);
	adopt(w);
	if (screen >= 0)
		w->showOnScreen(screen);
	else
		w->show();
	w->raise();
	w->activateWindow();
	scheduleSave();
	return w;
}

bool MonitorManager::raiseAny()
{
	for (const auto &w : m_windows)
		if (w) {
			if (w->isMinimized())
				w->showNormal();
			w->raise();
			w->activateWindow();
			return true;
		}
	return false;
}

void MonitorManager::closeWindows()
{
	QList<QPointer<MonitorWindow>> list = m_windows;
	for (const auto &w : list)
		if (w)
			w->close();
}

void MonitorManager::scheduleSave()
{
	if (m_closing)
		return;
	if (!m_saveTimer) {
		m_saveTimer = new QTimer(this);
		m_saveTimer->setSingleShot(true);
		m_saveTimer->setInterval(1000);
		connect(m_saveTimer, &QTimer::timeout, this, &MonitorManager::save);
	}
	m_saveTimer->start();
}

void MonitorManager::save()
{
	/* OBS sends a collection cleanup while it starts up: never write before we have read */
	if (!m_restored)
		return;
	OBSDataAutoRelease root = obs_data_create();
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const auto &w : m_windows) {
		if (!w)
			continue;
		OBSDataAutoRelease d = obs_data_create();
		w->save(d);
		obs_data_array_push_back(arr, d);
	}
	obs_data_set_array(root, "windows", arr);
	OBSDataAutoRelease hp = obs_data_create();
	AUDIOMON->save(hp);
	obs_data_set_obj(root, "headphones", hp);

	QString path = monitorConfigPath();
	char *dir = obs_module_config_path("");
	os_mkdirs(dir);
	bfree(dir);
	obs_data_save_json_safe(root, path.toUtf8().constData(), "tmp", "bak");
}

void MonitorManager::restore()
{
	m_suspended = false;
	if (!ENGINE->isInitialized())
		return;
	OBSDataAutoRelease root = obs_data_create_from_json_file_safe(monitorConfigPath().toUtf8().constData(), "bak");
	connect(AUDIOMON, &AudioMonitor::changed, this, &MonitorManager::scheduleSave, Qt::UniqueConnection);
	if (!root) {
		m_restored = true; /* nothing saved yet */
		refreshAll();      /* open windows: show the new collection */
		return;
	}
	OBSDataAutoRelease hp = obs_data_get_obj(root, "headphones");
	if (hp)
		AUDIOMON->load(hp);

	if (m_restored) {
		/* scene collection switched: windows stay open, their sources come back */
		refreshAll();
		return;
	}
	m_restored = true;
	OBSDataArrayAutoRelease arr = obs_data_get_array(root, "windows");
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease d = obs_data_array_item(arr, i);
		int id = (int)obs_data_get_int(d, "id");
		auto *w = new MonitorWindow(id > 0 ? id : m_nextId);
		adopt(w);
		w->load(d);
	}
}

void MonitorManager::refreshAll()
{
	for (const auto &w : m_windows)
		if (w)
			w->rebuild();
}

void MonitorManager::collectionCleanup()
{
	save();
	const QList<QPointer<MonitorWindow>> list = m_windows;
	for (const auto &w : list)
		if (w)
			w->releaseAll();
	m_suspended = true;
	AUDIOMON->shutdown();
}

void MonitorManager::closeAll()
{
	save();
	m_closing = true;
	QList<QPointer<MonitorWindow>> list = m_windows; /* deleting changes m_windows */
	m_windows.clear();
	for (const auto &w : list)
		if (w) {
			w->releaseAll();
			delete w.data();
		}
	AUDIOMON->shutdown();
}
