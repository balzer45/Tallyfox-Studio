#include "program-source.hpp"

#include <obs-module.h>
#include <graphics/graphics.h>

#include <mutex>

namespace {

std::mutex g_mutex;
obs_weak_source_t *g_program = nullptr;

struct ProgramInput {
	obs_source_t *self = nullptr;
	gs_texrender_t *tex[2] = {nullptr, nullptr};
	int shown = -1;      /* texture holding the last finished frame */
	bool rendering = false;
	uint64_t renderedFrame = 0; /* frame time of the last render */
};

uint32_t canvasWidth()
{
	obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_width : 0;
}

uint32_t canvasHeight()
{
	obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_height : 0;
}

obs_source_t *programRef()
{
	std::lock_guard<std::mutex> l(g_mutex);
	return g_program ? obs_weak_source_get_source(g_program) : nullptr;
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
	return "Tallyfox Program";
}

void *create(obs_data_t *, obs_source_t *source)
{
	auto *p = new ProgramInput();
	p->self = source;
	return p;
}

void destroy(void *data)
{
	auto *p = static_cast<ProgramInput *>(data);
	obs_enter_graphics();
	for (auto &t : p->tex)
		if (t)
			gs_texrender_destroy(t);
	obs_leave_graphics();
	delete p;
}

uint32_t getWidth(void *)
{
	return canvasWidth();
}

uint32_t getHeight(void *)
{
	return canvasHeight();
}

void render(void *data, gs_effect_t *)
{
	auto *p = static_cast<ProgramInput *>(data);
	const uint32_t cx = canvasWidth(), cy = canvasHeight();
	if (!cx || !cy)
		return;
	if (p->rendering) {
		/* Program contains this input: show the frame before (no endless recursion) */
		if (p->shown >= 0)
			drawTexture(gs_texrender_get_texture(p->tex[p->shown]), cx, cy);
		return;
	}
	const uint64_t frame = obs_get_video_frame_time();
	if (frame != p->renderedFrame || p->shown < 0) {
		/* render Program once per frame, however many places show this input */
		obs_source_t *prog = programRef();
		if (prog) {
			const int target = p->shown == 0 ? 1 : 0;
			if (!p->tex[target])
				p->tex[target] = gs_texrender_create(GS_RGBA, GS_ZS_NONE);
			gs_texrender_reset(p->tex[target]);
			p->rendering = true;
			if (gs_texrender_begin(p->tex[target], cx, cy)) {
				vec4 clear;
				vec4_zero(&clear);
				gs_clear(GS_CLEAR_COLOR, &clear, 0.0f, 0);
				gs_ortho(0.0f, (float)cx, 0.0f, (float)cy, -100.0f, 100.0f);
				gs_blend_state_push();
				gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
				obs_source_video_render(prog);
				gs_blend_state_pop();
				gs_texrender_end(p->tex[target]);
				p->shown = target;
			}
			p->rendering = false;
			obs_source_release(prog);
		}
		p->renderedFrame = frame;
	}
	if (p->shown >= 0)
		drawTexture(gs_texrender_get_texture(p->tex[p->shown]), cx, cy);
}

} // namespace

void ProgramSource::registerType()
{
	obs_source_info info = {};
	info.id = TALLYFOX_PROGRAM_SOURCE_ID;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	info.get_name = getName;
	info.create = create;
	info.destroy = destroy;
	info.get_width = getWidth;
	info.get_height = getHeight;
	info.video_render = render;
	obs_register_source(&info);
}

void ProgramSource::setProgram(obs_source_t *program)
{
	std::lock_guard<std::mutex> l(g_mutex);
	if (g_program)
		obs_weak_source_release(g_program);
	g_program = program ? obs_source_get_weak_source(program) : nullptr;
}
