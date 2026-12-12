/*
 * Tallyfox Studio - small live pictures for the web controller. See web-thumbs.hpp.
 */
#include "web-thumbs.hpp"
#include "engine.hpp"

#include <obs.hpp>
#include <graphics/graphics.h>
#include <graphics/vec4.h>

#include <QBuffer>
#include <QDateTime>
#include <QImage>
#include <QImageWriter>

#include <algorithm>
#include <map>
#include <mutex>

namespace WebThumbs {

namespace {

constexpr qint64 kKeepMs = 4000;    /* keep drawing a feed this long after a page asked */
constexpr qint64 kIntervalMs = 250; /* draw each feed at most 4 times a second */

struct Feed {
	/* asked for (any thread, under g_mutex) */
	qint64 askedMs = 0;
	int width = 384;
	/* found on the main thread */
	OBSWeakSource source;
	/* render thread */
	gs_texrender_t *tex = nullptr;
	gs_stagesurf_t *stage = nullptr;
	uint32_t cx = 0, cy = 0;
	bool staged = false;
	qint64 drawnMs = 0;
	/* the latest picture: raw from the render thread, encoded on request */
	QImage image;
	qint64 imageMs = 0;
	QByteArray encoded;
	qint64 encodedMs = 0;
};

std::mutex g_mutex;
std::map<QString, Feed> g_feeds;
bool g_started = false;

qint64 nowMs()
{
	return QDateTime::currentMSecsSinceEpoch();
}

void freeGraphics(Feed &f)
{
	if (f.tex)
		gs_texrender_destroy(f.tex);
	if (f.stage)
		gs_stagesurface_destroy(f.stage);
	f.tex = nullptr;
	f.stage = nullptr;
	f.staged = false;
}

void render(void *, uint32_t, uint32_t)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	if (g_feeds.empty())
		return;
	const qint64 now = nowMs();
	for (auto it = g_feeds.begin(); it != g_feeds.end();) {
		Feed &f = it->second;
		if (now - f.askedMs > kKeepMs) {
			freeGraphics(f);
			it = g_feeds.erase(it);
			continue;
		}
		++it;
		/* last round's copy is ready by now: read it back */
		if (f.staged) {
			uint8_t *data = nullptr;
			uint32_t linesize = 0;
			if (gs_stagesurface_map(f.stage, &data, &linesize)) {
				QImage img((int)f.cx, (int)f.cy, QImage::Format_RGBA8888);
				for (uint32_t y = 0; y < f.cy; y++)
					memcpy(img.scanLine((int)y), data + (size_t)y * linesize, (size_t)f.cx * 4);
				gs_stagesurface_unmap(f.stage);
				f.image = img;
				f.imageMs = now;
			}
			f.staged = false;
		}
		if (now - f.drawnMs < kIntervalMs)
			continue;
		OBSSourceAutoRelease src = obs_weak_source_get_source(f.source);
		if (!src)
			continue;
		const uint32_t sw = obs_source_get_width(src), sh = obs_source_get_height(src);
		if (!sw || !sh)
			continue;
		const uint32_t cx = (uint32_t)std::clamp(f.width, 64, 1280);
		const uint32_t cy = std::max<uint32_t>(2, (uint32_t)((uint64_t)cx * sh / sw) & ~1u);
		if (f.cx != cx || f.cy != cy) {
			freeGraphics(f);
			f.cx = cx;
			f.cy = cy;
		}
		if (!f.tex)
			f.tex = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
		if (!f.stage)
			f.stage = gs_stagesurface_create(cx, cy, GS_RGBA);
		if (!f.tex || !f.stage)
			continue;
		gs_texrender_reset(f.tex);
		if (gs_texrender_begin_with_color_space(f.tex, cx, cy, GS_CS_SRGB)) {
			vec4 clear;
			vec4_zero(&clear);
			gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
			gs_ortho(0.0f, (float)sw, 0.0f, (float)sh, -100.0f, 100.0f);
			gs_blend_state_push();
			gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
			obs_source_video_render(src);
			gs_blend_state_pop();
			gs_texrender_end(f.tex);
			gs_stage_texture(f.stage, gs_texrender_get_texture(f.tex));
			f.staged = true;
		}
		f.drawnMs = now;
	}
}

QByteArray format()
{
	static const QByteArray fmt = QImageWriter::supportedImageFormats().contains("jpeg") ? QByteArray("jpeg")
											     : QByteArray("png");
	return fmt;
}

} // namespace

void start()
{
	if (g_started)
		return;
	g_started = true;
	obs_add_main_render_callback(render, nullptr);
}

void stop()
{
	if (!g_started)
		return;
	g_started = false;
	obs_remove_main_render_callback(render, nullptr);
	obs_enter_graphics();
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		for (auto &kv : g_feeds)
			freeGraphics(kv.second);
		g_feeds.clear();
	}
	obs_leave_graphics();
}

QByteArray picture(const QString &feed, int w, QByteArray *contentType)
{
	*contentType = format() == "jpeg" ? QByteArray("image/jpeg") : QByteArray("image/png");
	if (!g_started)
		return QByteArray();
	QImage img;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		Feed &f = g_feeds[feed];
		f.askedMs = nowMs();
		f.width = std::clamp(w, 64, 1280);
		if (!f.encoded.isEmpty() && f.encodedMs == f.imageMs)
			return f.encoded;
		if (f.image.isNull())
			return QByteArray();
		img = f.image;
	}
	QByteArray out;
	QBuffer buf(&out);
	buf.open(QIODevice::WriteOnly);
	img.convertToFormat(QImage::Format_RGB888).save(&buf, format().constData(), 72);
	std::lock_guard<std::mutex> lock(g_mutex);
	auto it = g_feeds.find(feed);
	if (it != g_feeds.end()) {
		it->second.encoded = out;
		it->second.encodedMs = it->second.imageMs;
	}
	return out;
}

void resolveSources()
{
	std::lock_guard<std::mutex> lock(g_mutex);
	for (auto &kv : g_feeds) {
		const QString &feed = kv.first;
		obs_source_t *src = nullptr;
		if (feed == "program")
			src = ENGINE->masterSource();
		else if (feed == "preview")
			src = ENGINE->previewSource();
		else if (feed.startsWith("input:")) {
			if (Input *in = ENGINE->inputByKey(feed.mid(6)))
				src = in->sceneSource();
		}
		OBSWeakSourceAutoRelease weak = src ? obs_source_get_weak_source(src) : nullptr;
		kv.second.source = weak.Get();
	}
}

} // namespace WebThumbs
