/*
 * Tallyfox Studio - external outputs
 * SDI/HDMI (DeckLink), HDMI/DisplayPort screens, NDI, RTMP/SRT/RIST streams and ISO recorders.
 */
#include "outputs.hpp"
#include <obs-frontend-api.h>
#include <cstring>
#include "ui/screen-cover.hpp"
#include "engine.hpp"
#include "input-audio-tap.hpp"
#include "ui/obs-display.hpp"
#include "plugin-support.h"
#include "whip-sender.hpp"
#include "calls.hpp"
#include "global-audio.hpp"
#include "device-audio.hpp"
#include "ui/screen-mode.hpp"
#include "activity-log.hpp"

#include <algorithm>
#include <QCursor>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QRegularExpression>
#include <QScreen>
#include <QSet>
#include <QStorageInfo>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidget>
#include <QThread>
#ifdef __linux__
#include <csignal>
#include <unistd.h>
#endif

static ExternalOutputManager *g_outputs = nullptr;

/* how long one wait of an SRT listener for its receiver lasts (ms). Before OBS 32 each start of
 * an SRT output leaves a finished thread behind (OBS never joins it), so wait longer there; from
 * 32 on, stopping a waiting listener waits for its round to end, so keep the rounds short. */
static qint64 srtListenRoundMs()
{
	static const qint64 ms = obs_get_version() >= MAKE_SEMANTIC_VERSION(32, 0, 0) ? 1000 : 5000;
	return ms;
}
/* a wait that ends sooner than this failed for another reason (bad address, port in use) */
static constexpr qint64 kSrtMinRoundMs = 700;

ExternalOutputManager *ExternalOutputManager::instance()
{
	if (!g_outputs)
		g_outputs = new ExternalOutputManager();
	return g_outputs;
}

void ExternalOutputManager::destroyInstance()
{
	if (g_outputs) {
		g_outputs->shutdown();
		delete g_outputs;
		g_outputs = nullptr;
	}
}

static void refreshMixMinus(ExternalOutput *o);

ExternalOutput::ExternalOutput() = default;
ExternalOutput::~ExternalOutput() = default;

ExternalOutputManager::ExternalOutputManager()
{
	/* display outputs follow their screen: away when it is unplugged (or a wireless link
	 * drops), back when it returns, resized when its format changes */
	auto watchScreen = [this](QScreen *s) {
		connect(s, &QScreen::geometryChanged, this, &ExternalOutputManager::followScreens);
	};
	for (QScreen *s : QGuiApplication::screens())
		watchScreen(s);
	connect(qApp, &QGuiApplication::screenAdded, this, [this, watchScreen](QScreen *s) {
		watchScreen(s);
		/* Qt finishes setting a new screen up after telling: look once it has */
		QTimer::singleShot(300, this, &ExternalOutputManager::followScreens);
	});
	connect(qApp, &QGuiApplication::screenRemoved, this,
		[this]() { QTimer::singleShot(0, this, &ExternalOutputManager::followScreens); });
	/* keep "preview" / per-input outputs pointed at the right thing */
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &ExternalOutputManager::refreshFeeds);
	/* the Stream button's state (triggers, show timer) follows its stream outputs too */
	connect(this, &ExternalOutputManager::outputStateChanged, this, &ExternalOutputManager::checkStreaming);
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &ExternalOutputManager::refreshFeeds);
	connect(ENGINE, &OpenMixEngine::transitionSettingsChanged, this, &ExternalOutputManager::refreshFeeds);
	/* outputs carrying one input's audio, following its fader: open when it is heard */
	auto gateTaps = [this]() {
		for (auto &o : m_outputs)
			if (!o->mixMinusOf.isNull())
				refreshMixMinus(o.get());
			else if (o->audioTap && o->audioTap->followsFader())
				o->audioTap->setGate(ENGINE->isAudible(audioInputKey(o.get())));
	};
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, gateTaps);
	/* an output carrying that input's audio on its own listens to the old source: restart it */
	connect(ENGINE, &OpenMixEngine::inputSourceReplaced, this, [this](const QString &key) {
		QStringList ids;
		for (auto &o : m_outputs)
			if (o->audioTap && o->mixMinusOf.isNull() && audioInputKey(o.get()) == key)
				ids << o->id;
		for (const QString &id : ids)
			applySettings(id);
	});
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, gateTaps);
	connect(ENGINE, &OpenMixEngine::inputUpdated, this, gateTaps);
	/* an input's own recording goes with it (not when only its source is replaced) */
	connect(ENGINE, &OpenMixEngine::inputAboutToBeRemoved, this, [this](const QString &key, bool keepSource) {
		if (keepSource)
			return;
		setInputIso(key, false);
		removeMotionRecorder(key);
		/* the Record button recording that input: that recording ends with it (as an input's
		 * own recording does), and the button goes back to Program instead of pointing at an
		 * input that is gone */
		const QString rec = recordButtonRecorder(false);
		ExternalOutput *o = rec.isEmpty() ? nullptr : byId(rec);
		if (o && o->feed == "input:" + key) {
			if (isRecording(rec))
				stopRecording(rec);
			setFeed(rec, QStringLiteral("program"));
			obs_log(LOG_INFO, "The Record button recorded an input that was removed; it records Program now");
		}
	});
	m_statsTimer.setInterval(500);
	connect(&m_statsTimer, &QTimer::timeout, this, &ExternalOutputManager::pollStats);
	m_statsTimer.start();
}

/* ------------------------------------------------------------------ */
/* availability / labels                                              */

bool ExternalOutputManager::outputTypeExists(const char *id)
{
	const char *t;
	for (size_t i = 0; obs_enum_output_types(i, &t); i++)
		if (strcmp(t, id) == 0)
			return true;
	return false;
}

bool ExternalOutputManager::decklinkAvailable()
{
	return outputTypeExists("decklink_output");
}

bool ExternalOutputManager::ffmpegAvailable()
{
	return outputTypeExists("ffmpeg_output");
}

bool ExternalOutputManager::ndiAvailable()
{
	return outputTypeExists("ndi_output");
}

QString ExternalOutputManager::kindLabel(const QString &kind)
{
	if (kind == "decklink")
		return "SDI / HDMI (Blackmagic)";
	if (kind == "display")
		return "HDMI / Display";
	if (kind == "ndi")
		return "NDI";
	if (kind == "stream")
		return "Stream";
	if (kind == "record")
		return "Recorder";
	if (kind == "replay")
		return "Instant replay buffer";
	return "FFmpeg (custom)";
}

QString ExternalOutputManager::feedLabel(const QString &feed)
{
	if (feed == "program")
		return "Program";
	if (feed == "clean")
		return "Program (clean)";
	if (feed == "preview")
		return "Preview";
	if (feed == "multiview")
		return "Multiview";
	if (feed == "overlays")
		return "Overlays only (key/fill)";
	if (feed.startsWith("overlay:"))
		return QStringLiteral("Overlay %1 only").arg(feed.mid(8).toInt() + 1);
	if (feed.startsWith("output:")) {
		for (int i = 0; i < OUTPUTS->count(); i++)
			if (OUTPUTS->at(i)->id == feed.mid(7))
				return QStringLiteral("Output %1: %2").arg(i + 1).arg(OUTPUTS->at(i)->name);
		return QStringLiteral("(missing output)");
	}
	if (feed.startsWith("input:")) {
		QString key = feed.mid(6);
		int idx = ENGINE->indexOf(key);
		Input *in = ENGINE->inputByKey(key);
		return in ? QStringLiteral("Input %1: %2").arg(idx + 1).arg(in->title) : QStringLiteral("(missing input)");
	}
	if (feed.startsWith("obs:")) {
		OBSSourceAutoRelease s = obs_get_source_by_uuid(feed.mid(4).toUtf8().constData());
		return s ? QStringLiteral("OBS: %1").arg(QString::fromUtf8(obs_source_get_name(s)))
			 : QStringLiteral("(missing OBS source)");
	}
	return feed;
}

bool ExternalOutputManager::feedSupportsOverlays(const QString &feed)
{
	return feed != "multiview";
}

uint32_t ExternalOutputManager::defaultOverlayMask(const QString &feed)
{
	return (feed == "program" || feed == "overlays") ? 0xFFu : 0u;
}

uint32_t ExternalOutputManager::effectiveOverlayMask(const ExternalOutput *o) const
{
	uint32_t all = ENGINE->allOverlaysMask();
	uint32_t m = o->overlayMask < 0 ? defaultOverlayMask(o->feed) : (uint32_t)o->overlayMask;
	return m & all;
}

QString ExternalOutputManager::describe(const ExternalOutput *o)
{
	const obs_data_t *sd = o->settings;
	obs_data_t *s = const_cast<obs_data_t *>(sd);
	if (o->kind == "decklink") {
		QString dev = QString::fromUtf8(obs_data_get_string(s, "device_name"));
		return dev.isEmpty() ? QString() : dev + " " + QString::fromUtf8(obs_data_get_string(s, "mode_name"));
	}
	if (o->kind == "display")
		return QString::fromUtf8(obs_data_get_string(s, "screen_name"));
	if (o->kind == "ndi")
		return QString::fromUtf8(obs_data_get_string(s, "ndi_name"));
	if (o->kind == "stream") {
		QString proto = QString::fromUtf8(obs_data_get_string(s, "protocol")).toUpper();
		QString rc = QString::fromUtf8(obs_data_get_string(s, "rate_control"));
		return QStringLiteral("%1 %2 %3 kbps - %4")
			.arg(proto, rc)
			.arg(obs_data_get_int(s, "bitrate"))
			.arg(QString::fromUtf8(obs_data_get_string(s, "server")));
	}
	if (o->kind == "replay")
		return QStringLiteral("Keeps the last %1 s, %2 kbps")
			.arg(obs_data_get_int(s, "max_time_sec"))
			.arg(obs_data_get_int(s, "bitrate"));
	if (o->kind == "record") {
		QString rc = QString::fromUtf8(obs_data_get_string(s, "rate_control"));
		return QStringLiteral("%1 %2 kbps - %3")
			.arg(rc)
			.arg(obs_data_get_int(s, "bitrate"))
			.arg(QString::fromUtf8(obs_data_get_string(s, "target")).section('/', -1));
	}
	return QString::fromUtf8(obs_data_get_string(s, "target")).section('/', -1);
}

/* ------------------------------------------------------------------ */
/* lookup                                                             */

ExternalOutput *ExternalOutputManager::byId(const QString &id)
{
	for (auto &o : m_outputs)
		if (o->id == id)
			return o.get();
	return nullptr;
}

int ExternalOutputManager::count() const
{
	int n = 0;
	for (auto &o : m_outputs)
		if (o->kind != "record")
			n++;
	return n;
}

ExternalOutput *ExternalOutputManager::at(int i)
{
	if (i < 0)
		return nullptr;
	for (auto &o : m_outputs)
		if (o->kind != "record" && i-- == 0)
			return o.get();
	return nullptr;
}

QString ExternalOutputManager::recorderRole(const ExternalOutput *o)
{
	if (!o || o->kind != "record")
		return QString();
	const QString r = QString::fromUtf8(obs_data_get_string(o->settings, "role"));
	return r.isEmpty() ? QStringLiteral("extra") : r;
}

std::vector<ExternalOutput *> ExternalOutputManager::recorders(const QString &role)
{
	std::vector<ExternalOutput *> v;
	for (auto &o : m_outputs)
		if (o->kind == "record" && (role.isEmpty() || recorderRole(o.get()) == role))
			v.push_back(o.get());
	return v;
}

static void setRole(ExternalOutput *o, const char *role)
{
	obs_data_set_string(o->settings, "role", role);
}

QString ExternalOutputManager::recordButtonRecorder(bool create)
{
	const auto v = recorders("button");
	if (!v.empty())
		return v.front()->id;
	if (!create)
		return QString();
	const QString id = add("record", "Record");
	if (ExternalOutput *o = byId(id)) {
		setRole(o, "button");
		setFeed(id, "program");
	}
	emit outputsChanged();
	return id;
}

ExternalOutput *ExternalOutputManager::isoRecorderFor(const QString &inputKey)
{
	for (ExternalOutput *o : recorders("iso"))
		if (QString::fromUtf8(obs_data_get_string(o->settings, "iso_input")) == inputKey)
			return o;
	return nullptr;
}

QString ExternalOutputManager::isoSettingsId()
{
	const auto v = recorders("iso_settings");
	if (!v.empty())
		return v.front()->id;
	const QString id = add("record", "Input recordings");
	if (ExternalOutput *o = byId(id)) {
		setRole(o, "iso_settings");
		/* the input's name in the file name: "Camera 1 - 2026-01-31 - 20.15.00.mkv" */
		obs_data_set_bool(o->settings, "multicorder", false);
	}
	return id;
}

void ExternalOutputManager::syncIsoRecorder(ExternalOutput *o)
{
	if (!o || isRecording(o->id))
		return;
	const QString key = QString::fromUtf8(obs_data_get_string(o->settings, "iso_input"));
	if (Input *in = ENGINE->inputByKey(key))
		o->name = in->title;
	ExternalOutput *t = byId(isoSettingsId());
	if (!t)
		return;
	/* every input recording (and a nanny cam's motion clips) uses the shared settings: file,
	 * format, encoder */
	const char *role = recorderRole(o) == "motion" ? "motion" : "iso";
	OBSDataAutoRelease copy = obs_data_create();
	obs_data_apply(copy, t->settings);
	setRole(o, role);
	obs_data_set_string(copy, "role", role);
	obs_data_set_string(copy, "iso_input", key.toUtf8().constData());
	obs_data_set_string(copy, "audio_input", key.toUtf8().constData());
	obs_data_set_bool(copy, "audio_input_follow", false); /* isolated: before its fader, always on */
	obs_data_set_string(copy, "last_path", obs_data_get_string(o->settings, "last_path"));
	o->settings = copy.Get();
	o->feed = "input:" + key;
	o->overlayMask = -1;
	o->autoStart = false;
}

ExternalOutput *ExternalOutputManager::motionRecorderFor(const QString &inputKey, bool create)
{
	for (ExternalOutput *o : recorders("motion"))
		if (QString::fromUtf8(obs_data_get_string(o->settings, "iso_input")) == inputKey) {
			if (create)
				syncIsoRecorder(o); /* the input's name now and the latest shared settings */
			return o;
		}
	Input *in = create ? ENGINE->inputByKey(inputKey) : nullptr;
	if (!in)
		return nullptr;
	const QString id = add("record", in->title);
	ExternalOutput *o = byId(id);
	if (o) {
		setRole(o, "motion");
		obs_data_set_string(o->settings, "iso_input", inputKey.toUtf8().constData());
		syncIsoRecorder(o);
	}
	emit outputsChanged();
	return o;
}

void ExternalOutputManager::removeMotionRecorder(const QString &inputKey)
{
	ExternalOutput *o = motionRecorderFor(inputKey, false);
	if (!o)
		return;
	const QString id = o->id;
	if (isRecording(id))
		stopRecording(id);
	remove(id);
	emit outputsChanged();
}

void ExternalOutputManager::setInputIso(const QString &inputKey, bool on)
{
	ExternalOutput *o = isoRecorderFor(inputKey);
	if (on && !o) {
		Input *in = ENGINE->inputByKey(inputKey);
		if (!in)
			return;
		const bool running = multiCorderActive();
		const QString id = add("record", in->title);
		if ((o = byId(id))) {
			obs_data_set_string(o->settings, "iso_input", inputKey.toUtf8().constData());
			syncIsoRecorder(o);
		}
		emit outputsChanged();
		if (running) /* MultiCorder is recording: so is this input, from now */
			startRecording(id);
	} else if (!on && o) {
		const QString id = o->id;
		if (isRecording(id))
			stopRecording(id);
		remove(id);
	}
}

QString ExternalOutputManager::addExtraRecording(const QString &feed, const QString &name)
{
	const QString id = add("record", name);
	if (ExternalOutput *o = byId(id)) {
		setRole(o, "extra");
		obs_data_set_bool(o->settings, "multicorder", true);
		setFeed(id, feed);
	}
	emit outputsChanged();
	return id;
}

bool ExternalOutputManager::inMultiCorder(const ExternalOutput *o) const
{
	if (!o || o->kind == "replay")
		return false;
	if (o->kind == "record") {
		const QString r = recorderRole(o);
		return r == "iso" || (r == "extra" && obs_data_get_bool(o->settings, "multicorder"));
	}
	return feedInMultiCorder("output:" + o->id);
}

void ExternalOutputManager::setInMultiCorder(const QString &id, bool on)
{
	ExternalOutput *o = byId(id);
	if (!o || o->kind == "replay")
		return;
	if (o->kind != "record") {
		setFeedInMultiCorder("output:" + id, o->name, on);
		return;
	}
	const bool running = multiCorderActive();
	obs_data_set_bool(o->settings, "multicorder", on);
	emit outputsChanged();
	/* MultiCorder is recording: this one starts or stops with it now */
	if (running && on && !isRecording(id)) {
		syncExtraRecorder(o);
		startRecording(id);
	} else if (running && !on && isRecording(id)) {
		stopRecording(id);
	}
}

ExternalOutput *ExternalOutputManager::multiRecorderFor(const QString &feed) const
{
	for (auto &o : m_outputs)
		if (o->kind == "record" && o->feed == feed && recorderRole(o.get()) == "extra")
			return o.get();
	return nullptr;
}

bool ExternalOutputManager::feedInMultiCorder(const QString &feed) const
{
	ExternalOutput *o = multiRecorderFor(feed);
	return o && obs_data_get_bool(o->settings, "multicorder");
}

void ExternalOutputManager::setFeedInMultiCorder(const QString &feed, const QString &name, bool on)
{
	ExternalOutput *o = multiRecorderFor(feed);
	if (!o) {
		if (!on)
			return;
		const QString id = add("record", name);
		if (!(o = byId(id)))
			return;
		setRole(o, "extra");
		setFeed(id, feed);
		obs_data_set_bool(o->settings, "multicorder", false);
		syncExtraRecorder(o);
	}
	setInMultiCorder(o->id, on);
}

void ExternalOutputManager::syncExtraRecorder(ExternalOutput *o)
{
	if (!o || o->kind != "record" || recorderRole(o) != "extra" || isRecording(o->id))
		return;
	ExternalOutput *t = byId(isoSettingsId());
	if (!t)
		return;
	ExternalOutput *src = o->feed.startsWith("output:") ? byId(o->feed.mid(7)) : nullptr;
	/* the file is named after what it records: the output's name, "Program"... */
	o->name = src ? src->name : feedLabel(o->feed);
	const bool ticked = obs_data_get_bool(o->settings, "multicorder");
	OBSDataAutoRelease copy = obs_data_create();
	obs_data_apply(copy, t->settings);
	obs_data_set_string(copy, "role", "extra");
	obs_data_set_bool(copy, "multicorder", ticked);
	obs_data_set_string(copy, "last_path", obs_data_get_string(o->settings, "last_path"));
	if (src) {
		/* exactly what the output sends: its sound too */
		obs_data_set_string(copy, "audio_input", obs_data_get_string(src->settings, "audio_input"));
		obs_data_set_bool(copy, "audio_input_follow", obs_data_get_bool(src->settings, "audio_input_follow"));
		obs_data_set_int(copy, "audio_bus", obs_data_get_int(src->settings, "audio_bus"));
		obs_data_set_int(copy, "audio_buses", std::max<long long>(1, obs_data_get_int(src->settings, "audio_buses")));
	}
	o->settings = copy.Get();
	o->autoStart = false;
}

void ExternalOutputManager::syncMultiRecorders()
{
	for (auto &o : m_outputs) {
		if (o->kind != "record")
			continue;
		const QString r = recorderRole(o.get());
		if (r == "iso" || r == "motion")
			syncIsoRecorder(o.get());
		else if (r == "extra")
			syncExtraRecorder(o.get());
	}
}

/* Before 0.24 recorders were outputs in the External Outputs list. The Record button's one
 * (chosen in its settings) becomes its recorder; the others become MultiCorder recordings. */
void ExternalOutputManager::migrateRecorders()
{
	bool haveButton = false;
	for (auto &o : m_outputs) {
		if (o->kind != "record")
			continue;
		const QString r = QString::fromUtf8(obs_data_get_string(o->settings, "role"));
		if (r == "button" && !haveButton) {
			haveButton = true;
		} else if (r.isEmpty() && o->id == m_recordTarget && !haveButton) {
			setRole(o.get(), "button");
			haveButton = true;
		} else if (r.isEmpty() || r == "button") {
			setRole(o.get(), "extra");
			if (!obs_data_has_user_value(o->settings, "multicorder"))
				obs_data_set_bool(o->settings, "multicorder", false);
		}
	}
	ExternalOutput *t = byId(m_recordTarget);
	if (t && t->kind == "record")
		m_recordTarget.clear(); /* its recorder: the default target */

	/* Before 0.35 an output was ticked for MultiCorder on its own Recording tab and recorded
	 * with that tab's file settings. Now MultiCorder has one set of settings for everything it
	 * records: the output gets a MultiCorder recorder of what it sends, and when MultiCorder's
	 * files were never set, they go to the folder that output recorded to. */
	QStringList ticked;
	for (auto &o : m_outputs)
		if (o->kind != "record" && o->kind != "replay" && obs_data_get_bool(o->rec(), "multicorder"))
			ticked << o->id;
	for (const QString &id : ticked) {
		ExternalOutput *o = byId(id);
		if (!o)
			continue;
		obs_data_set_bool(o->rec(), "multicorder", false);
		ExternalOutput *shared = byId(isoSettingsId());
		const QString own = QString::fromUtf8(obs_data_get_string(o->rec(), "target")).trimmed();
		if (shared && !obs_data_get_bool(shared->settings, "files_set") && !own.isEmpty() && !own.contains("://")) {
			const QString dir = QFileInfo(own).path();
			if (!dir.isEmpty() && dir != ".") {
				const QString t2 = dir + "/" + QLatin1String(kDefaultFileName) + ".mkv";
				obs_data_set_string(shared->settings, "target", t2.toUtf8().constData());
				obs_data_set_bool(shared->settings, "files_set", true);
			}
		}
		setFeedInMultiCorder("output:" + id, o->name, true);
	}
	/* an output that is gone takes its MultiCorder recorder with it */
	QStringList orphans;
	for (auto &o : m_outputs)
		if (o->kind == "record" && o->feed.startsWith("output:") && recorderRole(o.get()) == "extra" &&
		    !byId(o->feed.mid(7)))
			orphans << o->id;
	for (const QString &id : orphans)
		remove(id);
}

ExternalOutput *ExternalOutputManager::resolve(const QString &ref)
{
	bool ok = false;
	int n = ref.trimmed().toInt(&ok);
	if (ok)
		return at(n - 1);
	if (ExternalOutput *o = byId(ref))
		return o;
	for (auto &o : m_outputs)
		if (o->name.compare(ref.trimmed(), Qt::CaseInsensitive) == 0)
			return o.get();
	return nullptr;
}

/* ------------------------------------------------------------------ */
/* encoders                                                           */

static bool encoderExists(const char *id)
{
	const char *t;
	for (size_t i = 0; obs_enum_encoder_types(i, &t); i++)
		if (strcmp(t, id) == 0)
			return true;
	return false;
}

QString ExternalOutputManager::defaultVideoEncoder()
{
	/* hardware first: Apple VideoToolbox, NVIDIA, Intel QSV, AMD, then x264 */
	static const char *prefs[] = {"com.apple.videotoolbox.videoencoder.ave.avc",
				      "com.apple.videotoolbox.videoencoder.h264.gva",
				      "obs_nvenc_h264_tex",
				      "jim_nvenc",
				      "obs_qsv11_v2",
				      "h264_texture_amf",
				      "obs_x264"};
	for (const char *id : prefs)
		if (encoderExists(id))
			return QString::fromUtf8(id);
	return "obs_x264";
}

QString ExternalOutputManager::defaultAudioEncoder()
{
	if (encoderExists("CoreAudio_AAC"))
		return "CoreAudio_AAC";
	return "ffmpeg_aac";
}

void ExternalOutputManager::applyStreamDefaults(obs_data_t *s)
{
	/* broadcast-standard defaults: H.264 High, CBR, 2 s GOP, AAC 48 kHz 160 kbps */
	obs_data_set_string(s, "venc", defaultVideoEncoder().toUtf8().constData());
	obs_data_set_string(s, "rate_control", "CBR");
	obs_data_set_int(s, "bitrate", 6000);
	obs_data_set_int(s, "max_bitrate", 0);
	obs_data_set_int(s, "buffer_size", 0);
	obs_data_set_int(s, "keyint_sec", 2);
	obs_data_set_string(s, "profile", "high");
	obs_data_set_int(s, "bframes", 2);
	obs_data_set_int(s, "cq_level", 20);
	obs_data_set_int(s, "scale_cx", 0);
	obs_data_set_int(s, "scale_cy", 0);
	obs_data_set_string(s, "aenc", defaultAudioEncoder().toUtf8().constData());
	obs_data_set_int(s, "abitrate", 160);
}

static bool truthy(const QString &v)
{
	QString l = v.trimmed().toLower();
	return l == "1" || l == "true" || l == "yes" || l == "on";
}

/* set a value using the encoder's own property type for that key */
static void setTyped(obs_data_t *d, obs_properties_t *props, const QString &key, const QString &v)
{
	QByteArray k = key.toUtf8();
	QByteArray val = v.toUtf8();
	obs_property_t *p = props ? obs_properties_get(props, k.constData()) : nullptr;
	obs_property_type t = p ? obs_property_get_type(p) : OBS_PROPERTY_INVALID;
	if (t == OBS_PROPERTY_LIST) {
		switch (obs_property_list_format(p)) {
		case OBS_COMBO_FORMAT_INT:
			obs_data_set_int(d, k.constData(), v.toLongLong());
			return;
		case OBS_COMBO_FORMAT_FLOAT:
			obs_data_set_double(d, k.constData(), v.toDouble());
			return;
		case OBS_COMBO_FORMAT_BOOL:
			obs_data_set_bool(d, k.constData(), truthy(v));
			return;
		default:
			obs_data_set_string(d, k.constData(), val.constData());
			return;
		}
	}
	switch (t) {
	case OBS_PROPERTY_BOOL:
		obs_data_set_bool(d, k.constData(), truthy(v));
		return;
	case OBS_PROPERTY_INT:
		obs_data_set_int(d, k.constData(), v.toLongLong());
		return;
	case OBS_PROPERTY_FLOAT:
		obs_data_set_double(d, k.constData(), v.toDouble());
		return;
	case OBS_PROPERTY_TEXT:
		obs_data_set_string(d, k.constData(), val.constData());
		return;
	default:
		break;
	}
	/* unknown key: infer */
	bool ok = false;
	QString l = v.trimmed().toLower();
	if (l == "true" || l == "false") {
		obs_data_set_bool(d, k.constData(), l == "true");
		return;
	}
	long long i = v.toLongLong(&ok);
	if (ok) {
		obs_data_set_int(d, k.constData(), i);
		return;
	}
	double f = v.toDouble(&ok);
	if (ok) {
		obs_data_set_double(d, k.constData(), f);
		return;
	}
	obs_data_set_string(d, k.constData(), val.constData());
}

static bool listHasString(obs_properties_t *props, const char *key, const QString &value)
{
	obs_property_t *p = props ? obs_properties_get(props, key) : nullptr;
	if (!p || obs_property_get_type(p) != OBS_PROPERTY_LIST)
		return false;
	for (size_t i = 0; i < obs_property_list_item_count(p); i++) {
		const char *s = obs_property_list_item_string(p, i);
		if (s && value.compare(QString::fromUtf8(s), Qt::CaseInsensitive) == 0)
			return true;
	}
	return false;
}

static obs_data_t *buildVideoEncoderSettings(const char *id, obs_data_t *s)
{
	obs_data_t *d = obs_encoder_defaults(id);
	if (!d)
		d = obs_data_create();
	obs_properties_t *props = obs_get_encoder_properties(id);

	QString rc = QString::fromUtf8(obs_data_get_string(s, "rate_control"));
	if (rc.isEmpty())
		rc = "CBR";
	/* map onto what this encoder actually calls it */
	if (props && obs_properties_get(props, "rate_control")) {
		QStringList candidates{rc};
		if (rc == "VBR")
			candidates << "ABR";
		else if (rc == "ABR")
			candidates << "VBR";
		else if (rc == "CRF")
			candidates << "CQP" << "CQVBR" << "ICQ" << "CQ";
		else if (rc == "CQP")
			candidates << "CRF" << "CQ";
		for (const QString &c : candidates) {
			if (listHasString(props, "rate_control", c)) {
				obs_data_set_string(d, "rate_control", c.toUtf8().constData());
				break;
			}
		}
	}

	int64_t bitrate = obs_data_get_int(s, "bitrate");
	int64_t maxBitrate = obs_data_get_int(s, "max_bitrate");
	int64_t bufSize = obs_data_get_int(s, "buffer_size");
	int64_t cq = obs_data_get_int(s, "cq_level");
	if (bitrate > 0)
		obs_data_set_int(d, "bitrate", bitrate);
	if (rc == "VBR" || rc == "ABR") {
		if (maxBitrate > 0) {
			obs_data_set_int(d, "max_bitrate", maxBitrate);
			if (props && obs_properties_get(props, "limit_bitrate"))
				obs_data_set_bool(d, "limit_bitrate", true);
		}
	}
	if (props && obs_properties_get(props, "use_bufsize")) {
		/* x264: CBR uses VBV = bitrate unless a custom buffer is set */
		obs_data_set_bool(d, "use_bufsize", bufSize > 0);
		obs_data_set_int(d, "buffer_size", bufSize > 0 ? bufSize : bitrate);
	}
	if (rc == "CRF" || rc == "CQP") {
		for (const char *k : {"crf", "cqp", "cqp_value"})
			if (props && obs_properties_get(props, k))
				obs_data_set_int(d, k, cq);
		if (props && obs_properties_get(props, "quality")) /* VideoToolbox: 0-100 */
			obs_data_set_int(d, "quality", std::clamp<int64_t>(100 - cq * 2, 0, 100));
	}
	obs_data_set_int(d, "keyint_sec", std::max<int64_t>(obs_data_get_int(s, "keyint_sec"), 0));

	QString profile = QString::fromUtf8(obs_data_get_string(s, "profile"));
	if (!profile.isEmpty() && props && obs_properties_get(props, "profile"))
		setTyped(d, props, "profile", profile);
	QString preset = QString::fromUtf8(obs_data_get_string(s, "preset"));
	if (!preset.isEmpty()) {
		const char *key = (props && obs_properties_get(props, "preset2")) ? "preset2" : "preset";
		setTyped(d, props, key, preset);
	}
	QString tune = QString::fromUtf8(obs_data_get_string(s, "tune"));
	if (!tune.isEmpty())
		setTyped(d, props, "tune", tune);

	int64_t bf = obs_data_get_int(s, "bframes");
	if (props && obs_properties_get(props, "bf"))
		obs_data_set_int(d, "bf", bf);
	if (props && obs_property_get_type(obs_properties_get(props, "bframes")) == OBS_PROPERTY_BOOL)
		obs_data_set_bool(d, "bframes", bf > 0);
	else if (props && obs_properties_get(props, "bframes"))
		obs_data_set_int(d, "bframes", bf);

	/* anything else: one key=value per line or separated by spaces */
	QString custom = QString::fromUtf8(obs_data_get_string(s, "venc_opts"));
	for (const QString &tok : custom.split(QRegularExpression("[\\s;]+"), Qt::SkipEmptyParts)) {
		qsizetype eq = tok.indexOf('=');
		if (eq > 0)
			setTyped(d, props, tok.left(eq), tok.mid(eq + 1));
	}

	if (props)
		obs_properties_destroy(props);
	return d;
}

/* caller, listener or rendezvous. A "mode=" typed into the address wins over the dropdown:
 * it is what OBS would act on. */
static QString srtModeOf(obs_data_t *s)
{
	const QString server = QString::fromUtf8(obs_data_get_string(s, "server"));
	if (int q = int(server.indexOf('?')); q >= 0) {
		for (const QString &kv : server.mid(q + 1).split('&', Qt::SkipEmptyParts)) {
			if (kv.section('=', 0, 0).trimmed().compare("mode", Qt::CaseInsensitive) != 0)
				continue;
			const QString v = kv.section('=', 1).trimmed().toLower();
			if (v == "listener" || v == "caller" || v == "rendezvous")
				return v;
		}
	}
	const QString mode = QString::fromUtf8(obs_data_get_string(s, "srt_mode")).toLower();
	return mode == "listener" || mode == "rendezvous" ? mode : QStringLiteral("caller");
}

QString ExternalOutputManager::composeStreamUrl(obs_data_t *s, QString *keyOut)
{
	QString proto = QString::fromUtf8(obs_data_get_string(s, "protocol")).toLower();
	QString server = QString::fromUtf8(obs_data_get_string(s, "server")).trimmed();
	if (proto.isEmpty())
		proto = "rtmp";
	if (keyOut)
		keyOut->clear();
	if (proto == "whip") {
		/* WebRTC (OBS 30+): an https endpoint plus a bearer token */
		if (!server.contains("://"))
			server = "https://" + server;
		if (keyOut)
			*keyOut = QString::fromUtf8(obs_data_get_string(s, "key")).trimmed();
		return server;
	}
	if (proto == "rtmp" || proto == "rtmps") {
		if (!server.contains("://"))
			server = proto + "://" + server;
		if (keyOut)
			*keyOut = QString::fromUtf8(obs_data_get_string(s, "key")).trimmed();
		return server;
	}
	if (!server.contains("://"))
		server = proto + "://" + server;
	if (proto != "srt")
		return server;

	QStringList params;
	const QString mode = srtModeOf(s);
	/* options typed into the address: the mode is ours to set (below), and a listener's own
	 * listen_timeout would undo the short rounds */
	if (int q = int(server.indexOf('?')); q >= 0) {
		QStringList kept;
		for (const QString &kv : server.mid(q + 1).split('&', Qt::SkipEmptyParts)) {
			const QString k = kv.section('=', 0, 0).trimmed().toLower();
			if (k != "mode" && !(mode == "listener" && k == "listen_timeout"))
				kept << kv;
		}
		server = server.left(q) + (kept.isEmpty() ? QString() : "?" + kept.join('&'));
	}
	if (mode != "caller")
		params << "mode=" + mode;
	/* OBS's SRT listener cannot be interrupted while it waits for a receiver: stopping or
	 * removing it then blocks OBS until someone connects. Wait in short rounds instead
	 * (microseconds); the output re-arms itself after each one (see outputStopped). */
	if (mode == "listener")
		params << QStringLiteral("listen_timeout=%1").arg(srtListenRoundMs() * 1000); /* microseconds */
	int64_t latency = obs_data_get_int(s, "srt_latency_ms");
	if (latency > 0)
		params << QStringLiteral("latency=%1").arg(latency * 1000); /* libsrt via FFmpeg: microseconds */
	QString pass = QString::fromUtf8(obs_data_get_string(s, "srt_passphrase"));
	if (!pass.isEmpty()) {
		params << "passphrase=" + QString::fromUtf8(QUrl::toPercentEncoding(pass));
		int64_t len = obs_data_get_int(s, "srt_pbkeylen");
		params << QStringLiteral("pbkeylen=%1").arg(len == 24 || len == 32 ? len : 16);
	}
	QString sid = QString::fromUtf8(obs_data_get_string(s, "srt_streamid"));
	if (!sid.isEmpty())
		params << "streamid=" + QString::fromUtf8(QUrl::toPercentEncoding(sid));
	params << "pkt_size=1316";
	if (params.isEmpty())
		return server;
	return server + (server.contains('?') ? "&" : "?") + params.join('&');
}

/* start the next wait of an SRT listener. OBS may still be finishing the last one when it
 * reports the stop, so start a moment later and retry a few times before giving up. */
void ExternalOutputManager::rearmSrtListener(const QString &id, OBSWeakOutput which, int attempt)
{
	QTimer::singleShot(attempt == 0 ? 100 : 500, this, [this, id, which, attempt]() {
		ExternalOutput *o = byId(id);
		/* stopped, removed or restarted by the user meanwhile: leave it */
		OBSOutputAutoRelease same = obs_weak_output_get_output(which);
		if (!o || !o->output || !same || same.Get() != o->output.Get())
			return;
		o->srtRoundStartMs = QDateTime::currentMSecsSinceEpoch();
		if (obs_output_start(o->output)) {
			emit outputStateChanged(id);
			return;
		}
		if (attempt < 5) {
			rearmSrtListener(id, which, attempt + 1);
			return;
		}
		const char *e = obs_output_get_last_error(o->output);
		fail(o, e && *e ? QString::fromUtf8(e) : QStringLiteral("Could not keep listening for an SRT receiver"));
	});
}

bool ExternalOutputManager::isSrtListener(const ExternalOutput *o)
{
	return o && o->kind == "stream" &&
	       QString::fromUtf8(obs_data_get_string(o->settings, "protocol")).toLower() == "srt" &&
	       srtModeOf(o->settings) == "listener";
}

/* ------------------------------------------------------------------ */
/* mix view, encoders, recorder defaults                              */

MixView::~MixView()
{
	if (view) {
		obs_view_set_source(view, 0, nullptr);
		obs_view_set_source(view, 1, nullptr);
		if (video)
			obs_view_remove(view);
		obs_view_destroy(view);
	}
}

QString ExternalOutput::diskWarning() const
{
	if (recFreeBytes < 0 || recFreeBytes >= 5LL * 1024 * 1024 * 1024)
		return QString();
	return QStringLiteral("only %1 GB free").arg((double)recFreeBytes / 1073741824.0, 0, 'f', 1);
}

obs_data_t *ExternalOutput::rec() const
{
	OBSDataAutoRelease r = obs_data_get_obj(settings, "rec");
	return r.Get(); /* still owned by settings */
}

bool ExternalOutputManager::supportsAudio(const QString &)
{
	return true; /* a display output plays its sound on a device chosen for it */
}

bool ExternalOutputManager::carriesAudio(const ExternalOutput *o)
{
	if (!o)
		return false;
	if (o->kind == "display")
		return obs_data_get_string(o->settings, "audio_device")[0] != '\0';
	return supportsAudio(o->kind);
}

QString ExternalOutputManager::audioInputKey(const ExternalOutput *o)
{
	if (!o || !supportsAudio(o->kind) ||
	    (o->kind == "record" && recorderRole(o) != "iso" && recorderRole(o) != "motion"))
		return QString();
	return QString::fromUtf8(obs_data_get_string(o->settings, "audio_input"));
}

/* a call return feed's audio is its own mix of a bus without the guest, unless turned off */
static bool wantsMixMinus(const ExternalOutput *o)
{
	return o && o->kind == "stream" && obs_data_get_bool(o->settings, "call_return") &&
	       (!obs_data_has_user_value(o->settings, "mix_minus") || obs_data_get_bool(o->settings, "mix_minus"));
}

static QString callInputOf(const ExternalOutput *o)
{
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (in && Calls::isCall(in) && Calls::info(in).returnOutput == o->id)
			return in->key;
	}
	return QString();
}

/* what a private mix-minus carries: every input and OBS audio device on the bus, heard as
 * the bus hears it now (live, layered, always-on; fader and mute), except the guest */
/* a source recording the headphone device would send the guest's own voice back to them */
static QString g_loopSource;

static void refreshMixMinus(ExternalOutput *o)
{
	if (!o->audioTap || o->mixMinusOf.isNull())
		return;
	const int bus = std::clamp((int)obs_data_get_int(o->settings, "audio_bus"), 0, kAudioBuses - 1);
	const uint32_t bit = 1u << bus;
	std::vector<InputAudioTap::SourceGate> list;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!in || !in->source || in->key == o->mixMinusOf ||
		    (!g_loopSource.isEmpty() && g_loopSource == QString::fromUtf8(obs_source_get_name(in->source))))
			continue;
		list.push_back({in->source, (in->audioBuses & bit) && ENGINE->isAudible(in->key)});
	}
	for (uint32_t ch = 1; ch <= 6; ch++) { /* Desktop Audio, Mic/Aux */
		OBSSourceAutoRelease g = obs_get_output_source(ch);
		if (g && (g_loopSource.isEmpty() || g_loopSource != QString::fromUtf8(obs_source_get_name(g))))
			list.push_back({g.Get(), (obs_source_get_audio_mixers(g) & bit) != 0});
	}
	o->audioTap->setSources(list);
}

uint32_t ExternalOutputManager::busesInUse() const
{
	uint32_t mask = 0;
	for (const auto &o : m_outputs) {
		if (!o || !carriesAudio(o.get()))
			continue;
		if (o->kind == "record") {
			const QString r = recorderRole(o.get());
			if (r == "button" || r == "extra")
				mask |= (uint32_t)obs_data_get_int(o->settings, "audio_buses");
		}
		else if (audioInputKey(o.get()).isEmpty())
			mask |= 1u << std::clamp((int)obs_data_get_int(o->settings, "audio_bus"), 0, kAudioBuses - 1);
	}
	return mask & kAllAudioBuses;
}

QString ExternalOutputManager::audioLabel(const ExternalOutput *o)
{
	if (!o || !supportsAudio(o->kind))
		return QStringLiteral("-");
	if (!carriesAudio(o))
		return QStringLiteral("No sound");
	if (o->kind == "record" && (recorderRole(o) == "iso" || recorderRole(o) == "motion"))
		return QStringLiteral("The input's own audio (isolated)");
	if (o->kind == "record")
		return OpenMixEngine::busMaskString((uint32_t)obs_data_get_int(o->settings, "audio_buses"));
	const QString key = audioInputKey(o);
	if (!key.isEmpty()) {
		Input *in = ENGINE->inputByKey(key);
		QString who = in ? QStringLiteral("Input %1: %2").arg(ENGINE->indexOf(key) + 1).arg(in->title)
				 : QStringLiteral("Input (removed)");
		return obs_data_get_bool(o->settings, "audio_input_follow") ? who + " (follows fader)" : who;
	}
	if (wantsMixMinus(o))
		return OpenMixEngine::busLongName(std::clamp((int)obs_data_get_int(o->settings, "audio_bus"), 0,
							     kAudioBuses - 1)) +
		       " minus the guest";
	return OpenMixEngine::busLongName(std::clamp((int)obs_data_get_int(o->settings, "audio_bus"), 0, kAudioBuses - 1));
}

/* Recordings made before 0.19 were named "Tallyfox <name> <date> <time>" by default: such
 * targets move to the new default name ("<name> - <date> - <time>") in the same folder. */
static void migrateOldDefaultName(obs_data_t *s)
{
	if (!s)
		return;
	const QString t = QString::fromUtf8(obs_data_get_string(s, "target"));
	static const QRegularExpression old(QStringLiteral("^(.*[/\\\\])Tallyfox \\{name\\} \\{date\\} \\{time\\}(\\.\\w+)$"));
	const QRegularExpressionMatch m = old.match(t);
	if (m.hasMatch())
		obs_data_set_string(s, "target",
				    (m.captured(1) + QLatin1String(ExternalOutputManager::kDefaultFileName) + m.captured(2))
					    .toUtf8()
					    .constData());
}

QString ExternalOutputManager::defaultRecordFolder()
{
	QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
	if (dir.isEmpty())
		dir = QDir::homePath();
	return dir;
}

QString ExternalOutputManager::defaultRecordTarget()
{
	return defaultRecordFolder() + "/" + QLatin1String(kDefaultFileName) + ".mkv";
}

void ExternalOutputManager::ensureRecDefaults(ExternalOutput *o)
{
	if (o->kind == "record")
		migrateOldDefaultName(o->settings);
	{
		OBSDataAutoRelease old = obs_data_get_obj(o->settings, "rec");
		migrateOldDefaultName(old);
	}
	if (!obs_data_has_user_value(o->settings, "audio_bus"))
		obs_data_set_int(o->settings, "audio_bus", 0);
	if (!obs_data_has_user_value(o->settings, "audio_buses"))
		obs_data_set_int(o->settings, "audio_buses", 1);
	OBSDataAutoRelease r = obs_data_get_obj(o->settings, "rec");
	if (r)
		return;
	r = obs_data_create();
	applyStreamDefaults(r);
	/* recording: high bitrate CBR, every bus this output uses */
	obs_data_set_int(r, "bitrate", 25000);
	obs_data_set_int(r, "abitrate", 320);
	obs_data_set_int(r, "audio_buses", 1);
	obs_data_set_bool(r, "multicorder", false);
	obs_data_set_bool(r, "auto", false);
	obs_data_set_bool(r, "shared", false);
	obs_data_set_string(r, "target", defaultRecordTarget().toUtf8().constData());
	obs_data_set_obj(o->settings, "rec", r);
}

OBSEncoder ExternalOutputManager::createVideoEncoder(ExternalOutput *o, obs_data_t *s, const QString &suffix,
						      QString &error)
{
	QString vid = QString::fromUtf8(obs_data_get_string(s, "venc"));
	if (vid.isEmpty() || !encoderExists(vid.toUtf8().constData()))
		vid = defaultVideoEncoder();
	QByteArray vidU = vid.toUtf8();
	QByteArray vname = QStringLiteral("Tallyfox %1 %2video").arg(o->name, suffix).toUtf8();
	OBSDataAutoRelease vs = buildVideoEncoderSettings(vidU.constData(), s);
	if (o->kind == "stream" &&
	    QString::fromUtf8(obs_data_get_string(o->settings, "protocol")).compare("whip", Qt::CaseInsensitive) == 0) {
		/* What OBS's own WHIP service applies to its encoders "for maximum compatibility with
		 * webrtc peers": SPS/PPS before every keyframe (hardware decoders in browsers and
		 * Safari need them to pick up the stream again; without them the picture can play for
		 * one keyframe interval and freeze) and no B-frames. */
		obs_data_set_bool(vs, "repeat_headers", true);
		obs_data_set_int(vs, "bf", 0);
		if (obs_data_get_bool(o->settings, "call_return")) {
			/* a call return is interactive: no look-ahead delay (NVENC) */
			obs_data_set_bool(vs, "lookahead", false);
			/* live commentary: the encoder must not hold frames back */
			obs_properties_t *ep = obs_get_encoder_properties(vidU.constData());
			if (ep) {
				if (listHasString(ep, "tune", "zerolatency"))
					obs_data_set_string(vs, "tune", "zerolatency"); /* x264 */
				else if (listHasString(ep, "tune", "ll"))
					obs_data_set_string(vs, "tune", "ll"); /* NVENC low latency */
				if (listHasString(ep, "latency", "ultra-low"))
					obs_data_set_string(vs, "latency", "ultra-low"); /* QuickSync */
				else if (listHasString(ep, "latency", "low"))
					obs_data_set_string(vs, "latency", "low");
				obs_properties_destroy(ep);
			}
		}
		obs_log(LOG_INFO, "Output '%s': WebRTC encoder settings (SPS/PPS on every keyframe, no B-frames%s)",
			o->name.toUtf8().constData(),
			obs_data_get_bool(o->settings, "call_return") ? ", no look-ahead, low-latency tuning" : "");
	}
	uint32_t cx = (uint32_t)obs_data_get_int(s, "scale_cx");
	uint32_t cy = (uint32_t)obs_data_get_int(s, "scale_cy");
	/* outputs and recorders of the same picture with the same encoding share one encoder:
	 * one hardware session (consumer NVIDIA cards allow only a few) and one encode */
	const QString poolKey = QStringLiteral("v|%1|%2|%3|%4x%5")
					.arg(QString::number((quintptr)o->video(), 16), vid,
					     QString::fromUtf8(obs_data_get_json(vs)))
					.arg(cx >= 16 && cy >= 16 ? cx & ~1u : 0)
					.arg(cx >= 16 && cy >= 16 ? cy & ~1u : 0);
	if (OBSEncoder shared = pooledEncoder(poolKey)) {
		if (obs_encoder_video(shared) == o->video()) {
			obs_log(LOG_INFO, "Output '%s': %sshares the video encoder '%s'", o->name.toUtf8().constData(),
				suffix.toUtf8().constData(), obs_encoder_get_name(shared));
			return shared;
		}
	}
	OBSEncoderAutoRelease venc = obs_video_encoder_create(vidU.constData(), vname.constData(), vs, nullptr);
	if (!venc) {
		error = "Could not create the video encoder " + vid;
		return nullptr;
	}
	obs_encoder_set_video(venc, o->video());
	if (cx >= 16 && cy >= 16) {
		obs_encoder_set_scaled_size(venc, cx & ~1u, cy & ~1u);
		/* As OBS's own outputs do: without a GPU scale type, a texture encoder (NVENC, QSV,
		 * AMF...) is fed the full-size frame, and the picture came out in the top-left corner
		 * with its edges smeared over the rest. Scaling on the GPU also costs the CPU nothing. */
		obs_encoder_set_gpu_scale_type(venc, OBS_SCALE_BICUBIC);
	}
	obs_log(LOG_INFO, "Output '%s': %svideo encoder %s", o->name.toUtf8().constData(),
		suffix.toUtf8().constData(), vidU.constData());
	m_encoderPool.insert(poolKey, OBSGetWeakRef(venc.Get()));
	return OBSEncoder(venc.Get());
}

/* one audio encoder per bus: bus n = OBS mixer / track n+1 */
bool ExternalOutputManager::createAudioEncoders(ExternalOutput *o, obs_data_t *s, uint32_t buses,
						const QString &suffix, std::vector<OBSEncoder> &out, QString &error,
						InputAudioTap *tap)
{
	QString aid = QString::fromUtf8(obs_data_get_string(s, "aenc"));
	if (aid.isEmpty() || !encoderExists(aid.toUtf8().constData()))
		aid = defaultAudioEncoder();
	QByteArray aidU = aid.toUtf8();
	if (tap) {
		/* one input's audio: a single track from its own audio stream (mix 0) */
		OBSDataAutoRelease as = obs_encoder_defaults(aidU.constData());
		if (!as)
			as = obs_data_create();
		int64_t abitrate = obs_data_get_int(s, "abitrate");
		obs_data_set_int(as, "bitrate", abitrate > 0 ? abitrate : 160);
		QByteArray aname = QStringLiteral("Tallyfox %1 %2audio input").arg(o->name, suffix).toUtf8();
		OBSEncoderAutoRelease aenc = obs_audio_encoder_create(aidU.constData(), aname.constData(), as, 0, nullptr);
		if (!aenc) {
			error = "Could not create the audio encoder " + aid;
			return false;
		}
		obs_encoder_set_audio(aenc, tap->audio());
		out.push_back(OBSEncoder(aenc.Get()));
		obs_log(LOG_INFO, "Output '%s': %saudio %s, %s", o->name.toUtf8().constData(),
			suffix.toUtf8().constData(), aidU.constData(), audioLabel(o).toUtf8().constData());
		return true;
	}
	buses &= kAllAudioBuses;
	if (!buses)
		buses = 1;
	for (int b = 0; b < kAudioBuses; b++) {
		if (!(buses & (1u << b)))
			continue;
		OBSDataAutoRelease as = obs_encoder_defaults(aidU.constData());
		if (!as)
			as = obs_data_create();
		int64_t abitrate = obs_data_get_int(s, "abitrate");
		obs_data_set_int(as, "bitrate", abitrate > 0 ? abitrate : 160);
		/* one encoder per bus and encoding, shared by every output that sends it */
		const QString poolKey = QStringLiteral("a|%1|%2|%3").arg(aid).arg(obs_data_get_int(as, "bitrate")).arg(b);
		if (OBSEncoder shared = pooledEncoder(poolKey)) {
			out.push_back(shared);
			continue;
		}
		QByteArray aname =
			QStringLiteral("Tallyfox %1 %2audio %3").arg(o->name, suffix, OpenMixEngine::busLongName(b)).toUtf8();
		OBSEncoderAutoRelease aenc =
			obs_audio_encoder_create(aidU.constData(), aname.constData(), as, (size_t)b, nullptr);
		if (!aenc) {
			error = "Could not create the audio encoder " + aid;
			return false;
		}
		obs_encoder_set_audio(aenc, obs_get_audio());
		m_encoderPool.insert(poolKey, OBSGetWeakRef(aenc.Get()));
		out.push_back(OBSEncoder(aenc.Get()));
	}
	obs_log(LOG_INFO, "Output '%s': %saudio %s, buses %s", o->name.toUtf8().constData(),
		suffix.toUtf8().constData(), aidU.constData(),
		OpenMixEngine::busMaskString(buses).toUtf8().constData());
	return true;
}

/* ------------------------------------------------------------------ */
/* add / remove / routing                                             */

QString ExternalOutputManager::add(const QString &kind, const QString &name)
{
	auto o = std::make_unique<ExternalOutput>();
	o->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	o->kind = kind;
	o->name = name;
	OBSDataAutoRelease s = obs_data_create();
	QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
	if (dir.isEmpty())
		dir = QDir::homePath();
	if (kind == "ndi") {
		obs_data_set_string(s, "ndi_name", name.toUtf8().constData());
		obs_data_set_bool(s, "uses_video", true);
		obs_data_set_bool(s, "uses_audio", true);
	} else if (kind == "display") {
		QList<QScreen *> screens = QGuiApplication::screens();
		/* pick the last screen - usually the external HDMI one */
		int idx = (int)screens.size() - 1;
		if (idx >= 0) {
			obs_data_set_string(s, "screen_name", screens[idx]->name().toUtf8().constData());
			obs_data_set_int(s, "screen_index", idx);
		}
	} else if (kind == "stream") {
		applyStreamDefaults(s);
		obs_data_set_string(s, "protocol", "rtmp");
		obs_data_set_string(s, "server", "rtmp://");
		obs_data_set_string(s, "srt_mode", "caller");
		obs_data_set_int(s, "srt_latency_ms", 200);
		obs_data_set_int(s, "srt_pbkeylen", 16);
		obs_data_set_bool(s, "reconnect", true);
		obs_data_set_int(s, "retry_delay", 2);
		obs_data_set_int(s, "max_retries", 25);
	} else if (kind == "record") {
		applyStreamDefaults(s);
		obs_data_set_int(s, "bitrate", 25000);
		obs_data_set_int(s, "abitrate", 320);
		obs_data_set_string(s, "target", defaultRecordTarget().toUtf8().constData());
	} else if (kind == "replay") {
		/* the last seconds of a picture, kept in memory; every keyframe a second so a replay
		 * can start exactly where it should */
		applyStreamDefaults(s);
		obs_data_set_int(s, "bitrate", 15000);
		obs_data_set_int(s, "abitrate", 192);
		obs_data_set_int(s, "keyint_sec", 1);
		obs_data_set_int(s, "bframes", 0);
		obs_data_set_int(s, "max_time_sec", 30);
	} else if (kind == "ffmpeg") {
		QString path = dir + "/Tallyfox {name} {date} {time}.mkv";
		obs_data_set_string(s, "target", path.toUtf8().constData());
		obs_data_set_string(s, "format_name", "matroska");
		/* NVIDIA's encoder chip when there is one: x264 would take several CPU cores */
		bool nvidia = encoderExists("obs_nvenc_h264_tex") || encoderExists("jim_nvenc");
		obs_data_set_string(s, "video_encoder", nvidia ? "h264_nvenc" : "libx264");
		obs_data_set_int(s, "video_bitrate", 12000);
		obs_data_set_string(s, "video_settings", nvidia ? "preset=p5 tune=hq rc=cbr" : "preset=veryfast");
		obs_data_set_string(s, "audio_encoder", "aac");
		obs_data_set_int(s, "audio_bitrate", 192);
		obs_data_set_int(s, "gop_size", 60);
	}
	o->settings = s.Get();
	ensureRecDefaults(o.get());
	QString id = o->id;
	m_outputs.push_back(std::move(o));
	emit outputsChanged();
	return id;
}

void ExternalOutputManager::remove(const QString &id)
{
	if (ExternalOutput *mc = multiRecorderFor("output:" + id)) {
		const QString mcId = mc->id;
		if (mcId != id)
			remove(mcId);
	}
	for (size_t i = 0; i < m_outputs.size(); i++) {
		if (m_outputs[i]->id == id) {
			teardown(m_outputs[i].get(), true);
			m_outputs.erase(m_outputs.begin() + (std::ptrdiff_t)i);
			emit outputsChanged();
			return;
		}
	}
}

void ExternalOutputManager::canonicalFeed(const QString &feedIn, int overlayMaskIn, QString &feed, uint32_t &mask)
{
	feed = feedIn;
	int overlayMask = overlayMaskIn;
	if (feed.startsWith("output:")) {
		ExternalOutput *t = byId(feed.mid(7));
		if (t && !t->feed.startsWith("output:")) {
			feed = t->feed;
			overlayMask = t->overlayMask;
		}
	}
	if (feed.startsWith("overlay:")) {
		int ch = feed.mid(8).toInt();
		feed = "overlays";
		overlayMask = (ch >= 0 && ch < 31) ? (int)(1u << ch) : 0;
	}
	mask = overlayMask < 0 ? defaultOverlayMask(feed) : (uint32_t)overlayMask;
	if (feed == "clean" && overlayMask < 0)
		mask = 0;
	if (ENGINE->isInitialized())
		mask &= ENGINE->allOverlaysMask();
	if (feed == "multiview")
		mask = 0;
}

QString ExternalOutputManager::mixKey(const ExternalOutput *o)
{
	if (obs_data_get_bool(o->settings, "own_mix"))
		return "own:" + o->id;
	QString feed;
	uint32_t mask = 0;
	canonicalFeed(o->feed, o->overlayMask, feed, mask);
	return feed + "|" + QString::number(mask);
}

/* another running output or recorder renders from this output's mix */
bool ExternalOutputManager::mixShared(const ExternalOutput *o) const
{
	if (!o->mix)
		return false;
	for (const auto &x : m_outputs)
		if (x.get() != o && x->mix == o->mix)
			return true;
	return false;
}

bool ExternalOutputManager::needsBacking(const ExternalOutput *o)
{
	if (!o)
		return true;
	QString feed;
	uint32_t mask = 0;
	canonicalFeed(o->feed, o->overlayMask, feed, mask);
	/* mixes are opaque like Program; a single input or the overlays keep their transparency for keying */
	return feed != "overlays" && !feed.startsWith("input:") && !feed.startsWith("obs:");
}

/* a mix that should be opaque gets black on channel 0 and the picture on channel 1, so where
 * nothing is (an empty mix, a camera that lost its signal) the output sends black at the
 * project's size and frame rate, never a see-through frame */
void ExternalOutputManager::setViewFeed(MixView *mix, bool backed, obs_source_t *feed)
{
	if (!mix || !mix->view)
		return;
	/* Program and clean Program already have the black at the bottom */
	if (feed && (feed == ENGINE->masterSource() || feed == ENGINE->cleanSource()))
		backed = false;
	obs_source_t *black = backed ? ENGINE->blackSource() : nullptr;
	if (!black)
		backed = false;
	obs_source_t *want0 = backed ? black : feed;
	obs_source_t *want1 = backed ? feed : nullptr;
	OBSSourceAutoRelease cur0 = obs_view_get_source(mix->view, 0);
	OBSSourceAutoRelease cur1 = obs_view_get_source(mix->view, 1);
	/* the channel that gets the picture first, so it is never missing for a frame */
	if (backed) {
		if (cur1.Get() != want1)
			obs_view_set_source(mix->view, 1, want1);
		if (cur0.Get() != want0)
			obs_view_set_source(mix->view, 0, want0);
	} else {
		if (cur0.Get() != want0)
			obs_view_set_source(mix->view, 0, want0);
		if (cur1.Get() != want1)
			obs_view_set_source(mix->view, 1, want1);
	}
}

OBSSource ExternalOutputManager::sourceFor(ExternalOutput *o)
{
	/* outputs showing the same picture use the same private mix (if one is needed) */
	const QString key = o->mix ? o->mix->key : mixKey(o);
	return resolveFeed("mix:" + key, o->feed, o->overlayMask);
}

OBSSource ExternalOutputManager::resolveFeed(const QString &mixId, const QString &feedIn, int overlayMask)
{
	if (!ENGINE->isInitialized())
		return nullptr;
	QString feed = feedIn;
	/* "output:<id>": exactly what that output carries (its feed and overlay channels) */
	if (feed.startsWith("output:")) {
		ExternalOutput *o = byId(feed.mid(7));
		if (!o || o->feed.startsWith("output:")) {
			ENGINE->releaseCustomMix(mixId);
			return nullptr;
		}
		feed = o->feed;
		overlayMask = o->overlayMask;
	}
	/* "overlay:<n>": one overlay channel on its own (transparent elsewhere) */
	if (feed.startsWith("overlay:")) {
		int ch = feed.mid(8).toInt();
		feed = "overlays";
		overlayMask = (ch >= 0 && ch < 31) ? (int)(1u << ch) : 0;
	}
	if (feed == "multiview") {
		ENGINE->releaseCustomMix(mixId);
		return ENGINE->multiviewSource();
	}

	QString base;
	if (feed == "program" || feed == "clean")
		base = "program";
	else if (feed == "overlays")
		base = "none";
	else if (feed == "preview")
		base = ENGINE->previewKey().isEmpty() ? QStringLiteral("none") : "input:" + ENGINE->previewKey();
	else if (feed.startsWith("input:") || feed.startsWith("obs:"))
		base = feed;
	else
		base = "program";

	uint32_t mask = overlayMask < 0 ? defaultOverlayMask(feed) : (uint32_t)overlayMask;
	if (feed == "clean" && overlayMask < 0)
		mask = 0;
	uint32_t all = ENGINE->allOverlaysMask();
	mask &= all;

	/* shared sources when nothing custom is needed */
	OBSSource direct;
	if (base == "program" && mask == all)
		direct = ENGINE->masterSource();
	else if (base == "program" && mask == 0)
		direct = ENGINE->cleanSource();
	else if (base == "none" && mask == all)
		direct = ENGINE->overlaysSource();
	else if (base.startsWith("input:") && mask == 0) {
		Input *in = ENGINE->inputByKey(base.mid(6));
		direct = in ? in->sceneSource() : nullptr;
		if (!in) {
			ENGINE->releaseCustomMix(mixId);
			return nullptr;
		}
	} else if (base.startsWith("obs:") && mask == 0) {
		OBSSourceAutoRelease s = obs_get_source_by_uuid(base.mid(4).toUtf8().constData());
		if (!s) {
			ENGINE->releaseCustomMix(mixId);
			return nullptr;
		}
		if (obs_scene_from_source(s))
			direct = s.Get();
	}
	if (direct) {
		ENGINE->releaseCustomMix(mixId);
		return direct;
	}
	return ENGINE->customMix(mixId, base, mask);
}

void ExternalOutputManager::setFeed(const QString &id, const QString &feed)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return;
	o->feed = feed;
	refreshFeeds();
	emit outputStateChanged(id);
}

void ExternalOutputManager::setOverlayMask(const QString &id, int mask)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return;
	o->overlayMask = mask < 0 ? -1 : (mask & 0xFF);
	refreshFeeds();
	emit outputStateChanged(id);
}

void ExternalOutputManager::refreshFeeds()
{
	QStringList restart;
	for (auto &o : m_outputs) {
		if (o->mix) {
			const QString key = mixKey(o.get());
			if (key != o->mix->key) {
				if (mixShared(o.get())) {
					restart << o->id;
					continue;
				}
				/* alone on its render: it simply shows the new picture */
				if (!pictureInUse(o->mix->key, o.get()))
					ENGINE->releaseCustomMix("mix:" + o->mix->key);
				if (m_mixPool.value(o->mix->key).lock() == o->mix)
					m_mixPool.remove(o->mix->key);
				o->mix->key = key;
				if (m_mixPool.value(key).expired())
					m_mixPool.insert(key, o->mix);
			}
		}
		if (o->view()) {
			OBSSource want = sourceFor(o.get());
			setViewFeed(o->mix.get(), needsBacking(o.get()), want);
		}
		if (o->window) {
			auto *d = o->window->findChild<OMDisplay *>();
			OBSSource want = sourceFor(o.get());
			if (d && d->source() != want.Get())
				d->setSource(want);
		}
	}
	for (const QString &id : restart)
		QTimer::singleShot(0, this, [this, id]() { restartOnNewMix(id); });
}

/* something other than `except` shows this picture (a running output, recorder or display) */
bool ExternalOutputManager::pictureInUse(const QString &key, const ExternalOutput *except)
{
	for (const auto &x : m_outputs) {
		if (x.get() == except || !(x->output || x->recOutput || x->window))
			continue;
		if ((x->mix ? x->mix->key : mixKey(x.get())) == key)
			return true;
	}
	return false;
}

/* ------------------------------------------------------------------ */
/* display (HDMI / DisplayPort / projector) output                    */

namespace {
class DisplayOutputWindow : public QWidget {
public:
	DisplayOutputWindow() : QWidget(nullptr, Qt::Window | Qt::FramelessWindowHint)
	{
		setAttribute(Qt::WA_DeleteOnClose);
		setCursor(Qt::BlankCursor);
		setStyleSheet("background:black;");
		auto *l = new QVBoxLayout(this);
		l->setContentsMargins(0, 0, 0, 0);
		/* an output: always drawn every frame, never paused or throttled */
		display = new OMDisplay(this, OMDisplay::Role::Output);
		display->setBackground(0x000000);
		display->setCursor(Qt::BlankCursor);
		l->addWidget(display);
	}
	OMDisplay *display;

protected:
	void keyPressEvent(QKeyEvent *e) override
	{
		/* Shift+Esc closes, so a stray Esc never kills a live output */
		if (e->key() == Qt::Key_Escape && (e->modifiers() & Qt::ShiftModifier))
			close();
		else
			QWidget::keyPressEvent(e);
	}
};
} // namespace

QScreen *ExternalOutputManager::displayScreen(const ExternalOutput *o) const
{
	const QList<QScreen *> screens = QGuiApplication::screens();
	const QString name = QString::fromUtf8(obs_data_get_string(o->settings, "screen_name"));
	const int index = (int)obs_data_get_int(o->settings, "screen_index");
	for (QScreen *s : screens)
		if (!name.isEmpty() && s->name() == name)
			return s;
	if (name.isEmpty() && index >= 0 && index < screens.size())
		return screens[index];
	return nullptr;
}

bool ExternalOutputManager::startDisplay(ExternalOutput *o)
{
	QScreen *screen = displayScreen(o);
	if (!screen) {
		fail(o, QStringLiteral("Display \"%1\" is not connected.")
				.arg(QString::fromUtf8(obs_data_get_string(o->settings, "screen_name"))));
		return false;
	}

	applyScreenMode(o, screen); /* before the window, so it opens at the new size */
	auto *w = new DisplayOutputWindow();
	w->setWindowTitle("Tallyfox Output - " + o->name);
	w->display->setSource(sourceFor(o));
	w->setAttribute(Qt::WA_ShowWithoutActivating); /* the Tallyfox window keeps the keyboard */
	ScreenCover::cover(w, screen);
	o->window = w;
	o->screenGone = false;
	QString id = o->id;
	connect(w, &QObject::destroyed, this, [this, id]() {
		ExternalOutput *out = byId(id);
		if (out && out->window.isNull()) {
			/* closed on the screen itself (Shift+Esc): sound and screen format go too */
			out->deviceAudio.reset();
			out->audioTap.reset();
			releaseScreenMode(out);
			releaseMixIfIdle(out);
			emit outputStateChanged(out->id);
		}
	});
	o->lastError.clear();
	obs_log(LOG_INFO, "Display output '%s' on %s", o->name.toUtf8().constData(),
		screen->name().toUtf8().constData());
	startDisplaySound(o);
	emit outputStateChanged(o->id);
	return true;
}

void ExternalOutputManager::applyScreenMode(ExternalOutput *o, QScreen *screen)
{
	releaseScreenMode(o);
	o->modeNote.clear();
	const QString setting = QString::fromUtf8(obs_data_get_string(o->settings, "screen_mode"));
	if (setting.isEmpty() || !ScreenMode::supported())
		return;
	ScreenMode::Mode mode;
	QString why;
	if (!ScreenMode::resolve(screen, setting, mode, why)) {
		o->modeNote = why + " - the screen keeps its own format";
		obs_log(LOG_WARNING, "Display output '%s': %s", o->name.toUtf8().constData(),
			o->modeNote.toUtf8().constData());
		return;
	}
	const QString err = ScreenMode::acquire(screen, mode);
	if (!err.isEmpty()) {
		o->modeNote = err;
		obs_log(LOG_WARNING, "Display output '%s': screen format %s not set: %s", o->name.toUtf8().constData(),
			mode.label().toUtf8().constData(), err.toUtf8().constData());
		return;
	}
	o->modeScreen = screen->name();
	o->modeNote = why; /* "using the nearest" or nothing */
}

void ExternalOutputManager::releaseScreenMode(ExternalOutput *o)
{
	if (o->modeScreen.isEmpty())
		return;
	ScreenMode::release(o->modeScreen);
	o->modeScreen.clear();
}

void ExternalOutputManager::startDisplaySound(ExternalOutput *o)
{
	o->deviceAudio.reset(); /* before the tap it listens to */
	o->audioTap.reset();
	o->soundNote.clear();
	o->soundLagNote.clear();
	o->soundCheckMs = QDateTime::currentMSecsSinceEpoch();
	const QString dev = QString::fromUtf8(obs_data_get_string(o->settings, "audio_device"));
	if (dev.isEmpty() || !o->window)
		return;
	if (!DeviceAudioOut::deviceExists(dev)) {
		o->soundNote = QStringLiteral("waiting for the sound device \"%1\"")
				       .arg(QString::fromUtf8(obs_data_get_string(o->settings, "audio_device_name")));
		return;
	}
	QString err;
	audio_t *audio = obs_get_audio();
	size_t mix = (size_t)std::clamp((int)obs_data_get_int(o->settings, "audio_bus"), 0, kAudioBuses - 1);
	const QString key = audioInputKey(o);
	if (!key.isEmpty()) {
		Input *in = ENGINE->inputByKey(key);
		if (!in)
			err = "the input chosen for its sound no longer exists";
		else
			o->audioTap = InputAudioTap::create(in->source, obs_data_get_bool(o->settings, "audio_input_follow"),
							    o->name + " / " + in->title, err);
		if (o->audioTap) {
			o->audioTap->setGate(ENGINE->isAudible(key));
			audio = o->audioTap->audio();
			mix = 0;
		}
	}
	if (err.isEmpty())
		o->deviceAudio = DeviceAudioOut::open(audio, mix, dev, err);
	if (!o->deviceAudio) {
		o->audioTap.reset();
		o->soundNote = "no sound: " + err;
		obs_log(LOG_WARNING, "Display output '%s': %s", o->name.toUtf8().constData(),
			o->soundNote.toUtf8().constData());
		return;
	}
	obs_log(LOG_INFO, "Display output '%s': sound (%s) on %s", o->name.toUtf8().constData(),
		audioLabel(o).toUtf8().constData(), DeviceAudioOut::deviceName(dev).toUtf8().constData());
}

/* every second while a display output should have sound: notice a device that went away (an HDMI
 * screen turned off, a wireless link dropped) and pick it up again when it is back */
void ExternalOutputManager::checkDisplaySound(qint64 now)
{
	for (auto &u : m_outputs) {
		ExternalOutput *o = u.get();
		if (o->kind != "display" || !o->window || o->screenGone || !carriesAudio(o) ||
		    now - o->soundCheckMs < 1000)
			continue;
		o->soundCheckMs = now;
		/* debug mode: how the sound keeps up with the device, once a minute */
		if (o->deviceAudio && ActivityLog::enabled() && now - o->soundStatsMs >= 60000) {
			o->soundStatsMs = now;
			obs_log(LOG_INFO, "Display output '%s' sound: %s", o->name.toUtf8().constData(),
				o->deviceAudio->stats().toUtf8().constData());
		}
		const QString dev = QString::fromUtf8(obs_data_get_string(o->settings, "audio_device"));
		const bool present = DeviceAudioOut::deviceExists(dev);
		if (o->deviceAudio && o->deviceAudio->alive() && present) {
			/* OBS delivering its audio unevenly (a very busy computer) makes the sound wait
			 * longer before it plays: say so when that is enough to see on lips */
			const int ms = o->deviceAudio->heldBackMs();
			const QString lag = ms > 100 ? QStringLiteral("sound %1 ms behind (the computer is very busy)")
							       .arg((ms + 5) / 10 * 10)
						     : QString();
			if (lag != o->soundLagNote) {
				o->soundLagNote = lag;
				emit outputStateChanged(o->id);
			}
			continue;
		}
		if (o->deviceAudio) {
			obs_log(LOG_WARNING, "Display output '%s': the sound device went away", o->name.toUtf8().constData());
			o->deviceAudio.reset();
			o->audioTap.reset();
			o->soundLagNote.clear();
			o->soundNote = QStringLiteral("waiting for the sound device \"%1\"")
					       .arg(QString::fromUtf8(obs_data_get_string(o->settings, "audio_device_name")));
			emit outputStateChanged(o->id);
		}
		if (present) {
			startDisplaySound(o);
			emit outputStateChanged(o->id);
		}
	}
}

void ExternalOutputManager::followScreens()
{
	for (auto &u : m_outputs) {
		ExternalOutput *o = u.get();
		if (o->kind != "display" || !o->window)
			continue;
		QWidget *w = o->window;
		QScreen *screen = displayScreen(o);
		if (!screen) {
			if (!o->screenGone) {
				/* never left on another screen (it would cover the Tallyfox window) */
				o->screenGone = true;
				w->hide();
				o->deviceAudio.reset();
				o->audioTap.reset();
				releaseScreenMode(o);
				obs_log(LOG_WARNING, "Display output '%s': its screen was disconnected; it comes back when "
						     "the screen does", o->name.toUtf8().constData());
				emit outputStateChanged(o->id);
			}
			continue;
		}
		if (o->screenGone) {
			o->screenGone = false;
			obs_log(LOG_INFO, "Display output '%s': its screen is back", o->name.toUtf8().constData());
			applyScreenMode(o, screen);
			ScreenCover::cover(w, screen);
			startDisplaySound(o);
			emit outputStateChanged(o->id);
		} else if (w->geometry() != screen->geometry()) {
			ScreenCover::cover(w, screen); /* its format changed: fill it again */
		}
	}
}

/* ------------------------------------------------------------------ */
/* start / stop                                                       */

void ExternalOutputManager::fail(ExternalOutput *o, const QString &error)
{
	o->lastError = error;
	obs_log(LOG_WARNING, "External output '%s' failed: %s", o->name.toUtf8().constData(),
		error.toUtf8().constData());
	teardownMain(o, false, false);
	releaseMixIfIdle(o);
	emit outputStateChanged(o->id);
}

void ExternalOutputManager::failRec(ExternalOutput *o, const QString &error)
{
	o->recError = error;
	obs_log(LOG_WARNING, "Recording of output '%s' failed: %s", o->name.toUtf8().constData(),
		error.toUtf8().constData());
	teardownRec(o, false, false);
	releaseMixIfIdle(o);
	emit outputStateChanged(o->id);
}

bool ExternalOutputManager::ensureMix(ExternalOutput *o, QString &error)
{
	if (o->mix)
		return true;
	const QString key = mixKey(o);
	if (std::shared_ptr<MixView> shared = m_mixPool.value(key).lock()) {
		/* the same picture is already rendered for another output: use it */
		o->mix = shared;
		obs_log(LOG_INFO, "Output '%s' shares the render of '%s'", o->name.toUtf8().constData(),
			key.toUtf8().constData());
		return true;
	}
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi)) {
		error = "Video not initialised";
		return false;
	}
	auto mix = std::make_shared<MixView>();
	mix->key = key;
	mix->view = obs_view_create();
	setViewFeed(mix.get(), needsBacking(o), resolveFeed("mix:" + key, o->feed, o->overlayMask));
	mix->video = obs_view_add2(mix->view, &ovi);
	if (!mix->video) {
		error = "Could not create a video mix for this output";
		return false; /* MixView destructor cleans up */
	}
	o->mix = mix;
	m_mixPool.insert(key, mix);
	return true;
}

void ExternalOutputManager::releaseMixIfIdle(ExternalOutput *o)
{
	if (o->output || o->recOutput || o->window)
		return;
	const QString key = o->mix ? o->mix->key : mixKey(o);
	o->mix.reset();
	/* the private mix scene goes once nothing shows that picture any more */
	if (pictureInUse(key, o))
		return;
	ENGINE->releaseCustomMix("mix:" + key);
	for (auto it = m_mixPool.begin(); it != m_mixPool.end();)
		it = it.value().expired() ? m_mixPool.erase(it) : std::next(it);
}

OBSEncoder ExternalOutputManager::pooledEncoder(const QString &key)
{
	auto it = m_encoderPool.find(key);
	if (it == m_encoderPool.end())
		return nullptr;
	OBSEncoder e = OBSGetStrongRef(it.value());
	if (!e)
		m_encoderPool.erase(it);
	return e;
}

/* An output on a shared render can't show another picture by itself: it restarts on a
 * render of the new one (with its recorder). Outputs alone on their render switch live. */
void ExternalOutputManager::restartOnNewMix(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return;
	const bool wasOut = o->output != nullptr;
	const bool wasRec = o->kind != "record" && o->recOutput != nullptr;
	obs_log(LOG_INFO, "Output '%s' changes to a picture another output doesn't share: restarting it on its own render",
		o->name.toUtf8().constData());
	if (wasRec)
		stopRecording(id);
	if (wasOut)
		stop(id);
	if (wasOut)
		start(id);
	if (wasRec)
		startRecording(id);
}

/* Every file name handed out this session: two recorders starting together (MultiCorder,
 * the same file name on two outputs) can't pick the same file before either has created it. */
static QSet<QString> g_usedTargets;

static bool targetTaken(const QString &path)
{
	return g_usedTargets.contains(QDir::cleanPath(path)) || QFileInfo::exists(path);
}

static const QStringList &recordExtensions()
{
	static const QStringList exts = {"mkv", "mov", "mp4", "m4v", "ts", "m2ts", "flv", "mxf", "avi", "nut", "webm"};
	return exts;
}

/* The file template with the blanks filled: empty = the default name in the default folder,
 * a folder alone = the default name in that folder, no extension = .mkv */
static QString completeTemplate(QString t, bool isFile)
{
	t = t.trimmed();
	if (!isFile)
		return t;
	if (t.isEmpty())
		return ExternalOutputManager::defaultRecordTarget();
	if (t.contains("://"))
		return t;
	if (t == "~")
		t = QDir::homePath() + "/";
	else if (t.startsWith("~/"))
		t = QDir::homePath() + t.mid(1);
	if (t.endsWith('/') || t.endsWith('\\') || QFileInfo(t).isDir())
		return QDir(t).absolutePath() + "/" + QLatin1String(ExternalOutputManager::kDefaultFileName) + ".mkv";
	if (QDir::isRelativePath(t))
		t = ExternalOutputManager::defaultRecordFolder() + "/" + t;
	if (!recordExtensions().contains(QFileInfo(t).suffix().toLower()))
		t += ".mkv";
	const QFileInfo fi(t);
	if (fi.completeBaseName().isEmpty()) /* just ".mkv": the default name */
		t = fi.path() + "/" + QLatin1String(ExternalOutputManager::kDefaultFileName) + "." + fi.suffix();
	return t;
}

/* FLV holds one audio track: given more, FFmpeg's muxer writes nothing at all, so a
 * recording to .flv keeps only the first of its tracks */
static uint32_t tracksForFile(obs_data_t *s, uint32_t buses)
{
	if (!(buses & (buses - 1)))
		return buses;
	const QString t = completeTemplate(QString::fromUtf8(obs_data_get_string(s, "target")), true);
	if (QFileInfo(t).suffix().compare(QLatin1String("flv"), Qt::CaseInsensitive) != 0)
		return buses;
	return buses & (~buses + 1);
}

static QString fillPlaceholders(QString t, const QString &name, const QDateTime &now)
{
	QString safeName = name;
	safeName.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
	t.replace("{name}", safeName);
	t.replace("{date}", now.toString("yyyy-MM-dd"));
	t.replace("{time}", now.toString("HH.mm.ss")); /* 24-hour clock; ':' isn't allowed in file names */
	return t;
}

ExternalOutputManager::RecordTarget ExternalOutputManager::nextTarget(obs_data_t *s, const QString &name, bool isFile)
{
	RecordTarget r;
	const QDateTime now = QDateTime::currentDateTime();
	QString tpl = completeTemplate(QString::fromUtf8(obs_data_get_string(s, "target")), isFile);
	if (!isFile || tpl.contains("://")) {
		r.path = fillPlaceholders(tpl, name, now);
		return r;
	}
	QFileInfo fi(tpl);
	const QString dir = fi.path();
	QString ext = fi.suffix();
	QString base = fi.fileName();
	base.chop(ext.size() + 1);
	ext = "." + ext;
	if (obs_data_get_bool(s, "number")) {
		/* "Heat 1" records Heat 1, then the file name moves on to Heat 2 (keeping leading
		 * zeros: Take 007 -> Take 008). No number yet: " 1" is added. A number already
		 * used on disk is skipped. */
		static const QRegularExpression trailing(QStringLiteral("^(.*?)(\\d+)$"));
		const QRegularExpressionMatch m = trailing.match(base);
		QString prefix = base + " ";
		qint64 n = 1;
		int width = 1;
		if (m.hasMatch() && m.captured(2).size() <= 15) {
			prefix = m.captured(1);
			n = m.captured(2).toLongLong();
			width = (int)m.captured(2).size();
		}
		for (int guard = 0; guard < 100000; guard++, n++) {
			const QString num = QStringLiteral("%1").arg(n, width, 10, QLatin1Char('0'));
			const QString cand = dir + "/" + fillPlaceholders(prefix + num, name, now) + ext;
			if (!targetTaken(cand)) {
				r.path = cand;
				r.number = n;
				r.nextTemplate = dir + "/" + prefix + QStringLiteral("%1").arg(n + 1, width, 10, QLatin1Char('0')) + ext;
				return r;
			}
		}
	}
	/* never record over an earlier file (a fixed file name, two starts in the same second,
	 * or an output restarted on a new feed): "name (2).mkv", "name (3).mkv"... */
	QString target = dir + "/" + fillPlaceholders(base, name, now) + ext;
	if (targetTaken(target)) {
		QFileInfo ti(target);
		const QString tb = ti.absolutePath() + "/" + ti.completeBaseName();
		for (int n = 2; n < 100000; n++) {
			const QString cand = QStringLiteral("%1 (%2)%3").arg(tb).arg(n).arg(ext);
			if (!targetTaken(cand)) {
				target = cand;
				break;
			}
		}
	}
	r.path = target;
	return r;
}

void ExternalOutputManager::commitTarget(obs_data_t *s, const RecordTarget &t)
{
	if (!t.path.contains("://"))
		g_usedTargets.insert(QDir::cleanPath(t.path));
	if (!t.nextTemplate.isEmpty())
		obs_data_set_string(s, "target", t.nextTemplate.toUtf8().constData());
}

QString ExternalOutputManager::previewTarget(obs_data_t *s, const QString &name)
{
	return nextTarget(s, name, true).path;
}

static QString stopCodeText(int code, const QString &proto, bool isCallReturn)
{
	const bool whip = proto == "whip";
	const bool isSrtLike = !whip && !proto.isEmpty() && !proto.startsWith("rtmp");
	if (whip && code == OBS_OUTPUT_CONNECT_FAILED)
		/* OBS gives up after 8 s; VDO.Ninja's relay only answers while the viewer page is open */
		return isCallReturn ? "The guest's page did not take the return feed: it is not open, or it is an "
				      "older link (send the current link from the call window)"
				    : "No usable answer from the WHIP server (no reply within 8 seconds, or a reply "
				      "that is not a WebRTC answer)";
	if (whip && code == OBS_OUTPUT_INVALID_STREAM)
		return "The WHIP server refused the connection (check the URL and bearer token)";
	if (whip && code == OBS_OUTPUT_ERROR)
		return isCallReturn
			       ? "WebRTC could not reach the guest, even through the relay servers. Check that "
				 "the guest's page is still open, then try again (the feed retries by itself)"
			       : "WebRTC connection failed (a firewall may be blocking UDP)";
	switch (code) {
	case OBS_OUTPUT_SUCCESS:
		return "Output stopped";
	case OBS_OUTPUT_BAD_PATH:
		return "Invalid path or URL";
	case OBS_OUTPUT_CONNECT_FAILED:
		return "Could not connect to the server";
	case OBS_OUTPUT_INVALID_STREAM:
		return isSrtLike ? "Could not connect - check the address, port, SRT mode, passphrase and stream ID"
				 : "Invalid stream key";
	case OBS_OUTPUT_DISCONNECTED:
		return "Disconnected from the server";
	case OBS_OUTPUT_NO_SPACE:
		return "Disk full";
	case OBS_OUTPUT_ENCODE_ERROR:
		return "Encoder error";
	default:
		return QStringLiteral("Output stopped (code %1)").arg(code);
	}
}

/* an output or recorder stopped (on request, or by itself: disconnect, disk full, device lost...) */
void ExternalOutputManager::outputStopped(void *data, calldata_t *cd)
{
	auto *self = static_cast<ExternalOutputManager *>(data);
	auto *out = static_cast<obs_output_t *>(calldata_ptr(cd, "output"));
	int code = (int)calldata_int(cd, "code");
	const char *lastError = calldata_string(cd, "last_error");
	QString err = lastError && *lastError ? QString::fromUtf8(lastError) : QString();
	if (err.isEmpty() && out) {
		const char *e = obs_output_get_last_error(out);
		if (e && *e)
			err = QString::fromUtf8(e);
	}
	OBSWeakOutputAutoRelease weak = obs_output_get_weak_output(out);
	OBSWeakOutput keep = weak.Get();
	QMetaObject::invokeMethod(
		self,
		[self, keep, code, err]() {
			/* Gone by now: it was let go of after it stopped, and a new output may have been
			 * made at the same address (a restart), which a pointer comparison can't tell from it. */
			OBSOutputAutoRelease stopped = obs_weak_output_get_output(keep);
			if (!stopped)
				return;
			for (auto &o : self->m_outputs) {
				bool isMain = o->output && o->output.Get() == stopped.Get();
				bool isRec = o->recOutput && o->recOutput.Get() == stopped.Get();
				if (!isMain && !isRec)
					continue;
				QString proto = isMain && o->kind == "stream"
							? QString::fromUtf8(obs_data_get_string(o->settings, "protocol")).toLower()
							: QString();
				/* An SRT listener whose wait ran out, or whose receiver left: wait again.
				 * OBS reports the timeout with a different code per system, so tell it
				 * apart from real failures by how long the round lasted. */
				const qint64 now = QDateTime::currentMSecsSinceEpoch();
				if (isMain && isSrtListener(o.get()) && code != OBS_OUTPUT_SUCCESS &&
				    code != OBS_OUTPUT_BAD_PATH && code != OBS_OUTPUT_ENCODE_ERROR &&
				    now - o->srtRoundStartMs >= kSrtMinRoundMs) {
					o->srtRoundStartMs = now;
					self->rearmSrtListener(o->id, keep, 0);
					return;
				}
				QString msg = err.isEmpty() ? stopCodeText(code, proto, obs_data_get_bool(o->settings, "call_return"))
							    : err;
				/* a recording never just ends: it carries on in a new file */
				if (isRec || o->kind == "record") {
					self->recoverRecording(o.get(), isRec, msg);
					return;
				}
				if (isMain)
					self->fail(o.get(), msg);
				else
					self->failRec(o.get(), msg);
				return;
			}
		},
		Qt::QueuedConnection);
}

QString ExternalOutputManager::replayFolder()
{
	return defaultRecordFolder() + "/Tallyfox Replays";
}

/* a replay buffer wrote its file (on an OBS thread): tell the replay inputs, on the UI thread */
void ExternalOutputManager::replaySavedSignal(void *data, calldata_t *)
{
	/* OBS 30 sends "saved" without saying which output: look at every replay buffer's last file on
	 * the UI thread and report the ones that changed (o->recPath keeps the last one reported) */
	auto *self = static_cast<ExternalOutputManager *>(data);
	QMetaObject::invokeMethod(
		self,
		[self]() {
			for (auto &o : self->m_outputs) {
				if (o->kind != "replay" || !o->output)
					continue;
				calldata_t pc = {};
				proc_handler_call(obs_output_get_proc_handler(o->output), "get_last_replay", &pc);
				const char *p = calldata_string(&pc, "path");
				const QString path = p ? QString::fromUtf8(p) : QString();
				calldata_free(&pc);
				if (path.isEmpty() || path == o->recPath)
					continue;
				o->recPath = path;
				obs_log(LOG_INFO, "Replay buffer '%s' saved %s", o->name.toUtf8().constData(),
					path.toUtf8().constData());
				emit self->replaySaved(o->id, path);
			}
		},
		Qt::QueuedConnection);
}

bool ExternalOutputManager::saveReplay(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o || o->kind != "replay" || !o->output || !obs_output_active(o->output))
		return false;
	calldata_t cd = {};
	proc_handler_call(obs_output_get_proc_handler(o->output), "save", &cd);
	calldata_free(&cd);
	return true;
}

void ExternalOutputManager::recoverRecording(ExternalOutput *o, bool isRec, const QString &why, bool stillRunning)
{
	const qint64 now = QDateTime::currentMSecsSinceEpoch();
	const QString id = o->id;
	auto &tries = o->recRecoveries;
	tries.erase(std::remove_if(tries.begin(), tries.end(), [now](qint64 t) { return now - t > 120000; }),
		    tries.end());
	const QString lost = QFileInfo(o->recPath).fileName();
	o->recWatchFileSize = -1;
	if (stillRunning) {
		/* OBS still thinks it records (its muxer died or hangs): stop it for good first */
		if (isRec)
			teardownRec(o, false, true);
		else
			teardownMain(o, false, true);
		releaseMixIfIdle(o);
	} else if (isRec) {
		failRec(o, why);
	} else {
		fail(o, why);
	}
	/* a full disk doesn't get better by trying again: say so at once */
	const QString folder = QFileInfo(o->recPath).absolutePath();
	const QStorageInfo disk(folder);
	const bool diskFull = !o->recPath.isEmpty() && disk.isValid() && disk.bytesAvailable() >= 0 &&
			      disk.bytesAvailable() < 100LL * 1024 * 1024;
	if (tries.size() >= 5 || diskFull) {
		const QString msg = diskFull ? QStringLiteral("Recording stopped: the disk is full (%1)").arg(folder)
					     : QStringLiteral("Recording stopped: %1 (gave up after 5 restarts in 2 "
							      "minutes)")
						       .arg(why);
		if (isRec)
			o->recError = msg;
		else
			o->lastError = msg;
		obs_log(LOG_ERROR, "Recording of '%s' %s", o->name.toUtf8().constData(),
			diskFull ? QStringLiteral("stopped for good: the disk is full (%1)").arg(folder).toUtf8().constData()
				 : QStringLiteral("stopped for good: %1").arg(why).toUtf8().constData());
		emit outputStateChanged(id);
		return;
	}
	tries.push_back(now);
	const QString msg = QStringLiteral("Recording interrupted (%1); continuing in a new file…").arg(why);
	if (isRec) {
		o->recError = msg;
		o->recRecoverPending = true;
	} else {
		o->lastError = msg;
		o->mainRecoverPending = true;
	}
	obs_log(LOG_WARNING, "Recording of '%s' stopped by itself (%s) after %s; restarting it in a new file",
		o->name.toUtf8().constData(), why.toUtf8().constData(), lost.toUtf8().constData());
	emit outputStateChanged(id);
	/* a short pause: the old muxer lets go of its file and the encoder is released */
	const int delay = 1000 + 1000 * (int)(tries.size() - 1);
	QTimer::singleShot(delay, this, [this, id, isRec]() {
		ExternalOutput *p = byId(id);
		if (!p || !(isRec ? p->recRecoverPending : p->mainRecoverPending))
			return; /* stopped (or restarted) meanwhile */
		const bool ok = isRec ? startRecording(id) : start(id);
		p = byId(id);
		if (!p)
			return;
		if (ok) {
			obs_log(LOG_INFO, "Recording of '%s' continues in %s", p->name.toUtf8().constData(),
				p->recPath.toUtf8().constData());
			if (isRec)
				p->recError = QStringLiteral("Recovered after an interruption at %1")
						      .arg(QTime::currentTime().toString("HH:mm:ss"));
		} else {
			const QString e = isRec ? p->recError : p->lastError;
			recoverRecording(p, isRec, e.isEmpty() ? QStringLiteral("could not restart") : e);
		}
	});
}

bool ExternalOutputManager::start(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return false;
	if (isActive(id))
		return true;
	if (isSrtListener(o)) {
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		if (now < o->srtPortFreeAtMs) {
			if (!o->srtStartPending) {
				o->srtStartPending = true;
				QTimer::singleShot(int(o->srtPortFreeAtMs - now) + 50, this, [this, id]() {
					ExternalOutput *p = byId(id);
					if (!p || !p->srtStartPending)
						return; /* stopped meanwhile */
					p->srtStartPending = false;
					p->srtPortFreeAtMs = 0;
					start(id);
					emit outputStateChanged(id);
				});
			}
			emit outputStateChanged(id);
			return true;
		}
	}
	o->srtStartPending = false;
	if (o->kind == "record" && !o->mainRecoverPending)
		o->renameTo.clear(); /* a new recording keeps its own name; one carrying on keeps the new name */
	o->mainRecoverPending = false;
	teardownMain(o, false);
	ensureRecDefaults(o);

	if (!ENGINE->isInitialized()) {
		o->lastError = "Engine not ready";
		return false;
	}
	if (o->kind == "display") {
		bool ok = startDisplay(o);
		if (ok && obs_data_get_bool(o->rec(), "auto"))
			startRecording(id);
		return ok;
	}

	QString proto = QString::fromUtf8(obs_data_get_string(o->settings, "protocol")).toLower();
	const char *type = "decklink_output";
	if (o->kind == "ndi")
		type = "ndi_output";
	else if (o->kind == "ffmpeg")
		type = "ffmpeg_output";
	else if (o->kind == "record")
		type = "ffmpeg_muxer";
	else if (o->kind == "replay")
		type = "replay_buffer";
	else if (o->kind == "stream")
		type = (proto == "srt" || proto == "rist") ? "ffmpeg_mpegts_muxer"
		       : proto == "whip"                   ? "whip_output"
							   : "rtmp_output";
	/* call return feeds use Tallyfox's own WebRTC sender: it puts every network route
	 * (including TURN relays) into the offer, so guests on other networks can connect */
	if (o->kind == "stream" && proto == "whip" && obs_data_get_bool(o->settings, "call_return") &&
	    tallyfoxWhipAvailable())
		type = TALLYFOX_WHIP_OUTPUT_ID;

	if (o->kind == "stream" && proto == "whip") {
		/* WebRTC needs Opus audio and no B-frames */
		obs_data_set_string(o->settings, "aenc", "ffmpeg_opus");
		obs_data_set_int(o->settings, "bframes", 0);
	}

	if (!outputTypeExists(type)) {
		fail(o, o->kind == "ndi"        ? "NDI output not available - install the DistroAV plugin."
			: o->kind == "decklink" ? "DeckLink output not available - install Blackmagic Desktop Video."
						: QStringLiteral("%1 is not available in this OBS build%2.")
							  .arg(type)
							  .arg(proto == "whip" ? " (WHIP needs OBS 30 or newer)" : ""));
		return false;
	}

	OBSDataAutoRelease outSettings = obs_data_create();
	RecordTarget recTarget;
	if (o->kind == "ffmpeg") {
		const RecordTarget t = nextTarget(o->settings, o->name, false);
		const QString target = t.path;
		obs_data_set_string(o->settings, "url", target.toUtf8().constData());
		if (!target.contains("://"))
			QDir().mkpath(QFileInfo(target).absolutePath());
		obs_data_apply(outSettings, o->settings);
	} else if (o->kind == "record") {
		recTarget = nextTarget(o->settings, o->name, true);
		const QString &target = recTarget.path;
		if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
			fail(o, "Can't create the folder " + QFileInfo(target).absolutePath());
			return false;
		}
		obs_data_set_string(outSettings, "path", target.toUtf8().constData());
		obs_data_set_string(outSettings, "muxer_settings", obs_data_get_string(o->settings, "muxer_settings"));
	} else if (o->kind == "replay") {
		/* saved replays go to a folder of their own (each is a few MB; delete them when you like) */
		const QString dir = replayFolder();
		if (!QDir().mkpath(dir)) {
			fail(o, "Can't create the folder " + dir);
			return false;
		}
		obs_data_set_string(outSettings, "directory", dir.toUtf8().constData());
		obs_data_set_string(outSettings, "format", "Replay %CCYY-%MM-%DD %hh-%mm-%ss");
		obs_data_set_string(outSettings, "extension", "mkv");
		obs_data_set_bool(outSettings, "allow_spaces", true);
		obs_data_set_int(outSettings, "max_time_sec",
				 std::clamp<int64_t>(obs_data_get_int(o->settings, "max_time_sec"), 5, 600));
		obs_data_set_int(outSettings, "max_size_mb", 4096);
	} else if (o->kind == "ndi") {
		if (!obs_data_has_user_value(o->settings, "ndi_name"))
			obs_data_set_string(o->settings, "ndi_name", o->name.toUtf8().constData());
		obs_data_apply(outSettings, o->settings);
	} else if (o->kind == "decklink") {
		obs_data_apply(outSettings, o->settings);
	}

	QString err;
	if (!ensureMix(o, err)) {
		fail(o, err);
		return false;
	}

	int bus = std::clamp((int)obs_data_get_int(o->settings, "audio_bus"), 0, kAudioBuses - 1);
	bool encoded = o->kind == "stream" || o->kind == "record" || o->kind == "replay";

	/* one input's audio on its own instead of a bus */
	o->audioTap.reset();
	o->mixMinusOf = QString();
	const QString audioKey = audioInputKey(o);
	if (!audioKey.isEmpty()) {
		Input *ain = ENGINE->inputByKey(audioKey);
		if (!ain) {
			fail(o, "The input chosen for this output's audio no longer exists");
			return false;
		}
		if (o->kind == "record" && !(obs_source_get_output_flags(ain->source) & OBS_SOURCE_AUDIO))
			o->audioTap = InputAudioTap::createMix(o->name, err); /* no sound: a silent track */
		else
			o->audioTap = InputAudioTap::create(ain->source,
							    obs_data_get_bool(o->settings, "audio_input_follow"),
							    o->name + " / " + ain->title, err);
		if (!o->audioTap) {
			fail(o, err);
			return false;
		}
		o->audioTap->setGate(ENGINE->isAudible(audioKey));
	} else if (wantsMixMinus(o)) {
		/* its own mix: unlimited guests, no bus used up per guest */
		o->audioTap = InputAudioTap::createMix(o->name, err);
		if (!o->audioTap) {
			fail(o, err);
			return false;
		}
		o->mixMinusOf = callInputOf(o);
		if (o->mixMinusOf.isNull())
			o->mixMinusOf = QStringLiteral(""); /* no guest found: the whole bus */
		refreshMixMinus(o);
	}

	if (encoded) {
		o->videoEncoder = createVideoEncoder(o, o->settings, QString(), err);
		/* recorders can carry several buses as separate tracks; streams carry one */
		uint32_t buses = o->kind == "record"
					 ? tracksForFile(o->settings, (uint32_t)obs_data_get_int(o->settings, "audio_buses"))
					 : (1u << bus);
		if (!o->videoEncoder || !createAudioEncoders(o, o->settings, buses, QString(), o->audioEncoders, err,
							     o->audioTap.get())) {
			fail(o, err);
			return false;
		}
	}

	QByteArray name = QStringLiteral("Tallyfox Output: %1").arg(o->name).toUtf8();
	OBSOutputAutoRelease out = obs_output_create(type, name.constData(), outSettings, nullptr);
	if (!out) {
		fail(o, "Could not create output");
		return false;
	}
	o->output = out.Get();
	signal_handler_connect(obs_output_get_signal_handler(o->output), "stop", outputStopped, this);

	if (encoded) {
		obs_output_set_video_encoder(o->output, o->videoEncoder);
		for (size_t i = 0; i < o->audioEncoders.size(); i++)
			obs_output_set_audio_encoder(o->output, o->audioEncoders[i], i);
	} else {
		if (o->audioTap) {
			obs_output_set_media(o->output, o->video(), o->audioTap->audio());
			obs_output_set_mixers(o->output, 1); /* the input's own audio stream */
		} else {
			obs_output_set_media(o->output, o->video(), obs_get_audio());
			obs_output_set_mixers(o->output, (size_t)1 << bus); /* raw audio from the chosen bus */
		}
	}

	if (o->kind == "stream") {
		QString key;
		QString url = composeStreamUrl(o->settings, &key);
		if (url.endsWith("://")) {
			fail(o, "No server URL set");
			return false;
		}
		OBSDataAutoRelease ss = obs_data_create();
		obs_data_set_string(ss, "server", url.toUtf8().constData());
		obs_data_set_string(ss, "key", key.toUtf8().constData());
		obs_data_set_bool(ss, "use_auth", false);
		if (proto == "whip")
			obs_data_set_string(ss, "bearer_token", key.toUtf8().constData());
		OBSServiceAutoRelease svc = obs_service_create_private(proto == "whip" ? "whip_custom" : "rtmp_custom",
								       name.constData(), ss);
		if (!svc) {
			fail(o, "Could not create the stream service");
			return false;
		}
		o->service = svc.Get();
		obs_output_set_service(o->output, o->service);
		/* an SRT listener re-arms itself as soon as its receiver leaves (outputStopped):
		 * OBS's own reconnect would wait longer and longer between short listens */
		bool reconnect = obs_data_get_bool(o->settings, "reconnect") && !isSrtListener(o);
		obs_output_set_reconnect_settings(o->output,
						  reconnect ? (int)obs_data_get_int(o->settings, "max_retries") : 0,
						  (int)std::max<int64_t>(1, obs_data_get_int(o->settings, "retry_delay")));
		QString safe = url;
		safe.replace(QRegularExpression("passphrase=[^&]*"), "passphrase=***");
		obs_log(LOG_INFO, "Output '%s' streaming to %s", o->name.toUtf8().constData(),
			safe.toUtf8().constData());
	}

	o->srtRoundStartMs = QDateTime::currentMSecsSinceEpoch();
	if (o->kind == "replay")
		signal_handler_connect(obs_output_get_signal_handler(o->output), "saved", replaySavedSignal, this);
	if (!obs_output_start(o->output)) {
		const char *e = obs_output_get_last_error(o->output);
		QString msg = e && *e ? QString::fromUtf8(e)
			      : o->kind == "decklink"
				      ? "Failed to start. Check the device is free and that the selected mode's frame rate "
					"matches OBS (Settings > Video)."
			      : o->kind == "stream" ? "Failed to connect. Check the server URL / stream key and network."
						    : "Failed to start.";
		fail(o, msg);
		return false;
	}
	o->lastError.clear();
	o->lastBytes = 0;
	o->lastStatsMs = QDateTime::currentMSecsSinceEpoch();
	o->kbps = 0;
	if (o->kind == "record") {
		commitTarget(o->settings, recTarget);
		obs_data_set_string(o->settings, "last_path", recTarget.path.toUtf8().constData());
		o->recPath = recTarget.path;
		o->recStartMs = o->lastStatsMs;
		obs_log(LOG_INFO, "Recorder '%s' writing %s", o->name.toUtf8().constData(),
			recTarget.path.toUtf8().constData());
	}
	obs_log(LOG_INFO, "External output '%s' started (%s, audio %s)", o->name.toUtf8().constData(), type,
		o->kind == "record"
			? OpenMixEngine::busMaskString((uint32_t)obs_data_get_int(o->settings, "audio_buses"))
				  .toUtf8()
				  .constData()
			: audioLabel(o).toUtf8().constData());
	emit outputStateChanged(id);
	if (obs_data_get_bool(o->rec(), "auto"))
		startRecording(id);
	return true;
}

/* ------------------------------------------------------------------ */
/* per-output recording                                               */

bool ExternalOutputManager::startRecording(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return false;
	if (o->recOutput)
		return true;
	if (o->kind == "record") {
		/* a recorder output already is a recording */
		return start(id);
	}
	if (o->kind == "replay")
		return false; /* it keeps its seconds in memory; replays are saved from the Replay input */
	if (!o->recRecoverPending)
		o->renameTo.clear();
	o->recRecoverPending = false;
	ensureRecDefaults(o);
	if (!ENGINE->isInitialized()) {
		o->recError = "Engine not ready";
		return false;
	}
	if (!outputTypeExists("ffmpeg_muxer")) {
		failRec(o, "The FFmpeg muxer is not available in this OBS build.");
		return false;
	}
	obs_data_t *r = o->rec();
	QString err;
	if (!ensureMix(o, err)) {
		failRec(o, err);
		return false;
	}

	/* "same encoding as the stream": reuse the running stream encoders (no extra CPU/GPU) */
	bool shared = o->kind == "stream" && obs_data_get_bool(r, "shared") && o->videoEncoder &&
		      !o->audioEncoders.empty();
	if (shared) {
		o->recVideoEncoder = o->videoEncoder;
		o->recAudioEncoders = o->audioEncoders;
	} else {
		o->recVideoEncoder = createVideoEncoder(o, r, "rec ", err);
		uint32_t buses = (uint32_t)obs_data_get_int(r, "audio_buses");
		if (!supportsAudio(o->kind) && !buses)
			buses = 1;
		buses = tracksForFile(r, buses);
		if (!o->recVideoEncoder || !createAudioEncoders(o, r, buses, "rec ", o->recAudioEncoders, err)) {
			failRec(o, err);
			return false;
		}
	}

	const RecordTarget rt = nextTarget(r, o->name, true);
	const QString target = rt.path;
	if (!QDir().mkpath(QFileInfo(target).absolutePath())) {
		failRec(o, "Can't create the folder " + QFileInfo(target).absolutePath());
		return false;
	}
	OBSDataAutoRelease rs = obs_data_create();
	obs_data_set_string(rs, "path", target.toUtf8().constData());
	obs_data_set_string(rs, "muxer_settings", obs_data_get_string(r, "muxer_settings"));
	QByteArray name = QStringLiteral("Tallyfox Recording: %1").arg(o->name).toUtf8();
	OBSOutputAutoRelease out = obs_output_create("ffmpeg_muxer", name.constData(), rs, nullptr);
	if (!out) {
		failRec(o, "Could not create the recorder");
		return false;
	}
	o->recOutput = out.Get();
	signal_handler_connect(obs_output_get_signal_handler(o->recOutput), "stop", outputStopped, this);
	obs_output_set_video_encoder(o->recOutput, o->recVideoEncoder);
	for (size_t i = 0; i < o->recAudioEncoders.size(); i++)
		obs_output_set_audio_encoder(o->recOutput, o->recAudioEncoders[i], i);
	if (!obs_output_start(o->recOutput)) {
		const char *e = obs_output_get_last_error(o->recOutput);
		failRec(o, e && *e ? QString::fromUtf8(e) : QStringLiteral("Failed to start recording"));
		return false;
	}
	commitTarget(r, rt);
	obs_data_set_string(r, "last_path", target.toUtf8().constData());
	o->recPath = target;
	o->recStartMs = QDateTime::currentMSecsSinceEpoch();
	o->recError.clear();
	o->recLastBytes = 0;
	o->recLastStatsMs = QDateTime::currentMSecsSinceEpoch();
	o->recKbps = 0;
	obs_log(LOG_INFO, "Recording output '%s' to %s%s", o->name.toUtf8().constData(), target.toUtf8().constData(),
		shared ? " (shared stream encoders)" : "");
	emit outputStateChanged(id);
	return true;
}

void ExternalOutputManager::stopRecording(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return;
	if (o->kind == "record") {
		stop(id);
		return;
	}
	o->recRecoverPending = false;
	teardownRec(o, true);
	releaseMixIfIdle(o);
	emit outputStateChanged(id);
}

bool ExternalOutputManager::isRecording(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return false;
	if (o->kind == "record")
		return isActive(id) || o->mainRecoverPending;
	return o->recOutput != nullptr || o->recRecoverPending;
}

QString ExternalOutputManager::recordingStatusText(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return QString();
	if (o->kind == "record")
		return isActive(id) ? QStringLiteral("(this is a recorder)") : QString();
	if (!o->recOutput)
		return o->recError;
	if (!obs_output_active(o->recOutput))
		return "… Starting";
	QString s = QStringLiteral("● REC %1  %2 kbps  %3")
			    .arg(elapsedText(QDateTime::currentMSecsSinceEpoch() - o->recStartMs))
			    .arg(qRound(o->recKbps))
			    .arg(QFileInfo(o->recPath).fileName());
	const QString w = o->diskWarning();
	if (!w.isEmpty())
		s += "  ⚠ " + w;
	if (!o->recError.isEmpty())
		s += "  (" + o->recError + ")";
	return s;
}

void ExternalOutputManager::startMultiCorder()
{
	/* every item is a recorder with the shared settings: give them those first */
	syncMultiRecorders();
	QStringList ids;
	for (auto &o : m_outputs)
		if (o->kind == "record" && inMultiCorder(o.get()) && !isRecording(o->id))
			ids << o->id;
	QString first;
	for (const QString &id : ids) {
		ExternalOutput *o = byId(id);
		if (!o)
			continue;
		if (recorderRole(o) == "iso" &&
		    !ENGINE->inputByKey(QString::fromUtf8(obs_data_get_string(o->settings, "iso_input"))))
			continue;
		if (o->feed.startsWith("output:") && !byId(o->feed.mid(7)))
			continue;
		if (startRecording(id) && first.isEmpty())
			first = id;
	}
	/* numbered files ("Camera 1 - Take 3"): the shared settings move on to the next take too */
	ExternalOutput *f = byId(first), *t = recorders("iso_settings").empty() ? nullptr
										: recorders("iso_settings").front();
	if (f && t && obs_data_get_bool(t->settings, "number"))
		obs_data_set_string(t->settings, "target", obs_data_get_string(f->settings, "target"));
}

void ExternalOutputManager::stopMultiCorder()
{
	QStringList ids;
	for (auto &o : m_outputs)
		if (o->kind == "record" && inMultiCorder(o.get()) && isRecording(o->id))
			ids << o->id;
	for (const QString &id : ids)
		stopRecording(id);
}

bool ExternalOutputManager::multiCorderActive()
{
	for (auto &o : m_outputs)
		if (o->kind == "record" && inMultiCorder(o.get()) && isActive(o->id))
			return true;
	return false;
}

/* ------------------------------------------------------------------ */
/* the Record button                                                  */

void ExternalOutputManager::setRecordTarget(const QString &target)
{
	if (m_recordTarget == target)
		return;
	m_recordTarget = target;
	emit outputsChanged();
}

QString ExternalOutputManager::resolveRecordTarget(bool create)
{
	if (m_recordTarget == kRecordObs)
		return m_recordTarget;
	/* an output's own recording (chosen through the API) */
	if (!m_recordTarget.isEmpty()) {
		ExternalOutput *o = byId(m_recordTarget);
		if (o && o->kind != "record" && o->kind != "replay")
			return m_recordTarget;
	}
	return recordButtonRecorder(create);
}

bool ExternalOutputManager::recordButtonActive()
{
	const QString t = resolveRecordTarget(false);
	if (t == kRecordObs)
		return obs_frontend_recording_active();
	return !t.isEmpty() && isRecording(t);
}

bool ExternalOutputManager::startRecordButton(QString *error)
{
	const QString t = resolveRecordTarget(true);
	if (t == kRecordObs) {
		if (!obs_frontend_recording_active())
			obs_frontend_recording_start();
		return true;
	}
	ExternalOutput *o = byId(t);
	if (!o)
		return false;
	if (startRecording(t))
		return true;
	if (error)
		*error = !o->recError.isEmpty() ? o->recError : o->lastError;
	return false;
}

void ExternalOutputManager::stopRecordButton()
{
	const QString t = resolveRecordTarget(false);
	if (t == kRecordObs) {
		if (obs_frontend_recording_active())
			obs_frontend_recording_stop();
	} else if (!t.isEmpty()) {
		stopRecording(t);
	}
}

QString ExternalOutputManager::recordButtonFile()
{
	const QString t = resolveRecordTarget(false);
	if (t == kRecordObs) {
		if (!obs_frontend_recording_active())
			return QString();
		OBSOutputAutoRelease ro = obs_frontend_get_recording_output();
		OBSDataAutoRelease rs = ro ? obs_output_get_settings(ro) : nullptr;
		return rs ? QString::fromUtf8(obs_data_get_string(rs, "path")) : QString();
	}
	ExternalOutput *o = byId(t);
	return o && isRecording(t) ? o->recPath : QString();
}

QString ExternalOutputManager::recordingProblem(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return QString();
	const bool main = o->kind == "record";
	const QString &e = main ? o->lastError : o->recError;
	if (main ? o->mainRecoverPending : o->recRecoverPending)
		return e;
	if (!isRecording(id) && e.startsWith(QLatin1String("Recording stopped")))
		return e;
	return QString();
}

QString ExternalOutputManager::recordButtonProblem()
{
	const QString t = resolveRecordTarget(false);
	return t.isEmpty() || t == kRecordObs ? QString() : recordingProblem(t);
}

QString ExternalOutputManager::multiCorderProblem()
{
	QStringList lines;
	for (auto &o : m_outputs)
		if (o->kind == "record" && inMultiCorder(o.get())) {
			const QString p = recordingProblem(o->id);
			if (!p.isEmpty())
				lines << o->name + ": " + p;
		}
	return lines.join('\n');
}

/* The finished file gets the name typed while it recorded, in the same folder and format;
 * a name already taken gets " (2)". false: it couldn't be renamed (yet). */
bool ExternalOutputManager::renameFinished(QString &path, const QString &wanted)
{
	static const QRegularExpression bad(QStringLiteral("[\\\\/:*?\"<>|\\x00-\\x1f]"));
	const QFileInfo fi(path);
	const QString ext = fi.suffix();
	const QString dot = ext.isEmpty() ? QString() : "." + ext;
	QString name = wanted;
	name.replace(bad, QStringLiteral("_"));
	name = name.trimmed();
	if (!dot.isEmpty() && name.endsWith(dot, Qt::CaseInsensitive))
		name.chop(dot.size()); /* typed with the extension */
	while (name.endsWith('.') || name.endsWith(' ')) /* Windows doesn't allow these at the end */
		name.chop(1);
	if (name.isEmpty() || !fi.isFile() || name == fi.completeBaseName())
		return true;
	const QString dir = fi.absolutePath();
	QString to = dir + "/" + name + dot;
	const bool caseOnly = to.compare(fi.absoluteFilePath(), Qt::CaseInsensitive) == 0;
	for (int n = 2; !caseOnly && targetTaken(to) && n < 10000; n++)
		to = QStringLiteral("%1/%2 (%3)%4").arg(dir, name, QString::number(n), dot);
	if (!QFile::rename(path, to))
		return false;
	const QString from = path;
	path = to;
	obs_log(LOG_INFO, "Renamed %s to %s, as typed while it recorded", from.toUtf8().constData(),
		QFileInfo(to).fileName().toUtf8().constData());
	const QByteArray f = from.toUtf8(), t = to.toUtf8();
	for (auto &o : m_outputs) /* "the last file" stays this file */
		for (obs_data_t *d : {(obs_data_t *)o->settings, o->rec()})
			if (d && f == obs_data_get_string(d, "last_path"))
				obs_data_set_string(d, "last_path", t.constData());
	emit recordingRenamed(from, to);
	return true;
}

bool ExternalOutputManager::setRecordButtonName(const QString &name)
{
	const QString t = resolveRecordTarget(false);
	if (t == kRecordObs) {
		if (!obs_frontend_recording_active())
			return false;
		m_obsRenameTo = name.trimmed();
		return true;
	}
	ExternalOutput *o = t.isEmpty() ? nullptr : byId(t);
	if (!o || !isRecording(t))
		return false;
	o->renameTo = name.trimmed();
	return true;
}

QString ExternalOutputManager::recordButtonName()
{
	const QString t = resolveRecordTarget(false);
	if (t == kRecordObs)
		return obs_frontend_recording_active() ? m_obsRenameTo : QString();
	ExternalOutput *o = t.isEmpty() ? nullptr : byId(t);
	return o && isRecording(t) ? o->renameTo : QString();
}

void ExternalOutputManager::obsRecordingEvent(bool started)
{
	if (started || m_obsRenameTo.isEmpty()) {
		m_obsRenameTo.clear();
		return;
	}
	char *last = obs_frontend_get_last_recording();
	const QString path = QString::fromUtf8(last ? last : "");
	bfree(last);
	const QString name = m_obsRenameTo;
	m_obsRenameTo.clear();
	if (path.isEmpty())
		return;
	renameObsRecording(path, name, 0);
}

/* OBS has closed the file by now; a player or virus scanner may hold it for a moment */
void ExternalOutputManager::renameObsRecording(QString path, const QString &name, int tries)
{
	if (renameFinished(path, name))
		return;
	if (tries >= 20) {
		obs_log(LOG_WARNING, "Could not rename %s to '%s': the file stays as it is", path.toUtf8().constData(),
			name.toUtf8().constData());
		return;
	}
	QTimer::singleShot(500, this, [this, path, name, tries]() { renameObsRecording(path, name, tries + 1); });
}

QString ExternalOutputManager::recordTargetLabel()
{
	const QString t = resolveRecordTarget(false);
	if (t == kRecordObs)
		return QStringLiteral("OBS's own recording");
	ExternalOutput *o = byId(t);
	if (!o)
		return QStringLiteral("Program");
	if (o->kind != "record")
		return QStringLiteral("%1's own recording").arg(o->name);
	return feedLabel(o->feed);
}

QString ExternalOutputManager::recordTargetFeed()
{
	const QString t = resolveRecordTarget(false);
	if (t == kRecordObs)
		return QStringLiteral("obs");
	ExternalOutput *o = byId(t);
	if (!o)
		return QStringLiteral("program");
	if (o->kind != "record")
		return "output:" + o->id;
	return o->feed;
}

/* ------------------------------------------------------------------ */
/* teardown                                                           */

static bool isFileWriter(obs_output_t *out)
{
	const char *type = out ? obs_output_get_id(out) : nullptr;
	return type && strcmp(type, "ffmpeg_muxer") == 0;
}

/* OBS before 31 has a race in its recorder process (obs-ffmpeg-mux): now and then, as a
 * recording stops, that process waits forever for its own file-writing thread. OBS waits for
 * the process on the render thread of that picture (every output of it freezes), and releasing
 * the recorder would wait for it too. Such a process is one OBS has already told to finish (it
 * closed the process's input) that uses no CPU between two looks: it is ended, which lets OBS
 * carry on. Only the last moments of that file can be missing. */
static bool rescueHungWriterPossible()
{
#ifdef __linux__
	return obs_get_version() < MAKE_SEMANTIC_VERSION(31, 0, 0);
#else
	return false;
#endif
}

bool ExternalOutputManager::rescueHungWriter(Retiring &r)
{
#ifdef __linux__
	if (!rescueHungWriterPossible() || r.recordedPath.isEmpty())
		return false;
	const QByteArray want = QFile::encodeName(r.recordedPath);
	const QByteArray self = QByteArray::number((int)getpid());
	auto link = [](const QByteArray &path) {
		char buf[256];
		const ssize_t n = readlink(path.constData(), buf, sizeof(buf) - 1);
		return n > 0 ? QByteArray(buf, (qsizetype)n) : QByteArray();
	};
	const QStringList procs = QDir("/proc").entryList(QDir::Dirs | QDir::NoDotAndDotDot);
	for (const QString &e : procs) {
		bool num = false;
		const int pid = e.toInt(&num);
		if (!num)
			continue;
		const QByteArray dir = "/proc/" + e.toLatin1();
		QFile st(QString::fromLatin1(dir + "/stat"));
		if (!st.open(QIODevice::ReadOnly))
			continue;
		const QByteArray stat = st.readAll();
		const qsizetype close = stat.lastIndexOf(')');
		/* after the name: state ppid pgrp session tty tpgid flags minflt cminflt majflt cmajflt utime stime */
		const QList<QByteArray> f = close < 0 ? QList<QByteArray>() : stat.mid(close + 2).split(' ');
		if (f.size() < 13 || f[1] != self)
			continue;
		QFile cl(QString::fromLatin1(dir + "/cmdline"));
		if (!cl.open(QIODevice::ReadOnly))
			continue;
		const QList<QByteArray> argv = cl.readAll().split('\0');
		if (argv.size() < 2 || !argv[0].endsWith("obs-ffmpeg-mux") || argv[1] != want)
			continue;
		const unsigned long long cpu = f[11].toULongLong() + f[12].toULongLong();
		const QByteArray input = link(dir + "/fd/0");
		bool fed = !input.startsWith("pipe:");
		if (!fed) {
			const QStringList mine = QDir("/proc/self/fd").entryList(QDir::System | QDir::NoDotAndDotDot);
			for (const QString &fd : mine)
				if (link("/proc/self/fd/" + fd.toLatin1()) == input) {
					fed = true; /* OBS still writes to it: not this race */
					break;
				}
		}
		if (fed || r.hungPid != pid || r.hungCpu != cpu) {
			r.hungPid = fed ? 0 : pid;
			r.hungCpu = cpu;
			return false;
		}
		kill(pid, SIGKILL);
		obs_log(LOG_ERROR,
			"The recorder process for %s hung as it closed the file (a bug in OBS before version 31) "
			"and was ended. The last moments of that file may be missing: update OBS to 31 or newer.",
			r.recordedPath.toUtf8().constData());
		r.hungPid = 0;
		return true;
	}
#else
	(void)r;
#endif
	return false;
}

void ExternalOutputManager::finishRetiring(Retiring &r, bool force)
{
	if (r.output && force && r.mayStop && obs_output_active(r.output))
		obs_output_force_stop(r.output);
	/* stopped before its first picture reached the file (Record pressed twice in a row): the
	 * file is a bare header that players call damaged. Only then (no frame and a few KB, or
	 * under 2 KB, too small for a single picture) is it removed. */
	if (r.output && !r.recordedPath.isEmpty() && !force) {
		QFileInfo fi(r.recordedPath);
		const bool noFrame = obs_output_get_total_frames(r.output) == 0 && fi.size() < 16 * 1024;
		if (fi.isFile() && (noFrame || fi.size() < 2048) && QFile::remove(r.recordedPath))
			obs_log(LOG_INFO, "Removed %s: the recording stopped before its first picture",
				r.recordedPath.toUtf8().constData());
	}
	r.output = nullptr;
	if (!r.renameTo.isEmpty()) /* not renamed yet (OBS quitting): the file is finished now */
		renameFinished(r.recordedPath, r.renameTo);
	r.renameTo.clear();
	r.encoders.clear(); /* encoders before the mix and audio they read from */
	r.service = nullptr;
	r.mix.reset();
	r.tap.reset();
}

void ExternalOutputManager::retire(OBSOutput &output, std::vector<OBSEncoder> encoders, OBSService service,
				   bool graceful, std::shared_ptr<MixView> mix, bool stopIt, std::shared_ptr<InputAudioTap> tap,
				   const QString &recordedPath, const QString &renameTo)
{
	if (!output) {
		encoders.clear();
		tap.reset();
		return;
	}
	Retiring r;
	r.output = output;
	r.encoders = std::move(encoders);
	r.service = service;
	r.mix = std::move(mix);
	r.tap = std::move(tap);
	r.recordedPath = recordedPath;
	r.renameTo = recordedPath.isEmpty() ? QString() : renameTo;
	output = nullptr;
	qint64 now = QDateTime::currentMSecsSinceEpoch();
	r.wasActive = obs_output_active(r.output);
	if (stopIt && obs_output_active(r.output)) {
		if (graceful)
			obs_output_stop(r.output); /* recorders finalise their file, streams flush */
		else
			obs_output_force_stop(r.output);
	}
	/* Keep the output, its encoders and its mix alive for a moment even once it reports stopped:
	 * some outputs (e.g. the SRT/RIST muxer) are still finishing on their own thread. */
	r.mayStop = stopIt;
	r.deadline = now + (stopIt ? 15000 : 60000);
	r.notBefore = now + 3000;
	m_retiring.push_back(std::move(r));
}

void ExternalOutputManager::teardownMain(ExternalOutput *o, bool graceful, bool stopIt)
{
	o->deviceAudio.reset(); /* stops listening before the tap below goes */
	o->soundNote.clear();
	o->soundLagNote.clear();
	releaseScreenMode(o);
	o->screenGone = false;
	if (o->window) {
		QWidget *w = o->window;
		o->window = nullptr;
		obs_log(LOG_INFO, "Display output '%s' closed", o->name.toUtf8().constData());
		w->hide();
		w->close();
	}
	std::vector<OBSEncoder> enc = o->audioEncoders;
	if (o->videoEncoder)
		enc.push_back(o->videoEncoder);
	qint64 listenerBusyUntil = 0;
	if (o->output && isSrtListener(o)) {
		/* OBS keeps the port, and the output's thread, until the current wait has run out */
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		listenerBusyUntil = o->srtRoundStartMs + srtListenRoundMs() + 500;
		o->srtPortFreeAtMs = std::max(now + 1500, listenerBusyUntil);
	}
	const bool hadOutput = o->output != nullptr;
	retire(o->output, std::move(enc), o->service, graceful, o->mix, stopIt, std::move(o->audioTap),
	       o->kind == "record" ? o->recPath : QString(), o->kind == "record" ? o->renameTo : QString());
	/* letting go of it any sooner would wait for that thread on this one */
	if (hadOutput && listenerBusyUntil && !m_retiring.empty())
		m_retiring.back().notBefore = std::max(m_retiring.back().notBefore, listenerBusyUntil);
	o->audioTap.reset();
	o->mixMinusOf = QString();
	o->output = nullptr;
	o->videoEncoder = nullptr;
	o->audioEncoders.clear();
	o->service = nullptr;
	o->kbps = 0;
}

void ExternalOutputManager::teardownRec(ExternalOutput *o, bool graceful, bool stopIt)
{
	std::vector<OBSEncoder> enc = o->recAudioEncoders;
	if (o->recVideoEncoder)
		enc.push_back(o->recVideoEncoder);
	retire(o->recOutput, std::move(enc), nullptr, graceful, o->mix, stopIt, nullptr,
	       o->recOutput ? o->recPath : QString(), o->recOutput ? o->renameTo : QString());
	o->recOutput = nullptr;
	o->recVideoEncoder = nullptr;
	o->recAudioEncoders.clear();
	o->recKbps = 0;
}

void ExternalOutputManager::teardown(ExternalOutput *o, bool graceful)
{
	teardownRec(o, graceful);
	teardownMain(o, graceful);
	releaseMixIfIdle(o);
}

static double measureKbps(obs_output_t *out, uint64_t &lastBytes, qint64 &lastMs, double prev, qint64 now)
{
	if (!out || !obs_output_active(out))
		return prev;
	uint64_t bytes = obs_output_get_total_bytes(out);
	qint64 dt = now - lastMs;
	if (dt < 1000)
		return prev;
	double kbps = bytes >= lastBytes ? (double)(bytes - lastBytes) * 8.0 / (double)dt : 0.0;
	lastBytes = bytes;
	lastMs = now;
	return kbps;
}

void ExternalOutputManager::pollStats()
{
	qint64 now = QDateTime::currentMSecsSinceEpoch();
	bool anyMixMinus = false;
	for (auto &o : m_outputs)
		anyMixMinus = anyMixMinus || !o->mixMinusOf.isNull();
	if (anyMixMinus) {
		const QString loop = GlobalAudio::findLoop().sourceName;
		if (loop != g_loopSource && !loop.isEmpty())
			obs_log(LOG_WARNING, "Mix-minus: leaving out '%s' (it records the headphone device, so it "
					     "would send guests their own voice)", loop.toUtf8().constData());
		g_loopSource = loop;
	}
	for (auto &o : m_outputs) /* OBS audio devices change buses without telling anyone */
		if (!o->mixMinusOf.isNull())
			refreshMixMinus(o.get());
	checkDisplaySound(now);
	for (size_t i = 0; i < m_retiring.size();) {
		Retiring &r = m_retiring[i];
		bool done = !r.output || !obs_output_active(r.output);
		/* the file is finished: give it the name typed while it recorded (a player or a virus
		 * scanner can hold it for a moment: tried again for 10 s) */
		if (done && !r.renameTo.isEmpty() && (renameFinished(r.recordedPath, r.renameTo) || ++r.renameTries >= 20)) {
			if (r.renameTries >= 20)
				obs_log(LOG_WARNING, "Could not rename %s to '%s': the file stays as it is",
					r.recordedPath.toUtf8().constData(), r.renameTo.toUtf8().constData());
			r.renameTo.clear();
		}
		if (!done && now > r.deadline && isFileWriter(r.output)) {
			/* Still finishing its file. Stopping it harder doesn't help a recorder, and letting
			 * go of it would wait for it right here, freezing Tallyfox: keep waiting. */
			if (!r.lateNoted)
				obs_log(LOG_WARNING, "Recorder '%s' is still finishing its file 15 s after it was stopped",
					obs_output_get_name(r.output));
			r.lateNoted = true;
			rescueHungWriter(r);
			r.deadline = now + 2500;
			i++;
			continue;
		}
		if ((done && now >= r.notBefore) || now > r.deadline) {
			finishRetiring(r, !done);
			m_retiring.erase(m_retiring.begin() + (std::ptrdiff_t)i);
		} else {
			i++;
		}
	}
	for (auto &o : m_outputs) {
		o->kbps = measureKbps(o->output, o->lastBytes, o->lastStatsMs, o->kbps, now);
		o->recKbps = measureKbps(o->recOutput, o->recLastBytes, o->recLastStatsMs, o->recKbps, now);
	}
	watchRecordings(now);
	/* free space where each recording goes, every 5 s while something records */
	if (now - m_lastDiskCheckMs >= 5000) {
		m_lastDiskCheckMs = now;
		for (auto &o : m_outputs) {
			const bool rec = (o->kind == "record" && o->output) || o->recOutput;
			if (!rec || o->recPath.isEmpty() || o->recPath.contains("://")) {
				o->recFreeBytes = -1;
				continue;
			}
			QStorageInfo si(QFileInfo(o->recPath).absolutePath());
			const qint64 before = o->recFreeBytes;
			o->recFreeBytes = si.isValid() ? si.bytesAvailable() : -1;
			const qint64 low = 5LL * 1024 * 1024 * 1024;
			if (o->recFreeBytes >= 0 && o->recFreeBytes < low && (before < 0 || before >= low))
				obs_log(LOG_WARNING, "Recording '%s': only %.1f GB free on the disk it records to",
					o->name.toUtf8().constData(), (double)o->recFreeBytes / 1073741824.0);
		}
	}
	bool busy = !m_retiring.empty();
	for (auto &o : m_outputs)
		busy = busy || o->output || o->recOutput || o->window;
	keepAwake(busy);
	if (busy && now - m_lastAwakeNudgeMs >= 30000) {
		m_lastAwakeNudgeMs = now;
		ScreenMode::nudgeAwake();
	}
}

/* OBS keeps the computer awake only while its own outputs run (or a projector is open). A show
 * running only Tallyfox outputs would otherwise let the display sleep, which blanks an HDMI
 * output and pauses its sound, or let the system sleep. On macOS a busy app whose windows are
 * hidden can also be put in App Nap, which slows its timers; a user-initiated activity prevents
 * that. Taken only while something runs, released when the last output stops. */
void ExternalOutputManager::keepAwake(bool on)
{
	if (on == m_keepingAwake)
		return;
	m_keepingAwake = on;
#if defined(_WIN32)
	/* Windows: libobs' inhibitor is one setting per thread that OBS also sets and clears on this
	 * thread, so either would cancel the other. pollStats nudges the idle timers instead. */
	obs_log(LOG_INFO, on ? "Outputs running: keeping the computer and its displays awake"
			     : "No outputs running: the computer may sleep again");
#else
	if (on) {
		if (!m_sleepInhibit)
			m_sleepInhibit = os_inhibit_sleep_create("Tallyfox Studio outputs are running");
		os_inhibit_sleep_set_active(m_sleepInhibit, true);
		if (!m_perfToken)
			m_perfToken = os_request_high_performance("Tallyfox Studio outputs are running");
		obs_log(LOG_INFO, "Outputs running: keeping the computer and its displays awake");
	} else {
		os_inhibit_sleep_set_active(m_sleepInhibit, false);
		if (m_perfToken)
			os_end_high_performance(m_perfToken);
		m_perfToken = nullptr;
		obs_log(LOG_INFO, "No outputs running: the computer may sleep again");
	}
#endif
}

/* OBS hands each recording to a separate muxer process. If that process dies (crash, killed by
 * the system) or hangs, OBS doesn't notice: the recording looks fine and nothing reaches the disk.
 * So: a file that hasn't grown for 10 s while OBS sent its recorder data meanwhile is a dead
 * recording, and it carries on in a new file. */
void ExternalOutputManager::watchRecordings(qint64 now)
{
	for (auto &u : m_outputs) {
		ExternalOutput *o = u.get();
		const bool isRec = o->kind != "record";
		obs_output_t *out = isRec ? o->recOutput.Get() : (o->kind == "record" ? o->output.Get() : nullptr);
		if (!out || !obs_output_active(out) || o->recPath.isEmpty() || o->recPath.contains("://")) {
			o->recWatchFileSize = -1;
			continue;
		}
		const qint64 size = QFileInfo(o->recPath).size();
		const uint64_t sent = obs_output_get_total_bytes(out);
		if (o->recWatchFileSize < 0 || size != o->recWatchFileSize) {
			o->recWatchFileSize = size;
			o->recWatchOutBytes = sent;
			o->recWatchSinceMs = now;
			continue;
		}
		if (now - o->recWatchSinceMs < 10000 || sent < o->recWatchOutBytes + 256 * 1024)
			continue;
		obs_log(LOG_WARNING,
			"Recording of '%s': %s hasn't grown for %lld s although %llu KB were sent to it: its muxer "
			"stopped working",
			o->name.toUtf8().constData(), o->recPath.toUtf8().constData(),
			(long long)((now - o->recWatchSinceMs) / 1000),
			(unsigned long long)((sent - o->recWatchOutBytes) / 1024));
		recoverRecording(o, isRec, "the file stopped growing (the recorder process quit)", true);
	}
}

QString ExternalOutputManager::statusText(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return QString();
	if (o->kind == "display") {
		if (!o->window)
			return o->lastError.isEmpty() ? "Stopped" : o->lastError;
		if (o->screenGone)
			return QStringLiteral("Waiting for its screen to come back");
		QStringList notes;
		if (!o->soundNote.isEmpty())
			notes << o->soundNote;
		if (!o->soundLagNote.isEmpty())
			notes << o->soundLagNote;
		if (!o->modeNote.isEmpty())
			notes << o->modeNote;
		return notes.isEmpty() ? QStringLiteral("● Live") : "● Live - " + notes.join("; ");
	}
	if (o->srtStartPending)
		return "Starting… (waiting for the port to free up)";
	if (!isActive(id))
		return o->lastError.isEmpty() ? "Stopped" : o->lastError;
	if (obs_output_reconnecting(o->output) && !isSrtListener(o))
		return "↻ Reconnecting…";
	if (!obs_output_active(o->output) || (isSrtListener(o) && obs_output_reconnecting(o->output))) {
		if (isSrtListener(o)) {
			QUrl u(QString::fromUtf8(obs_data_get_string(o->settings, "server")).trimmed());
			return u.port() > 0 ? QStringLiteral("… Waiting for a receiver on port %1").arg(u.port())
					    : QStringLiteral("… Waiting for a receiver");
		}
		return o->kind == "stream" ? "… Connecting" : "… Starting";
	}
	/* a WHIP output is active from the moment its offer is answered, but nothing flows
	 * until WebRTC finds a network path to the other side (up to about a minute) */
	if (o->kind == "stream" && obs_output_get_total_bytes(o->output) == 0 &&
	    QString::fromUtf8(obs_data_get_string(o->settings, "protocol")).compare("whip", Qt::CaseInsensitive) == 0)
		return "… Connecting (finding a network path to the other side)";
	if (o->kind == "replay")
		return QStringLiteral("● Keeping the last %1 s").arg(obs_data_get_int(o->settings, "max_time_sec"));
	QString s = "● Live";
	if (o->kind == "stream" || o->kind == "record") {
		s += QStringLiteral("  %1 kbps").arg(qRound(o->kbps));
		int total = obs_output_get_total_frames(o->output);
		int dropped = obs_output_get_frames_dropped(o->output);
		if (total > 0)
			s += QStringLiteral("  dropped %1 (%2%)").arg(dropped).arg(100.0 * dropped / total, 0, 'f', 1);
	}
	if (o->kind == "record") {
		s = QStringLiteral("● REC %1  %2 kbps  %3")
			    .arg(elapsedText(QDateTime::currentMSecsSinceEpoch() - o->recStartMs))
			    .arg(qRound(o->kbps))
			    .arg(QFileInfo(o->recPath).fileName());
		const QString w = o->diskWarning();
		if (!w.isEmpty())
			s += "  ⚠ " + w;
	}
	return s;
}

void ExternalOutputManager::stop(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return;
	o->srtStartPending = false;
	o->mainRecoverPending = false;
	ensureRecDefaults(o);
	/* "record whenever this output runs" stops with it; a manually started recording keeps going */
	if (obs_data_get_bool(o->rec(), "auto")) {
		o->recRecoverPending = false;
		teardownRec(o, true);
	}
	teardownMain(o, true);
	releaseMixIfIdle(o);
	emit outputStateChanged(id);
}

bool ExternalOutputManager::isActive(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return false;
	if (o->kind == "display")
		return !o->window.isNull();
	return o->output != nullptr; /* held from start (incl. connecting) until it stops */
}

bool ExternalOutputManager::isReconnecting(const QString &id)
{
	ExternalOutput *o = byId(id);
	return o && o->output && obs_output_reconnecting(o->output);
}

/* the External button: the external outputs, not the recorders (Record, MultiCorder) */
bool ExternalOutputManager::inGroup(const ExternalOutput *o, Group g)
{
	if (!o || o->kind == "record")
		return false;
	if (o->kind == "replay") /* instant replay buffers belong to their Replay inputs */
		return g == Group::All;
	switch (g) {
	case Group::External: return !isStreamKind(o->kind);
	case Group::Stream: return isStreamKind(o->kind);
	default: return true;
	}
}

void ExternalOutputManager::startAll(Group g)
{
	QStringList ids;
	for (auto &o : m_outputs)
		if (inGroup(o.get(), g))
			ids << o->id;
	for (const QString &id : ids)
		start(id);
}

void ExternalOutputManager::stopAll(Group g)
{
	QStringList ids;
	for (auto &o : m_outputs)
		if (inGroup(o.get(), g))
			ids << o->id;
	for (const QString &id : ids)
		stop(id);
}

bool ExternalOutputManager::anyActive(Group g)
{
	for (auto &o : m_outputs)
		if (inGroup(o.get(), g) && isActive(o->id))
			return true;
	return false;
}

bool ExternalOutputManager::withStreamButton(const ExternalOutput *o)
{
	if (!o || !isStreamKind(o->kind))
		return false;
	return !obs_data_has_user_value(o->settings, "stream_button") || obs_data_get_bool(o->settings, "stream_button");
}

void ExternalOutputManager::setWithStreamButton(const QString &id, bool on)
{
	if (ExternalOutput *o = byId(id)) {
		obs_data_set_bool(o->settings, "stream_button", on);
		emit outputsChanged();
	}
}

void ExternalOutputManager::setStreamUsesObs(bool on)
{
	m_streamUsesObs = on;
	emit outputsChanged();
}

bool ExternalOutputManager::streamButtonActive()
{
	return obs_frontend_streaming_active() || anyActive(Group::Stream);
}

bool ExternalOutputManager::startStreamButton(QString *error)
{
	bool any = false, ok = true;
	QStringList errors;
	if (m_streamUsesObs) {
		any = true;
		if (!obs_frontend_streaming_active())
			obs_frontend_streaming_start();
	}
	QStringList ids;
	for (auto &o : m_outputs)
		if (inGroup(o.get(), Group::Stream) && withStreamButton(o.get()))
			ids << o->id;
	for (const QString &id : ids) {
		any = true;
		if (isActive(id))
			continue;
		if (!start(id)) {
			ok = false;
			if (ExternalOutput *o = byId(id))
				errors << o->name + ": " + o->lastError;
		}
	}
	if (!any) {
		ok = false;
		errors << QStringLiteral("Nothing to stream: add a stream (right-click the Stream button) or tick "
					 "OBS's own stream");
	}
	if (error)
		*error = errors.join('\n');
	checkStreaming();
	return ok;
}

void ExternalOutputManager::stopStreamButton()
{
	if (obs_frontend_streaming_active())
		obs_frontend_streaming_stop();
	stopAll(Group::Stream);
	checkStreaming();
}

void ExternalOutputManager::checkStreaming()
{
	const bool on = streamButtonActive();
	if (on == m_streamWasActive)
		return;
	m_streamWasActive = on;
	emit streamingChanged(on);
}

void ExternalOutputManager::applySettings(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (o && isActive(id)) {
		bool wasRecording = o->recOutput != nullptr;
		teardown(o, true);
		start(id);
		if (wasRecording)
			startRecording(id);
	} else {
		refreshFeeds();
	}
	emit outputsChanged();
}

QStringList ExternalOutputManager::videoUsers(QStringList *replays) const
{
	QStringList names;
	for (const auto &o : m_outputs) {
		if (!(o->output || o->recOutput || o->mix || o->window))
			continue;
		if (o->kind == "replay" && replays)
			*replays << o->name;
		else
			names << o->name;
	}
	if (!m_retiring.empty())
		names << QStringLiteral("%1 stopping output(s) (a few seconds)").arg(m_retiring.size());
	return names;
}

QStringList ExternalOutputManager::pauseReplays()
{
	QStringList ids;
	for (auto &o : m_outputs)
		if (o->kind == "replay" && (o->output || o->mix)) {
			ids << o->id;
			teardown(o.get(), false);
		}
	/* let go of them now: nothing else is retiring (videoUsers() was empty) */
	for (auto &r : m_retiring)
		finishRetiring(r, true);
	m_retiring.clear();
	return ids;
}

void ExternalOutputManager::resumeReplays(const QStringList &ids)
{
	for (const QString &id : ids)
		start(id);
	emit outputsChanged();
}

void ExternalOutputManager::shutdown()
{
	for (auto &o : m_outputs)
		teardown(o.get(), false);
	for (auto &r : m_retiring) {
		/* An output that is still connecting (a WHIP call return, a stream) isn't "active" yet, so
		 * nothing above stopped it. Stop it now so it lets go of its encoders before OBS quits.
		 * Never one that already ran and stopped, nor a file recorder: stopping one of those
		 * again makes OBS wait, as it is released, for a stop that never comes. */
		const char *type = r.output ? obs_output_get_id(r.output) : nullptr;
		const bool fileWriter = type && (strcmp(type, "ffmpeg_muxer") == 0 || strcmp(type, "replay_buffer") == 0);
		if (r.output && r.mayStop && !r.wasActive && !fileWriter && !obs_output_active(r.output))
			obs_output_force_stop(r.output);
		/* a recorder still finishing its file: letting go of it waits for that. One whose
		 * process hung (OBS before 31) would never finish, so look for that meanwhile. */
		while (r.output && isFileWriter(r.output) && obs_output_active(r.output) && rescueHungWriterPossible()) {
			QThread::msleep(500);
			rescueHungWriter(r);
		}
		finishRetiring(r, true);
	}
	m_retiring.clear();
	m_outputs.clear();
	m_mixPool.clear();
	m_encoderPool.clear();
	keepAwake(false);
	os_inhibit_sleep_destroy(m_sleepInhibit);
	m_sleepInhibit = nullptr;
}

/* ------------------------------------------------------------------ */
/* persistence                                                        */

void ExternalOutputManager::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (auto &o : m_outputs) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_string(d, "id", o->id.toUtf8().constData());
		obs_data_set_string(d, "name", o->name.toUtf8().constData());
		obs_data_set_string(d, "kind", o->kind.toUtf8().constData());
		obs_data_set_string(d, "feed", o->feed.toUtf8().constData());
		obs_data_set_int(d, "overlay_mask", o->overlayMask);
		obs_data_set_bool(d, "auto_start", o->autoStart);
		obs_data_set_obj(d, "settings", o->settings);
		obs_data_array_push_back(arr, d);
	}
	obs_data_set_array(data, "external_outputs", arr);
	obs_data_set_string(data, "record_button_output", m_recordTarget.toUtf8().constData());
	obs_data_set_bool(data, "stream_uses_obs", m_streamUsesObs);
}

void ExternalOutputManager::load(obs_data_t *data)
{
	shutdown();
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "external_outputs");
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease d = obs_data_array_item(arr, i);
		auto o = std::make_unique<ExternalOutput>();
		o->id = QString::fromUtf8(obs_data_get_string(d, "id"));
		o->name = QString::fromUtf8(obs_data_get_string(d, "name"));
		o->kind = QString::fromUtf8(obs_data_get_string(d, "kind"));
		o->feed = QString::fromUtf8(obs_data_get_string(d, "feed"));
		o->overlayMask = obs_data_has_user_value(d, "overlay_mask") ? (int)obs_data_get_int(d, "overlay_mask") : -1;
		o->autoStart = obs_data_get_bool(d, "auto_start");
		OBSDataAutoRelease s = obs_data_get_obj(d, "settings");
		if (!s)
			s = obs_data_create();
		o->settings = s.Get();
		if (o->id.isEmpty())
			o->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		ensureRecDefaults(o.get());
		m_outputs.push_back(std::move(o));
	}
	m_recordTarget = QString::fromUtf8(obs_data_get_string(data, "record_button_output"));
	m_streamUsesObs = !obs_data_has_user_value(data, "stream_uses_obs") || obs_data_get_bool(data, "stream_uses_obs");
	migrateRecorders();
	emit outputsChanged();
	for (auto &o : m_outputs)
		if (o->autoStart)
			start(o->id);
}
