/*
 * Tallyfox Studio - Mix inputs (extra program mixes)
 */
#include "mix-source.hpp"
#include "engine.hpp"
#include "functions.hpp"

#include <obs-module.h>
#include <obs.hpp>
#include <mutex>

namespace {

struct MixData {
	obs_source_t *self = nullptr;
	std::mutex lock;
	obs_source_t *tr = nullptr; /* the transition showing Program (owned) */
	QString trType;
	QString preview, program;   /* input keys (UI thread only) */
	bool resolved = false;      /* Program has been put into the transition */
	bool rendering = false;     /* graphics thread: recursion guard */
};

uint32_t canvasW()
{
	obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_width : 1920;
}
uint32_t canvasH()
{
	obs_video_info ovi;
	return obs_get_video_info(&ovi) ? ovi.base_height : 1080;
}

obs_source_t *makeTransition(const QString &type)
{
	obs_source_t *t = obs_source_create_private(type.toUtf8().constData(), "Tallyfox Mix transition", nullptr);
	if (!t)
		t = obs_source_create_private("fade_transition", "Tallyfox Mix transition", nullptr);
	if (t) {
		obs_transition_set_size(t, canvasW(), canvasH());
		obs_transition_set_alignment(t, OBS_ALIGN_CENTER);
		obs_transition_set_scale_type(t, OBS_TRANSITION_SCALE_ASPECT);
	}
	return t;
}

MixData *dataOf(obs_source_t *src)
{
	if (!src || strcmp(obs_source_get_id(src), TALLYFOX_MIX_SOURCE_ID) != 0)
		return nullptr;
	return static_cast<MixData *>(obs_obj_get_data(src));
}

obs_source_t *transitionRef(MixData *d)
{
	std::lock_guard<std::mutex> l(d->lock);
	return d->tr ? obs_source_get_ref(d->tr) : nullptr;
}

/* swap in a transition of another type, keeping what's on Program */
void useType(MixData *d, const QString &type)
{
	if (d->trType == type && d->tr)
		return;
	obs_source_t *nt = makeTransition(type);
	if (!nt)
		return;
	obs_source_t *old = transitionRef(d);
	if (old) {
		OBSSourceAutoRelease cur = obs_transition_get_active_source(old);
		obs_transition_set(nt, cur);
	}
	obs_source_add_active_child(d->self, nt);
	{
		std::lock_guard<std::mutex> l(d->lock);
		std::swap(d->tr, nt); /* nt now holds the old one */
		d->trType = type;
	}
	if (nt) {
		obs_source_remove_active_child(d->self, nt);
		obs_source_release(nt);
	}
	if (old)
		obs_source_release(old);
}

obs_source_t *inputScene(const QString &key)
{
	Input *in = key.isEmpty() ? nullptr : ENGINE->inputByKey(key);
	return in ? in->sceneSource() : nullptr;
}

/* would putting `scene` on `mix` make a loop (scene already shows the mix somewhere inside)? */
bool wouldLoop(obs_source_t *mix, obs_source_t *scene)
{
	if (!scene)
		return false;
	struct Find {
		obs_source_t *target;
		bool found;
	} f = {mix, scene == mix};
	obs_source_enum_full_tree(
		scene,
		[](obs_source_t *, obs_source_t *child, void *p) {
			auto *ff = static_cast<Find *>(p);
			if (child == ff->target)
				ff->found = true;
		},
		&f);
	return f.found;
}

void store(MixData *d)
{
	OBSDataAutoRelease s = obs_source_get_settings(d->self);
	obs_data_set_string(s, "preview", d->preview.toUtf8().constData());
	obs_data_set_string(s, "program", d->program.toUtf8().constData());
}

const char *getName(void *)
{
	return "Tallyfox Mix";
}

void *create(obs_data_t *settings, obs_source_t *source)
{
	auto *d = new MixData();
	d->self = source;
	d->preview = QString::fromUtf8(obs_data_get_string(settings, "preview"));
	d->program = QString::fromUtf8(obs_data_get_string(settings, "program"));
	if (obs_data_get_int(settings, "mix") < 2) /* a new Mix input: the next free number */
		obs_data_set_int(settings, "mix", MIXES->nextFreeNumber());
	d->tr = makeTransition("fade_transition");
	d->trType = "fade_transition";
	return d;
}

void destroy(void *data)
{
	auto *d = static_cast<MixData *>(data);
	if (d->tr)
		obs_source_release(d->tr);
	delete d;
}

uint32_t width(void *)
{
	return canvasW();
}
uint32_t height(void *)
{
	return canvasH();
}

void render(void *data, gs_effect_t *)
{
	auto *d = static_cast<MixData *>(data);
	if (d->rendering)
		return; /* the mix shows an input that contains this mix */
	obs_source_t *t = transitionRef(d);
	if (!t)
		return;
	d->rendering = true;
	obs_source_video_render(t);
	d->rendering = false;
	obs_source_release(t);
}

void enumActive(void *data, obs_source_enum_proc_t cb, void *param)
{
	auto *d = static_cast<MixData *>(data);
	obs_source_t *t = transitionRef(d);
	if (t) {
		cb(d->self, t, param);
		obs_source_release(t);
	}
}

} // namespace

/* ------------------------------------------------------------------ */

static Mixes *g_mixes = nullptr;

Mixes *Mixes::instance()
{
	if (!g_mixes)
		g_mixes = new Mixes();
	return g_mixes;
}

void Mixes::destroyInstance()
{
	delete g_mixes;
	g_mixes = nullptr;
}

Mixes::Mixes()
{
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &Mixes::resolveAll);
}

void Mixes::registerSource()
{
	obs_source_info info = {};
	info.id = TALLYFOX_MIX_SOURCE_ID;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW;
	info.get_name = getName;
	info.create = create;
	info.destroy = destroy;
	info.get_width = width;
	info.get_height = height;
	info.video_render = render;
	info.enum_active_sources = enumActive;
	obs_register_source(&info);
}

bool Mixes::isMix(obs_source_t *src)
{
	return dataOf(src) != nullptr;
}

int Mixes::number(obs_source_t *src)
{
	if (!isMix(src))
		return 0;
	OBSDataAutoRelease s = obs_source_get_settings(src);
	return (int)obs_data_get_int(s, "mix");
}

Input *Mixes::byNumber(int n)
{
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (in && number(in->source) == n)
			return in;
	}
	return nullptr;
}

int Mixes::nextFreeNumber()
{
	int n = 2;
	while (byNumber(n))
		n++;
	return n;
}

QString Mixes::previewKey(obs_source_t *mix)
{
	MixData *d = dataOf(mix);
	return d ? d->preview : QString();
}

QString Mixes::programKey(obs_source_t *mix)
{
	MixData *d = dataOf(mix);
	return d ? d->program : QString();
}

bool Mixes::setPreview(obs_source_t *mix, const QString &key)
{
	MixData *d = dataOf(mix);
	if (!d)
		return false;
	if (d->preview == key)
		return true;
	if (wouldLoop(mix, inputScene(key)))
		return false;
	d->preview = key;
	store(d);
	emit mixChanged();
	return true;
}

bool Mixes::cutDirect(obs_source_t *mix, const QString &key)
{
	MixData *d = dataOf(mix);
	if (!d || wouldLoop(mix, inputScene(key)))
		return false;
	obs_source_t *t = transitionRef(d);
	if (t) {
		obs_transition_set(t, inputScene(key));
		obs_source_release(t);
	}
	d->program = key;
	d->resolved = true;
	store(d);
	emit mixChanged();
	return true;
}

void Mixes::cut(obs_source_t *mix)
{
	MixData *d = dataOf(mix);
	if (!d || d->preview.isEmpty())
		return;
	const QString old = d->program;
	if (!cutDirect(mix, d->preview))
		return;
	d->preview = old; /* vMix: what was on Program goes to Preview */
	store(d);
	emit mixChanged();
}

void Mixes::transition(obs_source_t *mix, const QString &type, int ms)
{
	MixData *d = dataOf(mix);
	if (!d || d->preview.isEmpty())
		return;
	if (ms <= 0 || type == "cut_transition") {
		cut(mix);
		return;
	}
	if (wouldLoop(mix, inputScene(d->preview)))
		return;
	useType(d, type);
	obs_source_t *t = transitionRef(d);
	if (!t)
		return;
	obs_transition_start(t, OBS_TRANSITION_MODE_AUTO, (uint32_t)ms, inputScene(d->preview));
	obs_source_release(t);
	std::swap(d->preview, d->program);
	d->resolved = true;
	store(d);
	emit mixChanged();
}

void Mixes::resolveAll()
{
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		MixData *d = in ? dataOf(in->source) : nullptr;
		if (!d)
			continue;
		/* an input that was removed: let go of it */
		if (d->resolved && !d->program.isEmpty() && !ENGINE->inputByKey(d->program)) {
			if (obs_source_t *t = transitionRef(d)) {
				obs_transition_set(t, nullptr);
				obs_source_release(t);
			}
			d->program.clear();
			store(d);
			emit mixChanged();
		}
		if (!d->preview.isEmpty() && !ENGINE->inputByKey(d->preview)) {
			d->preview.clear();
			store(d);
			emit mixChanged();
		}
		if (d->resolved || d->program.isEmpty())
			continue;
		if (obs_source_t *sc = inputScene(d->program)) {
			obs_source_t *t = transitionRef(d);
			if (t) {
				obs_transition_set(t, sc);
				obs_source_release(t);
			}
			d->resolved = true;
		}
	}
}

static FunctionResult loopFail()
{
	return FunctionResult::fail("That input already shows this mix, so it can't go on it (it would loop).");
}

bool Mixes::handle(const FunctionCall &c, int mixParam, FunctionResult &out)
{
	static const QHash<QString, QString> effects = {
		{"fade", "fade_transition"},   {"merge", "swipe_transition"}, {"wipe", "wipe_transition"},
		{"slide", "slide_transition"}, {"fadetocolour", "fade_to_color_transition"},
		{"stinger1", "obs_stinger_transition"}};
	const QString n = c.name.toLower();
	const bool known = n == "cut" || n == "cutdirect" || n == "previewinput" || n == "activeinput" ||
			   effects.contains(n);
	if (!known)
		return false;
	Input *mix = byNumber(mixParam + 1);
	if (!mix) {
		out = FunctionResult::fail(QStringLiteral("No Mix %1 (add a Mix input first).").arg(mixParam + 1));
		return true;
	}
	Input *in = nullptr;
	if (!c.input.isEmpty()) {
		in = ENGINE->resolveInput(c.input);
		if (!in) {
			out = FunctionResult::fail("Input not found: " + c.input);
			return true;
		}
		if (in == mix) {
			out = FunctionResult::fail("A mix can't show itself.");
			return true;
		}
	}
	if (n == "cutdirect" || n == "activeinput") {
		if (!in) {
			out = FunctionResult::fail("Input is required.");
			return true;
		}
		if (!cutDirect(mix->source, in->key)) {
			out = loopFail();
			return true;
		}
	} else if (n == "previewinput") {
		if (!in) {
			out = FunctionResult::fail("Input is required.");
			return true;
		}
		if (!setPreview(mix->source, in->key)) {
			out = loopFail();
			return true;
		}
	} else {
		if (in && !setPreview(mix->source, in->key)) {
			out = loopFail();
			return true;
		}
		if (n == "cut") {
			cut(mix->source);
		} else {
			bool ok = false;
			int ms = c.duration.toInt(&ok);
			if (!ok)
				ms = 1000;
			transition(mix->source, effects.value(n), ms);
		}
	}
	out = FunctionResult::success();
	return true;
}
