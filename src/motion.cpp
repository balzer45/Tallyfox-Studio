/*
 * Tallyfox Studio - nanny cam: recording on motion. See motion.hpp.
 */
#include "motion.hpp"
#include "activity-log.hpp"
#include "engine.hpp"
#include "outputs.hpp"
#include "plugin-support.h"
#include "undo.hpp"

#include <obs.hpp>
#include <graphics/graphics.h>
#include <graphics/vec4.h>

#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QTimer>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <map>
#include <mutex>
#include <vector>

namespace Motion {

namespace {

constexpr qint64 kSampleMs = 200;   /* look 5 times a second */
constexpr int kBlocksWide = 64;     /* the picture compared: 64 blocks wide */
constexpr int kBlockPx = 4;         /* each block is the average of 4 × 4 drawn pixels */
constexpr int kWarmupSamples = 10;  /* learn the scene for 2 s before calling anything motion */
constexpr int kPixelThreshold = 20; /* a block changed when it differs by this much (0..255) */
constexpr int kHitsToStart = 2;     /* motion in 2 looks in a row (0.4 s): not a flicker */
constexpr qint64 kRetryMs = 10000;  /* after a clip failed to start, try again this much later */

/* the share of the picture that must change, by sensitivity 1..10 */
float minShare(int sens)
{
	return 0.25f * std::pow(0.6f, (float)(std::clamp(sens, 1, 10) - 1));
}

/* render thread side, under g_mutex */
struct Watch {
	OBSWeakSource source;
	int sens = 6;
	gs_texrender_t *tex = nullptr;
	gs_stagesurf_t *stage = nullptr;
	uint32_t cx = 0, cy = 0;
	bool staged = false;
	qint64 drawnMs = 0;
	std::vector<float> background; /* the scene without motion, slowly following it */
	int samples = 0;
	int hits = 0;
	/* results, read by the UI thread */
	bool picture = false; /* the source has a picture at all */
	bool watching = false;
	qint64 lastMotionMs = 0;
};

std::mutex g_mutex;
std::map<QString, Watch> g_watch;
std::vector<std::pair<gs_texrender_t *, gs_stagesurf_t *>> g_trash; /* freed on the render thread */
bool g_callback = false;

/* UI thread side */
struct Clip {
	OBSSource shown; /* kept "showing" so its camera keeps sending pictures */
	bool recording = false;
	qint64 startMs = 0;
	qint64 retryAfterMs = 0;
	int clips = 0;
	QString lastClip;
	QString problem;
};
QHash<QString, Clip> g_clips;
QTimer *g_timer = nullptr;
Notifier *g_notifier = nullptr;
bool g_down = false;

qint64 nowMs()
{
	return QDateTime::currentMSecsSinceEpoch();
}

void freeGraphics(Watch &w)
{
	if (w.tex)
		gs_texrender_destroy(w.tex);
	if (w.stage)
		gs_stagesurface_destroy(w.stage);
	w.tex = nullptr;
	w.stage = nullptr;
	w.staged = false;
}

/* compares the picture just read back with the scene; returns true on motion */
bool compare(Watch &w, const uint8_t *data, uint32_t linesize)
{
	const int bw = (int)w.cx / kBlockPx, bh = (int)w.cy / kBlockPx, n = bw * bh;
	if (n <= 0)
		return false;
	std::vector<float> cur((size_t)n);
	for (int by = 0; by < bh; by++)
		for (int bx = 0; bx < bw; bx++) {
			int sum = 0;
			for (int y = 0; y < kBlockPx; y++) {
				const uint8_t *p =
					data + (size_t)(by * kBlockPx + y) * linesize + (size_t)bx * kBlockPx * 4;
				for (int x = 0; x < kBlockPx; x++, p += 4)
					sum += (p[0] * 77 + p[1] * 150 + p[2] * 29) >> 8;
			}
			cur[(size_t)(by * bw + bx)] = (float)sum / (kBlockPx * kBlockPx);
		}
	if (w.background.size() != cur.size()) {
		w.background = cur;
		w.samples = 0;
		w.hits = 0;
		return false;
	}
	/* the whole picture getting lighter or darker (a cloud, auto exposure) is not motion */
	double shift = 0;
	for (int i = 0; i < n; i++)
		shift += cur[(size_t)i] - w.background[(size_t)i];
	shift /= n;
	int changed = 0;
	for (int i = 0; i < n; i++)
		if (std::fabs(cur[(size_t)i] - w.background[(size_t)i] - (float)shift) > kPixelThreshold)
			changed++;
	/* the scene slowly takes in what stays (a chair moved, someone sitting still) */
	for (int i = 0; i < n; i++)
		w.background[(size_t)i] += 0.12f * (cur[(size_t)i] - w.background[(size_t)i]);
	if (w.samples < kWarmupSamples) {
		w.samples++;
		return false;
	}
	return (float)changed / (float)n >= minShare(w.sens);
}

void render(void *, uint32_t, uint32_t)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	for (auto &t : g_trash) {
		if (t.first)
			gs_texrender_destroy(t.first);
		if (t.second)
			gs_stagesurface_destroy(t.second);
	}
	g_trash.clear();
	if (g_watch.empty())
		return;
	const qint64 now = nowMs();
	for (auto &kv : g_watch) {
		Watch &w = kv.second;
		if (w.staged) {
			uint8_t *data = nullptr;
			uint32_t linesize = 0;
			if (gs_stagesurface_map(w.stage, &data, &linesize)) {
				const bool hit = compare(w, data, linesize);
				gs_stagesurface_unmap(w.stage);
				w.watching = w.samples >= kWarmupSamples;
				w.hits = hit ? w.hits + 1 : 0;
				if (w.hits >= kHitsToStart)
					w.lastMotionMs = now;
			}
			w.staged = false;
		}
		if (now - w.drawnMs < kSampleMs)
			continue;
		w.drawnMs = now;
		OBSSourceAutoRelease src = obs_weak_source_get_source(w.source);
		if (!src)
			continue;
		const uint32_t sw = obs_source_get_width(src), sh = obs_source_get_height(src);
		w.picture = sw && sh;
		if (!w.picture) {
			/* no picture (camera unplugged): nothing to compare, learn the scene again after */
			w.watching = false;
			w.background.clear();
			continue;
		}
		const uint32_t cx = kBlocksWide * kBlockPx;
		const uint32_t cy = std::clamp<uint32_t>((uint32_t)((uint64_t)cx * sh / sw) / kBlockPx * kBlockPx,
							 4 * kBlockPx, cx);
		if (w.cx != cx || w.cy != cy) {
			freeGraphics(w);
			w.cx = cx;
			w.cy = cy;
			w.background.clear();
		}
		if (!w.tex)
			w.tex = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		if (!w.stage)
			w.stage = gs_stagesurface_create(cx, cy, GS_RGBA);
		if (!w.tex || !w.stage)
			continue;
		gs_texrender_reset(w.tex);
		if (gs_texrender_begin_with_color_space(w.tex, cx, cy, GS_CS_SRGB)) {
			vec4 clear;
			vec4_zero(&clear);
			gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
			gs_ortho(0.0f, (float)sw, 0.0f, (float)sh, -100.0f, 100.0f);
			gs_blend_state_push();
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
			obs_source_video_render(src);
			gs_blend_state_pop();
			gs_texrender_end(w.tex);
			gs_stage_texture(w.stage, gs_texrender_get_texture(w.tex));
			w.staged = true;
		}
	}
}

QString elapsed(qint64 ms)
{
	const qint64 s = ms / 1000;
	return s >= 3600 ? QStringLiteral("%1:%2:%3")
				   .arg(s / 3600)
				   .arg(s / 60 % 60, 2, 10, QLatin1Char('0'))
				   .arg(s % 60, 2, 10, QLatin1Char('0'))
			 : QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

void startClip(const QString &key, Clip &c)
{
	Input *in = ENGINE->inputByKey(key);
	ExternalOutput *o = in ? OUTPUTS->motionRecorderFor(key, true) : nullptr;
	if (!o) {
		c.problem = QStringLiteral("Could not set up its recorder");
		c.retryAfterMs = nowMs() + kRetryMs;
		return;
	}
	if (!OUTPUTS->startRecording(o->id)) {
		c.problem = o->lastError.isEmpty() ? QStringLiteral("The clip could not be started") : o->lastError;
		c.retryAfterMs = nowMs() + kRetryMs;
		obs_log(LOG_WARNING, "Nanny cam '%s': %s", in->title.toUtf8().constData(),
			c.problem.toUtf8().constData());
		return;
	}
	c.recording = true;
	c.startMs = nowMs();
	c.problem.clear();
	c.clips++;
	c.lastClip = o->recPath;
	obs_log(LOG_INFO, "Nanny cam '%s' saw motion: recording %s", in->title.toUtf8().constData(),
		o->recPath.toUtf8().constData());
	ActivityLog::note(QStringLiteral("Nanny cam %1 saw motion: recording %2").arg(in->title, o->recPath));
	emit g_notifier->changed(key);
	emit g_notifier->motionStarted(key);
}

void stopClip(const QString &key, Clip &c)
{
	if (!c.recording)
		return;
	c.recording = false;
	if (ExternalOutput *o = OUTPUTS->motionRecorderFor(key, false)) {
		if (!o->recPath.isEmpty())
			c.lastClip = o->recPath;
		OUTPUTS->stopRecording(o->id);
	}
	Input *in = ENGINE->inputByKey(key);
	const QString name = in ? in->title : key;
	obs_log(LOG_INFO, "Nanny cam '%s': clip saved (%s long)", name.toUtf8().constData(),
		elapsed(nowMs() - c.startMs).toUtf8().constData());
	ActivityLog::note(QStringLiteral("Nanny cam %1: clip saved (%2)").arg(name, elapsed(nowMs() - c.startMs)));
	emit g_notifier->changed(key);
	emit g_notifier->motionStopped(key);
}

void tick()
{
	const qint64 now = nowMs();
	QHash<QString, qint64> motion;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		for (auto &kv : g_watch)
			motion.insert(kv.first, kv.second.lastMotionMs);
	}
	for (auto it = g_clips.begin(); it != g_clips.end(); ++it) {
		const QString &key = it.key();
		Clip &c = it.value();
		Input *in = ENGINE->inputByKey(key);
		if (!in)
			continue;
		const qint64 last = motion.value(key);
		if (c.recording) {
			ExternalOutput *o = OUTPUTS->motionRecorderFor(key, false);
			if (!o || !OUTPUTS->isRecording(o->id)) {
				/* it stopped by itself (disk full, removed): let the next motion try again */
				c.recording = false;
				c.problem = o && !o->lastError.isEmpty() ? o->lastError
									 : QStringLiteral("The recording stopped");
				emit g_notifier->changed(key);
			} else if (now - last > (qint64)in->motionAfterSec * 1000) {
				stopClip(key, c);
			}
		} else if (last && now - last < 1000 && now >= c.retryAfterMs) {
			startClip(key, c);
		}
	}
}

/* watch exactly the inputs that are nanny cams now */
void sync()
{
	if (g_down)
		return;
	QHash<QString, Input *> want;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (in && in->motionRec && in->source)
			want.insert(in->key, in);
	}
	/* stop the ones no longer wanted, or whose source was replaced */
	for (auto it = g_clips.begin(); it != g_clips.end();) {
		Input *in = want.value(it.key());
		if (in && it.value().shown == in->source) {
			++it;
			continue;
		}
		stopClip(it.key(), it.value());
		if (it.value().shown)
			obs_source_dec_showing(it.value().shown);
		const QString key = it.key();
		it = g_clips.erase(it);
		std::lock_guard<std::mutex> lock(g_mutex);
		auto w = g_watch.find(key);
		if (w != g_watch.end()) {
			g_trash.emplace_back(w->second.tex, w->second.stage);
			g_watch.erase(w);
		}
	}
	for (auto it = want.begin(); it != want.end(); ++it) {
		Input *in = it.value();
		std::lock_guard<std::mutex> lock(g_mutex);
		if (!g_clips.contains(it.key())) {
			Clip &c = g_clips[it.key()];
			c.shown = in->source;
			obs_source_inc_showing(in->source);
			Watch &w = g_watch[it.key()];
			w.source = OBSGetWeakRef(in->source);
		}
		g_watch[it.key()].sens = in->motionSens;
	}
	const bool any = !g_clips.isEmpty();
	if (any && !g_callback) {
		obs_add_main_render_callback(render, nullptr);
		g_callback = true;
	}
	if (any && !g_timer->isActive())
		g_timer->start();
	else if (!any)
		g_timer->stop();
	/* the render callback stays until shutdown once added: it frees what was removed and does
	 * nothing more while no input is watched */
}

} // namespace

Notifier *notifier()
{
	if (!g_notifier)
		g_notifier = new Notifier();
	return g_notifier;
}

void init()
{
	if (g_timer)
		return;
	notifier();
	g_timer = new QTimer(g_notifier);
	g_timer->setInterval(250);
	QObject::connect(g_timer, &QTimer::timeout, g_notifier, &tick);
	QObject::connect(ENGINE, &OpenMixEngine::inputsChanged, g_notifier, &sync);
	QObject::connect(ENGINE, &OpenMixEngine::stateLoaded, g_notifier, []() {
		g_down = false;
		sync();
	});
	QObject::connect(ENGINE, &OpenMixEngine::inputSourceReplaced, g_notifier, &sync);
	QObject::connect(ENGINE, &OpenMixEngine::inputAboutToBeRemoved, g_notifier, [](const QString &key, bool) {
		auto it = g_clips.find(key);
		if (it != g_clips.end())
			stopClip(key, it.value());
	});
}

void shutdown()
{
	if (!g_timer)
		return;
	g_down = true;
	g_timer->stop();
	for (auto it = g_clips.begin(); it != g_clips.end(); ++it) {
		stopClip(it.key(), it.value());
		if (it.value().shown)
			obs_source_dec_showing(it.value().shown);
	}
	g_clips.clear();
	if (g_callback) {
		obs_remove_main_render_callback(render, nullptr);
		g_callback = false;
	}
	obs_enter_graphics();
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		for (auto &kv : g_watch)
			freeGraphics(kv.second);
		g_watch.clear();
		for (auto &t : g_trash) {
			if (t.first)
				gs_texrender_destroy(t.first);
			if (t.second)
				gs_stagesurface_destroy(t.second);
		}
		g_trash.clear();
	}
	obs_leave_graphics();
}

State state(const QString &key)
{
	State s;
	Input *in = ENGINE->inputByKey(key);
	s.on = in && in->motionRec;
	auto it = g_clips.constFind(key);
	if (it == g_clips.constEnd())
		return s;
	s.recording = it->recording;
	s.clipStartMs = it->startMs;
	s.clips = it->clips;
	s.lastClip = it->lastClip;
	s.problem = it->problem;
	std::lock_guard<std::mutex> lock(g_mutex);
	auto w = g_watch.find(key);
	if (w != g_watch.end()) {
		s.picture = w->second.picture;
		s.watching = w->second.watching;
		s.lastMotionMs = w->second.lastMotionMs;
	}
	return s;
}

void setOn(const QString &key, bool on)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in || in->motionRec == on)
		return;
	if (Undo::recording())
		Undo::push(
			(on ? "Nanny cam on: " : "Nanny cam off: ") + in->title, [key, on]() { setOn(key, !on); },
			[key, on]() { setOn(key, on); });
	in->motionRec = on;
	if (!on)
		OUTPUTS->removeMotionRecorder(key);
	sync();
	emit ENGINE->inputUpdated(key);
	emit g_notifier->changed(key);
}

void setSensitivity(const QString &key, int sens)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return;
	sens = std::clamp(sens, 1, 10);
	if (Undo::recording() && in->motionSens != sens)
		Undo::push(
			"Motion sensitivity: " + in->title, [key, was = in->motionSens]() { setSensitivity(key, was); },
			[key, sens]() { setSensitivity(key, sens); }, "motionSens:" + key);
	in->motionSens = sens;
	sync();
	emit ENGINE->inputUpdated(key);
}

void setAfterSeconds(const QString &key, int sec)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return;
	sec = std::clamp(sec, 2, 600);
	if (Undo::recording() && in->motionAfterSec != sec)
		Undo::push(
			"Motion stop delay: " + in->title, [key, was = in->motionAfterSec]() { setAfterSeconds(key, was); },
			[key, sec]() { setAfterSeconds(key, sec); }, "motionAfter:" + key);
	in->motionAfterSec = sec;
	emit ENGINE->inputUpdated(key);
}

QString badge(const QString &key)
{
	const State s = state(key);
	if (!s.on)
		return QString();
	if (s.recording)
		return QStringLiteral("● REC %1").arg(elapsed(nowMs() - s.clipStartMs));
	if (!s.problem.isEmpty())
		return QStringLiteral("⚠ REC");
	return s.watching  ? QStringLiteral("◉ Watching")
	       : s.picture ? QStringLiteral("◌ Starting")
			   : QStringLiteral("◌ No picture");
}

QString clipFolder(const QString &key)
{
	ExternalOutput *t = OUTPUTS->byId(OUTPUTS->isoSettingsId());
	Input *in = ENGINE->inputByKey(key);
	if (!t)
		return ExternalOutputManager::defaultRecordFolder();
	return QFileInfo(ExternalOutputManager::previewTarget(t->settings, in ? in->title : key)).absolutePath();
}

} // namespace Motion
