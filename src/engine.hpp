/*
 * Tallyfox Studio - a live production switcher built on OBS
 * Copyright (C) 2026
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#pragma once

#include <obs.hpp>
#include <QObject>
#include <functional>
#include <memory>
#include "bus-sends.hpp"
#include <QString>
#include <QStringList>
#include <QVector>
#include <QHash>
#include <QSet>
#include <QTimer>
#include <algorithm>
#include <atomic>
#include <cmath>
#include "auto-gain.hpp"
#include "ducking.hpp"
#include "input-trim.hpp"
#include <memory>
#include <vector>

constexpr int kMaxLayers = 10;
constexpr int kTransitionButtons = 4;
constexpr int kDefaultOverlayChannels = 8;
constexpr int kMaxOverlayChannels = 8;
/* audio buses = OBS audio tracks: Master (track 1) + buses A-E (tracks 2-6) */
constexpr int kAudioBuses = 6;
constexpr uint32_t kAllAudioBuses = (1u << kAudioBuses) - 1u;

enum class Tally { Off = 0, Program = 1, Preview = 2 };

/* A layer of an input: another input composited on top, vMix multiview-layer style */
struct InputLayer {
	QString inputKey; /* empty = unused */
	bool enabled = true;
	/* normalized rect in canvas units 0..1 */
	double x = 0.0, y = 0.0, w = 1.0, h = 1.0;
	double cropL = 0, cropT = 0, cropR = 0, cropB = 0; /* pixels */
	obs_sceneitem_t *item = nullptr;                   /* runtime */
};

struct AudioLevels {
	std::atomic<float> peakL{-100.0f};
	std::atomic<float> peakR{-100.0f};
	std::atomic<float> magL{-100.0f};
	std::atomic<float> magR{-100.0f};
	std::atomic<uint64_t> lastNs{0}; /* when OBS last measured it (a source that stops sending
					  * audio stops being measured: see OpenMixEngine's meter timer) */
};

struct Input {
	QString key;   /* stable id (uuid) */
	QString title; /* user-visible name */
	OBSSource source; /* the primary source (camera, NDI, media...) */
	OBSScene scene;   /* composite: source + layers */
	obs_sceneitem_t *mainItem = nullptr;
	/* the input as it looks on its own (zoom and position) without its layers, framed like the
	 * canvas: what a layer of another input shows, as in vMix. Made only while the input has a
	 * zoom or position and is someone's layer; otherwise layers show the plain source */
	OBSScene lookScene;
	obs_sceneitem_t *lookItem = nullptr;
	obs_sceneitem_t *busItem = nullptr; /* item in the audio bus scene */
	InputLayer layers[kMaxLayers];
	bool audioAlwaysOn = false; /* false = audio follows video (AFV) */
	bool overlayAudio = false;  /* heard when on an overlay channel (layers of Program are always heard) */
	bool hideInMixer = false;   /* no strip in the audio mixer (still heard when live) */
	uint32_t audioBuses = 1u;   /* bit 0 = Master, bit 1..5 = buses A..E */
	double sendPct[6] = {100, 100, 100, 100, 100, 100}; /* level to each bus, fader scale */
	std::unique_ptr<BusSends> sends; /* per-bus levels (bus-sends.hpp); null: direct routing */
	bool loop = false;
	/* a clip going live and leaving (vMix's AutoPlay / AutoPause / AutoRestart): play when it
	 * goes live, pause when it leaves, start from the beginning each time. All three on is OBS's
	 * own "restart when activated" (stops when it leaves); otherwise Tallyfox does it, and a clip
	 * resumes where it was paused. Live = on Program, an overlay channel, or a layer of either. */
	bool airPlay = true, airPause = true, airRestart = true;
	bool airManaged() const { return !(airPlay && airPause && airRestart); }
	/* nanny cam (motion.cpp): records a clip whenever it sees motion, like a doorbell camera */
	bool motionRec = false;
	int motionSens = 6;      /* 1 (only big movements) .. 10 (the smallest) */
	int motionAfterSec = 10; /* keeps recording this long after the last motion */
	double zoom = 1.0, panX = 0.0, panY = 0.0; /* -2..2 like vMix */
	obs_volmeter_t *volmeter = nullptr;
	std::shared_ptr<AudioLevels> levels = std::make_shared<AudioLevels>();
	OBSSignal mediaEndedSignal;
	OBSSignal mediaStartedSignal;
	OBSSignal deactivateSignal; /* video files: show frame one again once off air */
	/* automatic gain (auto-gain.cpp) */
	bool autoGain = false;
	float autoGainDb = 0.0f;         /* the gain applied now */
	double autoGainLevel = -100.0;   /* smoothed incoming level (before the gain), dBFS */
	bool autoGainLevelKnown = false;
	std::shared_ptr<AutoGainMeter> autoGainMeter;
	OBSSource autoGainFilter;
	/* ducking (ducking.cpp): Music inputs are turned down while a Voice input talks */
	DuckRole duckRole = DuckRole::Off;
	OBSSource duckFilter;
	/* input gain and channels (input-trim.cpp) */
	float trimDb = 0.0f;            /* 0..+20 dB */
	int chIn = InputTrim::kBoth;    /* channels taken in: bit 0 left, bit 1 right */
	int chOut = InputTrim::kBoth;   /* sides of the stereo output it goes to */
	OBSSource trimFilter;

	obs_source_t *sceneSource() const { return obs_scene_get_source(scene); }
	bool hasOwnLook() const { return std::abs(zoom - 1.0) > 1e-6 || std::abs(panX) > 1e-6 || std::abs(panY) > 1e-6; }
	QString typeId() const { return QString::fromUtf8(obs_source_get_unversioned_id(source)); }
};

struct TransitionSlot {
	QString type = "fade_transition"; /* obs transition type id */
	int durationMs = 500;
	OBSSource source;                 /* private transition source */
	obs_sceneitem_t *item = nullptr;      /* in master scene */
	obs_sceneitem_t *cleanItem = nullptr; /* in clean-feed scene */
};

struct OverlayChannel {
	QString type = "fade_transition";
	int durationMs = 500;
	OBSSource source;
	obs_sceneitem_t *item = nullptr;
	obs_sceneitem_t *ovItem = nullptr; /* in overlays-only scene */
	QString inputKey; /* currently shown input, empty if none */
	QString lastInputKey; /* the last input shown (for OverlayInputNLast) */
	int outGen = 0;       /* a title's out animation is playing before the channel clears */
	/* where the channel sits on the canvas: fullscreen, or a picture-in-picture box
	 * (normalized, top-left origin; the input is fitted inside keeping its aspect) */
	bool pip = false;
	double x = 0.66, y = 0.04, w = 0.30, h = 0.30;
};

/* Named picture-in-picture positions for overlay channels. */
struct OverlayPreset {
	const char *id;
	const char *name;
	double x, y, w, h;
};
extern const OverlayPreset kOverlayPresets[];
extern const int kOverlayPresetCount;

/* A per-output composition: a base feed plus any subset of overlay channels. */
struct CustomMix {
	QString base;      /* "program" | "none" | "input:<key>" | "obs:<uuid>" */
	uint32_t mask = 0; /* bit n = overlay channel n+1 */
	OBSScene scene;
	obs_sceneitem_t *trans[kTransitionButtons + 1] = {};
};

class OpenMixEngine : public QObject {
	Q_OBJECT

public:
	static OpenMixEngine *instance();
	static void destroyInstance();

	/* lifecycle */
	void initialize();                 /* builds master scene etc. */
	void shutdown();                   /* releases all OBS objects */
	/* OBS's canvas changed size: fit inputs, layers, overlays, transitions and the multiview */
	void refitCanvas();
	bool isInitialized() const { return m_initialized; }
	void load(obs_data_t *data);       /* from scene collection */
	void save(obs_data_t *data) const; /* into scene collection */
	void takeOverProgram();            /* make OBS program show our master */

	/* inputs */
	int inputCount() const { return (int)m_inputs.size(); }
	Input *inputAt(int index) const;
	Input *inputByKey(const QString &key) const;
	int indexOf(const QString &key) const;
	Input *resolveInput(const QString &ref) const; /* number, key or title */
	QString addInput(obs_source_t *source, const QString &title = QString(), const QString &key = QString());
	QString createInput(const QString &typeId, const QString &title, obs_data_t *settings = nullptr);
	void removeInput(const QString &key, bool keepSource = false);
	/* swap the input's source for another; key, title, layers, triggers, tile, audio
	 * routing and fader stay. copyFilters: take the old source's filters along. */
	bool replaceInputSource(const QString &key, obs_source_t *source, bool copyFilters);
	void moveInput(const QString &key, int newIndex);
	void renameInput(const QString &key, const QString &title);
	QString duplicateInput(const QString &key);
	/* inputs saved in another project ("inputs" of its Tallyfox data), with new keys */
	QStringList importInputs(obs_data_array_t *inputs, const QSet<QString> &onlyKeys = {});
	/* undo: one input as saved (without uuids), putting one back, and recording an added one */
	void saveInput(const Input *in, obs_data_t *o) const;
	OBSData snapshotInput(const QString &key) const;
	void restoreSnapshot(obs_data_t *snap, int index, const QVector<QPair<QString, int>> &shownIn);
	void recordAdded(const QString &key);

	/* layers */
	void setLayer(const QString &inputKey, int layer, const QString &layerInputKey);
	void setLayerEnabled(const QString &inputKey, int layer, bool enabled);
	void setLayerRect(const QString &inputKey, int layer, double x, double y, double w, double h);
	void setLayerCrop(const QString &inputKey, int layer, double l, double t, double r, double b);
	void setInputZoomPan(const QString &inputKey, double zoom, double panX, double panY);

	/* switching */
	QString previewKey() const { return m_previewKey; }
	void notifyAudioToolsChanged() { emit audioToolsChanged(); }
	QString programKey() const { return m_programKey; }
	void setPreview(const QString &key);
	void cut();                      /* preview -> program, instantly */
	void cutDirect(const QString &key); /* key straight to program */
	void transition(int button);     /* 0..3, uses that button's effect */
	/* settings (e.g. a slide direction) apply to the ad-hoc transition used for this one */
	void transitionWith(const QString &type, int durationMs, obs_data_t *settings = nullptr);
	void quickPlay(const QString &key);
	bool isTransitioning() const;
	void setTBar(double position); /* 0..1 manual transition */
	double tBar() const { return m_tbar; }

	TransitionSlot &transitionSlot(int i) { return m_transitions[i]; }
	void setTransitionEffect(int button, const QString &type);
	void setTransitionDuration(int button, int ms);
	void openTransitionProperties(int button);

	/* overlays */
	int overlayChannelCount() const { return m_overlayCount; }
	void setOverlayChannelCount(int count);
	OverlayChannel &overlay(int ch) { return m_overlays[ch]; }
	void overlayIn(int ch, const QString &key);
	void overlayOut(int ch);
	void overlayToggle(int ch, const QString &key);
	void overlayAllOff();
	void setOverlayEffect(int ch, const QString &type, int durationMs);
	/* pip=false puts the channel back to fullscreen; the rect is kept for next time */
	void setOverlayPosition(int ch, bool pip, double x, double y, double w, double h);
	void setOverlayFullscreen(int ch) { setOverlayPosition(ch, false, m_overlays[ch].x, m_overlays[ch].y, m_overlays[ch].w, m_overlays[ch].h); }
	/* preset id (e.g. "TopRight") or "x,y,w,h" in percent / 0..1; "Fullscreen" too */
	bool setOverlayPositionByName(int ch, const QString &value);

	/* fade to black */
	void fadeToBlack(int durationMs = -1);
	bool isFadedToBlack() const { return m_ftb; }

	/* audio */
	void setAudioAlwaysOn(const QString &key, bool on);
	/* automatic gain (Settings -> Audio sets the target level) */
	void setAutoGain(const QString &key, bool on);
	bool autoGain(const QString &key) const;
	float autoGainDb(const QString &key) const;
	/* input gain (0..+20 dB, before the input's filters) and channels in / out */
	void setInputTrim(const QString &key, double db);
	void setInputChannels(const QString &key, int in, int out);
	/* ducking: each input is Off, Music (turned down) or Voice (turns the music down) */
	void setDuckRole(const QString &key, DuckRole role);
	DuckRole duckRole(const QString &key) const;
	float duckDb(const QString &key) const; /* how far a Music input is turned down now */
	bool duckingEnabled() const { return m_duckingEnabled; }
	void setDuckingEnabled(bool on);
	bool voiceTalking() const { return m_voiceTalking; } /* a Voice input is talking now */
	void setVolume(const QString &key, double percent);
	void fadeVolume(const QString &key, double percent, int ms);
	void setMuted(const QString &key, bool muted);
	double volumePercent(const QString &key) const;
	bool isMuted(const QString &key) const;
	std::shared_ptr<AudioLevels> masterLevels() const { return m_busLevels[0]; }
	std::shared_ptr<AudioLevels> busLevels(int bus) const { return m_busLevels[std::clamp(bus, 0, kAudioBuses - 1)]; }
	void setAudioBuses(const QString &key, uint32_t mask);
	void setAudioBus(const QString &key, int bus, bool on);
	/* bus faders (0-100, the input fader's scale) and mutes; bus 0 = Master */
	double busVolume(int bus) const;
	void setBusVolume(int bus, double percent);
	void fadeBusVolume(int bus, double percent, int ms);
	bool busMuted(int bus) const;
	void setBusMuted(int bus, bool muted);
	/* an input's level to one bus (0-100, 100 = as the input fader) */
	double sendLevel(const QString &key, int bus) const;
	void setSendLevel(const QString &key, int bus, double percent);
	bool hasSendLevels(const QString &key) const; /* false: this input can't (scene, Program...) */
	float sendGain(const QString &key, int bus) const; /* send level x bus fader, as a multiplier */
	static QString busName(int bus);            /* 0 -> "M", 1 -> "A" ... */
	static QString busLongName(int bus);        /* "Master", "Bus A" ... */
	static int busIndex(const QString &name);   /* "M"/"Master"/"A".."E"/"1".."6" -> 0..5, -1 if invalid */
	static QString busMaskString(uint32_t mask); /* "M,A" */

	/* media */
	void mediaPlay(const QString &key);
	void mediaPause(const QString &key);
	void mediaPlayPause(const QString &key);
	void mediaRestart(const QString &key);
	void showFirstFrame(const QString &key);
	/* before a take: video files that restart when they go live are put back on frame one.
	 * A clip rolled or scrubbed in Preview needs a moment to re-cue: then the take is run
	 * again by `retake` ~60 ms later and this returns true (the caller stops there). */
	/* lane: kProgramLane for Program, else the overlay channel. One take per lane can wait. */
	static constexpr int kProgramLane = -1;
	bool cueMediaForTake(obs_source_t *dest, const std::function<void()> &retake = {}, int lane = kProgramLane);
	void mediaStop(const QString &key);
	void mediaSetLoop(const QString &key, bool loop);
	void mediaSeek(const QString &key, int64_t ms);
	void mediaNext(const QString &key);
	void mediaPrevious(const QString &key);

	/* tally */
	Tally tallyOf(const QString &key) const;
	bool isOnOverlay(const QString &key) const;
	/* the input's audio is going out right now: not muted, and always on or live (program,
	 * an overlay, or a layer of either) */
	bool isAudible(const QString &key) const;
	void setOverlayAudio(const QString &key, bool on);
	/* what a video does when it goes live and leaves (Input::airPlay...) */
	void setAirPlayback(const QString &key, bool play, bool pause, bool restart);
	/* a video whose file was just (re)opened off air: pause it once it starts, as vMix shows a
	 * clip that isn't live paused */
	void noteOperatorPlay(const QString &key); /* played off air on purpose: not held paused */
	bool isLive(const QString &key) const { return liveNow().contains(key); }
	void setHideInMixer(const QString &key, bool hide);

	/* sources used by external outputs & multiview */
	obs_source_t *masterSource() const { return obs_scene_get_source(m_master); }
	/* opaque black at the canvas size (Fade to Black, and what outputs show where nothing is) */
	obs_source_t *blackSource() const { return m_black; }
	obs_source_t *cleanSource() const { return obs_scene_get_source(m_clean); }
	obs_source_t *multiviewSource() const { return obs_scene_get_source(m_multiview); }
	obs_source_t *overlaysSource() const { return obs_scene_get_source(m_overlayOnly); }
	obs_source_t *previewSource() const;

	/* per-output mixes with a chosen set of overlay channels (owned by the engine, keyed by output id) */
	obs_source_t *customMix(const QString &id, const QString &base, uint32_t mask);
	void releaseCustomMix(const QString &id);
	uint32_t allOverlaysMask() const { return (1u << m_overlayCount) - 1u; }

	/* dynamic variables (usable by triggers/conditions) */
	QString variable(const QString &name) const { return m_variables.value(name); }
	void setVariable(const QString &name, const QString &value);
	const QHash<QString, QString> &variables() const { return m_variables; }

	/* misc settings */
	int ftbDurationMs() const { return m_ftbDurationMs; }
	void setFtbDuration(int ms) { m_ftbDurationMs = ms; }
	bool tbarActive() const { return m_tbarActive; }

	/* transition types available on this system */
	static QVector<QPair<QString, QString>> availableTransitions();
	static QString transitionDisplayName(const QString &type);

signals:
	void inputsChanged();
	/* just before an input is removed (still there): anything it owns (a call's return feed,
	 * a replay buffer) is cleaned up here. keepSource: its source lives on in another input */
	void inputAboutToBeRemoved(const QString &key, bool keepSource);
	void inputDuplicated(const QString &fromKey, const QString &newKey);
	void inputSourceReplaced(const QString &key);
	void inputUpdated(const QString &key);
	void busLevelsChanged();
	void tallyChanged();
	void mixerHiddenChanged();
	void audioToolsChanged(); /* an input's EQ/compressor/gate... turned on or off */
	void duckingChanged();    /* ducking turned on/off, or the music went down / came back */
	void transitionStarted(const QString &newProgram, const QString &oldProgram);
	void overlayChanged(int channel, const QString &inputKey, bool in);
	void ftbChanged(bool on);
	void tbarChanged(double pos);
	void transitionSettingsChanged();
	void mediaEnded(const QString &key);
	void mediaStarted(const QString &key);
	/* a video with its own going-live settings went live or left (Input::airManaged) */
	void airLiveChanged(const QString &key, bool live);
	void stateLoaded();
	void variableChanged(const QString &name, const QString &value);

private:
	void applyAirPlayback();
	void holdOffAir(const QString &key, int tries = 0); /* tries: re-checks while it opens */
	QSet<QString> liveNow() const;
	QSet<QString> m_airLive;    /* managed clips live at the last check */
	QSet<QString> m_airLeaving; /* left while a transition still showed them: pause at its end */
	QSet<QString> m_airOperator; /* played off air by an operator: left playing */
	QTimer *m_airTimer = nullptr;
	OpenMixEngine();
	~OpenMixEngine() override;

	void buildMaster();
	void rebuildTransitionSource(int i);
	void rebuildOverlaySource(int ch);
	void applyOverlayTransform(obs_sceneitem_t *item, int ch);
	void showTransitionSlot(int i);
	void startTransition(int slot, const QString &type, int durationMs, obs_source_t *dest);
	void applyLayer(Input *in, int layer);
	QStringList restoreInputs(obs_data_array_t *inputs, bool asNew, const QSet<QString> &onlyKeys);
	void applyMainTransform(Input *in);
	void placeMain(Input *in, obs_sceneitem_t *item);
	obs_source_t *layerSourceOf(Input *src);
	void applyLayerCrop(const InputLayer &l, obs_source_t *shown, Input *src);
	void refreshAudioBus();
	void keepMediaPlace(const QString &key, int64_t at, bool paused, bool joined, qint64 t0, int tries);
	void attachInputRuntime(Input *in);
	void detachInputRuntime(Input *in);
	void removeLayersReferencing(const QString &key);
	void rebuildMultiview();
	void updateMultiviewLabels();
	void swapAfterTransition(const QString &newProgram);
	void canvasSize(uint32_t &cx, uint32_t &cy) const;
	void populateCustomMix(CustomMix &mix);
	void rebuildCustomMixes();
	obs_source_t *createPrivateTransition(const QString &type, const char *name);

	bool m_initialized = false;
	std::vector<std::unique_ptr<Input>> m_inputs;
	QString m_previewKey, m_programKey;
	double m_busPct[6] = {100, 100, 100, 100, 100, 100};
	bool m_busMuted[6] = {};
	QTimer *m_busFade[6] = {};
	void applyBusGain(int bus);
	void applyAudioRouting(Input *in);
	void refreshLayerSends(Input *host);
	void setSendItemsVisible(obs_scene_t *scene, Input *in, bool visible);
	bool m_cueRetake = false; /* running a take that already waited for its clips */
	/* per lane, the take waiting for its clips: a newer take on the lane replaces it (or, if it
	 * need not wait, cancels it), so the last command wins */
	QHash<int, QPair<quint64, std::function<void()>>> m_pendingTakes;
	quint64 m_takeSerial = 0;

	OBSScene m_master;    /* public "Tallyfox Program" scene */
	OBSScene m_clean;     /* program without overlays */
	OBSScene m_empty;     /* nothing */
	OBSScene m_audioBus;  /* always-on audio inputs */
	OBSScene m_multiview; /* multiview composition */
	OBSScene m_overlayOnly; /* overlay channels only, transparent elsewhere */
	OBSSource m_black;
	OBSSource m_ftbTransition;
	obs_sceneitem_t *m_ftbItem = nullptr;
	obs_sceneitem_t *m_ftbCleanItem = nullptr;
	obs_sceneitem_t *m_busItem = nullptr;
	bool m_ftb = false;
	int m_ftbDurationMs = 1000;

	TransitionSlot m_transitions[kTransitionButtons + 1]; /* [4] = ad-hoc slot */
	int m_activeSlot = 0;
	OverlayChannel m_overlays[kMaxOverlayChannels];
	int m_overlayCount = kDefaultOverlayChannels;

	double m_tbar = 0.0;
	bool m_tbarActive = false;
	QString m_tbarDest;

	std::vector<OBSSource> m_mvLabels;
	std::shared_ptr<AudioLevels> m_busLevels[kAudioBuses] = {
		std::make_shared<AudioLevels>(), std::make_shared<AudioLevels>(), std::make_shared<AudioLevels>(),
		std::make_shared<AudioLevels>(), std::make_shared<AudioLevels>(), std::make_shared<AudioLevels>()};
	QHash<QString, QString> m_variables;
	QHash<QString, QTimer *> m_volumeFades;
	QTimer m_mvTimer;
	QTimer m_autoGainTimer;
	QTimer m_duckTimer;
	bool m_duckingEnabled = true;
	bool m_voiceTalking = false;
	uint64_t m_lastTalkNs = 0;
	bool m_ducked = false;
	void duckStep();
	void updateDuckTimer();
	QHash<QString, CustomMix> m_mixes;
	static void masterAudioCallback(void *param, size_t mix_idx, struct audio_data *data);
};

#define ENGINE (OpenMixEngine::instance())
