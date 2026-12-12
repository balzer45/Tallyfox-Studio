/*
 * Tallyfox Studio - instant replay
 */
#include "replay.hpp"
#include "engine.hpp"
#include "outputs.hpp"
#include "plugin-support.h"

#include <obs.hpp>
#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QPointer>
#include <QTimer>

#include <algorithm>
#include <cstring>

namespace Replay {

static const char *kOutput = "openmix_replay_output";
static const char *kLength = "openmix_replay_len";
static const char *kSpeed = "openmix_replay_speed";
static const char *kAir = "openmix_replay_air";
static const char *kBack = "openmix_replay_back";

struct Pending {
	QString key; /* the Replay input */
	int lengthSec;
	int speed;
	qint64 askedMs;
};

static QHash<QString, Pending> g_pending;  /* buffer output id -> request waiting for its file */
static QHash<QString, QString> g_returnTo; /* replay input -> the shot to go back to */
static QHash<QString, QString> g_status;   /* replay input -> last thing that happened */
static QHash<QString, int> g_lastStartMs;  /* replay input -> where its last replay started */

bool isReplay(const Input *in)
{
	if (!in || !in->source || strcmp(obs_source_get_unversioned_id(in->source), "ffmpeg_source") != 0)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	return *obs_data_get_string(s, kOutput) != '\0';
}

QString bufferOutput(const Input *in)
{
	if (!in || !in->source)
		return QString();
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	return QString::fromUtf8(obs_data_get_string(s, kOutput));
}

Options options(const Input *in)
{
	Options o;
	if (!in || !in->source)
		return o;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	if (obs_data_has_user_value(s, kLength))
		o.lengthSec = (int)obs_data_get_int(s, kLength);
	if (obs_data_has_user_value(s, kSpeed))
		o.speed = (int)obs_data_get_int(s, kSpeed);
	if (obs_data_has_user_value(s, kAir))
		o.toAir = obs_data_get_bool(s, kAir);
	if (obs_data_has_user_value(s, kBack))
		o.back = obs_data_get_bool(s, kBack);
	if (ExternalOutput *out = OUTPUTS->byId(QString::fromUtf8(obs_data_get_string(s, kOutput)))) {
		o.feed = out->feed;
		o.bufferSec = (int)obs_data_get_int(out->settings, "max_time_sec");
	}
	return o;
}

void setOptions(const QString &key, const Options &o)
{
	Input *in = ENGINE->inputByKey(key);
	if (!isReplay(in))
		return;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	obs_data_set_int(s, kLength, std::clamp(o.lengthSec, 1, 600));
	obs_data_set_int(s, kSpeed, std::clamp(o.speed, 10, 200));
	obs_data_set_bool(s, kAir, o.toAir);
	obs_data_set_bool(s, kBack, o.back);
	if (ExternalOutput *out = OUTPUTS->byId(QString::fromUtf8(obs_data_get_string(s, kOutput)))) {
		const int buf = std::clamp(o.bufferSec, 5, 600);
		const bool changed = out->feed != o.feed || obs_data_get_int(out->settings, "max_time_sec") != buf;
		obs_data_set_int(out->settings, "max_time_sec", buf);
		if (out->feed != o.feed)
			OUTPUTS->setFeed(out->id, o.feed);
		if (changed)
			OUTPUTS->applySettings(out->id); /* restarts it if running */
	}
	emit ENGINE->inputUpdated(key);
}

QString create(const QString &title, const Options &o)
{
	const QString outId = OUTPUTS->add("replay", "Replay buffer (" + title + ")");
	ExternalOutput *out = OUTPUTS->byId(outId);
	if (!out)
		return QString();
	obs_data_set_int(out->settings, "max_time_sec", std::clamp(o.bufferSec, 5, 600));
	out->autoStart = true; /* a replay must always have its seconds ready */
	OUTPUTS->setFeed(outId, o.feed);

	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_bool(s, "is_local_file", true);
	obs_data_set_string(s, "local_file", "");
	obs_data_set_bool(s, "looping", false);
	obs_data_set_bool(s, "restart_on_activate", false); /* played by Replay, not by going on air */
	obs_data_set_bool(s, "close_when_inactive", false);
	obs_data_set_bool(s, "clear_on_media_end", false); /* hold the last frame */
	obs_data_set_string(s, kOutput, outId.toUtf8().constData());
	obs_data_set_int(s, kLength, o.lengthSec);
	obs_data_set_int(s, kSpeed, o.speed);
	obs_data_set_bool(s, kAir, o.toAir);
	obs_data_set_bool(s, kBack, o.back);
	const QString key = ENGINE->createInput("ffmpeg_source", title, s);
	if (key.isEmpty()) {
		OUTPUTS->remove(outId);
		return QString();
	}
	OUTPUTS->start(outId);
	emit OUTPUTS->outputsChanged();
	return key;
}

bool replay(const QString &key, int lengthSec, int speed, QString *error)
{
	Input *in = ENGINE->inputByKey(key);
	if (!isReplay(in)) {
		if (error)
			*error = "Not a Replay input";
		return false;
	}
	const Options o = options(in);
	const QString outId = bufferOutput(in);
	ExternalOutput *out = OUTPUTS->byId(outId);
	if (!out) {
		if (error)
			*error = "Its replay buffer output was deleted";
		return false;
	}
	if (!OUTPUTS->isActive(outId)) {
		OUTPUTS->start(outId);
		g_status[key] = "The replay buffer was off: it's on now, replays are ready in a few seconds";
		if (error)
			*error = g_status[key];
		emit ENGINE->inputUpdated(key);
		return false;
	}
	if (g_pending.contains(outId) && QDateTime::currentMSecsSinceEpoch() - g_pending[outId].askedMs < 5000)
		return true; /* already saving: one replay at a time */
	if (!OUTPUTS->saveReplay(outId)) {
		if (error)
			*error = "The replay buffer isn't ready yet";
		return false;
	}
	g_pending[outId] = {key, lengthSec > 0 ? lengthSec : o.lengthSec, speed > 0 ? speed : o.speed,
			    QDateTime::currentMSecsSinceEpoch()};
	g_status[key] = "Saving…";
	emit ENGINE->inputUpdated(key);
	return true;
}

/* the file is loaded: wait until it plays, start it lengthSec before the end */
static void cue(const QString &key, int lengthSec, bool toAir, int tries)
{
	QTimer::singleShot(50, ENGINE, [key, lengthSec, toAir, tries]() {
		Input *in = ENGINE->inputByKey(key);
		if (!in)
			return;
		const int64_t dur = obs_source_media_get_duration(in->source);
		const obs_media_state st = obs_source_media_get_state(in->source);
		if ((dur <= 0 || st != OBS_MEDIA_STATE_PLAYING) && tries < 100) {
			cue(key, lengthSec, toAir, tries + 1);
			return;
		}
		const int64_t from = std::max<int64_t>(0, dur - (int64_t)lengthSec * 1000);
		if (from > 0)
			obs_source_media_set_time(in->source, from);
		g_lastStartMs[key] = (int)from;
		g_status[key] = QStringLiteral("Playing the last %1 s").arg(lengthSec);
		if (toAir && ENGINE->programKey() != key) {
			const QString prog = ENGINE->programKey();
			if (!prog.isEmpty())
				g_returnTo[key] = prog;
			ENGINE->quickPlay(key);
		}
		emit ENGINE->inputUpdated(key);
	});
}

static void onSaved(const QString &outId, const QString &path)
{
	if (!g_pending.contains(outId))
		return; /* saved from elsewhere (OBS's own hotkey...) */
	const Pending p = g_pending.take(outId);
	Input *in = ENGINE->inputByKey(p.key);
	if (!in)
		return;
	if (path.isEmpty() || !QFileInfo(path).isFile()) {
		g_status[p.key] = "The replay could not be saved (see the log)";
		emit ENGINE->inputUpdated(p.key);
		return;
	}
	const Options o = options(in);
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	obs_data_set_string(s, "local_file", path.toUtf8().constData());
	obs_data_set_int(s, "speed_percent", std::clamp(p.speed, 10, 200));
	obs_data_set_bool(s, "looping", false);
	obs_data_set_bool(s, "restart_on_activate", false);
	obs_source_update(in->source, s);
	obs_source_media_restart(in->source);
	obs_log(LOG_INFO, "Replay '%s': last %d s of %s at %d%%", in->title.toUtf8().constData(), p.lengthSec,
		path.toUtf8().constData(), p.speed);
	cue(p.key, p.lengthSec, o.toAir, 0);
}

bool again(const QString &key)
{
	Input *in = ENGINE->inputByKey(key);
	if (!isReplay(in))
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	if (!*obs_data_get_string(s, "local_file"))
		return false;
	obs_source_media_restart(in->source);
	const int from = g_lastStartMs.value(key, 0);
	QTimer::singleShot(150, ENGINE, [key, from]() {
		if (Input *i = ENGINE->inputByKey(key))
			if (from > 0)
				obs_source_media_set_time(i->source, from);
	});
	const Options o = options(in);
	if (o.toAir && ENGINE->programKey() != key) {
		g_returnTo[key] = ENGINE->programKey();
		ENGINE->quickPlay(key);
	}
	return true;
}

QString status(const QString &key)
{
	return g_status.value(key);
}

void init()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	QObject::connect(OUTPUTS, &ExternalOutputManager::replaySaved, ENGINE, onSaved);
	/* a Replay input that is removed takes its replay buffer with it */
	QObject::connect(
		ENGINE, &OpenMixEngine::inputAboutToBeRemoved, ENGINE,
		[](const QString &key, bool keepSource) {
			Input *in = ENGINE->inputByKey(key);
			if (keepSource || !isReplay(in))
				return;
			const QString id = bufferOutput(in);
			if (OUTPUTS->byId(id)) {
				if (OUTPUTS->isActive(id))
					OUTPUTS->stop(id);
				OUTPUTS->remove(id);
			}
			g_pending.remove(id);
			g_returnTo.remove(key);
			g_status.remove(key);
			g_lastStartMs.remove(key);
		},
		Qt::DirectConnection);
	/* a replay that ends on air goes back to the shot it interrupted */
	QObject::connect(ENGINE, &OpenMixEngine::mediaEnded, ENGINE, [](const QString &key) {
		Input *in = ENGINE->inputByKey(key);
		if (!isReplay(in))
			return;
		g_status[key] = "Finished";
		const QString back = g_returnTo.take(key);
		if (options(in).back && ENGINE->programKey() == key && ENGINE->inputByKey(back))
			ENGINE->quickPlay(back);
		emit ENGINE->inputUpdated(key);
	});
	/* a buffer that never answers (e.g. it stopped): don't wait forever */
	auto *t = new QTimer(ENGINE);
	t->setInterval(2000);
	QObject::connect(t, &QTimer::timeout, ENGINE, []() {
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		for (auto it = g_pending.begin(); it != g_pending.end();) {
			if (now - it->askedMs > 15000) {
				g_status[it->key] = "The replay buffer didn't save in time";
				it = g_pending.erase(it);
			} else {
				++it;
			}
		}
	});
	t->start();
}

} // namespace Replay
