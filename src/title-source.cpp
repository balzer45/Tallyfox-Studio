/*
 * Tallyfox Studio - the title source
 *
 * Each element is drawn into its own texture (only again when its look or
 * text changes); every frame only places those textures with the animation
 * applied. Clocks and countdowns are redrawn when the shown text changes.
 */
#include "title-source.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <graphics/graphics.h>
#include <graphics/matrix4.h>
#include <graphics/vec2.h>
#include <obs.hpp>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QMetaObject>
#include <QTimer>
#include <algorithm>
#include <cmath>
#include <mutex>
#include <set>

namespace {

struct Layer {
	QImage pending;
	bool dirty = false;
	gs_texture_t *tex = nullptr;
	int texW = 0, texH = 0;
	QString key;  /* element JSON + text it was drawn with */
	QString text; /* text drawn */
};

struct CountdownState {
	qint64 remainMs = 0;      /* when stopped / paused */
	qint64 startedAtMs = 0;   /* monotonic ms when started */
	bool running = false;
	bool initialised = false;
};

struct Title {
	obs_source_t *source = nullptr;
	std::mutex m;
	TitleDoc doc;
	std::vector<Layer> layers;
	std::vector<CountdownState> countdowns;
	gs_effect_t *effect = nullptr;
	gs_eparam_t *pImage = nullptr, *pOpacity = nullptr, *pClip = nullptr;

	int animDir = 1;            /* 1 in, -1 out */
	uint64_t animStart = 0;     /* 0: fully in (preview, idle) */
	uint64_t scrollStart = 0;
	bool hasClocks = false;
	uint64_t gen = 0; /* bumped when the design changes: a clock picture drawn meanwhile is stale */
};

std::mutex g_regMutex;
std::set<Title *> g_titles;
QTimer *g_clockTimer = nullptr;

QElapsedTimer &mono()
{
	static QElapsedTimer t;
	if (!t.isValid())
		t.start();
	return t;
}

const char *kEffect = R"(
uniform float4x4 ViewProj;
uniform texture2d image;
uniform float opacity;
uniform float2 clipX; /* visible x range in the sprite's own pixels: soft, sub-pixel edges */
sampler_state def_sampler {
	Filter   = Linear;
	AddressU = Clamp;
	AddressV = Clamp;
};
struct VertIn {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
};
struct VertOut {
	float4 pos : POSITION;
	float2 uv  : TEXCOORD0;
	float2 local : TEXCOORD1;
};
VertOut VSDefault(VertIn vert_in)
{
	VertOut vert_out;
	vert_out.pos = mul(float4(vert_in.pos.xyz, 1.0), ViewProj);
	vert_out.uv  = vert_in.uv;
	vert_out.local = vert_in.pos.xy;
	return vert_out;
}
float4 PSDraw(VertOut vert_in) : TARGET
{
	float4 c = image.Sample(def_sampler, vert_in.uv);
	float cover = saturate(vert_in.local.x - clipX.x + 0.5) * saturate(clipX.y - vert_in.local.x + 0.5);
	c.a *= opacity * cover;
	return c;
}
technique Draw
{
	pass
	{
		vertex_shader = VSDefault(vert_in);
		pixel_shader  = PSDraw(vert_in);
	}
}
)";

qint64 remainMs(const CountdownState &c)
{
	if (!c.running)
		return c.remainMs;
	return std::max<qint64>(0, c.remainMs - (mono().elapsed() - c.startedAtMs));
}

QString elementKey(const TitleElement &e)
{
	TitleDoc one;
	one.elements.push_back(e);
	return one.toJson();
}

/* (re)draw the elements whose look or text changed; caller holds t->m */
void redraw(Title *t, bool onlyClocks)
{
	t->layers.resize(t->doc.elements.size());
	t->countdowns.resize(t->doc.elements.size());
	t->hasClocks = false;
	for (size_t i = 0; i < t->doc.elements.size(); i++) {
		const TitleElement &e = t->doc.elements[i];
		CountdownState &cd = t->countdowns[i];
		if (e.type == TitleElement::Type::Countdown && !cd.initialised) {
			cd.remainMs = (qint64)e.countdownSec * 1000;
			cd.initialised = true;
		}
		const bool clocky = e.isLive();
		t->hasClocks |= clocky;
		if (onlyClocks && !clocky)
			continue;
		QColor color;
		const QString text = TitleRender::textNow(e, remainMs(cd), &color);
		/* the colour can change with the text (a production clock turning red) */
		const QString shown = color == e.color ? text : text + QChar(0) + color.name(QColor::HexArgb);
		Layer &l = t->layers[i];
		const QString key = onlyClocks ? l.key : elementKey(e);
		if (key == l.key && shown == l.text && (l.tex || l.dirty))
			continue;
		l.key = key;
		l.text = shown;
		if (color == e.color) {
			l.pending = TitleRender::element(e, text);
		} else {
			TitleElement x = e;
			x.color = color;
			l.pending = TitleRender::element(x, text);
		}
		l.dirty = true;
	}
}

void clockTick()
{
	/* clocks and countdowns: find what changed under the title's lock, but draw the new text
	 * outside it, so the video thread never waits on a picture being drawn (a held-up frame) */
	struct Job {
		size_t index;
		TitleElement element;
		QString text, shown;
		QImage image;
	};
	std::lock_guard<std::mutex> g(g_regMutex);
	for (Title *t : g_titles) {
		std::vector<Job> jobs;
		uint64_t gen = 0;
		{
			std::lock_guard<std::mutex> lk(t->m);
			if (!t->hasClocks)
				continue;
			gen = t->gen;
			for (size_t i = 0; i < t->doc.elements.size() && i < t->layers.size() &&
					   i < t->countdowns.size();
			     i++) {
				const TitleElement &e = t->doc.elements[i];
				if (!e.isLive())
					continue;
				QColor color;
				const QString text = TitleRender::textNow(e, remainMs(t->countdowns[i]), &color);
				const QString shown = color == e.color ? text
								       : text + QChar(0) + color.name(QColor::HexArgb);
				const Layer &l = t->layers[i];
				if (shown == l.text && (l.tex || l.dirty))
					continue;
				Job j{i, e, text, shown, QImage()};
				j.element.color = color;
				jobs.push_back(std::move(j));
			}
		}
		if (jobs.empty())
			continue;
		for (Job &j : jobs)
			j.image = TitleRender::element(j.element, j.text);
		std::lock_guard<std::mutex> lk(t->m);
		if (t->gen != gen)
			continue; /* redesigned meanwhile: update() drew it already */
		for (Job &j : jobs) {
			if (j.index >= t->layers.size())
				continue;
			Layer &l = t->layers[j.index];
			l.text = j.shown;
			l.pending = std::move(j.image);
			l.dirty = true;
		}
	}
}

void ensureClockTimer()
{
	/* one timer for every title, on the UI thread */
	QMetaObject::invokeMethod(
		qApp,
		[]() {
			if (g_clockTimer)
				return;
			g_clockTimer = new QTimer(qApp);
			g_clockTimer->setInterval(100);
			QObject::connect(g_clockTimer, &QTimer::timeout, clockTick);
			g_clockTimer->start();
		},
		Qt::QueuedConnection);
}

Title *titleOf(obs_source_t *src)
{
	if (!src || strcmp(obs_source_get_unversioned_id(src), TALLYFOX_TITLE_SOURCE_ID) != 0)
		return nullptr;
	return static_cast<Title *>(obs_obj_get_data(src));
}

/* ----------------------------------------------------------- callbacks */

const char *getName(void *)
{
	return "Tallyfox Title";
}

void update(void *data, obs_data_t *settings)
{
	auto *t = static_cast<Title *>(data);
	TitleDoc d = TitleDoc::fromJson(QString::fromUtf8(obs_data_get_string(settings, "doc")));
	if (d.elements.empty() && !obs_data_has_user_value(settings, "doc")) {
		obs_video_info ovi = {};
		obs_get_video_info(&ovi);
		d = TitleDoc::preset("Lower third", (int)ovi.base_width, (int)ovi.base_height);
	}
	std::lock_guard<std::mutex> lk(t->m);
	const bool resized = d.elements.size() != t->doc.elements.size();
	t->doc = std::move(d);
	t->gen++;
	if (resized) {
		/* element list changed shape: countdowns restart from their lengths */
		t->countdowns.clear();
	}
	redraw(t, false);
}

void *create(obs_data_t *settings, obs_source_t *source)
{
	auto *t = new Title();
	t->source = source;
	t->scrollStart = os_gettime_ns();
	update(t, settings);
	{
		std::lock_guard<std::mutex> g(g_regMutex);
		g_titles.insert(t);
	}
	ensureClockTimer();
	return t;
}

void destroy(void *data)
{
	auto *t = static_cast<Title *>(data);
	{
		std::lock_guard<std::mutex> g(g_regMutex);
		g_titles.erase(t);
	}
	obs_enter_graphics();
	for (auto &l : t->layers)
		if (l.tex)
			gs_texture_destroy(l.tex);
	if (t->effect)
		gs_effect_destroy(t->effect);
	obs_leave_graphics();
	delete t;
}

uint32_t getWidth(void *data)
{
	auto *t = static_cast<Title *>(data);
	std::lock_guard<std::mutex> lk(t->m);
	return (uint32_t)t->doc.width;
}

uint32_t getHeight(void *data)
{
	auto *t = static_cast<Title *>(data);
	std::lock_guard<std::mutex> lk(t->m);
	return (uint32_t)t->doc.height;
}

void activate(void *data)
{
	/* went live (program or an overlay channel): play the in animation */
	auto *t = static_cast<Title *>(data);
	std::lock_guard<std::mutex> lk(t->m);
	t->animDir = 1;
	t->animStart = os_gettime_ns();
	t->scrollStart = t->animStart;
}

void deactivate(void *data)
{
	/* off air: back to fully shown, ready for preview and the next time */
	auto *t = static_cast<Title *>(data);
	std::lock_guard<std::mutex> lk(t->m);
	t->animDir = 1;
	t->animStart = 0;
}

double ease(double p)
{
	p = std::clamp(p, 0.0, 1.0);
	return 1.0 - std::pow(1.0 - p, 3.0);
}

void render(void *data, gs_effect_t *)
{
	auto *t = static_cast<Title *>(data);
	std::lock_guard<std::mutex> lk(t->m);
	if (!t->effect) {
		char *err = nullptr;
		t->effect = gs_effect_create(kEffect, nullptr, &err); /* no name: named effects are cached by libobs and never freed */
		if (err) {
			blog(LOG_WARNING, "[tallyfox] title effect: %s", err);
			bfree(err);
		}
		if (!t->effect)
			return;
		t->pImage = gs_effect_get_param_by_name(t->effect, "image");
		t->pOpacity = gs_effect_get_param_by_name(t->effect, "opacity");
		t->pClip = gs_effect_get_param_by_name(t->effect, "clipX");
	}

	/* animate on the video frame's own time, not the moment this draw happens: every frame
	 * moves by the same step, and Program, Preview and the multiview show the same position */
	uint64_t now = obs_get_video_frame_time();
	if (!now)
		now = os_gettime_ns();
	auto since = [now](uint64_t start) { return now > start ? (double)(now - start) : 0.0; };
	const bool prevSrgb = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA);

	for (size_t i = 0; i < t->layers.size() && i < t->doc.elements.size(); i++) {
		Layer &l = t->layers[i];
		const TitleElement &e = t->doc.elements[i];
		if (l.dirty) {
			if (l.tex)
				gs_texture_destroy(l.tex);
			l.tex = nullptr;
			if (!l.pending.isNull()) {
				const uint8_t *bits = l.pending.constBits();
				l.tex = gs_texture_create((uint32_t)l.pending.width(), (uint32_t)l.pending.height(), GS_RGBA,
							  1, &bits, 0);
				l.texW = l.pending.width();
				l.texH = l.pending.height();
			}
			l.pending = QImage();
			l.dirty = false;
		}
		if (!e.visible || !l.tex || e.opacity <= 0.0)
			continue;

		/* animation */
		double p = 1.0;
		const QString &anim = t->animDir > 0 ? e.animIn : e.animOut;
		if (t->animStart) {
			const double ms = since(t->animStart) / 1e6 - e.delayMs;
			double lin = anim == "none" ? (ms >= 0 ? 1.0 : 0.0)
						    : std::clamp(ms / std::max(1, e.animMs), 0.0, 1.0);
			if (t->animDir < 0)
				lin = 1.0 - lin;
			p = t->animDir > 0 ? ease(lin) : 1.0 - ease(1.0 - lin);
		}
		if (p <= 0.0)
			continue;

		double opacity = e.opacity, dx = 0, dy = 0, scale = 1.0, wipe = 1.0;
		bool wipeFromRight = false;
		if (anim == "fade") {
			opacity *= p;
		} else if (anim == "slide-left") {
			dx = -(1 - p) * std::min(e.rect.width() * 0.5, 300.0);
			opacity *= p;
		} else if (anim == "slide-right") {
			dx = (1 - p) * std::min(e.rect.width() * 0.5, 300.0);
			opacity *= p;
		} else if (anim == "slide-up") {
			dy = (1 - p) * std::max(e.rect.height(), 40.0);
			opacity *= p;
		} else if (anim == "slide-down") {
			dy = -(1 - p) * std::max(e.rect.height(), 40.0);
			opacity *= p;
		} else if (anim == "wipe-right") {
			wipe = p;
		} else if (anim == "wipe-left") {
			wipe = p;
			wipeFromRight = true;
		} else if (anim == "zoom") {
			scale = 0.6 + 0.4 * p;
			opacity *= p;
		}

		gs_effect_set_texture(t->pImage, l.tex);
		gs_effect_set_float(t->pOpacity, (float)opacity);
		gs_matrix_push();
		gs_matrix_translate3f((float)(e.rect.x() + dx), (float)(e.rect.y() + dy), 0.0f);
		if (scale != 1.0) {
			const float cx = (float)e.rect.width() / 2, cy = (float)e.rect.height() / 2;
			gs_matrix_translate3f(cx, cy, 0.0f);
			gs_matrix_scale3f((float)scale, (float)scale, 1.0f);
			gs_matrix_translate3f(-cx, -cy, 0.0f);
		}

		/* tickers and wipes move by fractions of a pixel (a whole-pixel crop steps 3, 4, 3 px
		 * a frame and judders): the shader fades the edge over one pixel */
		const bool scrolling = e.isTextual() && e.scrollSpeed > 0;
		double drawX = 0.0, clip0 = -1e7, clip1 = 1e7;
		bool draw = true;
		if (scrolling) {
			/* ticker: the text enters at the right edge and leaves at the left */
			const double w = e.rect.width();
			const double L = l.texW + w;
			const double off = std::fmod(since(t->scrollStart) / 1e9 * e.scrollSpeed, L);
			drawX = w - off;
			clip0 = -drawX;
			clip1 = w - drawX;
		} else if (wipe < 1.0) {
			const double cw = l.texW * wipe;
			draw = cw > 0.0;
			if (wipeFromRight)
				clip0 = l.texW - cw;
			else
				clip1 = cw;
		}
		if (draw) {
			vec2 clip;
			vec2_set(&clip, (float)clip0, (float)clip1);
			gs_effect_set_vec2(t->pClip, &clip);
			if (drawX != 0.0)
				gs_matrix_translate3f((float)drawX, 0.0f, 0.0f);
			while (gs_effect_loop(t->effect, "Draw"))
				gs_draw_sprite(l.tex, 0, 0, 0);
		}
		gs_matrix_pop();
	}

	gs_blend_state_pop();
	gs_enable_framebuffer_srgb(prevSrgb);
}

obs_properties_t *getProperties(void *)
{
	obs_properties_t *p = obs_properties_create();
	obs_properties_add_text(p, "info",
				"Edit this title in Tallyfox: right-click its input and choose Edit Title…",
				OBS_TEXT_INFO);
	return p;
}

} // namespace

/* ------------------------------------------------------------------ API */

void TitleSource::registerSource()
{
	obs_source_info info = {};
	info.id = TALLYFOX_TITLE_SOURCE_ID;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	info.get_name = getName;
	info.create = create;
	info.destroy = destroy;
	info.update = update;
	info.get_width = getWidth;
	info.get_height = getHeight;
	info.activate = activate;
	info.deactivate = deactivate;
	info.video_render = render;
	info.get_properties = getProperties;
	info.icon_type = OBS_ICON_TYPE_TEXT;
	obs_register_source(&info);
}

bool TitleSource::isTitle(obs_source_t *src)
{
	return titleOf(src) != nullptr;
}

TitleDoc TitleSource::doc(obs_source_t *src)
{
	if (Title *t = titleOf(src)) {
		std::lock_guard<std::mutex> lk(t->m);
		return t->doc;
	}
	return {};
}

QString TitleSource::docJson(const TitleDoc &doc)
{
	return doc.toJson();
}

void TitleSource::setDoc(obs_source_t *src, const TitleDoc &doc)
{
	Title *t = titleOf(src);
	if (!t)
		return;
	{
		/* OBS applies settings to video sources on the next frame: take the
		 * design now, so a second change right after this one builds on it */
		std::lock_guard<std::mutex> lk(t->m);
		if (doc.elements.size() != t->doc.elements.size())
			t->countdowns.clear();
		t->doc = doc;
		redraw(t, false);
	}
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "doc", doc.toJson().toUtf8().constData());
	obs_source_update(src, s);
}

void TitleSource::beginAnimation(obs_source_t *src, bool in)
{
	if (Title *t = titleOf(src)) {
		std::lock_guard<std::mutex> lk(t->m);
		t->animDir = in ? 1 : -1;
		t->animStart = os_gettime_ns();
		if (in)
			t->scrollStart = t->animStart;
	}
}

int TitleSource::outDurationMs(obs_source_t *src)
{
	int ms = 0;
	if (Title *t = titleOf(src)) {
		std::lock_guard<std::mutex> lk(t->m);
		for (const auto &e : t->doc.elements)
			if (e.visible && e.animOut != "none")
				ms = std::max(ms, e.delayMs + e.animMs);
	}
	return ms;
}

bool TitleSource::countdown(obs_source_t *src, int element, Countdown cmd, qint64 ms)
{
	Title *t = titleOf(src);
	if (!t)
		return false;
	std::lock_guard<std::mutex> lk(t->m);
	redraw(t, true); /* makes sure the countdown states exist */
	bool any = false;
	const qint64 now = mono().elapsed();
	for (size_t i = 0; i < t->doc.elements.size(); i++) {
		if (element >= 0 && (size_t)element != i)
			continue;
		const TitleElement &e = t->doc.elements[i];
		if (e.type != TitleElement::Type::Countdown)
			continue;
		CountdownState &c = t->countdowns[i];
		const qint64 left = remainMs(c);
		switch (cmd) {
		case Countdown::Start:
			if (!c.running) {
				if (left <= 0)
					c.remainMs = (qint64)e.countdownSec * 1000; /* finished: start again */
				c.startedAtMs = now;
				c.running = true;
			}
			break;
		case Countdown::Pause:
			c.remainMs = left;
			c.running = !c.running ? (c.startedAtMs = now, true) : false;
			break;
		case Countdown::Stop:
			c.running = false;
			c.remainMs = (qint64)e.countdownSec * 1000;
			break;
		case Countdown::Set:
			c.remainMs = std::max<qint64>(0, ms);
			c.startedAtMs = now;
			break;
		case Countdown::Adjust:
			c.remainMs = std::max<qint64>(0, left + ms);
			c.startedAtMs = now;
			break;
		}
		any = true;
	}
	redraw(t, true);
	return any;
}

bool TitleSource::countdownRunning(obs_source_t *src, int element)
{
	Title *t = titleOf(src);
	if (!t)
		return false;
	std::lock_guard<std::mutex> lk(t->m);
	for (size_t i = 0; i < t->countdowns.size(); i++)
		if ((element < 0 || (size_t)element == i) && t->countdowns[i].running && remainMs(t->countdowns[i]) > 0)
			return true;
	return false;
}

QString TitleSource::textNow(obs_source_t *src, int element)
{
	Title *t = titleOf(src);
	if (!t)
		return {};
	std::lock_guard<std::mutex> lk(t->m);
	if (element < 0 || (size_t)element >= t->doc.elements.size())
		return {};
	const CountdownState c = element < (int)t->countdowns.size() ? t->countdowns[element] : CountdownState{};
	return TitleRender::textNow(t->doc.elements[element], remainMs(c));
}
