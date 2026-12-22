/*
 * Tallyfox Studio - switching engine
 *
 * Signal flow (bottom to top of the master "Tallyfox Program" scene):
 *   [audio bus]  off-canvas scene holding "Always On" audio inputs
 *   [T1..T4,TX]  one transition source per transition button; only the
 *                active one is visible. Each holds the program input's
 *                composite scene (input source + its layers).
 *   [OV1..OVn]   overlay channels, each a transition source between
 *                "empty" and an input composite.
 *   [FTB]        fade-to-black transition between "empty" and black.
 *
 * A second "clean" scene shares the T1..T4 transitions + FTB without
 * overlays, giving a clean program feed for external outputs.
 */
#include "engine.hpp"
#include "undo.hpp"
#include "input-delay.hpp"
#include "settings.hpp"
#include "program-source.hpp"
#include "input-props.hpp"
#include "playlist.hpp"
#include "title-source.hpp"
#include "plugin-support.h"

#include <obs-frontend-api.h>
#include <util/platform.h>
#include <QUuid>
#include <QPointer>
#include <QTimer>
#include <QDateTime>
#include <cmath>
#include <algorithm>
#include <utility>

static OpenMixEngine *g_engine = nullptr;
static const char *kMasterName = "Tallyfox Program";
static const char *kOldMasterName = "OpenMix Program"; /* before the rename to Tallyfox */

const OverlayPreset kOverlayPresets[] = {
	{"TopRight", "Top right", 0.66, 0.04, 0.30, 0.30},
	{"TopLeft", "Top left", 0.04, 0.04, 0.30, 0.30},
	{"BottomRight", "Bottom right", 0.66, 0.66, 0.30, 0.30},
	{"BottomLeft", "Bottom left", 0.04, 0.66, 0.30, 0.30},
	{"Center", "Centre (half size)", 0.25, 0.25, 0.50, 0.50},
	{"LeftHalf", "Left half", 0.0, 0.0, 0.50, 1.0},
	{"RightHalf", "Right half", 0.50, 0.0, 0.50, 1.0},
	{"LowerThird", "Lower third strip", 0.0, 0.67, 1.0, 0.33},
	{"SmallTopRight", "Small top right", 0.78, 0.04, 0.18, 0.18},
	{"LargeRight", "Large right (2/3)", 0.33, 0.0, 0.67, 0.67},
};
const int kOverlayPresetCount = (int)(sizeof(kOverlayPresets) / sizeof(kOverlayPresets[0]));

OpenMixEngine *OpenMixEngine::instance()
{
	if (!g_engine)
		g_engine = new OpenMixEngine();
	return g_engine;
}

void OpenMixEngine::destroyInstance()
{
	if (g_engine) {
		g_engine->shutdown();
		delete g_engine;
		g_engine = nullptr;
	}
}

static bool isClip(const Input *in)
{
	return in && in->source && strcmp(obs_source_get_unversioned_id(in->source), "ffmpeg_source") == 0;
}

OpenMixEngine::OpenMixEngine()
{
	/* an always-on (AFV off) clip joins the audio feed only while it plays: see refreshAudioBus */
	connect(this, &OpenMixEngine::mediaStarted, this, [this]() { refreshAudioBus(); });
	connect(this, &OpenMixEngine::tallyChanged, this, &OpenMixEngine::applyAirPlayback);
	connect(this, &OpenMixEngine::mediaStarted, this, [this](const QString &key) {
		/* a clip with its own going-live settings opens at once (on load, on import, as a List
		 * moves on): off air it waits paused, unless an operator played it there */
		holdOffAir(key);
	});
	connect(this, &OpenMixEngine::mediaEnded, this, [this]() { refreshAudioBus(); });
	/* a source that stops sending audio (a clip that ended, a stopped jingle) is no longer
	 * measured, so its meter would freeze at its last level: drop it to silence instead */
	auto *meterTimer = new QTimer(this);
	meterTimer->setInterval(250);
	connect(meterTimer, &QTimer::timeout, this, [this]() {
		const uint64_t now = os_gettime_ns();
		for (const auto &in : m_inputs) {
			AudioLevels *lv = in->levels.get();
			if (lv && lv->peakL.load() > -100.0f && now - lv->lastNs.load() > 400000000ULL)
				lv->peakL = lv->peakR = lv->magL = lv->magR = -100.0f;
		}
	});
	meterTimer->start();
	m_transitions[0].type = "fade_transition";
	m_transitions[0].durationMs = 500;
	m_transitions[1].type = "swipe_transition";
	m_transitions[1].durationMs = 1000;
	m_transitions[2].type = "slide_transition";
	m_transitions[2].durationMs = 1000;
	m_transitions[3].type = "wipe_transition";
	m_transitions[3].durationMs = 1000;
	m_transitions[4].type = "fade_transition";

	m_mvTimer.setSingleShot(true);
	m_mvTimer.setInterval(50);
	connect(&m_mvTimer, &QTimer::timeout, this, &OpenMixEngine::rebuildMultiview);
	connect(this, &OpenMixEngine::inputsChanged, this, [this]() { m_mvTimer.start(); });
	connect(this, &OpenMixEngine::tallyChanged, this, &OpenMixEngine::updateMultiviewLabels);

	/* automatic gain: 20 controller steps a second for the inputs that have it on */
	m_autoGainTimer.setInterval(50);
	connect(&m_autoGainTimer, &QTimer::timeout, this, [this]() {
		bool any = false;
		for (auto &in : m_inputs)
			if (in->autoGain) {
				AutoGain::step(in.get(), 0.05);
				any = true;
			}
		if (!any)
			m_autoGainTimer.stop();
	});

	/* ducking: 20 looks a second, only while there is a Music input and a Voice input */
	m_duckTimer.setInterval(50);
	connect(&m_duckTimer, &QTimer::timeout, this, &OpenMixEngine::duckStep);
	connect(this, &OpenMixEngine::inputsChanged, this, &OpenMixEngine::updateDuckTimer);
}

OpenMixEngine::~OpenMixEngine() = default;

void OpenMixEngine::canvasSize(uint32_t &cx, uint32_t &cy) const
{
	obs_video_info ovi = {};
	if (obs_get_video_info(&ovi)) {
		cx = ovi.base_width;
		cy = ovi.base_height;
	} else {
		cx = 1920;
		cy = 1080;
	}
}

QVector<QPair<QString, QString>> OpenMixEngine::availableTransitions()
{
	QVector<QPair<QString, QString>> list;
	const char *id;
	for (size_t i = 0; obs_enum_transition_types(i, &id); i++) {
		const char *name = obs_source_get_display_name(id);
		if (!name)
			continue;
		uint32_t caps = obs_get_source_output_flags(id);
		if (caps & OBS_SOURCE_DEPRECATED)
			continue;
		list.append({QString::fromUtf8(id), QString::fromUtf8(name)});
	}
	return list;
}

QString OpenMixEngine::transitionDisplayName(const QString &type)
{
	const char *name = obs_source_get_display_name(type.toUtf8().constData());
	return name ? QString::fromUtf8(name) : type;
}

obs_source_t *OpenMixEngine::createPrivateTransition(const QString &type, const char *name)
{
	QByteArray t = type.toUtf8();
	if (!obs_source_get_display_name(t.constData()))
		t = "fade_transition";
	obs_source_t *tr = obs_source_create_private(t.constData(), name, nullptr);
	if (!tr)
		tr = obs_source_create_private("fade_transition", name, nullptr);
	uint32_t cx, cy;
	canvasSize(cx, cy);
	obs_transition_set_size(tr, cx, cy);
	obs_transition_set_alignment(tr, OBS_ALIGN_CENTER);
	obs_transition_set_scale_type(tr, OBS_TRANSITION_SCALE_ASPECT);
	return tr;
}

/* ------------------------------------------------------------------ */
/* lifecycle                                                          */

/* Remove every item of a scene. Items are released while the scene is locked, and releasing
 * needs the graphics context; a display rendering the same scene holds the graphics context and
 * then waits for the scene lock. Take the graphics context first so both go in the same order. */
static void clearScene(obs_scene_t *scene)
{
	if (!scene)
		return;
	obs_enter_graphics();
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *) {
			obs_sceneitem_remove(item);
			return true;
		},
		nullptr);
	obs_leave_graphics();
}

void OpenMixEngine::initialize()
{
	if (m_initialized)
		return;

	uint32_t cx, cy;
	canvasSize(cx, cy);

	/* master scene: reuse the public one from the scene collection if present */
	OBSSourceAutoRelease existing = obs_get_source_by_name(kMasterName);
	if (!existing) {
		/* scene collections saved as OpenMix: take that scene over under the new name */
		existing = obs_get_source_by_name(kOldMasterName);
		if (existing && obs_scene_from_source(existing)) {
			obs_source_set_name(existing, kMasterName);
			obs_log(LOG_INFO, "Renamed scene '%s' to '%s'", kOldMasterName, kMasterName);
		}
	}
	if (existing && obs_scene_from_source(existing)) {
		m_master = obs_scene_from_source(existing);
		/* wipe whatever OBS restored - we rebuild every item ourselves */
		clearScene(m_master);
	} else {
		OBSSceneAutoRelease s = obs_scene_create(kMasterName);
		m_master = s.Get();
	}

	OBSSceneAutoRelease clean = obs_scene_create_private("Tallyfox Clean Program");
	m_clean = clean.Get();
	OBSSceneAutoRelease empty = obs_scene_create_private("Tallyfox Empty");
	m_empty = empty.Get();
	OBSSceneAutoRelease bus = obs_scene_create_private("Tallyfox Audio Bus");
	m_audioBus = bus.Get();
	OBSSceneAutoRelease mv = obs_scene_create_private("Tallyfox Multiview");
	m_multiview = mv.Get();
	OBSSceneAutoRelease ovo = obs_scene_create_private("Tallyfox Overlays Only");
	m_overlayOnly = ovo.Get();

	OBSDataAutoRelease blackSettings = obs_data_create();
	obs_data_set_int(blackSettings, "color", 0xFF000000);
	obs_data_set_int(blackSettings, "width", cx);
	obs_data_set_int(blackSettings, "height", cy);
	OBSSourceAutoRelease black = obs_source_create_private("color_source_v3", "Tallyfox Black", blackSettings);
	if (!black)
		black = obs_source_create_private("color_source", "Tallyfox Black", blackSettings);
	m_black = black.Get();

	buildMaster();
	ProgramSource::setProgram(obs_scene_get_source(m_master));

	for (int b = 0; b < kAudioBuses; b++)
		obs_add_raw_audio_callback((size_t)b, nullptr, masterAudioCallback, m_busLevels[b].get());

	m_initialized = true;
	rebuildMultiview();
}

void OpenMixEngine::buildMaster()
{
	/* opaque black at the bottom: an empty Program (or a picture that doesn't fill the frame)
	 * is black, never see-through, for every output that takes OBS's program in a format
	 * with transparency (NDI in RGBA/BGRA, snapshots, Program as an input) */
	if (m_black) {
		obs_sceneitem_set_locked(obs_scene_add(m_master, m_black), true);
		obs_sceneitem_set_locked(obs_scene_add(m_clean, m_black), true);
	}

	/* audio bus, parked off canvas so only its audio matters */
	m_busItem = obs_scene_add(m_master, obs_scene_get_source(m_audioBus));
	vec2 off = {-100000.0f, -100000.0f};
	obs_sceneitem_set_pos(m_busItem, &off);
	obs_sceneitem_set_locked(m_busItem, true);

	for (int i = 0; i <= kTransitionButtons; i++)
		rebuildTransitionSource(i);
	showTransitionSlot(0);

	for (int ch = 0; ch < kMaxOverlayChannels; ch++)
		rebuildOverlaySource(ch);

	OBSSourceAutoRelease ftb = createPrivateTransition("fade_transition", "Tallyfox FTB");
	m_ftbTransition = ftb.Get();
	obs_transition_set(m_ftbTransition, obs_scene_get_source(m_empty));
	m_ftbItem = obs_scene_add(m_master, m_ftbTransition);
	m_ftbCleanItem = obs_scene_add(m_clean, m_ftbTransition);
}

static void transitionStopSignal(void *data, calldata_t *)
{
	auto *engine = static_cast<OpenMixEngine *>(data);
	QMetaObject::invokeMethod(engine, [engine]() { emit engine->tallyChanged(); }, Qt::QueuedConnection);
}

void OpenMixEngine::rebuildTransitionSource(int i)
{
	TransitionSlot &t = m_transitions[i];
	obs_source_t *current = nullptr;
	if (t.source)
		current = obs_transition_get_active_source(t.source);

	QByteArray name = QStringLiteral("Tallyfox Transition %1").arg(i + 1).toUtf8();
	OBSSourceAutoRelease tr = createPrivateTransition(t.type, name.constData());
	t.type = QString::fromUtf8(obs_source_get_unversioned_id(tr));
	signal_handler_connect(obs_source_get_signal_handler(tr), "transition_stop", transitionStopSignal, this);

	bool wasVisible = t.item ? obs_sceneitem_visible(t.item) : (i == m_activeSlot);
	obs_transition_set(tr, current ? current : obs_scene_get_source(m_empty));
	if (current)
		obs_source_release(current);

	/* insert at the same stacking position */
	if (t.item) {
		int order = obs_sceneitem_get_order_position(t.item);
		obs_sceneitem_t *newItem = obs_scene_add(m_master, tr);
		obs_sceneitem_set_order_position(newItem, order);
		obs_sceneitem_set_visible(newItem, wasVisible);
		obs_sceneitem_remove(t.item);
		t.item = newItem;

		int cleanOrder = obs_sceneitem_get_order_position(t.cleanItem);
		obs_sceneitem_t *newClean = obs_scene_add(m_clean, tr);
		obs_sceneitem_set_order_position(newClean, cleanOrder);
		obs_sceneitem_set_visible(newClean, wasVisible);
		obs_sceneitem_remove(t.cleanItem);
		t.cleanItem = newClean;
	} else {
		t.item = obs_scene_add(m_master, tr);
		t.cleanItem = obs_scene_add(m_clean, tr);
		obs_sceneitem_set_visible(t.item, wasVisible);
		obs_sceneitem_set_visible(t.cleanItem, wasVisible);
	}
	if (t.source)
		signal_handler_disconnect(obs_source_get_signal_handler(t.source), "transition_stop",
					  transitionStopSignal, this);
	t.source = tr.Get();
	if (m_initialized)
		rebuildCustomMixes();
}

void OpenMixEngine::rebuildOverlaySource(int ch)
{
	OverlayChannel &o = m_overlays[ch];
	QByteArray name = QStringLiteral("Tallyfox Overlay %1").arg(ch + 1).toUtf8();
	OBSSourceAutoRelease tr = createPrivateTransition(o.type, name.constData());
	o.type = QString::fromUtf8(obs_source_get_unversioned_id(tr));
	Input *in = inputByKey(o.inputKey);
	obs_transition_set(tr, in ? in->sceneSource() : obs_scene_get_source(m_empty));
	/* a new transition starts at full volume: the channel carries its input's audio only
	 * if the input allows it (changing the effect, or opening a project, rebuilds it) */
	obs_source_set_volume(tr, in && in->overlayAudio ? 1.0f : 0.0f);

	if (o.item) {
		int order = obs_sceneitem_get_order_position(o.item);
		obs_sceneitem_t *newItem = obs_scene_add(m_master, tr);
		obs_sceneitem_set_order_position(newItem, order);
		obs_sceneitem_remove(o.item);
		o.item = newItem;
		int ovOrder = obs_sceneitem_get_order_position(o.ovItem);
		obs_sceneitem_t *newOv = obs_scene_add(m_overlayOnly, tr);
		obs_sceneitem_set_order_position(newOv, ovOrder);
		obs_sceneitem_remove(o.ovItem);
		o.ovItem = newOv;
	} else {
		o.item = obs_scene_add(m_master, tr);
		o.ovItem = obs_scene_add(m_overlayOnly, tr);
	}
	obs_sceneitem_set_visible(o.item, ch < m_overlayCount);
	obs_sceneitem_set_visible(o.ovItem, ch < m_overlayCount);
	applyOverlayTransform(o.item, ch);
	applyOverlayTransform(o.ovItem, ch);
	o.source = tr.Get();
	if (m_initialized)
		rebuildCustomMixes();
}

void OpenMixEngine::showTransitionSlot(int i)
{
	/* show the new one first so the program never drops out */
	obs_sceneitem_set_visible(m_transitions[i].item, true);
	obs_sceneitem_set_visible(m_transitions[i].cleanItem, true);
	for (int j = 0; j <= kTransitionButtons; j++) {
		if (j == i)
			continue;
		obs_sceneitem_set_visible(m_transitions[j].item, false);
		obs_sceneitem_set_visible(m_transitions[j].cleanItem, false);
		obs_transition_set(m_transitions[j].source, obs_scene_get_source(m_empty));
	}
	for (auto it = m_mixes.begin(); it != m_mixes.end(); ++it) {
		if (it->trans[i])
			obs_sceneitem_set_visible(it->trans[i], true);
		for (int j = 0; j <= kTransitionButtons; j++)
			if (j != i && it->trans[j])
				obs_sceneitem_set_visible(it->trans[j], false);
	}
	m_activeSlot = i;
}

/* ------------------------------------------------------------------ */
/* per-output custom mixes                                            */

void OpenMixEngine::populateCustomMix(CustomMix &mix)
{
	clearScene(mix.scene);
	for (auto &t : mix.trans)
		t = nullptr;

	if (mix.base == "program") {
		for (int j = 0; j <= kTransitionButtons; j++) {
			if (!m_transitions[j].source)
				continue;
			mix.trans[j] = obs_scene_add(mix.scene, m_transitions[j].source);
			obs_sceneitem_set_visible(mix.trans[j], j == m_activeSlot);
		}
	} else if (mix.base.startsWith("input:")) {
		if (Input *in = inputByKey(mix.base.mid(6)))
			obs_scene_add(mix.scene, in->sceneSource());
	} else if (mix.base.startsWith("obs:")) {
		OBSSourceAutoRelease src = obs_get_source_by_uuid(mix.base.mid(4).toUtf8().constData());
		if (src && src.Get() != obs_scene_get_source(mix.scene)) {
			obs_sceneitem_t *item = obs_scene_add(mix.scene, src);
			if (item && !obs_scene_from_source(src)) {
				/* a plain source (camera, media...) - fit it to the canvas like an input */
				uint32_t cx, cy;
				canvasSize(cx, cy);
				vec2 bounds = {(float)cx, (float)cy};
				obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
				obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
				obs_sceneitem_set_bounds(item, &bounds);
			}
		}
	}

	for (int ch = 0; ch < m_overlayCount; ch++)
		if ((mix.mask & (1u << ch)) && m_overlays[ch].source)
			applyOverlayTransform(obs_scene_add(mix.scene, m_overlays[ch].source), ch);

	if (mix.base == "program" && m_ftbTransition)
		obs_scene_add(mix.scene, m_ftbTransition);
}

void OpenMixEngine::rebuildCustomMixes()
{
	for (auto it = m_mixes.begin(); it != m_mixes.end(); ++it)
		populateCustomMix(*it);
}

obs_source_t *OpenMixEngine::customMix(const QString &id, const QString &base, uint32_t mask)
{
	if (!m_initialized)
		return nullptr;
	auto it = m_mixes.find(id);
	if (it == m_mixes.end()) {
		CustomMix mix;
		QByteArray name = QStringLiteral("Tallyfox Output Mix %1").arg(id.left(8)).toUtf8();
		OBSSceneAutoRelease scene = obs_scene_create_private(name.constData());
		mix.scene = scene.Get();
		mix.base = base;
		mix.mask = mask;
		populateCustomMix(mix);
		it = m_mixes.insert(id, mix);
	} else if (it->base != base || it->mask != mask) {
		it->base = base;
		it->mask = mask;
		populateCustomMix(*it);
	}
	return obs_scene_get_source(it->scene);
}

void OpenMixEngine::releaseCustomMix(const QString &id)
{
	auto it = m_mixes.find(id);
	if (it == m_mixes.end())
		return;
	clearScene(it->scene);
	m_mixes.erase(it);
}

void OpenMixEngine::shutdown()
{
	ProgramSource::setProgram(nullptr);
	if (!m_initialized)
		return;
	Undo::clear(); /* its steps hold sources and refer to these inputs */
	m_initialized = false;
	m_pendingTakes.clear();
	InputProps::clear(); /* holds OBS data */

	for (int b = 0; b < kAudioBuses; b++)
		obs_remove_raw_audio_callback((size_t)b, masterAudioCallback, m_busLevels[b].get());

	for (auto *t : m_volumeFades)
		t->deleteLater();
	m_volumeFades.clear();

	for (const QString &id : m_mixes.keys())
		releaseCustomMix(id);

	for (int i = 0; i <= kTransitionButtons; i++) {
		TransitionSlot &t = m_transitions[i];
		if (t.source) {
			signal_handler_disconnect(obs_source_get_signal_handler(t.source), "transition_stop",
						  transitionStopSignal, this);
			obs_transition_clear(t.source);
		}
		t.source = nullptr;
		t.item = t.cleanItem = nullptr;
	}
	for (auto &o : m_overlays) {
		if (o.source)
			obs_transition_clear(o.source);
		o.source = nullptr;
		o.item = nullptr;
		o.ovItem = nullptr;
		o.inputKey.clear();
	}
	if (m_ftbTransition)
		obs_transition_clear(m_ftbTransition);
	m_ftbTransition = nullptr;
	m_ftbItem = m_ftbCleanItem = m_busItem = nullptr;
	m_ftb = false;

	for (auto &in : m_inputs)
		detachInputRuntime(in.get());
	m_inputs.clear();

	m_mvLabels.clear();
	if (m_master) {
		clearScene(m_master);
	}
	m_master = nullptr;
	m_clean = nullptr;
	m_empty = nullptr;
	m_audioBus = nullptr;
	m_multiview = nullptr;
	m_overlayOnly = nullptr;
	m_black = nullptr;
	m_previewKey.clear();
	m_programKey.clear();
	m_tbar = 0;
	m_tbarActive = false;
	m_variables.clear();
	emit inputsChanged();
	emit tallyChanged();
}

void OpenMixEngine::refitCanvas()
{
	if (!m_initialized)
		return;
	uint32_t cx, cy;
	canvasSize(cx, cy);
	for (TransitionSlot &t : m_transitions)
		if (t.source)
			obs_transition_set_size(t.source, cx, cy);
	if (m_ftbTransition)
		obs_transition_set_size(m_ftbTransition, cx, cy);
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		OverlayChannel &o = m_overlays[ch];
		if (o.source)
			obs_transition_set_size(o.source, cx, cy);
		if (o.item)
			applyOverlayTransform(o.item, ch);
		if (o.ovItem)
			applyOverlayTransform(o.ovItem, ch);
	}
	if (m_black) {
		OBSDataAutoRelease s = obs_data_create();
		obs_data_set_int(s, "width", cx);
		obs_data_set_int(s, "height", cy);
		obs_source_update(m_black, s);
	}
	for (auto &in : m_inputs) {
		applyMainTransform(in.get());
		for (int i = 0; i < kMaxLayers; i++)
			if (!in->layers[i].inputKey.isEmpty())
				applyLayer(in.get(), i);
	}
	rebuildCustomMixes();
	rebuildMultiview();
	obs_log(LOG_INFO, "Fitted inputs, layers and overlays to the %ux%u canvas", cx, cy);
	emit inputsChanged();
}

void OpenMixEngine::takeOverProgram()
{
	if (!m_master)
		return;
	obs_source_t *src = obs_scene_get_source(m_master);
	if (obs_frontend_preview_program_mode_active())
		obs_frontend_set_preview_program_mode(false);
	obs_frontend_set_current_scene(src);
}

/* ------------------------------------------------------------------ */
/* inputs                                                             */

Input *OpenMixEngine::inputAt(int index) const
{
	if (index < 0 || index >= (int)m_inputs.size())
		return nullptr;
	return m_inputs[index].get();
}

Input *OpenMixEngine::inputByKey(const QString &key) const
{
	if (key.isEmpty())
		return nullptr;
	for (auto &in : m_inputs)
		if (in->key == key)
			return in.get();
	return nullptr;
}

int OpenMixEngine::indexOf(const QString &key) const
{
	for (int i = 0; i < (int)m_inputs.size(); i++)
		if (m_inputs[i]->key == key)
			return i;
	return -1;
}

Input *OpenMixEngine::resolveInput(const QString &refIn) const
{
	QString ref = refIn.trimmed();
	if (ref.isEmpty())
		return nullptr;
	bool ok = false;
	int n = ref.toInt(&ok);
	if (ok)
		return inputAt(n - 1);
	if (Input *in = inputByKey(ref))
		return in;
	for (auto &in : m_inputs)
		if (in->title.compare(ref, Qt::CaseInsensitive) == 0)
			return in.get();
	return nullptr;
}

static void volmeterCallback(void *param, const float magnitude[MAX_AUDIO_CHANNELS],
			     const float peak[MAX_AUDIO_CHANNELS], const float[MAX_AUDIO_CHANNELS])
{
	auto *lv = static_cast<AudioLevels *>(param);
	lv->peakL = peak[0];
	lv->peakR = peak[1];
	lv->magL = magnitude[0];
	lv->magR = magnitude[1];
	lv->lastNs = os_gettime_ns();
}

static void mediaEndedSignal(void *data, calldata_t *cd)
{
	auto *engine = static_cast<OpenMixEngine *>(data);
	obs_source_t *src = (obs_source_t *)calldata_ptr(cd, "source");
	OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(src);
	QPointer<OpenMixEngine> guard(engine);
	QMetaObject::invokeMethod(
		engine,
		[guard, w = OBSWeakSource(weak.Get())]() {
			if (!guard)
				return;
			OBSSourceAutoRelease s = obs_weak_source_get_source(w);
			for (int i = 0; i < guard->inputCount(); i++) {
				Input *in = guard->inputAt(i);
				if (in->source.Get() == s.Get()) {
					emit guard->mediaEnded(in->key);
					break;
				}
			}
		},
		Qt::QueuedConnection);
}

static void mediaStartedSignal(void *data, calldata_t *cd)
{
	auto *engine = static_cast<OpenMixEngine *>(data);
	obs_source_t *src = (obs_source_t *)calldata_ptr(cd, "source");
	OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(src);
	QPointer<OpenMixEngine> guard(engine);
	QMetaObject::invokeMethod(
		engine,
		[guard, w = OBSWeakSource(weak.Get())]() {
			if (!guard)
				return;
			OBSSourceAutoRelease s = obs_weak_source_get_source(w);
			for (int i = 0; i < guard->inputCount(); i++) {
				Input *in = guard->inputAt(i);
				if (in->source.Get() == s.Get()) {
					emit guard->mediaStarted(in->key);
					break;
				}
			}
		},
		Qt::QueuedConnection);
}

/* A video file set to restart when it goes live is stopped by OBS when it goes off air, and its
 * picture cleared; the decoder can still hand over one last frame after that, so the input then
 * sat on an old frame (or black) and the next take showed it for a frame or two before the
 * restart arrived. OBS keeps the file's first frame decoded for exactly this moment: show it once
 * the input is off air (and after loading), so Preview and the take both start on frame one. */
static void mediaDeactivatedSignal(void *data, calldata_t *)
{
	auto *in = static_cast<Input *>(data);
	QMetaObject::invokeMethod(
		ENGINE,
		[key = in->key]() {
			QTimer::singleShot(200, ENGINE, [key]() { ENGINE->showFirstFrame(key); });
		},
		Qt::QueuedConnection);
}

void OpenMixEngine::showFirstFrame(const QString &key)
{
	Input *in = inputByKey(key);
	if (!in || obs_source_active(in->source))
		return;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	if (!obs_data_get_bool(s, "is_local_file") || !obs_data_get_bool(s, "restart_on_activate") ||
	    !(obs_data_get_bool(s, "clear_on_media_end") || obs_data_get_bool(s, "looping")))
		return; /* OBS only keeps the first frame with one of those two on */
	obs_media_state st = obs_source_media_get_state(in->source);
	if (st == OBS_MEDIA_STATE_PLAYING || st == OBS_MEDIA_STATE_PAUSED)
		return; /* someone is playing it off air */
	obs_source_show_preloaded_video(in->source);
}

struct MediaCollect {
	std::vector<obs_source_t *> *out;
	int depth;
};

static void collectMedia(obs_source_t *src, std::vector<obs_source_t *> &out, int depth)
{
	if (!src || depth > 4)
		return;
	if (obs_scene_t *scene = obs_scene_from_source(src)) {
		MediaCollect c{&out, depth + 1};
		obs_scene_enum_items(
			scene,
			[](obs_scene_t *, obs_sceneitem_t *item, void *p) {
				auto *c = static_cast<MediaCollect *>(p);
				if (obs_sceneitem_visible(item))
					collectMedia(obs_sceneitem_get_source(item), *c->out, c->depth);
				return true;
			},
			&c);
		return;
	}
	if (strcmp(obs_source_get_unversioned_id(src), "ffmpeg_source") == 0)
		out.push_back(src);
}

/* OBS restarts such a clip only once the take has made it live, so the first frames of the take
 * showed whatever the clip had on screen before: where it was rolling in Preview, or an old frame.
 * Put frame one up first. OBS keeps that frame decoded while the clip is stopped; a clip that is
 * rolling (or was scrubbed) is stopped so OBS decodes frame one again, and the take waits for it. */
bool OpenMixEngine::cueMediaForTake(obs_source_t *dest, const std::function<void()> &retake, int lane)
{
	std::vector<obs_source_t *> media;
	collectMedia(dest, media, 0);
	bool wait = false;
	for (obs_source_t *src : media) {
		if (obs_source_active(src))
			continue; /* already live: OBS will not restart it */
		OBSDataAutoRelease s = obs_source_get_settings(src);
		if (!obs_data_get_bool(s, "is_local_file") || !obs_data_get_bool(s, "restart_on_activate"))
			continue;
		obs_media_state st = obs_source_media_get_state(src);
		bool rolling = st == OBS_MEDIA_STATE_PLAYING || st == OBS_MEDIA_STATE_PAUSED;
		if (rolling && retake && !m_cueRetake) {
			obs_source_media_stop(src);
			wait = true;
			continue;
		}
		if (rolling)
			obs_source_media_play_pause(src, true); /* no more frames from the Preview roll */
		obs_source_output_video(src, nullptr);          /* drop frames already queued */
		if (obs_data_get_bool(s, "clear_on_media_end") || obs_data_get_bool(s, "looping"))
			obs_source_show_preloaded_video(src); /* frame one */
	}
	if (!m_cueRetake) {
		if (!wait) {
			m_pendingTakes.remove(lane); /* this take happens now: an older waiting one is void */
			return false;
		}
		const quint64 serial = ++m_takeSerial;
		m_pendingTakes.insert(lane, qMakePair(serial, retake)); /* replaces an older waiting take */
		QTimer::singleShot(60, this, [this, lane, serial]() {
			auto it = m_pendingTakes.find(lane);
			if (it == m_pendingTakes.end() || it->first != serial)
				return; /* replaced or cancelled by a later take */
			const std::function<void()> take = it->second;
			m_pendingTakes.erase(it);
			m_cueRetake = true;
			take();
			m_cueRetake = false;
		});
		return true;
	}
	return false;
}

void OpenMixEngine::attachInputRuntime(Input *in)
{
	uint32_t flags = obs_source_get_output_flags(in->source);
	if (flags & OBS_SOURCE_AUDIO) {
		in->volmeter = obs_volmeter_create(OBS_FADER_LOG);
		obs_volmeter_attach_source(in->volmeter, in->source);
		obs_volmeter_add_callback(in->volmeter, volmeterCallback, in->levels.get());
	}
	signal_handler_t *sh = obs_source_get_signal_handler(in->source);
	in->mediaEndedSignal.Connect(sh, "media_ended", mediaEndedSignal, this);
	in->mediaStartedSignal.Connect(sh, "media_started", mediaStartedSignal, this);
	if (strcmp(obs_source_get_unversioned_id(in->source), "ffmpeg_source") == 0) {
		in->deactivateSignal.Connect(sh, "deactivate", mediaDeactivatedSignal, in);
		QTimer::singleShot(500, this, [this, key = in->key]() { showFirstFrame(key); });
	}

	in->busItem = obs_scene_add(m_audioBus, in->source);
	obs_sceneitem_set_visible(in->busItem, false);
	if (BusSends::canSend(in->source))
		in->sends = std::make_unique<BusSends>(in->source);
	applyAudioRouting(in);
}

void OpenMixEngine::detachInputRuntime(Input *in)
{
	in->sends.reset(); /* its sends leave every scene */
	AutoGain::release(in);
	in->mediaEndedSignal.Disconnect();
	in->mediaStartedSignal.Disconnect();
	in->deactivateSignal.Disconnect();
	if (in->volmeter) {
		obs_volmeter_remove_callback(in->volmeter, volmeterCallback, in->levels.get());
		obs_volmeter_detach_source(in->volmeter);
		obs_volmeter_destroy(in->volmeter);
		in->volmeter = nullptr;
	}
	if (in->busItem)
		obs_sceneitem_remove(in->busItem);
	in->busItem = nullptr;
	if (in->scene) {
		clearScene(in->scene);
	}
	in->mainItem = nullptr;
	if (in->lookScene)
		clearScene(in->lookScene);
	in->lookItem = nullptr;
	in->lookScene = nullptr;
	for (auto &l : in->layers)
		l.item = nullptr;
}

QString OpenMixEngine::addInput(obs_source_t *source, const QString &title, const QString &keyIn)
{
	if (!source || !m_initialized)
		return QString();

	auto in = std::make_unique<Input>();
	in->key = keyIn.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : keyIn;
	in->title = title.isEmpty() ? QString::fromUtf8(obs_source_get_name(source)) : title;
	in->source = source;

	QByteArray sceneName = QStringLiteral("Tallyfox Input: %1").arg(in->title).toUtf8();
	OBSSceneAutoRelease scene = obs_scene_create_private(sceneName.constData());
	in->scene = scene.Get();
	in->mainItem = obs_scene_add(in->scene, source);
	applyMainTransform(in.get());
	attachInputRuntime(in.get());

	QString key = in->key;
	m_inputs.push_back(std::move(in));

	if (m_previewKey.isEmpty())
		setPreview(key);
	emit inputsChanged();
	recordAdded(key);
	return key;
}

QString OpenMixEngine::createInput(const QString &typeId, const QString &title, obs_data_t *settings)
{
	QByteArray id = typeId.toUtf8();
	QByteArray name = title.toUtf8();
	/* an unknown type would make a placeholder source that shows nothing (OBS keeps those only
	 * for projects saved with a plugin that is missing now) */
	if (id.isEmpty() || !obs_source_get_display_name(id.constData())) {
		blog(LOG_WARNING, "[tallyfox] No source type '%s'", id.constData());
		return QString();
	}
	OBSSourceAutoRelease src = obs_source_create_private(id.constData(), name.constData(), settings);
	if (!src)
		return QString();
	return addInput(src, title);
}

void OpenMixEngine::removeLayersReferencing(const QString &key)
{
	for (auto &in : m_inputs) {
		for (int l = 0; l < kMaxLayers; l++) {
			if (in->layers[l].inputKey == key) {
				in->layers[l].inputKey.clear();
				applyLayer(in.get(), l);
			}
		}
	}
}

void OpenMixEngine::removeInput(const QString &key, bool keepSource)
{
	int idx = indexOf(key);
	if (idx < 0)
		return;
	/* undo puts it back as it is now, where it is, in the layers that show it; with what the
	 * handlers below take with it (its triggers...) in the same step */
	Undo::Group undoGroup;
	if (!keepSource && Undo::recording()) {
		QVector<QPair<QString, int>> shownIn;
		for (auto &other : m_inputs)
			for (int l = 0; l < kMaxLayers; l++)
				if (other->layers[l].inputKey == key)
					shownIn.append({other->key, l});
		auto snap = std::make_shared<OBSData>(snapshotInput(key));
		Undo::push(
			"Remove input: " + m_inputs[idx]->title,
			[snap, idx, shownIn]() { ENGINE->restoreSnapshot(*snap, idx, shownIn); },
			[key]() { ENGINE->removeInput(key); });
	}
	emit inputAboutToBeRemoved(key, keepSource);
	idx = indexOf(key); /* a handler could have changed the list */
	if (idx < 0)
		return;

	if (m_programKey == key)
		cutDirect(QString());
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		if (m_overlays[ch].inputKey == key) {
			obs_transition_set(m_overlays[ch].source, obs_scene_get_source(m_empty));
			m_overlays[ch].inputKey.clear();
			emit overlayChanged(ch, key, false);
		}
	}
	if (m_previewKey == key)
		m_previewKey.clear();
	if (m_tbarDest == key)
		m_tbarDest.clear();
	removeLayersReferencing(key);

	Input *in = m_inputs[idx].get();
	detachInputRuntime(in);
	if (!keepSource)
		obs_source_remove(in->source);
	m_inputs.erase(m_inputs.begin() + idx);
	rebuildCustomMixes();

	if (m_previewKey.isEmpty() && !m_inputs.empty())
		m_previewKey = m_inputs[std::min(idx, (int)m_inputs.size() - 1)]->key;

	emit inputsChanged();
	emit tallyChanged();
}

bool OpenMixEngine::replaceInputSource(const QString &key, obs_source_t *source, bool copyFilters)
{
	Input *in = inputByKey(key);
	if (!in || !source || source == in->source.Get())
		return false;
	OBSSource old = in->source;

	/* what the fader and audio settings were */
	const float volume = obs_source_get_volume(old);
	const bool muted = obs_source_muted(old);
	const float balance = obs_source_get_balance_value(old);
	const int64_t syncOffset = obs_source_get_sync_offset(old);
	const int videoDelay = InputDelay::videoMs(old);
	const obs_monitoring_type monitoring = obs_source_get_monitoring_type(old);
	const bool autoGainWasOn = in->autoGain;
	const DuckRole duckRoleWas = in->duckRole;
	const float trimWas = in->trimDb;
	const int chInWas = in->chIn, chOutWas = in->chOut;

	if (autoGainWasOn)
		AutoGain::setEnabled(in, false); /* takes its filter off the old source */
	if (duckRoleWas != DuckRole::Off)
		Ducking::setRole(in, DuckRole::Off); /* and the ducking filter */
	in->trimDb = 0.0f; /* and the gain / channels filter */
	in->chIn = in->chOut = InputTrim::kBoth;
	InputTrim::apply(in);
	in->mediaEndedSignal.Disconnect();
	in->mediaStartedSignal.Disconnect();
	in->deactivateSignal.Disconnect();
	if (in->volmeter) {
		obs_volmeter_remove_callback(in->volmeter, volmeterCallback, in->levels.get());
		obs_volmeter_detach_source(in->volmeter);
		obs_volmeter_destroy(in->volmeter);
		in->volmeter = nullptr;
	}
	if (in->busItem)
		obs_sceneitem_remove(in->busItem);
	in->busItem = nullptr;
	if (in->mainItem)
		obs_sceneitem_remove(in->mainItem);

	if (copyFilters)
		obs_source_copy_filters(source, old);
	if (InputDelay::videoMs(source) != videoDelay)
		InputDelay::setVideoMs(source, videoDelay); /* the input's delay stays with the input */
	in->source = source;
	obs_source_set_name(source, in->title.toUtf8().constData());
	in->mainItem = obs_scene_add(in->scene, source);
	obs_sceneitem_set_order(in->mainItem, OBS_ORDER_MOVE_BOTTOM); /* layers stay on top */
	if (in->lookScene) {
		if (in->lookItem)
			obs_sceneitem_remove(in->lookItem);
		in->lookItem = obs_scene_add(in->lookScene, source);
	}
	applyMainTransform(in);
	attachInputRuntime(in);

	obs_source_set_volume(source, volume);
	obs_source_set_muted(source, muted);
	obs_source_set_balance_value(source, balance);
	obs_source_set_sync_offset(source, syncOffset);
	obs_source_set_monitoring_type(source, monitoring);
	if (autoGainWasOn)
		setAutoGain(key, true);
	if (duckRoleWas != DuckRole::Off)
		setDuckRole(key, duckRoleWas);
	in->trimDb = trimWas;
	in->chIn = chInWas;
	in->chOut = chOutWas;
	InputTrim::apply(in);

	/* layers of other inputs show this input's own source: point them at the new one */
	for (auto &other : m_inputs)
		for (int l = 0; l < kMaxLayers; l++)
			if (other.get() != in && other->layers[l].inputKey == key)
				applyLayer(other.get(), l);

	obs_source_remove(old);
	refreshAudioBus();
	obs_log(LOG_INFO, "Input '%s': source replaced (%s -> %s)", in->title.toUtf8().constData(),
		obs_source_get_unversioned_id(old), obs_source_get_unversioned_id(source));
	emit inputSourceReplaced(key);
	emit inputsChanged();
	emit inputUpdated(key);
	emit tallyChanged();
	m_mvTimer.start();
	return true;
}

void OpenMixEngine::moveInput(const QString &key, int newIndex)
{
	int idx = indexOf(key);
	if (idx < 0)
		return;
	newIndex = std::clamp(newIndex, 0, (int)m_inputs.size() - 1);
	if (idx == newIndex)
		return;
	if (Undo::recording())
		Undo::push(
			"Move input: " + m_inputs[idx]->title, [key, idx]() { ENGINE->moveInput(key, idx); },
			[key, newIndex]() { ENGINE->moveInput(key, newIndex); });
	auto ptr = std::move(m_inputs[idx]);
	m_inputs.erase(m_inputs.begin() + idx);
	m_inputs.insert(m_inputs.begin() + newIndex, std::move(ptr));
	emit inputsChanged();
}

void OpenMixEngine::renameInput(const QString &key, const QString &title)
{
	Input *in = inputByKey(key);
	if (!in || title.isEmpty() || title == in->title)
		return;
	if (Undo::recording())
		Undo::push(
			"Rename input: " + title, [key, was = in->title]() { ENGINE->renameInput(key, was); },
			[key, title]() { ENGINE->renameInput(key, title); });
	in->title = title;
	obs_source_set_name(in->source, title.toUtf8().constData());
	emit inputUpdated(key);
	m_mvTimer.start();
}

QString OpenMixEngine::duplicateInput(const QString &key)
{
	Input *in = inputByKey(key);
	if (!in)
		return QString();
	QString title = in->title + " (copy)";
	auto noUndo = std::make_unique<Undo::Pause>(); /* one step for the new input, recorded below */
	OBSDataAutoRelease settings = obs_source_get_settings(in->source);
	OBSDataAutoRelease copy = obs_data_create();
	obs_data_apply(copy, settings);
	/* versioned id (e.g. color_source_v3), not the unversioned one */
	QString newKey = createInput(QString::fromUtf8(obs_source_get_id(in->source)), title, copy);
	Input *dup = inputByKey(newKey);
	if (!dup)
		return newKey;
	obs_source_copy_filters(dup->source, in->source);
	{
		/* a List's items and options */
		OBSDataAutoRelease from = obs_source_get_private_settings(in->source);
		OBSDataAutoRelease to = obs_source_get_private_settings(dup->source);
		obs_data_apply(to, from);
	}
	dup->loop = in->loop;
	dup->audioAlwaysOn = in->audioAlwaysOn;
	dup->overlayAudio = in->overlayAudio;
	dup->airPlay = in->airPlay;
	dup->airPause = in->airPause;
	dup->airRestart = in->airRestart;
	dup->motionRec = in->motionRec;
	dup->motionSens = in->motionSens;
	dup->motionAfterSec = in->motionAfterSec;
	dup->hideInMixer = in->hideInMixer;
	if (in->autoGain)
		setAutoGain(dup->key, true);
	/* the copied filters include the ducking filter: this takes it over (or off) */
	setDuckRole(dup->key, in->duckRole);
	dup->trimDb = in->trimDb;
	dup->chIn = in->chIn;
	dup->chOut = in->chOut;
	InputTrim::apply(dup);
	for (int b = 0; b < kAudioBuses; b++)
		dup->sendPct[b] = in->sendPct[b];
	setAudioBuses(dup->key, in->audioBuses);
	dup->zoom = in->zoom;
	dup->panX = in->panX;
	dup->panY = in->panY;
	applyMainTransform(dup);
	for (int l = 0; l < kMaxLayers; l++) {
		dup->layers[l].inputKey = in->layers[l].inputKey;
		dup->layers[l].enabled = in->layers[l].enabled;
		dup->layers[l].x = in->layers[l].x;
		dup->layers[l].y = in->layers[l].y;
		dup->layers[l].w = in->layers[l].w;
		dup->layers[l].h = in->layers[l].h;
		dup->layers[l].cropL = in->layers[l].cropL;
		dup->layers[l].cropT = in->layers[l].cropT;
		dup->layers[l].cropR = in->layers[l].cropR;
		dup->layers[l].cropB = in->layers[l].cropB;
		applyLayer(dup, l);
	}
	noUndo.reset();
	recordAdded(newKey);
	emit inputDuplicated(key, newKey);
	emit inputUpdated(newKey);
	return newKey;
}

/* ------------------------------------------------------------------ */
/* layers & transforms                                                */

void OpenMixEngine::applyMainTransform(Input *in)
{
	placeMain(in, in->mainItem);
	placeMain(in, in->lookItem);
}

void OpenMixEngine::placeMain(Input *in, obs_sceneitem_t *item)
{
	if (!item)
		return;
	uint32_t cx, cy;
	canvasSize(cx, cy);
	/* Titles/text keep their natural size and sit in the lower third
	 * (like a GT title); everything else is scaled to fill the frame. */
	bool isText = in->typeId().startsWith("text_");
	obs_sceneitem_set_alignment(item, OBS_ALIGN_CENTER);
	obs_sceneitem_set_bounds_type(item, isText ? OBS_BOUNDS_MAX_ONLY : OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
	vec2 bounds = {(float)(cx * in->zoom), (float)(cy * in->zoom)};
	if (isText)
		bounds = {(float)(cx * 0.9 * in->zoom), (float)(cy * 0.3 * in->zoom)};
	obs_sceneitem_set_bounds(item, &bounds);
	if (isText && in->zoom != 1.0) {
		vec2 sc = {(float)in->zoom, (float)in->zoom};
		obs_sceneitem_set_scale(item, &sc);
	}
	double baseY = isText ? cy * 0.82 : cy / 2.0;
	vec2 pos = {(float)(cx / 2.0 + in->panX * cx / 2.0), (float)(baseY - in->panY * cy / 2.0)};
	obs_sceneitem_set_pos(item, &pos);
}

void OpenMixEngine::applyLayer(Input *in, int layer)
{
	InputLayer &l = in->layers[layer];
	if (l.item) {
		obs_sceneitem_remove(l.item);
		l.item = nullptr;
	}
	Input *src = inputByKey(l.inputKey);
	if (!src || src == in) {
		refreshLayerSends(in);
		return;
	}

	/* the layer input's own source, or its look (never its composite, so layers can't recurse) */
	obs_source_t *shown = layerSourceOf(src);
	l.item = obs_scene_add(in->scene, shown);
	if (!l.item) {
		refreshLayerSends(in);
		return;
	}

	/* keep stacking order: main item at bottom, then layers 1..10 */
	int pos = 1;
	for (int i = 0; i < layer; i++)
		if (in->layers[i].item)
			pos++;
	obs_sceneitem_set_order_position(l.item, pos);

	uint32_t cx, cy;
	canvasSize(cx, cy);
	obs_sceneitem_set_alignment(l.item, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
	obs_sceneitem_set_bounds_type(l.item, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(l.item, OBS_ALIGN_CENTER);
	vec2 p = {(float)(l.x * cx), (float)(l.y * cy)};
	vec2 b = {(float)(l.w * cx), (float)(l.h * cy)};
	obs_sceneitem_set_pos(l.item, &p);
	obs_sceneitem_set_bounds(l.item, &b);
	applyLayerCrop(l, shown, src);
	obs_sceneitem_set_visible(l.item, l.enabled);
	refreshLayerSends(in); /* the layer input's bus sends go with it */
}

obs_source_t *OpenMixEngine::layerSourceOf(Input *src)
{
	if (!src->hasOwnLook())
		return src->source;
	if (!src->lookScene) {
		const QByteArray name = QStringLiteral("Tallyfox Look: %1").arg(src->title).toUtf8();
		OBSSceneAutoRelease look = obs_scene_create_private(name.constData());
		src->lookScene = look.Get();
		src->lookItem = obs_scene_add(src->lookScene, src->source);
		placeMain(src, src->lookItem);
	}
	return obs_scene_get_source(src->lookScene);
}

/* a layer's crop is kept in pixels of the input's own source; a look is canvas-sized */
void OpenMixEngine::applyLayerCrop(const InputLayer &l, obs_source_t *shown, Input *src)
{
	double fx = 1, fy = 1;
	if (src && shown && shown != src->source.Get()) {
		uint32_t cx, cy;
		canvasSize(cx, cy);
		const uint32_t sw = obs_source_get_width(src->source), sh = obs_source_get_height(src->source);
		if (sw && sh) {
			fx = (double)cx / sw;
			fy = (double)cy / sh;
		}
	}
	obs_sceneitem_crop crop = {(int)(l.cropL * fx), (int)(l.cropT * fy), (int)(l.cropR * fx), (int)(l.cropB * fy)};
	obs_sceneitem_set_crop(l.item, &crop);
}

void OpenMixEngine::setLayer(const QString &inputKey, int layer, const QString &layerInputKey)
{
	Input *in = inputByKey(inputKey);
	if (!in || layer < 0 || layer >= kMaxLayers)
		return;
	if (Undo::recording() && in->layers[layer].inputKey != layerInputKey)
		Undo::push(
			QStringLiteral("Layer %1: %2").arg(layer + 1).arg(in->title),
			[inputKey, layer, was = in->layers[layer].inputKey]() { ENGINE->setLayer(inputKey, layer, was); },
			[inputKey, layer, layerInputKey]() { ENGINE->setLayer(inputKey, layer, layerInputKey); });
	in->layers[layer].inputKey = layerInputKey;
	/* re-add all layers above so stacking stays correct */
	for (int l = layer; l < kMaxLayers; l++)
		applyLayer(in, l);
	emit inputUpdated(inputKey);
	emit tallyChanged();
}

void OpenMixEngine::setLayerEnabled(const QString &inputKey, int layer, bool enabled)
{
	Input *in = inputByKey(inputKey);
	if (!in || layer < 0 || layer >= kMaxLayers)
		return;
	if (Undo::recording() && in->layers[layer].enabled != enabled)
		Undo::push(
			QStringLiteral("Layer %1 %2: %3").arg(layer + 1).arg(enabled ? "on" : "off").arg(in->title),
			[inputKey, layer, enabled]() { ENGINE->setLayerEnabled(inputKey, layer, !enabled); },
			[inputKey, layer, enabled]() { ENGINE->setLayerEnabled(inputKey, layer, enabled); });
	in->layers[layer].enabled = enabled;
	if (in->layers[layer].item)
		obs_sceneitem_set_visible(in->layers[layer].item, enabled);
	refreshLayerSends(in);
	emit inputUpdated(inputKey);
	emit tallyChanged();
}

void OpenMixEngine::setLayerRect(const QString &inputKey, int layer, double x, double y, double w, double h)
{
	Input *in = inputByKey(inputKey);
	if (!in || layer < 0 || layer >= kMaxLayers)
		return;
	InputLayer &l = in->layers[layer];
	if (Undo::recording() && (l.x != x || l.y != y || l.w != w || l.h != h))
		Undo::push(
			QStringLiteral("Layer %1 position: %2").arg(layer + 1).arg(in->title),
			[inputKey, layer, x = l.x, y = l.y, w = l.w, h = l.h]() {
				ENGINE->setLayerRect(inputKey, layer, x, y, w, h);
			},
			[inputKey, layer, x, y, w, h]() { ENGINE->setLayerRect(inputKey, layer, x, y, w, h); },
			QStringLiteral("layerRect:%1:%2").arg(inputKey).arg(layer));
	l.x = x;
	l.y = y;
	l.w = std::max(0.001, w);
	l.h = std::max(0.001, h);
	if (l.item) {
		uint32_t cx, cy;
		canvasSize(cx, cy);
		vec2 p = {(float)(l.x * cx), (float)(l.y * cy)};
		vec2 b = {(float)(l.w * cx), (float)(l.h * cy)};
		obs_sceneitem_set_pos(l.item, &p);
		obs_sceneitem_set_bounds(l.item, &b);
	}
	emit inputUpdated(inputKey);
}

void OpenMixEngine::setLayerCrop(const QString &inputKey, int layer, double cl, double ct, double cr, double cb)
{
	Input *in = inputByKey(inputKey);
	if (!in || layer < 0 || layer >= kMaxLayers)
		return;
	InputLayer &l = in->layers[layer];
	if (Undo::recording() && (l.cropL != cl || l.cropT != ct || l.cropR != cr || l.cropB != cb))
		Undo::push(
			QStringLiteral("Layer %1 crop: %2").arg(layer + 1).arg(in->title),
			[inputKey, layer, a = l.cropL, b = l.cropT, c = l.cropR, d = l.cropB]() {
				ENGINE->setLayerCrop(inputKey, layer, a, b, c, d);
			},
			[inputKey, layer, cl, ct, cr, cb]() { ENGINE->setLayerCrop(inputKey, layer, cl, ct, cr, cb); },
			QStringLiteral("layerCrop:%1:%2").arg(inputKey).arg(layer));
	l.cropL = cl;
	l.cropT = ct;
	l.cropR = cr;
	l.cropB = cb;
	if (l.item)
		applyLayerCrop(l, obs_sceneitem_get_source(l.item), inputByKey(l.inputKey));
	emit inputUpdated(inputKey);
}

void OpenMixEngine::setInputZoomPan(const QString &inputKey, double zoom, double panX, double panY)
{
	Input *in = inputByKey(inputKey);
	if (!in)
		return;
	const bool hadLook = in->hasOwnLook();
	if (Undo::recording() && (in->zoom != zoom || in->panX != panX || in->panY != panY))
		Undo::push(
			"Zoom / position: " + in->title,
			[inputKey, z = in->zoom, x = in->panX, y = in->panY]() { ENGINE->setInputZoomPan(inputKey, z, x, y); },
			[inputKey, zoom, panX, panY]() { ENGINE->setInputZoomPan(inputKey, zoom, panX, panY); },
			"zoom:" + inputKey);
	in->zoom = std::clamp(zoom, 0.0, 5.0);
	in->panX = std::clamp(panX, -2.0, 2.0);
	in->panY = std::clamp(panY, -2.0, 2.0);
	applyMainTransform(in);
	if (hadLook != in->hasOwnLook()) {
		/* layers showing this input switch between its plain source and its look */
		for (auto &other : m_inputs)
			for (int l = 0; l < kMaxLayers; l++)
				if (other.get() != in && other->layers[l].inputKey == inputKey)
					applyLayer(other.get(), l);
		if (!in->hasOwnLook() && in->lookScene) {
			clearScene(in->lookScene);
			in->lookItem = nullptr;
			in->lookScene = nullptr;
		}
	}
	emit inputUpdated(inputKey);
}

/* ------------------------------------------------------------------ */
/* switching                                                          */

obs_source_t *OpenMixEngine::previewSource() const
{
	Input *in = inputByKey(m_previewKey);
	return in ? in->sceneSource() : obs_scene_get_source(m_empty);
}

void OpenMixEngine::setPreview(const QString &key)
{
	if (m_tbarActive)
		return; /* vMix locks preview while the T-bar is mid-way */
	if (!key.isEmpty() && !inputByKey(key))
		return;
	if (m_previewKey == key)
		return;
	m_previewKey = key;
	emit tallyChanged();
}

void OpenMixEngine::swapAfterTransition(const QString &newProgram)
{
	QString oldProgram = m_programKey;
	m_programKey = newProgram;
	/* vMix behaviour: the old program goes back to preview */
	if (!oldProgram.isEmpty() && inputByKey(oldProgram))
		m_previewKey = oldProgram;
	else if (m_previewKey == newProgram)
		m_previewKey = oldProgram;
	refreshAudioBus();
	emit transitionStarted(newProgram, oldProgram);
	emit tallyChanged();
}

void OpenMixEngine::startTransition(int slot, const QString &type, int durationMs, obs_source_t *dest)
{
	if (slot == kTransitionButtons) {
		TransitionSlot &adhoc = m_transitions[kTransitionButtons];
		if (adhoc.type != type) {
			adhoc.type = type;
			rebuildTransitionSource(kTransitionButtons);
		}
	}
	TransitionSlot &t = m_transitions[slot];
	Input *prog = inputByKey(m_programKey);
	obs_source_t *progSrc = prog ? prog->sceneSource() : obs_scene_get_source(m_empty);
	if (slot != m_activeSlot) {
		obs_transition_set(t.source, progSrc);
		showTransitionSlot(slot);
	}
	if (durationMs <= 0 || t.type == "cut_transition")
		obs_transition_set(t.source, dest);
	else
		obs_transition_start(t.source, OBS_TRANSITION_MODE_AUTO, (uint32_t)durationMs, dest);
}

void OpenMixEngine::cut()
{
	if (m_tbarActive)
		return;
	Input *pv = inputByKey(m_previewKey);
	if (!pv || m_previewKey == m_programKey)
		return;
	if (cueMediaForTake(pv->sceneSource(), [this]() { cut(); }))
		return;
	obs_transition_set(m_transitions[m_activeSlot].source, pv->sceneSource());
	swapAfterTransition(pv->key);
}

void OpenMixEngine::cutDirect(const QString &key)
{
	if (m_tbarActive)
		return;
	Input *in = inputByKey(key);
	if (in && key != m_programKey && cueMediaForTake(in->sceneSource(), [this, key]() { cutDirect(key); }))
		return;
	obs_source_t *dest = in ? in->sceneSource() : obs_scene_get_source(m_empty);
	obs_transition_set(m_transitions[m_activeSlot].source, dest);
	QString old = m_programKey;
	m_programKey = in ? in->key : QString();
	if (m_previewKey == m_programKey && !old.isEmpty())
		m_previewKey = old;
	refreshAudioBus();
	emit transitionStarted(m_programKey, old);
	emit tallyChanged();
}

void OpenMixEngine::transition(int button)
{
	if (button < 0 || button >= kTransitionButtons || m_tbarActive)
		return;
	Input *pv = inputByKey(m_previewKey);
	if (!pv || m_previewKey == m_programKey)
		return;
	if (cueMediaForTake(pv->sceneSource(), [this, button]() { transition(button); }))
		return;
	TransitionSlot &t = m_transitions[button];
	startTransition(button, t.type, t.durationMs, pv->sceneSource());
	swapAfterTransition(pv->key);
}

void OpenMixEngine::transitionWith(const QString &type, int durationMs, obs_data_t *settings)
{
	if (m_tbarActive)
		return;
	Input *pv = inputByKey(m_previewKey);
	if (!pv || m_previewKey == m_programKey)
		return;
	/* use a button slot if one already has this effect, else the ad-hoc slot;
	 * a variant with its own settings always uses the ad-hoc slot */
	int slot = kTransitionButtons;
	if (!settings)
		for (int i = 0; i < kTransitionButtons; i++)
			if (m_transitions[i].type == type)
				slot = i;
	if (settings && slot == m_activeSlot && isTransitioning())
		return; /* do not restyle a transition that is running */
	if (cueMediaForTake(pv->sceneSource(), [this, type, durationMs, keep = OBSData(settings)]() {
		    transitionWith(type, durationMs, keep);
	    }))
		return;
	if (settings) {
		TransitionSlot &adhoc = m_transitions[kTransitionButtons];
		if (adhoc.type != type) {
			adhoc.type = type;
			rebuildTransitionSource(kTransitionButtons);
		}
		obs_source_update(adhoc.source, settings);
	}
	startTransition(slot, type, durationMs, pv->sceneSource());
	swapAfterTransition(pv->key);
}

void OpenMixEngine::quickPlay(const QString &key)
{
	Input *in = inputByKey(key);
	if (!in || m_tbarActive)
		return;
	m_previewKey = key;
	transition(0);
}

bool OpenMixEngine::isTransitioning() const
{
	obs_source_t *t = m_transitions[m_activeSlot].source;
	if (!t)
		return false;
	float time = obs_transition_get_time(t);
	return time > 0.0f && time < 1.0f;
}

void OpenMixEngine::setTBar(double position)
{
	position = std::clamp(position, 0.0, 1.0);
	TransitionSlot &t = m_transitions[0];

	if (!m_tbarActive) {
		if (position <= 0.0) {
			m_tbar = 0.0;
			return;
		}
		Input *pv = inputByKey(m_previewKey);
		if (!pv || m_previewKey == m_programKey) {
			m_tbar = 0.0;
			emit tbarChanged(0.0);
			return;
		}
		Input *prog = inputByKey(m_programKey);
		obs_source_t *progSrc = prog ? prog->sceneSource() : obs_scene_get_source(m_empty);
		if (m_activeSlot != 0) {
			obs_transition_set(t.source, progSrc);
			showTransitionSlot(0);
		}
		cueMediaForTake(pv->sceneSource()); /* a T-bar move can't wait: best effort */
		obs_transition_set_manual_torque(t.source, 8.0f, 0.05f);
		obs_transition_start(t.source, OBS_TRANSITION_MODE_MANUAL, 0, pv->sceneSource());
		m_tbarActive = true;
		m_tbarDest = pv->key;
	}

	m_tbar = position;
	obs_transition_set_manual_time(t.source, (float)position);
	emit tbarChanged(position);

	if (position >= 1.0) {
		/* completed: commit */
		m_tbarActive = false;
		m_tbar = 0.0;
		QString dest = m_tbarDest;
		m_tbarDest.clear();
		obs_transition_set(t.source, inputByKey(dest) ? inputByKey(dest)->sceneSource()
							      : obs_scene_get_source(m_empty));
		swapAfterTransition(dest);
		emit tbarChanged(0.0);
	} else if (position <= 0.0) {
		/* pulled all the way back: cancel */
		m_tbarActive = false;
		m_tbarDest.clear();
		Input *prog = inputByKey(m_programKey);
		obs_transition_set(t.source, prog ? prog->sceneSource() : obs_scene_get_source(m_empty));
		emit tallyChanged();
	}
}

void OpenMixEngine::setTransitionEffect(int button, const QString &type)
{
	if (button < 0 || button >= kTransitionButtons)
		return;
	if (m_transitions[button].type == type)
		return;
	if (Undo::recording())
		Undo::push(
			QStringLiteral("Transition %1 effect").arg(button + 1),
			[button, was = m_transitions[button].type]() { ENGINE->setTransitionEffect(button, was); },
			[button, type]() { ENGINE->setTransitionEffect(button, type); });
	m_transitions[button].type = type;
	rebuildTransitionSource(button);
	emit transitionSettingsChanged();
}

void OpenMixEngine::setTransitionDuration(int button, int ms)
{
	if (button < 0 || button >= kTransitionButtons)
		return;
	ms = std::clamp(ms, 0, 60000);
	if (Undo::recording() && m_transitions[button].durationMs != ms)
		Undo::push(
			QStringLiteral("Transition %1 duration").arg(button + 1),
			[button, was = m_transitions[button].durationMs]() { ENGINE->setTransitionDuration(button, was); },
			[button, ms]() { ENGINE->setTransitionDuration(button, ms); },
			QStringLiteral("transDur:%1").arg(button));
	m_transitions[button].durationMs = ms;
	emit transitionSettingsChanged();
}

void OpenMixEngine::openTransitionProperties(int button)
{
	if (button < 0 || button >= kTransitionButtons)
		return;
	if (obs_source_configurable(m_transitions[button].source))
		obs_frontend_open_source_properties(m_transitions[button].source);
}

/* ------------------------------------------------------------------ */
/* overlays                                                           */

void OpenMixEngine::setOverlayChannelCount(int count)
{
	count = std::clamp(count, 1, kMaxOverlayChannels);
	if (Undo::recording() && count != m_overlayCount)
		Undo::push(
			"Overlay channels", [was = m_overlayCount]() { ENGINE->setOverlayChannelCount(was); },
			[count]() { ENGINE->setOverlayChannelCount(count); });
	m_overlayCount = count;
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		if (m_overlays[ch].item)
			obs_sceneitem_set_visible(m_overlays[ch].item, ch < m_overlayCount);
		if (m_overlays[ch].ovItem)
			obs_sceneitem_set_visible(m_overlays[ch].ovItem, ch < m_overlayCount);
		if (ch >= m_overlayCount && !m_overlays[ch].inputKey.isEmpty())
			overlayOut(ch);
	}
	rebuildCustomMixes();
	emit transitionSettingsChanged();
}

void OpenMixEngine::applyOverlayTransform(obs_sceneitem_t *item, int ch)
{
	if (!item)
		return;
	const OverlayChannel &o = m_overlays[ch];
	obs_sceneitem_defer_update_begin(item);
	if (!o.pip) {
		vec2 p = {0.0f, 0.0f}, sc = {1.0f, 1.0f};
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_NONE);
		obs_sceneitem_set_pos(item, &p);
		obs_sceneitem_set_scale(item, &sc);
	} else {
		uint32_t cx, cy;
		canvasSize(cx, cy);
		vec2 p = {(float)(o.x * cx), (float)(o.y * cy)};
		vec2 b = {(float)(o.w * cx), (float)(o.h * cy)};
		obs_sceneitem_set_alignment(item, OBS_ALIGN_TOP | OBS_ALIGN_LEFT);
		obs_sceneitem_set_bounds_type(item, OBS_BOUNDS_SCALE_INNER);
		obs_sceneitem_set_bounds_alignment(item, OBS_ALIGN_CENTER);
		obs_sceneitem_set_bounds(item, &b);
		obs_sceneitem_set_pos(item, &p);
	}
	obs_sceneitem_defer_update_end(item);
}

void OpenMixEngine::setOverlayPosition(int ch, bool pip, double x, double y, double w, double h)
{
	if (ch < 0 || ch >= kMaxOverlayChannels)
		return;
	OverlayChannel &o = m_overlays[ch];
	if (Undo::recording() && (o.pip != pip || o.x != x || o.y != y || o.w != w || o.h != h))
		Undo::push(
			QStringLiteral("Overlay %1 position").arg(ch + 1),
			[ch, p = o.pip, x = o.x, y = o.y, w = o.w, h = o.h]() { ENGINE->setOverlayPosition(ch, p, x, y, w, h); },
			[ch, pip, x, y, w, h]() { ENGINE->setOverlayPosition(ch, pip, x, y, w, h); },
			QStringLiteral("ovPos:%1").arg(ch));
	o.pip = pip;
	o.w = std::clamp(w, 0.02, 1.0);
	o.h = std::clamp(h, 0.02, 1.0);
	o.x = std::clamp(x, -0.5, 1.0);
	o.y = std::clamp(y, -0.5, 1.0);
	applyOverlayTransform(o.item, ch);
	applyOverlayTransform(o.ovItem, ch);
	rebuildCustomMixes();
	emit transitionSettingsChanged();
}

bool OpenMixEngine::setOverlayPositionByName(int ch, const QString &value)
{
	const QString v = value.trimmed();
	if (v.isEmpty() || v.compare("Fullscreen", Qt::CaseInsensitive) == 0 ||
	    v.compare("Full", Qt::CaseInsensitive) == 0) {
		setOverlayFullscreen(ch);
		return true;
	}
	if (v.compare("PIP", Qt::CaseInsensitive) == 0) {
		const OverlayChannel &o = m_overlays[ch];
		setOverlayPosition(ch, true, o.x, o.y, o.w, o.h);
		return true;
	}
	for (int i = 0; i < kOverlayPresetCount; i++) {
		const OverlayPreset &p = kOverlayPresets[i];
		if (v.compare(QLatin1String(p.id), Qt::CaseInsensitive) == 0) {
			setOverlayPosition(ch, true, p.x, p.y, p.w, p.h);
			return true;
		}
	}
	const QStringList parts = v.split(',');
	if (parts.size() != 4)
		return false;
	double n[4];
	bool percent = false;
	for (int i = 0; i < 4; i++) {
		bool ok = false;
		n[i] = parts[i].trimmed().remove('%').toDouble(&ok);
		if (!ok)
			return false;
		if (n[i] > 1.0)
			percent = true;
	}
	if (percent)
		for (double &d : n)
			d /= 100.0;
	setOverlayPosition(ch, true, n[0], n[1], n[2], n[3]);
	return true;
}

void OpenMixEngine::overlayIn(int ch, const QString &key)
{
	if (ch < 0 || ch >= m_overlayCount)
		return;
	Input *in = inputByKey(key);
	if (!in)
		return;
	if (m_overlays[ch].inputKey != key &&
	    cueMediaForTake(in->sceneSource(), [this, ch, key]() { overlayIn(ch, key); }, ch))
		return;
	/* an input can only live on one overlay channel at a time */
	for (int other = 0; other < m_overlayCount; other++) {
		if (other != ch && m_overlays[other].inputKey == key)
			overlayOut(other);
	}
	OverlayChannel &o = m_overlays[ch];
	QString previous = o.inputKey;
	o.outGen++; /* a title still playing its out animation here is replaced */
	o.inputKey = key;
	if (TitleSource::isTitle(in->source))
		TitleSource::beginAnimation(in->source, true); /* also after a quick out and back in */
	o.lastInputKey = key;
	/* the channel carries the input's audio only if the input allows it */
	obs_source_set_volume(o.source, in->overlayAudio ? 1.0f : 0.0f);
	if (o.durationMs <= 0 || o.type == "cut_transition")
		obs_transition_set(o.source, in->sceneSource());
	else
		obs_transition_start(o.source, OBS_TRANSITION_MODE_AUTO, o.durationMs, in->sceneSource());
	if (!previous.isEmpty() && previous != key)
		emit overlayChanged(ch, previous, false);
	emit overlayChanged(ch, key, true);
	refreshAudioBus();
	emit tallyChanged();
}

void OpenMixEngine::overlayOut(int ch)
{
	if (ch < 0 || ch >= kMaxOverlayChannels)
		return;
	m_pendingTakes.remove(ch); /* an In still waiting for its clip: out wins */
	OverlayChannel &o = m_overlays[ch];
	if (o.inputKey.isEmpty())
		return;
	QString previous = o.inputKey;
	o.inputKey.clear();
	const int gen = ++o.outGen;
	Input *was = inputByKey(previous);
	const int titleOutMs = was ? TitleSource::outDurationMs(was->source) : 0;
	if (titleOutMs > 0) {
		/* a designed title plays its out animation, then the channel clears */
		TitleSource::beginAnimation(was->source, false);
		QTimer::singleShot(titleOutMs + 30, this, [this, ch, gen]() {
			OverlayChannel &oc = m_overlays[ch];
			if (oc.outGen == gen && oc.inputKey.isEmpty() && oc.source)
				obs_transition_set(oc.source, obs_scene_get_source(m_empty));
		});
	} else if (o.durationMs <= 0 || o.type == "cut_transition")
		obs_transition_set(o.source, obs_scene_get_source(m_empty));
	else
		obs_transition_start(o.source, OBS_TRANSITION_MODE_AUTO, o.durationMs,
				     obs_scene_get_source(m_empty));
	emit overlayChanged(ch, previous, false);
	refreshAudioBus();
	emit tallyChanged();
}

void OpenMixEngine::overlayToggle(int ch, const QString &key)
{
	if (ch < 0 || ch >= m_overlayCount)
		return;
	OverlayChannel &o = m_overlays[ch];
	if (key.isEmpty()) {
		/* no input named: a plain on/off for the channel. It brings back the input
		 * last used on it, so it sticks until another input is put on the channel
		 * (an input tile's OV button, or naming an input); preview only the first time. */
		if (!o.inputKey.isEmpty())
			overlayOut(ch);
		else if (inputByKey(o.lastInputKey))
			overlayIn(ch, o.lastInputKey);
		else if (!m_previewKey.isEmpty())
			overlayIn(ch, m_previewKey);
		return;
	}
	if (o.inputKey == key)
		overlayOut(ch);
	else
		overlayIn(ch, key);
}

void OpenMixEngine::overlayAllOff()
{
	for (int ch = 0; ch < kMaxOverlayChannels; ch++)
		overlayOut(ch);
}

void OpenMixEngine::setOverlayEffect(int ch, const QString &type, int durationMs)
{
	if (ch < 0 || ch >= kMaxOverlayChannels)
		return;
	OverlayChannel &o = m_overlays[ch];
	durationMs = std::clamp(durationMs, 0, 60000);
	if (Undo::recording() && (o.type != type || o.durationMs != durationMs))
		Undo::push(
			QStringLiteral("Overlay %1 effect").arg(ch + 1),
			[ch, t = o.type, d = o.durationMs]() { ENGINE->setOverlayEffect(ch, t, d); },
			[ch, type, durationMs]() { ENGINE->setOverlayEffect(ch, type, durationMs); },
			QStringLiteral("ovFx:%1").arg(ch));
	o.durationMs = durationMs;
	if (o.type != type) {
		o.type = type;
		rebuildOverlaySource(ch);
	}
	emit transitionSettingsChanged();
}

/* ------------------------------------------------------------------ */
/* fade to black                                                      */

void OpenMixEngine::fadeToBlack(int durationMs)
{
	if (!m_ftbTransition)
		return;
	int ms = durationMs >= 0 ? durationMs : m_ftbDurationMs;
	m_ftb = !m_ftb;
	obs_source_t *dest = m_ftb ? m_black.Get() : obs_scene_get_source(m_empty);
	if (ms <= 0)
		obs_transition_set(m_ftbTransition, dest);
	else
		obs_transition_start(m_ftbTransition, OBS_TRANSITION_MODE_AUTO, ms, dest);
	emit ftbChanged(m_ftb);
}

/* ------------------------------------------------------------------ */
/* audio                                                              */

/* A clip set to "restart when activated" (OBS's default, and every List) starts playing as soon
 * as anything puts it on air, and stops when it leaves. The audio feed of always-on inputs is on
 * air, so turning AFV off started a stopped clip (a commercial set rolled by itself). Such a clip
 * joins the feed only while it is playing or paused, and keeps its place when it joins or leaves. */
static bool restartsOnActivate(obs_source_t *src)
{
	if (!src || strcmp(obs_source_get_unversioned_id(src), "ffmpeg_source") != 0)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(src);
	return obs_data_get_bool(s, "restart_on_activate");
}

static bool isRolling(obs_source_t *src)
{
	const obs_media_state st = obs_source_media_get_state(src);
	return st == OBS_MEDIA_STATE_PLAYING || st == OBS_MEDIA_STATE_PAUSED;
}

static QHash<QString, qint64> g_userStoppedAt; /* Stop pressed: don't bring a clip back */

/* OBS restarts (joining) or stops (leaving) the clip on its own threads, a moment later: watch for
 * it for up to 1.5 s and put the clip back at its place (playing on, or paused). */
void OpenMixEngine::keepMediaPlace(const QString &key, int64_t at, bool paused, bool joined, qint64 t0, int tries)
{
	QTimer::singleShot(100, this, [this, key, at, paused, joined, t0, tries]() {
		Input *p = inputByKey(key);
		if (!p || g_userStoppedAt.value(key) >= t0)
			return;
		const qint64 now = QDateTime::currentMSecsSinceEpoch();
		const int64_t resumeAt = at + (paused ? 0 : now - t0);
		const int64_t cur = obs_source_media_get_time(p->source);
		const bool rolling = isRolling(p->source);
		bool done = false;
		if (joined && rolling && cur + 400 < resumeAt) {
			obs_source_media_set_time(p->source, resumeAt); /* restarted on joining */
			if (paused)
				obs_source_media_play_pause(p->source, true);
			done = true;
		} else if (!joined && !rolling) {
			obs_source_media_restart(p->source); /* stopped on leaving: carry on off air */
			QTimer::singleShot(120, this, [this, key, resumeAt, paused]() {
				if (Input *q = inputByKey(key)) {
					obs_source_media_set_time(q->source, resumeAt + 120);
					if (paused)
						obs_source_media_play_pause(q->source, true);
				}
			});
			done = true;
		}
		if (!done && tries < 15)
			keepMediaPlace(key, at, paused, joined, t0, tries + 1);
	});
}

void OpenMixEngine::refreshAudioBus()
{
	/* Always-On inputs are heard through the bus unless they are already
	 * live in program/overlay (avoids playing the same audio twice). */
	for (auto &in : m_inputs) {
		if (!in->busItem)
			continue;
		bool live = (in->key == m_programKey) || (in->overlayAudio && isOnOverlay(in->key));
		const bool visible = obs_sceneitem_visible(in->busItem);
		if (!visible && !in->audioAlwaysOn) { /* the usual case: no settings to read */
			if (in->sends)
				setSendItemsVisible(m_audioBus, in.get(), false);
			continue;
		}
		const bool restarts = restartsOnActivate(in->source);
		const bool rolling = restarts && isRolling(in->source);
		bool want = in->audioAlwaysOn && !live && (!restarts || rolling);
		if (visible == want) {
			if (in->sends)
				setSendItemsVisible(m_audioBus, in.get(), want);
			continue;
		}
		/* a rolling clip that joins or leaves the feed: OBS restarts it on joining and stops it on
		 * leaving (when nothing else has it on air). Put it back where it was. */
		const bool wasActive = obs_source_active(in->source);
		const int64_t at = rolling ? obs_source_media_get_time(in->source) : 0;
		const bool paused = rolling && obs_source_media_get_state(in->source) == OBS_MEDIA_STATE_PAUSED;
		obs_sceneitem_set_visible(in->busItem, want);
		if (in->sends)
			setSendItemsVisible(m_audioBus, in.get(), want);
		if (!rolling || (want && wasActive) || at < 500)
			continue;
		keepMediaPlace(in->key, at, paused, want, QDateTime::currentMSecsSinceEpoch(), 0);
	}
}

QString OpenMixEngine::busName(int bus)
{
	return bus <= 0 ? QStringLiteral("M") : QString(QChar('A' + (bus - 1)));
}

QString OpenMixEngine::busLongName(int bus)
{
	return bus <= 0 ? QStringLiteral("Master") : QStringLiteral("Bus ") + busName(bus);
}

int OpenMixEngine::busIndex(const QString &nameIn)
{
	QString n = nameIn.trimmed().toUpper();
	if (n.startsWith("BUS"))
		n = n.mid(3).trimmed();
	if (n == "M" || n == "MASTER" || n == "0")
		return 0;
	if (n.size() == 1 && n[0] >= 'A' && n[0] < QChar('A' + (kAudioBuses - 1)))
		return n[0].unicode() - 'A' + 1;
	bool ok = false;
	int track = n.toInt(&ok); /* OBS track numbers 1-6 */
	if (ok && track >= 1 && track <= kAudioBuses)
		return track - 1;
	return -1;
}

QString OpenMixEngine::busMaskString(uint32_t mask)
{
	QStringList l;
	for (int b = 0; b < kAudioBuses; b++)
		if (mask & (1u << b))
			l << busName(b);
	return l.join(',');
}

void OpenMixEngine::setAudioBuses(const QString &key, uint32_t mask)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	if (Undo::recording() && in->audioBuses != (mask & kAllAudioBuses))
		Undo::push(
			"Buses: " + in->title, [key, was = in->audioBuses]() { ENGINE->setAudioBuses(key, was); },
			[key, mask]() { ENGINE->setAudioBuses(key, mask); });
	in->audioBuses = mask & kAllAudioBuses;
	applyAudioRouting(in);
	emit inputUpdated(key);
}

void OpenMixEngine::setAudioBus(const QString &key, int bus, bool on)
{
	Input *in = inputByKey(key);
	if (!in || bus < 0 || bus >= kAudioBuses)
		return;
	setAudioBuses(key, on ? (in->audioBuses | (1u << bus)) : (in->audioBuses & ~(1u << bus)));
}

void OpenMixEngine::setHideInMixer(const QString &key, bool hide)
{
	Input *in = inputByKey(key);
	if (!in || in->hideInMixer == hide)
		return;
	if (Undo::recording())
		Undo::push(
			(hide ? "Hide in mixer: " : "Show in mixer: ") + in->title,
			[key, hide]() { ENGINE->setHideInMixer(key, !hide); }, [key, hide]() { ENGINE->setHideInMixer(key, hide); });
	in->hideInMixer = hide;
	emit inputUpdated(key); /* saved with the project */
	emit mixerHiddenChanged();
}

/* ------------------------------------------------------------------ */
/* a video going live and leaving (vMix's AutoPlay / AutoPause / AutoRestart) */

void OpenMixEngine::setAirPlayback(const QString &key, bool play, bool pause, bool restart)
{
	Input *in = inputByKey(key);
	if (!isClip(in))
		return;
	const bool was = in->airManaged();
	if (Undo::recording() && (in->airPlay != play || in->airPause != pause || in->airRestart != restart))
		Undo::push(
			"On-air playback: " + in->title,
			[key, a = in->airPlay, b = in->airPause, c = in->airRestart]() { ENGINE->setAirPlayback(key, a, b, c); },
			[key, play, pause, restart]() { ENGINE->setAirPlayback(key, play, pause, restart); });
	in->airPlay = play;
	in->airPause = pause;
	in->airRestart = restart;
	const bool managed = in->airManaged();
	if (was != managed) {
		/* all three on: OBS restarts it when it goes live and stops it when it leaves */
		OBSDataAutoRelease s = obs_source_get_settings(in->source);
		if (obs_data_get_bool(s, "restart_on_activate") == managed) {
			OBSDataAutoRelease d = obs_data_create();
			obs_data_set_bool(d, "restart_on_activate", !managed);
			obs_source_update(in->source, d);
		}
	}
	const bool live = liveNow().contains(key);
	if (managed && live)
		m_airLive.insert(key);
	else
		m_airLive.remove(key);
	m_airOperator.remove(key);
	if (managed && !live && pause) {
		/* now that OBS no longer waits for it to go live it opens and plays: hold it paused,
		 * once more after it has had time to open (it may not report starting off air) */
		holdOffAir(key, 40);
	}
	emit inputUpdated(key);
}

/* a clip with its own going-live settings that plays off air without an operator asking waits paused */
void OpenMixEngine::holdOffAir(const QString &key, int tries)
{
	Input *in = inputByKey(key);
	if (!in || !in->airManaged() || !in->airPause || !isClip(in) || m_airOperator.contains(key) ||
	    m_airLive.contains(key) || liveNow().contains(key))
		return;
	const obs_media_state st = obs_source_media_get_state(in->source);
	if (st == OBS_MEDIA_STATE_PLAYING) {
		obs_source_media_play_pause(in->source, true);
	} else if ((st == OBS_MEDIA_STATE_NONE || st == OBS_MEDIA_STATE_OPENING || st == OBS_MEDIA_STATE_BUFFERING) &&
		   tries > 0) {
		/* OBS applies the new file on a later frame and a large file takes a while to open */
		QTimer::singleShot(250, this, [this, key, tries]() { holdOffAir(key, tries - 1); });
	}
}

void OpenMixEngine::noteOperatorPlay(const QString &key)
{
	Input *in = inputByKey(key);
	if (in && in->airManaged() && !m_airLive.contains(key))
		m_airOperator.insert(key);
}

QSet<QString> OpenMixEngine::liveNow() const
{
	QSet<QString> live;
	auto add = [this, &live](const QString &k) {
		if (k.isEmpty())
			return;
		live.insert(k);
		if (Input *in = inputByKey(k))
			for (const auto &l : in->layers)
				if (l.enabled && !l.inputKey.isEmpty())
					live.insert(l.inputKey);
	};
	add(m_programKey);
	for (int ch = 0; ch < m_overlayCount; ch++)
		add(m_overlays[ch].inputKey);
	return live;
}

/* runs on every tally change: only clips with their own going-live settings are looked at */
void OpenMixEngine::applyAirPlayback()
{
	bool any = false;
	for (const auto &in : m_inputs)
		any = any || (in->airManaged() && isClip(in.get()));
	if (!any && m_airLive.isEmpty() && m_airLeaving.isEmpty())
		return;
	const QSet<QString> live = liveNow();
	for (const auto &up : m_inputs) {
		Input *in = up.get();
		if (!in->airManaged() || !isClip(in))
			continue;
		const bool was = m_airLive.contains(in->key), now = live.contains(in->key);
		if (now && !was) {
			m_airLive.insert(in->key);
			m_airLeaving.remove(in->key);
			m_airOperator.remove(in->key);
			const obs_media_state st = obs_source_media_get_state(in->source);
			if (in->airRestart) {
				if (in->airPlay) {
					obs_source_media_restart(in->source);
				} else {
					obs_source_media_set_time(in->source, 0);
					if (st == OBS_MEDIA_STATE_PLAYING)
						obs_source_media_play_pause(in->source, true);
				}
			} else if (in->airPlay) {
				if (st == OBS_MEDIA_STATE_PAUSED)
					obs_source_media_play_pause(in->source, false);
				else if (st != OBS_MEDIA_STATE_PLAYING && st != OBS_MEDIA_STATE_OPENING &&
					 st != OBS_MEDIA_STATE_BUFFERING)
					obs_source_media_restart(in->source); /* stopped or at its end */
			}
			emit airLiveChanged(in->key, true);
		} else if (!now && was) {
			m_airLive.remove(in->key);
			m_airOperator.remove(in->key);
			if (in->airPause)
				m_airLeaving.insert(in->key); /* paused once the transition has taken it off */
			emit airLiveChanged(in->key, false);
		}
	}
	if (m_airLeaving.isEmpty())
		return;
	if (!m_airTimer) {
		m_airTimer = new QTimer(this);
		m_airTimer->setInterval(40);
		connect(m_airTimer, &QTimer::timeout, this, [this]() {
			if (isTransitioning())
				return;
			m_airTimer->stop();
			const QSet<QString> leaving = std::exchange(m_airLeaving, {});
			for (const QString &k : leaving) {
				Input *in = inputByKey(k);
				if (in && !m_airLive.contains(k) && !m_airOperator.contains(k) &&
				    obs_source_media_get_state(in->source) == OBS_MEDIA_STATE_PLAYING)
					obs_source_media_play_pause(in->source, true);
			}
		});
	}
	if (!m_airTimer->isActive())
		m_airTimer->start();
}

void OpenMixEngine::setOverlayAudio(const QString &key, bool on)
{
	Input *in = inputByKey(key);
	if (!in || in->overlayAudio == on)
		return;
	if (Undo::recording())
		Undo::push(
			"Overlay audio: " + in->title, [key, on]() { ENGINE->setOverlayAudio(key, !on); },
			[key, on]() { ENGINE->setOverlayAudio(key, on); });
	in->overlayAudio = on;
	for (int ch = 0; ch < m_overlayCount; ch++)
		if (m_overlays[ch].inputKey == key && m_overlays[ch].source)
			obs_source_set_volume(m_overlays[ch].source, on ? 1.0f : 0.0f);
	refreshAudioBus();
	emit inputUpdated(key);
	emit tallyChanged(); /* audio gates (taps, mix-minus) follow isAudible */
}

void OpenMixEngine::setAudioAlwaysOn(const QString &key, bool on)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	if (Undo::recording() && in->audioAlwaysOn != on)
		Undo::push(
			"AFV: " + in->title, [key, on]() { ENGINE->setAudioAlwaysOn(key, !on); },
			[key, on]() { ENGINE->setAudioAlwaysOn(key, on); });
	in->audioAlwaysOn = on;
	refreshAudioBus();
	emit inputUpdated(key);
}

static float percentToMul(double p)
{
	p = std::clamp(p, 0.0, 100.0) / 100.0;
	return (float)(p * p * p); /* cubic taper: 100 = 0 dB, 50 ~ -18 dB */
}

static double mulToPercent(float mul)
{
	return std::cbrt(std::max(0.0f, mul)) * 100.0;
}

void OpenMixEngine::setVolume(const QString &key, double percent)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	if (QTimer *t = m_volumeFades.take(key)) {
		t->stop();
		t->deleteLater();
	}
	if (Undo::recording()) {
		const double was = mulToPercent(obs_source_get_volume(in->source));
		if (std::fabs(was - std::clamp(percent, 0.0, 100.0)) > 0.01)
			Undo::push(
				"Fader: " + in->title, [key, was]() { ENGINE->setVolume(key, was); },
				[key, percent]() { ENGINE->setVolume(key, percent); }, "vol:" + key);
	}
	obs_source_set_volume(in->source, percentToMul(percent));
	emit inputUpdated(key);
}

void OpenMixEngine::fadeVolume(const QString &key, double percent, int ms)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	if (QTimer *t = m_volumeFades.take(key)) {
		t->stop();
		t->deleteLater();
	}
	double start = volumePercent(key);
	if (ms <= 0) {
		setVolume(key, percent);
		return;
	}
	auto *timer = new QTimer(this);
	timer->setInterval(20);
	uint64_t t0 = os_gettime_ns();
	connect(timer, &QTimer::timeout, this, [this, key, start, percent, ms, t0, timer]() {
		Input *in = inputByKey(key);
		double f = (double)(os_gettime_ns() - t0) / 1e6 / ms;
		if (!in) {
			m_volumeFades.remove(key);
			timer->deleteLater();
			return;
		}
		if (f >= 1.0) {
			obs_source_set_volume(in->source, percentToMul(percent));
			m_volumeFades.remove(key);
			timer->stop();
			timer->deleteLater();
		} else {
			obs_source_set_volume(in->source, percentToMul(start + (percent - start) * f));
		}
		emit inputUpdated(key);
	});
	m_volumeFades.insert(key, timer);
	timer->start();
}

void OpenMixEngine::setMuted(const QString &key, bool muted)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	if (Undo::recording() && obs_source_muted(in->source) != muted)
		Undo::push(
			(muted ? "Mute: " : "Unmute: ") + in->title, [key, muted]() { ENGINE->setMuted(key, !muted); },
			[key, muted]() { ENGINE->setMuted(key, muted); });
	obs_source_set_muted(in->source, muted);
	emit inputUpdated(key);
}

void OpenMixEngine::setAutoGain(const QString &key, bool on)
{
	Input *in = inputByKey(key);
	if (!in || in->autoGain == on)
		return;
	if (Undo::recording())
		Undo::push(
			QStringLiteral("Auto gain %1: %2").arg(on ? "on" : "off", in->title),
			[key, on]() { ENGINE->setAutoGain(key, !on); }, [key, on]() { ENGINE->setAutoGain(key, on); });
	AutoGain::setEnabled(in, on);
	if (in->autoGain && !m_autoGainTimer.isActive())
		m_autoGainTimer.start();
	obs_log(LOG_INFO, "Input '%s': auto gain %s", in->title.toUtf8().constData(), in->autoGain ? "on" : "off");
	emit inputUpdated(key);
}

void OpenMixEngine::setInputTrim(const QString &key, double db)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	db = std::clamp(std::round(db * 10.0) / 10.0, 0.0, InputTrim::kMaxDb);
	if (std::fabs(in->trimDb - db) < 0.05)
		return;
	if (Undo::recording())
		Undo::push(
			"Gain: " + in->title, [key, was = (double)in->trimDb]() { ENGINE->setInputTrim(key, was); },
			[key, db]() { ENGINE->setInputTrim(key, db); }, "trim:" + key);
	in->trimDb = (float)db;
	InputTrim::apply(in);
	emit inputUpdated(key);
}

void OpenMixEngine::setInputChannels(const QString &key, int chIn, int chOut)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	chIn &= InputTrim::kBoth;
	chOut &= InputTrim::kBoth;
	if (in->chIn == chIn && in->chOut == chOut)
		return;
	if (Undo::recording())
		Undo::push(
			"Channels: " + in->title,
			[key, i = in->chIn, o = in->chOut]() { ENGINE->setInputChannels(key, i, o); },
			[key, chIn, chOut]() { ENGINE->setInputChannels(key, chIn, chOut); });
	in->chIn = chIn;
	in->chOut = chOut;
	InputTrim::apply(in);
	obs_log(LOG_INFO, "Input '%s': channels in %s, out %s", in->title.toUtf8().constData(),
		InputTrim::maskName(chIn), InputTrim::maskName(chOut));
	emit inputUpdated(key);
}

void OpenMixEngine::setDuckRole(const QString &key, DuckRole role)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	const bool had = in->duckRole != DuckRole::Off || in->duckFilter;
	if (in->duckRole == role && (role != DuckRole::Music || in->duckFilter))
		return;
	if (Undo::recording() && in->duckRole != role)
		Undo::push(
			"Ducking: " + in->title, [key, was = in->duckRole]() { ENGINE->setDuckRole(key, was); },
			[key, role]() { ENGINE->setDuckRole(key, role); });
	Ducking::setRole(in, role);
	if (in->duckRole == DuckRole::Music)
		Ducking::setDucked(in, m_ducked && m_duckingEnabled);
	if (had || in->duckRole != DuckRole::Off)
		obs_log(LOG_INFO, "Input '%s': ducking %s", in->title.toUtf8().constData(),
			Ducking::roleName(in->duckRole).toUtf8().constData());
	updateDuckTimer();
	emit inputUpdated(key);
	emit duckingChanged();
}

DuckRole OpenMixEngine::duckRole(const QString &key) const
{
	Input *in = inputByKey(key);
	return in ? in->duckRole : DuckRole::Off;
}

float OpenMixEngine::duckDb(const QString &key) const
{
	Input *in = inputByKey(key);
	return in && in->duckRole == DuckRole::Music ? Ducking::currentDb(in) : 0.0f;
}

void OpenMixEngine::setDuckingEnabled(bool on)
{
	if (m_duckingEnabled == on)
		return;
	if (Undo::recording())
		Undo::push(
			on ? "Ducking on" : "Ducking off", [on]() { ENGINE->setDuckingEnabled(!on); },
			[on]() { ENGINE->setDuckingEnabled(on); });
	m_duckingEnabled = on;
	obs_log(LOG_INFO, "Ducking %s", on ? "on" : "off");
	updateDuckTimer();
	duckStep(); /* lets the music back up at once when turned off */
	emit duckingChanged();
}

void OpenMixEngine::updateDuckTimer()
{
	bool music = false, voice = false;
	for (auto &in : m_inputs) {
		music |= in->duckRole == DuckRole::Music;
		voice |= in->duckRole == DuckRole::Voice;
	}
	if (music && voice && m_duckingEnabled) {
		if (!m_duckTimer.isActive())
			m_duckTimer.start();
	} else if (m_duckTimer.isActive()) {
		m_duckTimer.stop();
		duckStep(); /* one last look: lets the music back up */
	}
}

void OpenMixEngine::duckStep()
{
	const OpenMixSettings &st = OpenMixSettings::get();
	const uint64_t now = os_gettime_ns();
	bool talking = false;
	if (m_duckingEnabled && m_duckTimer.isActive()) {
		for (auto &in : m_inputs) {
			if (in->duckRole != DuckRole::Voice)
				continue;
			const AudioLevels &lv = *in->levels;
			/* the meter (after the fader) has to be current: a source that stopped
			 * sending audio keeps its last numbers */
			if (now - lv.lastNs.load() > 300000000ULL)
				continue;
			const float db = std::max(lv.magL.load(), lv.magR.load());
			if (db > (float)st.duckThreshold && isAudible(in->key)) {
				talking = true;
				break;
			}
		}
	}
	if (talking)
		m_lastTalkNs = now;
	const bool ducked = m_duckingEnabled && m_duckTimer.isActive() &&
			    (talking || (m_lastTalkNs && now - m_lastTalkNs < (uint64_t)st.duckHoldMs * 1000000ULL));
	const bool changed = ducked != m_ducked || talking != m_voiceTalking;
	m_voiceTalking = talking;
	m_ducked = ducked;
	/* every step: the amount and times may have changed in Settings */
	for (auto &in : m_inputs)
		if (in->duckRole == DuckRole::Music)
			Ducking::setDucked(in.get(), ducked);
	if (changed)
		emit duckingChanged();
}

bool OpenMixEngine::autoGain(const QString &key) const
{
	Input *in = inputByKey(key);
	return in && in->autoGain;
}

float OpenMixEngine::autoGainDb(const QString &key) const
{
	Input *in = inputByKey(key);
	return in && in->autoGain ? in->autoGainDb : 0.0f;
}

double OpenMixEngine::volumePercent(const QString &key) const
{
	Input *in = inputByKey(key);
	return in ? mulToPercent(obs_source_get_volume(in->source)) : 0.0;
}

bool OpenMixEngine::isMuted(const QString &key) const
{
	Input *in = inputByKey(key);
	return in ? obs_source_muted(in->source) : true;
}

void OpenMixEngine::masterAudioCallback(void *param, size_t, struct audio_data *data)
{
	auto *lv = static_cast<AudioLevels *>(param);
	float peak[2] = {0, 0};
	for (int ch = 0; ch < 2; ch++) {
		const float *s = (const float *)data->data[ch];
		if (!s)
			continue;
		for (uint32_t i = 0; i < data->frames; i++)
			peak[ch] = std::max(peak[ch], std::fabs(s[i]));
	}
	auto toDb = [](float v) { return v > 0.0f ? 20.0f * std::log10(v) : -100.0f; };
	lv->peakL = toDb(peak[0]);
	lv->peakR = toDb(peak[1]);
}

/* ------------------------------------------------------------------ */
/* media                                                              */

void OpenMixEngine::mediaPlay(const QString &key)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	noteOperatorPlay(key);
	obs_media_state s = obs_source_media_get_state(in->source);
	if (s == OBS_MEDIA_STATE_PLAYING || s == OBS_MEDIA_STATE_PAUSED)
		obs_source_media_play_pause(in->source, false);
	else
		obs_source_media_restart(in->source); /* stopped or ended: pausing back in does nothing */
}

void OpenMixEngine::mediaPause(const QString &key)
{
	m_airOperator.remove(key);
	if (Input *in = inputByKey(key))
		obs_source_media_play_pause(in->source, true);
}

void OpenMixEngine::mediaPlayPause(const QString &key)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	obs_media_state s = obs_source_media_get_state(in->source);
	if (s == OBS_MEDIA_STATE_PLAYING) {
		m_airOperator.remove(key);
		obs_source_media_play_pause(in->source, true);
		return;
	}
	noteOperatorPlay(key);
	if (s == OBS_MEDIA_STATE_ENDED || s == OBS_MEDIA_STATE_STOPPED)
		obs_source_media_restart(in->source);
	else
		obs_source_media_play_pause(in->source, false);
}

void OpenMixEngine::mediaRestart(const QString &key)
{
	noteOperatorPlay(key);
	if (Input *in = inputByKey(key))
		obs_source_media_restart(in->source);
}

void OpenMixEngine::mediaStop(const QString &key)
{
	m_airOperator.remove(key);
	if (Input *in = inputByKey(key)) {
		g_userStoppedAt[key] = QDateTime::currentMSecsSinceEpoch();
		obs_source_media_stop(in->source);
		QTimer::singleShot(100, this, [this]() { refreshAudioBus(); });
	}
}

void OpenMixEngine::mediaSetLoop(const QString &key, bool loop)
{
	Input *in = inputByKey(key);
	if (!in)
		return;
	in->loop = loop;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	QString t = in->typeId();
	const char *name = t == "ffmpeg_source" ? "looping" : (t == "vlc_source" || t.startsWith("slideshow")) ? "loop" : nullptr;
	const bool want = loop && !(t == "ffmpeg_source" && Playlists::isList(in)); /* a List loops itself */
	/* an update restarts the media (and reports it as ended): only when it changes */
	if (name && obs_data_get_bool(s, name) != want) {
		obs_data_set_bool(s, name, want);
		obs_source_update(in->source, s);
	}
	emit inputUpdated(key);
}

void OpenMixEngine::mediaSeek(const QString &key, int64_t ms)
{
	if (Input *in = inputByKey(key))
		obs_source_media_set_time(in->source, ms);
}

void OpenMixEngine::mediaNext(const QString &key)
{
	noteOperatorPlay(key);
	if (Playlists::isList(key))
		PLAYLISTS->next(key);
	else if (Input *in = inputByKey(key))
		obs_source_media_next(in->source);
}

void OpenMixEngine::mediaPrevious(const QString &key)
{
	noteOperatorPlay(key);
	if (Playlists::isList(key))
		PLAYLISTS->previous(key);
	else if (Input *in = inputByKey(key))
		obs_source_media_previous(in->source);
}

/* ------------------------------------------------------------------ */
/* tally                                                              */

bool OpenMixEngine::isAudible(const QString &key) const
{
	Input *in = inputByKey(key);
	if (!in || isMuted(key))
		return false;
	if (in->audioAlwaysOn)
		return true;
	/* on an overlay channel only an input that lets its audio follow there is heard */
	auto live = [this](const QString &k) {
		if (k == m_programKey)
			return true;
		Input *i = inputByKey(k);
		return i && i->overlayAudio && isOnOverlay(k);
	};
	if (live(key))
		return true;
	for (auto &other : m_inputs) /* a layer of something live is heard too */
		if (live(other->key))
			for (const auto &l : other->layers)
				if (l.inputKey == key && l.enabled)
					return true;
	return false;
}

bool OpenMixEngine::isOnOverlay(const QString &key) const
{
	for (int ch = 0; ch < m_overlayCount; ch++)
		if (m_overlays[ch].inputKey == key)
			return true;
	return false;
}

Tally OpenMixEngine::tallyOf(const QString &key) const
{
	auto contains = [this](const QString &top, const QString &k) {
		if (top == k)
			return true;
		Input *in = inputByKey(top);
		if (!in)
			return false;
		for (const auto &l : in->layers)
			if (l.enabled && l.inputKey == k)
				return true;
		return false;
	};
	if (contains(m_programKey, key))
		return Tally::Program;
	for (int ch = 0; ch < m_overlayCount; ch++)
		if (contains(m_overlays[ch].inputKey, key))
			return Tally::Program;
	if (m_tbarActive && contains(m_tbarDest, key))
		return Tally::Program;
	if (contains(m_previewKey, key))
		return Tally::Preview;
	return Tally::Off;
}

void OpenMixEngine::setVariable(const QString &name, const QString &value)
{
	if (m_variables.value(name) == value && m_variables.contains(name))
		return;
	m_variables.insert(name, value);
	emit variableChanged(name, value);
}

/* ------------------------------------------------------------------ */
/* multiview                                                          */

static const char *textSourceId()
{
	static const char *candidates[] = {"text_ft2_source_v2", "text_gdiplus_v3", "text_gdiplus_v2",
					   "text_gdiplus", "text_ft2_source"};
	for (const char *c : candidates)
		if (obs_source_get_display_name(c))
			return c;
	return nullptr;
}

static obs_source_t *makeLabel(const QString &text, int size)
{
	const char *id = textSourceId();
	if (!id)
		return nullptr;
	OBSDataAutoRelease s = obs_data_create();
	OBSDataAutoRelease font = obs_data_create();
	obs_data_set_string(font, "face", "Arial");
	obs_data_set_int(font, "size", size);
	obs_data_set_obj(s, "font", font);
	obs_data_set_string(s, "text", text.toUtf8().constData());
	obs_data_set_bool(s, "outline", true);
	obs_data_set_bool(s, "drop_shadow", true);
	return obs_source_create_private(id, "Tallyfox MV Label", s);
}

static obs_source_t *makeColor(uint32_t abgr, uint32_t w, uint32_t h)
{
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_int(s, "color", abgr);
	obs_data_set_int(s, "width", w);
	obs_data_set_int(s, "height", h);
	return obs_source_create_private("color_source_v3", "Tallyfox MV Box", s);
}

static void addCell(obs_scene_t *scene, obs_source_t *src, float x, float y, float w, float h)
{
	obs_sceneitem_t *it = obs_scene_add(scene, src);
	if (!it)
		return;
	obs_sceneitem_set_alignment(it, OBS_ALIGN_LEFT | OBS_ALIGN_TOP);
	obs_sceneitem_set_bounds_type(it, OBS_BOUNDS_SCALE_INNER);
	obs_sceneitem_set_bounds_alignment(it, OBS_ALIGN_CENTER);
	vec2 p = {x, y}, b = {w, h};
	obs_sceneitem_set_pos(it, &p);
	obs_sceneitem_set_bounds(it, &b);
}

void OpenMixEngine::rebuildMultiview()
{
	if (!m_multiview)
		return;
	clearScene(m_multiview);
	m_mvLabels.clear();

	uint32_t cx, cy;
	canvasSize(cx, cy);
	float W = (float)cx, H = (float)cy, pad = std::max(2.0f, W / 480.0f);
	int labelSize = std::max(12, (int)(H / 36));

	OBSSourceAutoRelease bg = makeColor(0xFF161616, cx, cy);
	addCell(m_multiview, bg, 0, 0, W, H);

	/* preview (top-left) + program (top-right) */
	struct Cell {
		float x, y, w, h;
	};
	Cell pv = {0, 0, W / 2, H / 2}, pg = {W / 2, 0, W / 2, H / 2};
	OBSSourceAutoRelease pvBorder = makeColor(0xFF00C000, (uint32_t)pv.w, (uint32_t)pv.h);
	OBSSourceAutoRelease pgBorder = makeColor(0xFF0000E0, (uint32_t)pg.w, (uint32_t)pg.h);
	addCell(m_multiview, pvBorder, pv.x, pv.y, pv.w, pv.h);
	addCell(m_multiview, pgBorder, pg.x, pg.y, pg.w, pg.h);
	addCell(m_multiview, previewSource(), pv.x + pad, pv.y + pad, pv.w - 2 * pad, pv.h - 2 * pad);
	addCell(m_multiview, masterSource(), pg.x + pad, pg.y + pad, pg.w - 2 * pad, pg.h - 2 * pad);

	auto label = [&](const QString &txt, float x, float y) {
		OBSSourceAutoRelease l = makeLabel(txt, labelSize);
		if (!l)
			return;
		obs_sceneitem_t *it = obs_scene_add(m_multiview, l);
		vec2 p = {x + pad * 3, y + pad * 2};
		obs_sceneitem_set_pos(it, &p);
		m_mvLabels.push_back(l.Get());
	};
	Input *pvIn = inputByKey(m_previewKey);
	Input *pgIn = inputByKey(m_programKey);
	label(QStringLiteral("PREVIEW  %1").arg(pvIn ? pvIn->title : QString()), pv.x, pv.y);
	label(QStringLiteral("PROGRAM  %1").arg(pgIn ? pgIn->title : QString()), pg.x, pg.y);

	/* inputs grid in the bottom half, cells keep the canvas aspect ratio */
	int n = (int)m_inputs.size();
	if (n > 0) {
		int cols = n <= 4 ? 4 : (n <= 8 ? 4 : (n <= 18 ? 6 : 8));
		int rows = (n + cols - 1) / cols;
		float cw = W / cols;
		float ch = std::min((H / 2) / rows, cw * H / W);
		float gridW = cw * cols, gridH = ch * rows;
		float ox = (W - gridW) / 2, oy = H / 2 + ((H / 2) - gridH) / 2;
		for (int i = 0; i < n; i++) {
			Input *in = m_inputs[i].get();
			float x = ox + (i % cols) * cw, y = oy + (i / cols) * ch;
			Tally t = tallyOf(in->key);
			uint32_t color = t == Tally::Program ? 0xFF0000E0
						: (t == Tally::Preview ? 0xFF00C000 : 0xFF3A3A3A);
			OBSSourceAutoRelease border = makeColor(color, (uint32_t)(cw - pad), (uint32_t)(ch - pad));
			addCell(m_multiview, border, x + pad / 2, y + pad / 2, cw - pad, ch - pad);
			addCell(m_multiview, in->sceneSource(), x + pad * 1.5f, y + pad * 1.5f, cw - 3 * pad,
				ch - 3 * pad);
			label(QStringLiteral("%1  %2").arg(i + 1).arg(in->title), x, y);
		}
	}
}

void OpenMixEngine::updateMultiviewLabels()
{
	/* tally colours and the preview cell change often; a full rebuild
	 * is cheap (a few dozen scene items) and keeps the code simple. */
	m_mvTimer.start();
}

/* ------------------------------------------------------------------ */
/* persistence                                                        */

/* one input as a project saves it */
void OpenMixEngine::saveInput(const Input *in, obs_data_t *o) const
{
	obs_data_set_string(o, "key", in->key.toUtf8().constData());
	obs_data_set_string(o, "title", in->title.toUtf8().constData());
	obs_data_set_bool(o, "audio_always_on", in->audioAlwaysOn);
	obs_data_set_bool(o, "overlay_audio", in->overlayAudio);
	if (in->airManaged()) {
		obs_data_set_bool(o, "air_play", in->airPlay);
		obs_data_set_bool(o, "air_pause", in->airPause);
		obs_data_set_bool(o, "air_restart", in->airRestart);
	}
	if (in->hideInMixer)
		obs_data_set_bool(o, "hide_in_mixer", true);
	if (in->motionRec) {
		obs_data_set_bool(o, "motion_rec", true);
		obs_data_set_int(o, "motion_sens", in->motionSens);
		obs_data_set_int(o, "motion_after", in->motionAfterSec);
	}
	obs_data_set_bool(o, "auto_gain", in->autoGain);
	obs_data_set_int(o, "duck_role", (int)in->duckRole);
	obs_data_set_double(o, "trim_db", in->trimDb);
	obs_data_set_int(o, "ch_in", in->chIn);
	obs_data_set_int(o, "ch_out", in->chOut);
	obs_data_set_int(o, "audio_buses", in->audioBuses);
	OBSDataArrayAutoRelease sends = obs_data_array_create();
	for (int b = 0; b < kAudioBuses; b++) {
		OBSDataAutoRelease v = obs_data_create();
		obs_data_set_double(v, "level", in->sendPct[b]);
		obs_data_array_push_back(sends, v);
	}
	obs_data_set_array(o, "bus_sends", sends);
	obs_data_set_bool(o, "loop", in->loop);
	obs_data_set_double(o, "zoom", in->zoom);
	obs_data_set_double(o, "pan_x", in->panX);
	obs_data_set_double(o, "pan_y", in->panY);
	OBSDataAutoRelease src = obs_save_source(in->source);
	obs_data_set_obj(o, "source", src);
	OBSDataArrayAutoRelease layers = obs_data_array_create();
	for (const auto &l : in->layers) {
		OBSDataAutoRelease lo = obs_data_create();
		obs_data_set_string(lo, "input", l.inputKey.toUtf8().constData());
		obs_data_set_bool(lo, "enabled", l.enabled);
		obs_data_set_double(lo, "x", l.x);
		obs_data_set_double(lo, "y", l.y);
		obs_data_set_double(lo, "w", l.w);
		obs_data_set_double(lo, "h", l.h);
		obs_data_set_double(lo, "crop_l", l.cropL);
		obs_data_set_double(lo, "crop_t", l.cropT);
		obs_data_set_double(lo, "crop_r", l.cropR);
		obs_data_set_double(lo, "crop_b", l.cropB);
		obs_data_array_push_back(layers, lo);
	}
	obs_data_set_array(o, "layers", layers);
}

/* ---- undo ---- */

/* one input as saved, for undo: without uuids, so restoring it can't collide with its old source
 * (something may still hold that) */
OBSData OpenMixEngine::snapshotInput(const QString &key) const
{
	Input *in = inputByKey(key);
	if (!in)
		return OBSData();
	OBSDataAutoRelease o = obs_data_create();
	saveInput(in, o);
	OBSDataAutoRelease src = obs_data_get_obj(o, "source");
	if (src) {
		obs_data_unset_user_value(src, "uuid");
		OBSDataArrayAutoRelease filters = obs_data_get_array(src, "filters");
		for (size_t f = 0; f < obs_data_array_count(filters); f++) {
			OBSDataAutoRelease fo = obs_data_array_item(filters, f);
			obs_data_unset_user_value(fo, "uuid");
		}
	}
	return OBSData(o.Get());
}

/* puts back an input removed by undo or by the operator: where it was, with the layers of other
 * inputs that showed it */
void OpenMixEngine::restoreSnapshot(obs_data_t *snap, int index, const QVector<QPair<QString, int>> &shownIn)
{
	if (!snap || !m_initialized)
		return;
	const QString key = QString::fromUtf8(obs_data_get_string(snap, "key"));
	if (key.isEmpty() || inputByKey(key))
		return;
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	obs_data_array_push_back(arr, snap);
	if (restoreInputs(arr, false, {}).isEmpty())
		return;
	moveInput(key, index);
	for (const auto &r : shownIn)
		if (Input *other = inputByKey(r.first); other && other->layers[r.second].inputKey.isEmpty())
			setLayer(r.first, r.second, key);
	refreshAudioBus();
	rebuildCustomMixes();
	emit inputsChanged();
	emit tallyChanged();
}

/* the operator added an input: undo takes it away (as it is then), redo puts that back */
void OpenMixEngine::recordAdded(const QString &key)
{
	Input *in = inputByKey(key);
	if (!in || !Undo::recording())
		return;
	struct Held {
		OBSData snap;
		int index = 0;
		QVector<QPair<QString, int>> shownIn;
	};
	auto held = std::make_shared<Held>();
	Undo::push(
		"Add input: " + in->title,
		[key, held]() {
			held->index = ENGINE->indexOf(key);
			held->snap = ENGINE->snapshotInput(key);
			held->shownIn.clear();
			for (int i = 0; i < ENGINE->inputCount(); i++)
				if (Input *other = ENGINE->inputAt(i))
					for (int l = 0; l < kMaxLayers; l++)
						if (other->layers[l].inputKey == key)
							held->shownIn.append({other->key, l});
			ENGINE->removeInput(key);
		},
		[held]() { ENGINE->restoreSnapshot(held->snap, held->index, held->shownIn); });
}

void OpenMixEngine::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease inputs = obs_data_array_create();
	for (auto &in : m_inputs) {
		OBSDataAutoRelease o = obs_data_create();
		saveInput(in.get(), o);
		obs_data_array_push_back(inputs, o);
	}
	obs_data_set_array(data, "inputs", inputs);

	OBSDataArrayAutoRelease trans = obs_data_array_create();
	for (int i = 0; i < kTransitionButtons; i++) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "type", m_transitions[i].type.toUtf8().constData());
		obs_data_set_int(o, "duration", m_transitions[i].durationMs);
		if (m_transitions[i].source) {
			OBSDataAutoRelease s = obs_source_get_settings(m_transitions[i].source);
			obs_data_set_obj(o, "settings", s);
		}
		obs_data_array_push_back(trans, o);
	}
	obs_data_set_array(data, "transitions", trans);

	OBSDataArrayAutoRelease ovs = obs_data_array_create();
	for (int ch = 0; ch < kMaxOverlayChannels; ch++) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "type", m_overlays[ch].type.toUtf8().constData());
		obs_data_set_int(o, "duration", m_overlays[ch].durationMs);
		obs_data_set_bool(o, "pip", m_overlays[ch].pip);
		obs_data_set_double(o, "x", m_overlays[ch].x);
		obs_data_set_double(o, "y", m_overlays[ch].y);
		obs_data_set_double(o, "w", m_overlays[ch].w);
		obs_data_set_double(o, "h", m_overlays[ch].h);
		obs_data_set_string(o, "last_input", m_overlays[ch].lastInputKey.toUtf8().constData());
		obs_data_array_push_back(ovs, o);
	}
	obs_data_set_array(data, "overlays", ovs);
	OBSDataArrayAutoRelease buses = obs_data_array_create();
	for (int b = 0; b < kAudioBuses; b++) {
		OBSDataAutoRelease v = obs_data_create();
		obs_data_set_double(v, "volume", m_busPct[b]);
		obs_data_set_bool(v, "muted", m_busMuted[b]);
		obs_data_array_push_back(buses, v);
	}
	obs_data_set_array(data, "bus_levels", buses);
	obs_data_set_int(data, "overlay_count", m_overlayCount);
	obs_data_set_int(data, "overlay_count_version", 2);
	obs_data_set_int(data, "ftb_duration", m_ftbDurationMs);
	obs_data_set_bool(data, "ducking_enabled", m_duckingEnabled);
	obs_data_set_string(data, "preview", m_previewKey.toUtf8().constData());
	obs_data_set_string(data, "program", m_programKey.toUtf8().constData());

	OBSDataAutoRelease vars = obs_data_create();
	for (auto it = m_variables.begin(); it != m_variables.end(); ++it)
		obs_data_set_string(vars, it.key().toUtf8().constData(), it.value().toUtf8().constData());
	obs_data_set_obj(data, "variables", vars);
}

/* Inputs from saved data. With asNew (importing from another project) each input gets a new
 * key and fresh source uuids, and layers point at the new keys of inputs imported alongside;
 * a layer showing an input that was not imported is left empty. onlyKeys limits which saved
 * inputs are restored (empty = all). Returns the keys of the restored inputs. */
QStringList OpenMixEngine::restoreInputs(obs_data_array_t *inputs, bool asNew, const QSet<QString> &onlyKeys)
{
	QStringList added;
	Undo::Pause noUndo; /* importInputs records what it added; undo and loading record nothing */
	QHash<QString, QString> keyMap; /* saved key -> key in this project */
	const size_t count = obs_data_array_count(inputs);
	for (size_t i = 0; i < count; i++) {
		OBSDataAutoRelease o = obs_data_array_item(inputs, i);
		const QString savedKey = QString::fromUtf8(obs_data_get_string(o, "key"));
		if (!onlyKeys.isEmpty() && !onlyKeys.contains(savedKey))
			continue;
		OBSDataAutoRelease srcData = obs_data_get_obj(o, "source");
		if (asNew && srcData) {
			/* a copy without uuids, so it can't collide with sources already loaded */
			OBSDataAutoRelease copy = obs_data_create_from_json(obs_data_get_json(srcData));
			obs_data_unset_user_value(copy, "uuid");
			OBSDataArrayAutoRelease filters = obs_data_get_array(copy, "filters");
			for (size_t f = 0; f < obs_data_array_count(filters); f++) {
				OBSDataAutoRelease fo = obs_data_array_item(filters, f);
				obs_data_unset_user_value(fo, "uuid");
			}
			srcData = std::move(copy);
		}
		OBSSourceAutoRelease src = obs_load_private_source(srcData);
		if (!src) {
			obs_log(LOG_WARNING, "Could not restore input '%s'", obs_data_get_string(o, "title"));
			continue;
		}
		obs_source_load2(src);
		QString key = addInput(src, QString::fromUtf8(obs_data_get_string(o, "title")),
				       asNew ? QString() : savedKey);
		Input *in = inputByKey(key);
		if (!in)
			continue;
		keyMap.insert(savedKey, key);
		added << key;
		in->audioAlwaysOn = obs_data_get_bool(o, "audio_always_on");
		in->overlayAudio = obs_data_get_bool(o, "overlay_audio");
		if (obs_data_has_user_value(o, "air_play") || obs_data_has_user_value(o, "air_pause") ||
		    obs_data_has_user_value(o, "air_restart")) {
			obs_data_set_default_bool(o, "air_play", true);
			obs_data_set_default_bool(o, "air_pause", true);
			obs_data_set_default_bool(o, "air_restart", true);
			in->airPlay = obs_data_get_bool(o, "air_play");
			in->airPause = obs_data_get_bool(o, "air_pause");
			in->airRestart = obs_data_get_bool(o, "air_restart");
			if (in->airManaged())
				QTimer::singleShot(250, this, [this, key]() { holdOffAir(key, 40); });
		}
		in->hideInMixer = obs_data_get_bool(o, "hide_in_mixer");
		in->motionRec = obs_data_get_bool(o, "motion_rec");
		if (in->motionRec) {
			in->motionSens = std::clamp((int)obs_data_get_int(o, "motion_sens"), 1, 10);
			in->motionAfterSec = std::clamp((int)obs_data_get_int(o, "motion_after"), 2, 600);
		}
		in->audioBuses = obs_data_has_user_value(o, "audio_buses")
					 ? (uint32_t)obs_data_get_int(o, "audio_buses") & kAllAudioBuses
					 : 1u;
		if (OBSDataArrayAutoRelease sends = obs_data_get_array(o, "bus_sends"))
			for (size_t b = 0; b < obs_data_array_count(sends) && b < (size_t)kAudioBuses; b++) {
				OBSDataAutoRelease v = obs_data_array_item(sends, b);
				in->sendPct[b] = std::clamp(obs_data_get_double(v, "level"), 0.0, 100.0);
			}
		applyAudioRouting(in);
		in->loop = obs_data_get_bool(o, "loop");
		if (obs_data_get_bool(o, "auto_gain"))
			setAutoGain(key, true);
		{
			/* also takes a leftover ducking filter off an input that isn't Music */
			const int role = (int)obs_data_get_int(o, "duck_role");
			setDuckRole(key, role >= 0 && role <= 2 ? (DuckRole)role : DuckRole::Off);
		}
		/* gain and channels (also takes a leftover filter off) */
		in->trimDb = (float)obs_data_get_double(o, "trim_db");
		in->chIn = obs_data_has_user_value(o, "ch_in") ? (int)obs_data_get_int(o, "ch_in") : InputTrim::kBoth;
		in->chOut = obs_data_has_user_value(o, "ch_out") ? (int)obs_data_get_int(o, "ch_out") : InputTrim::kBoth;
		InputTrim::apply(in);
		in->zoom = obs_data_has_user_value(o, "zoom") ? obs_data_get_double(o, "zoom") : 1.0;
		in->panX = obs_data_get_double(o, "pan_x");
		in->panY = obs_data_get_double(o, "pan_y");
		applyMainTransform(in);
	}
	/* layers second pass (they reference other inputs) */
	for (size_t i = 0; i < count; i++) {
		OBSDataAutoRelease o = obs_data_array_item(inputs, i);
		Input *in = inputByKey(keyMap.value(QString::fromUtf8(obs_data_get_string(o, "key"))));
		if (!in)
			continue;
		OBSDataArrayAutoRelease layers = obs_data_get_array(o, "layers");
		for (int l = 0; l < kMaxLayers && l < (int)obs_data_array_count(layers); l++) {
			OBSDataAutoRelease lo = obs_data_array_item(layers, l);
			InputLayer &L = in->layers[l];
			const QString layerKey = QString::fromUtf8(obs_data_get_string(lo, "input"));
			L.inputKey = asNew ? keyMap.value(layerKey) : layerKey;
			L.enabled = obs_data_get_bool(lo, "enabled");
			L.x = obs_data_get_double(lo, "x");
			L.y = obs_data_get_double(lo, "y");
			L.w = obs_data_get_double(lo, "w");
			L.h = obs_data_get_double(lo, "h");
			L.cropL = obs_data_get_double(lo, "crop_l");
			L.cropT = obs_data_get_double(lo, "crop_t");
			L.cropR = obs_data_get_double(lo, "crop_r");
			L.cropB = obs_data_get_double(lo, "crop_b");
			if (L.w <= 0)
				L.w = 1;
			if (L.h <= 0)
				L.h = 1;
			applyLayer(in, l);
		}
	}
	return added;
}

QStringList OpenMixEngine::importInputs(obs_data_array_t *inputs, const QSet<QString> &onlyKeys)
{
	if (!m_initialized)
		return {};
	QStringList added = restoreInputs(inputs, true, onlyKeys);
	{
		Undo::Group undoGroup(added.size() == 1 ? QString() : QStringLiteral("Import %1 inputs").arg(added.size()));
		for (const QString &key : added)
			recordAdded(key);
	}
	if (!added.isEmpty()) {
		refreshAudioBus();
		emit inputsChanged();
		emit tallyChanged();
	}
	return added;
}

void OpenMixEngine::load(obs_data_t *data)
{
	Undo::clear(); /* another project: what was done to the last one can't be undone here */
	Undo::Pause noUndo;
	if (!m_initialized)
		initialize();
	if (!data) {
		emit stateLoaded();
		return;
	}

	OBSDataArrayAutoRelease trans = obs_data_get_array(data, "transitions");
	for (int i = 0; i < kTransitionButtons && i < (int)obs_data_array_count(trans); i++) {
		OBSDataAutoRelease o = obs_data_array_item(trans, i);
		const char *type = obs_data_get_string(o, "type");
		if (type && *type && m_transitions[i].type != type) {
			m_transitions[i].type = QString::fromUtf8(type);
			rebuildTransitionSource(i);
		}
		m_transitions[i].durationMs = (int)obs_data_get_int(o, "duration");
		OBSDataAutoRelease s = obs_data_get_obj(o, "settings");
		if (s && m_transitions[i].source)
			obs_source_update(m_transitions[i].source, s);
	}

	OBSDataArrayAutoRelease ovs = obs_data_get_array(data, "overlays");
	for (int ch = 0; ch < kMaxOverlayChannels && ch < (int)obs_data_array_count(ovs); ch++) {
		OBSDataAutoRelease o = obs_data_array_item(ovs, ch);
		const char *type = obs_data_get_string(o, "type");
		m_overlays[ch].durationMs = (int)obs_data_get_int(o, "duration");
		m_overlays[ch].lastInputKey = QString::fromUtf8(obs_data_get_string(o, "last_input"));
		if (type && *type && m_overlays[ch].type != type) {
			m_overlays[ch].type = QString::fromUtf8(type);
			rebuildOverlaySource(ch);
		}
		if (obs_data_has_user_value(o, "w"))
			setOverlayPosition(ch, obs_data_get_bool(o, "pip"), obs_data_get_double(o, "x"),
					   obs_data_get_double(o, "y"), obs_data_get_double(o, "w"),
					   obs_data_get_double(o, "h"));
	}
	/* projects saved before all 8 channels were on by default come up with 8 once;
	 * after that the saved choice is kept */
	if (obs_data_has_user_value(data, "overlay_count") && obs_data_get_int(data, "overlay_count_version") >= 2)
		setOverlayChannelCount((int)obs_data_get_int(data, "overlay_count"));
	else
		setOverlayChannelCount(kDefaultOverlayChannels);
	if (obs_data_has_user_value(data, "ftb_duration"))
		m_ftbDurationMs = (int)obs_data_get_int(data, "ftb_duration");
	m_duckingEnabled = !obs_data_has_user_value(data, "ducking_enabled") || obs_data_get_bool(data, "ducking_enabled");
	updateDuckTimer();

	{
		OBSDataArrayAutoRelease buses = obs_data_get_array(data, "bus_levels");
		for (int b = 0; b < kAudioBuses; b++) {
			OBSDataAutoRelease v = buses && (size_t)b < obs_data_array_count(buses)
						       ? obs_data_array_item(buses, b)
						       : nullptr;
			m_busPct[b] = v && obs_data_has_user_value(v, "volume")
					      ? std::clamp(obs_data_get_double(v, "volume"), 0.0, 100.0)
					      : 100.0;
			m_busMuted[b] = v && obs_data_get_bool(v, "muted");
			applyBusGain(b);
		}
		emit busLevelsChanged();
	}
	OBSDataArrayAutoRelease inputs = obs_data_get_array(data, "inputs");
	restoreInputs(inputs, false, {});

	OBSDataAutoRelease vars = obs_data_get_obj(data, "variables");
	for (obs_data_item_t *item = obs_data_first(vars); item; obs_data_item_next(&item))
		m_variables.insert(QString::fromUtf8(obs_data_item_get_name(item)),
				   QString::fromUtf8(obs_data_item_get_string(item)));

	QString program = QString::fromUtf8(obs_data_get_string(data, "program"));
	QString preview = QString::fromUtf8(obs_data_get_string(data, "preview"));
	if (inputByKey(program))
		cutDirect(program);
	if (inputByKey(preview))
		m_previewKey = preview;
	refreshAudioBus();

	emit inputsChanged();
	emit tallyChanged();
	emit transitionSettingsChanged();
	emit stateLoaded();
}

/* ------------------------------------------------------------------ */
/* bus faders and per-bus send levels (bus-sends.hpp)                 */

void OpenMixEngine::applyBusGain(int bus)
{
	BusSends::setBusGain(bus, m_busMuted[bus] ? 0.0f : percentToMul(m_busPct[bus]));
}

double OpenMixEngine::busVolume(int bus) const
{
	return bus >= 0 && bus < kAudioBuses ? m_busPct[bus] : 0.0;
}

bool OpenMixEngine::busMuted(int bus) const
{
	return bus >= 0 && bus < kAudioBuses && m_busMuted[bus];
}

void OpenMixEngine::setBusVolume(int bus, double percent)
{
	if (bus < 0 || bus >= kAudioBuses)
		return;
	if (m_busFade[bus]) {
		m_busFade[bus]->stop();
		m_busFade[bus]->deleteLater();
		m_busFade[bus] = nullptr;
	}
	percent = std::clamp(percent, 0.0, 100.0);
	if (Undo::recording() && std::fabs(m_busPct[bus] - percent) > 0.01)
		Undo::push(
			bus == 0 ? QStringLiteral("Master fader") : QStringLiteral("Bus %1 fader").arg(QChar('A' + bus - 1)),
			[bus, was = m_busPct[bus]]() { ENGINE->setBusVolume(bus, was); },
			[bus, percent]() { ENGINE->setBusVolume(bus, percent); }, QStringLiteral("bus:%1").arg(bus));
	m_busPct[bus] = percent;
	applyBusGain(bus);
	emit busLevelsChanged();
}

void OpenMixEngine::fadeBusVolume(int bus, double percent, int ms)
{
	if (bus < 0 || bus >= kAudioBuses)
		return;
	const double start = m_busPct[bus], target = std::clamp(percent, 0.0, 100.0);
	if (ms <= 0) {
		setBusVolume(bus, target);
		return;
	}
	setBusVolume(bus, start); /* stops a fade already running */
	auto *timer = new QTimer(this);
	m_busFade[bus] = timer;
	const qint64 t0 = QDateTime::currentMSecsSinceEpoch();
	connect(timer, &QTimer::timeout, this, [this, bus, start, target, ms, t0, timer]() {
		const double f = std::min(1.0, (QDateTime::currentMSecsSinceEpoch() - t0) / (double)ms);
		m_busPct[bus] = start + (target - start) * f;
		applyBusGain(bus);
		emit busLevelsChanged();
		if (f >= 1.0) {
			timer->stop();
			timer->deleteLater();
			if (m_busFade[bus] == timer)
				m_busFade[bus] = nullptr;
		}
	});
	timer->start(20);
}

void OpenMixEngine::setBusMuted(int bus, bool muted)
{
	if (bus < 0 || bus >= kAudioBuses)
		return;
	if (Undo::recording() && m_busMuted[bus] != muted)
		Undo::push(
			QStringLiteral("%1 %2").arg(muted ? "Mute" : "Unmute",
						    bus == 0 ? QStringLiteral("Master")
							     : QStringLiteral("bus %1").arg(QChar('A' + bus - 1))),
			[bus, muted]() { ENGINE->setBusMuted(bus, !muted); }, [bus, muted]() { ENGINE->setBusMuted(bus, muted); });
	m_busMuted[bus] = muted;
	applyBusGain(bus);
	emit busLevelsChanged();
}

double OpenMixEngine::sendLevel(const QString &key, int bus) const
{
	Input *in = inputByKey(key);
	return in && bus >= 0 && bus < kAudioBuses ? in->sendPct[bus] : 100.0;
}

bool OpenMixEngine::hasSendLevels(const QString &key) const
{
	Input *in = inputByKey(key);
	return in && in->sends;
}

void OpenMixEngine::setSendLevel(const QString &key, int bus, double percent)
{
	Input *in = inputByKey(key);
	if (!in || bus < 0 || bus >= kAudioBuses)
		return;
	percent = std::clamp(percent, 0.0, 100.0);
	if (Undo::recording() && std::fabs(in->sendPct[bus] - percent) > 0.01)
		Undo::push(
			"Send level: " + in->title, [key, bus, was = in->sendPct[bus]]() { ENGINE->setSendLevel(key, bus, was); },
			[key, bus, percent]() { ENGINE->setSendLevel(key, bus, percent); },
			QStringLiteral("send:%1:%2").arg(key).arg(bus));
	in->sendPct[bus] = percent;
	if (in->sends)
		in->sends->setLevel(bus, percentToMul(in->sendPct[bus]));
	emit inputUpdated(key);
}

/* the input's buses: through its sends (each at its own level) or, for inputs that can't, OBS's
 * direct routing */
void OpenMixEngine::applyAudioRouting(Input *in)
{
	if (!in->sends) {
		obs_source_set_audio_mixers(in->source, in->audioBuses);
		return;
	}
	obs_source_set_audio_mixers(in->source, 0);
	for (int b = 0; b < kAudioBuses; b++)
		in->sends->setLevel(b, percentToMul(in->sendPct[b]));
	const std::vector<int> added = in->sends->setRouting(in->audioBuses);
	if (added.empty())
		return;
	const bool busVisible = in->busItem && obs_sceneitem_visible(in->busItem);
	for (int b : added) {
		obs_source_t *s = in->sends->send(b);
		obs_scene_add(in->scene, s);
		if (obs_sceneitem_t *bi = obs_scene_add(m_audioBus, s))
			obs_sceneitem_set_visible(bi, busVisible);
	}
	for (auto &host : m_inputs)
		for (auto &l : host->layers)
			if (l.item && l.inputKey == in->key) {
				refreshLayerSends(host.get());
				break;
			}
}

static std::vector<obs_sceneitem_t *> sendItemsOf(obs_scene_t *scene)
{
	std::vector<obs_sceneitem_t *> items;
	obs_scene_enum_items(
		scene,
		[](obs_scene_t *, obs_sceneitem_t *item, void *p) {
			if (BusSends::isSend(obs_sceneitem_get_source(item))) {
				obs_sceneitem_addref(item);
				static_cast<std::vector<obs_sceneitem_t *> *>(p)->push_back(item);
			}
			return true;
		},
		&items);
	return items; /* each holds a reference: release it */
}

/* a host input's scene carries the sends of the inputs it shows as layers (they are heard
 * with the layer, as before), shown and hidden with the layer */
void OpenMixEngine::refreshLayerSends(Input *host)
{
	if (!host->scene)
		return;
	for (obs_sceneitem_t *item : sendItemsOf(host->scene)) {
		if (!host->sends || !host->sends->owns(obs_sceneitem_get_source(item)))
			obs_sceneitem_remove(item);
		obs_sceneitem_release(item);
	}
	for (auto &l : host->layers) {
		if (!l.item)
			continue;
		Input *src = inputByKey(l.inputKey);
		if (!src || src == host || !src->sends)
			continue;
		for (int b = 0; b < kAudioBuses; b++)
			if (obs_source_t *s = src->sends->send(b))
				if (obs_sceneitem_t *item = obs_scene_add(host->scene, s))
					obs_sceneitem_set_visible(item, l.enabled);
	}
}

void OpenMixEngine::setSendItemsVisible(obs_scene_t *scene, Input *in, bool visible)
{
	for (obs_sceneitem_t *item : sendItemsOf(scene)) {
		if (in->sends->owns(obs_sceneitem_get_source(item)) && obs_sceneitem_visible(item) != visible)
			obs_sceneitem_set_visible(item, visible);
		obs_sceneitem_release(item);
	}
}

float OpenMixEngine::sendGain(const QString &key, int bus) const
{
	Input *in = inputByKey(key);
	if (!in || !in->sends || bus < 0 || bus >= kAudioBuses)
		return 1.0f; /* direct routing: no send level, no bus fader */
	return percentToMul(in->sendPct[bus]) * (m_busMuted[bus] ? 0.0f : percentToMul(m_busPct[bus]));
}
