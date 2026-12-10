#include "input-delay.hpp"
#include <obs-module.h>
#include <graphics/graphics.h>
#include <graphics/vec4.h>
#include <algorithm>
#include <cmath>
#include <deque>
#include <vector>

namespace {

struct Frame {
	gs_texrender_t *tex = nullptr;
	uint64_t ts = 0;
	uint32_t cx = 0, cy = 0;
};

struct DelayFilter {
	obs_source_t *self = nullptr;
	uint64_t delayNs = 0;
	std::deque<Frame> frames; /* oldest first */
	std::vector<Frame> pool;  /* spare textures */
	uint64_t lastCapture = 0;
	uint32_t cx = 0, cy = 0;
	bool rendering = false;
};

uint64_t frameIntervalNs()
{
	obs_video_info ovi;
	if (obs_get_video_info(&ovi) && ovi.fps_num)
		return (uint64_t)ovi.fps_den * 1000000000ULL / ovi.fps_num;
	return 33333333ULL;
}

void recycle(DelayFilter *f, Frame fr)
{
	if (fr.tex)
		f->pool.push_back(fr);
}

void clearAll(DelayFilter *f)
{
	for (auto &fr : f->frames)
		gs_texrender_destroy(fr.tex);
	for (auto &fr : f->pool)
		gs_texrender_destroy(fr.tex);
	f->frames.clear();
	f->pool.clear();
}

void drawTexture(gs_texture_t *tex, uint32_t cx, uint32_t cy)
{
	if (!tex)
		return;
	gs_effect_t *eff = obs_get_base_effect(OBS_EFFECT_DEFAULT);
	gs_eparam_t *img = gs_effect_get_param_by_name(eff, "image");
	const bool prevSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	gs_effect_set_texture(img, tex);
	while (gs_effect_loop(eff, "Draw"))
		gs_draw_sprite(tex, 0, cx, cy);
	gs_enable_framebuffer_srgb(prevSrgb);
}

const char *getName(void *)
{
	return TALLYFOX_DELAY_FILTER_NAME;
}

void update(void *data, obs_data_t *s)
{
	auto *f = static_cast<DelayFilter *>(data);
	const int ms = std::clamp((int)obs_data_get_int(s, "delay_ms"), 0, InputDelay::kMaxVideoDelayMs);
	f->delayNs = (uint64_t)ms * 1000000ULL;
}

void *create(obs_data_t *s, obs_source_t *source)
{
	auto *f = new DelayFilter();
	f->self = source;
	update(f, s);
	return f;
}

void destroy(void *data)
{
	auto *f = static_cast<DelayFilter *>(data);
	obs_enter_graphics();
	clearAll(f);
	obs_leave_graphics();
	delete f;
}

void getDefaults(obs_data_t *s)
{
	obs_data_set_default_int(s, "delay_ms", 0);
}

obs_properties_t *getProperties(void *)
{
	obs_properties_t *p = obs_properties_create();
	obs_property_t *d = obs_properties_add_int_slider(p, "delay_ms", "Video delay", 0, InputDelay::kMaxVideoDelayMs, 10);
	obs_property_int_set_suffix(d, " ms");
	return p;
}

uint32_t getWidth(void *data)
{
	auto *f = static_cast<DelayFilter *>(data);
	return f->cx;
}

uint32_t getHeight(void *data)
{
	auto *f = static_cast<DelayFilter *>(data);
	return f->cy;
}

void tick(void *data, float)
{
	auto *f = static_cast<DelayFilter *>(data);
	obs_source_t *target = obs_filter_get_target(f->self);
	f->cx = target ? obs_source_get_base_width(target) : 0;
	f->cy = target ? obs_source_get_base_height(target) : 0;
}

void capture(DelayFilter *f, obs_source_t *target, obs_source_t *parent, uint64_t now)
{
	Frame fr;
	/* reuse a spare texture of the right size */
	while (!f->pool.empty()) {
		fr = f->pool.back();
		f->pool.pop_back();
		if (fr.cx == f->cx && fr.cy == f->cy)
			break;
		gs_texrender_destroy(fr.tex);
		fr = Frame();
	}
	if (!fr.tex)
		fr.tex = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
	fr.cx = f->cx;
	fr.cy = f->cy;
	fr.ts = now;
	gs_texrender_reset(fr.tex);
	f->rendering = true;
	if (gs_texrender_begin(fr.tex, fr.cx, fr.cy)) {
		vec4 clear;
		vec4_zero(&clear);
		gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
		gs_ortho(0.0f, (float)fr.cx, 0.0f, (float)fr.cy, -100.0f, 100.0f);
		gs_blend_state_push();
		gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
		const uint32_t flags = obs_source_get_output_flags(target);
		if (target == parent && !(flags & OBS_SOURCE_CUSTOM_DRAW) && !(flags & OBS_SOURCE_ASYNC))
			obs_source_default_render(target);
		else
			obs_source_video_render(target);
		gs_blend_state_pop();
		gs_texrender_end(fr.tex);
		f->frames.push_back(fr);
	} else {
		recycle(f, fr);
	}
	f->rendering = false;
}

void render(void *data, gs_effect_t *)
{
	auto *f = static_cast<DelayFilter *>(data);
	obs_source_t *target = obs_filter_get_target(f->self);
	obs_source_t *parent = obs_filter_get_parent(f->self);
	if (!target || !parent || !f->cx || !f->cy || f->rendering) {
		obs_source_skip_video_filter(f->self);
		return;
	}
	if (!f->delayNs) {
		if (!f->frames.empty()) {
			while (!f->frames.empty()) {
				recycle(f, f->frames.front());
				f->frames.pop_front();
			}
		}
		obs_source_skip_video_filter(f->self);
		return;
	}
	const uint64_t now = obs_get_video_frame_time();
	if (now != f->lastCapture) {
		const uint64_t interval = frameIntervalNs();
		/* the input was off screen for a while: its old frames would play late, drop them */
		if (f->lastCapture && now - f->lastCapture > f->delayNs + 4 * interval)
			while (!f->frames.empty()) {
				recycle(f, f->frames.front());
				f->frames.pop_front();
			}
		f->lastCapture = now;
		capture(f, target, parent, now);
		/* keep the newest frame that is at least `delay` old at the front */
		while (f->frames.size() >= 2 && f->frames[1].ts + f->delayNs <= now) {
			recycle(f, f->frames.front());
			f->frames.pop_front();
		}
		/* never hold more than the delay needs (e.g. after the delay was shortened) */
		const size_t maxFrames = (size_t)(f->delayNs / interval) + 3;
		while (f->frames.size() > maxFrames) {
			recycle(f, f->frames.front());
			f->frames.pop_front();
		}
		/* spare textures beyond a few are freed */
		while (f->pool.size() > 4) {
			gs_texrender_destroy(f->pool.back().tex);
			f->pool.pop_back();
		}
	}
	if (f->frames.empty()) {
		obs_source_skip_video_filter(f->self);
		return;
	}
	const Frame &shown = f->frames.front();
	/* until the buffer has filled the first frame waits: show black rather than live video */
	if (shown.ts + f->delayNs > now)
		return;
	drawTexture(gs_texrender_get_texture(shown.tex), shown.cx, shown.cy);
}

obs_source_t *findFilter(obs_source_t *source)
{
	return source ? obs_source_get_filter_by_name(source, TALLYFOX_DELAY_FILTER_NAME) : nullptr;
}

} // namespace

void InputDelay::registerType()
{
	obs_source_info info = {};
	info.id = TALLYFOX_DELAY_FILTER_ID;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_VIDEO;
	info.get_name = getName;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.get_defaults = getDefaults;
	info.get_properties = getProperties;
	info.get_width = getWidth;
	info.get_height = getHeight;
	info.video_tick = tick;
	info.video_render = render;
	obs_register_source(&info);
}

int InputDelay::videoMs(obs_source_t *source)
{
	obs_source_t *f = findFilter(source);
	if (!f)
		return 0;
	obs_data_t *s = obs_source_get_settings(f);
	const int ms = obs_source_enabled(f) ? (int)obs_data_get_int(s, "delay_ms") : 0;
	obs_data_release(s);
	obs_source_release(f);
	return ms;
}

void InputDelay::setVideoMs(obs_source_t *source, int ms)
{
	if (!source || !(obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO))
		return;
	ms = std::clamp(ms, 0, kMaxVideoDelayMs);
	obs_source_t *f = findFilter(source);
	if (ms == 0) {
		if (f) {
			obs_source_filter_remove(source, f);
			obs_source_release(f);
		}
		return;
	}
	obs_data_t *s = obs_data_create();
	obs_data_set_int(s, "delay_ms", ms);
	if (f) {
		obs_source_update(f, s);
		obs_source_set_enabled(f, true);
	} else {
		f = obs_source_create_private(TALLYFOX_DELAY_FILTER_ID, TALLYFOX_DELAY_FILTER_NAME, s);
		if (f)
			obs_source_filter_add(source, f);
	}
	obs_data_release(s);
	if (f)
		obs_source_release(f);
}

int InputDelay::audioMs(obs_source_t *source)
{
	return source ? (int)(obs_source_get_sync_offset(source) / 1000000LL) : 0;
}

void InputDelay::setAudioMs(obs_source_t *source, int ms)
{
	if (source)
		obs_source_set_sync_offset(source, (int64_t)std::clamp(ms, -950, kMaxAudioDelayMs) * 1000000LL);
}

int InputDelay::msToFrames(int ms)
{
	return (int)std::lround(ms * 1000000.0 / (double)frameIntervalNs());
}

int InputDelay::framesToMs(int frames)
{
	return (int)std::lround(frames * (double)frameIntervalNs() / 1000000.0);
}

int InputDelay::estimateMB(obs_source_t *source, int ms)
{
	if (!source || ms <= 0)
		return 0;
	const double bytes = (double)obs_source_get_base_width(source) * obs_source_get_base_height(source) * 4.0;
	return (int)std::ceil(bytes * (msToFrames(ms) + 3) / (1024.0 * 1024.0));
}
