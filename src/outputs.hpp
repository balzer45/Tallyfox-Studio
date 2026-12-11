/*
 * Tallyfox Studio - external outputs
 *
 * Any number of outputs, each with its own feed and its own choice of
 * overlay channels:
 *   decklink - SDI / HDMI out of Blackmagic DeckLink, UltraStudio, Intensity
 *   display  - full-screen on any display the computer drives (HDMI, DisplayPort,
 *              USB-C, projector)
 *   ndi      - NDI sender (DistroAV plugin)
 *   stream   - RTMP / RTMPS / SRT / RIST, encoded by OBS's own encoders
 *              (hardware VideoToolbox / NVENC / QSV / AMF, or x264), CBR etc.
 *   record   - ISO recording with the same encoders (mkv / mov / mp4 / ts)
 *   ffmpeg   - legacy raw FFmpeg output (custom container / URL)
 *
 * Each output gets its own obs_view, so every output can carry a different
 * feed. The only limit is the number of physical ports and GPU/CPU headroom.
 */
#pragma once

#include <obs.hpp>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <vector>
#include <memory>

class QWidget;

/* the GPU mix an output (and its recorder) renders from; destroyed with the last user */
class InputAudioTap;

/* Outputs (and recorders) showing the same picture share one MixView: the picture is
 * rendered, converted and read back once however many outputs use it. key = the picture
 * ("program|255", "input:<key>|0", ... or "own:<output id>" for an output with its own). */
struct MixView {
	QString key;
	obs_view_t *view = nullptr;
	video_t *video = nullptr;
	MixView() = default;
	MixView(const MixView &) = delete;
	MixView &operator=(const MixView &) = delete;
	~MixView();
};

struct ExternalOutput {
	QString id;
	QString name;
	QString kind = "decklink"; /* decklink | display | ndi | stream | record | ffmpeg */
	/* "program" | "clean" | "preview" | "multiview" | "overlays" | "input:<key>" | "obs:<uuid>" */
	QString feed = "program";
	/* overlay channels shown on this output, bit n = channel n+1; -1 = the feed's default
	 * (all for Program / Overlays-only, none for Clean / Preview / inputs / OBS sources) */
	int overlayMask = -1;
	/* output / encoder settings. Audio: "audio_bus" (0 = Master, 1-5 = A-E) for single-track
	 * outputs, "audio_buses" (mask) for recorders. "audio_input" (an input key) instead takes
	 * only that input's audio, with "audio_input_follow" applying its fader and mute.
	 * "rec" holds this output's own recorder. */
	OBSData settings;
	bool autoStart = false;

	/* runtime: shared mix */
	std::shared_ptr<MixView> mix;
	/* runtime: the output itself */
	OBSOutput output;
	OBSEncoder videoEncoder;
	std::vector<OBSEncoder> audioEncoders;
	std::shared_ptr<InputAudioTap> audioTap; /* "audio_input": that input's audio on its own */
	QString mixMinusOf; /* call return feed: the guest left out of audioTap's private mix */
	OBSService service;
	QPointer<QWidget> window; /* display kind */
	QString lastError;
	uint64_t lastBytes = 0;
	qint64 lastStatsMs = 0;
	qint64 srtRoundStartMs = 0; /* SRT listener: when its current wait for a receiver began */
	/* SRT listener: a stopped instance can hold the port for up to one listen round,
	 * so a restart waits until then (settings changes, quick Stop/Start) */
	qint64 srtPortFreeAtMs = 0;
	bool srtStartPending = false;
	double kbps = 0.0;
	/* runtime: this output's recorder */
	OBSOutput recOutput;
	OBSEncoder recVideoEncoder;
	std::vector<OBSEncoder> recAudioEncoders;
	QString recPath;
	QString recError;
	uint64_t recLastBytes = 0;
	qint64 recLastStatsMs = 0;
	double recKbps = 0.0;

	obs_view_t *view() const { return mix ? mix->view : nullptr; }
	video_t *video() const { return mix ? mix->video : nullptr; }
	obs_data_t *rec() const; /* "rec" settings object (borrowed) */
};

class ExternalOutputManager : public QObject {
	Q_OBJECT
public:
	static ExternalOutputManager *instance();
	static void destroyInstance();

	int count() const { return (int)m_outputs.size(); }
	ExternalOutput *at(int i) { return (i >= 0 && i < count()) ? m_outputs[i].get() : nullptr; }
	ExternalOutput *byId(const QString &id);
	ExternalOutput *resolve(const QString &ref); /* number (1-based), id or name */

	QString add(const QString &kind, const QString &name);
	void remove(const QString &id);
	void setFeed(const QString &id, const QString &feed);
	void setOverlayMask(const QString &id, int mask);
	void applySettings(const QString &id); /* restart if running */

	bool start(const QString &id);
	void stop(const QString &id);
	bool isActive(const QString &id);
	bool isReconnecting(const QString &id);

	/* recording of each output (its own mix, encoder and audio buses) */
	bool startRecording(const QString &id);
	void stopRecording(const QString &id);
	bool isRecording(const QString &id);
	QString recordingStatusText(const QString &id);
	void startMultiCorder(); /* every output ticked "Include in MultiCorder" */
	void stopMultiCorder();
	bool multiCorderActive();
	static bool supportsAudio(const QString &kind);
	uint32_t busesInUse() const; /* buses whose audio an output carries (bit 0 = Master) */
	/* the input whose audio an output carries alone, or "" for a bus */
	static QString audioInputKey(const ExternalOutput *o);
	static QString audioLabel(const ExternalOutput *o); /* "Bus A", "Input 3: Mic" ... */
	void startAll();
	void stopAll();
	bool anyActive();

	/* call when preview changes / inputs removed */
	void refreshFeeds();

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void shutdown();

	/* The picture for a feed: program, clean, preview, overlays, overlay:<n>, multiview,
	 * input:<key>, obs:<uuid> or output:<id> (what that output carries), with an overlay
	 * mask (-1 = the feed's default). mixId names the private mix used when one is needed;
	 * release it with ENGINE->releaseCustomMix(mixId). */
	OBSSource resolveFeed(const QString &mixId, const QString &feed, int overlayMask);

	/* overlay mask actually in effect for an output (resolves -1) */
	uint32_t effectiveOverlayMask(const ExternalOutput *o) const;
	static uint32_t defaultOverlayMask(const QString &feed);
	static bool feedSupportsOverlays(const QString &feed);

	QString statusText(const QString &id);
	static bool isSrtListener(const ExternalOutput *o);
	void rearmSrtListener(const QString &id, OBSWeakOutput which, int attempt);
	static QString kindLabel(const QString &kind);
	static QString describe(const ExternalOutput *o);

	static bool decklinkAvailable();
	static bool ndiAvailable();
	static bool ffmpegAvailable();
	static bool outputTypeExists(const char *id);
	static QString feedLabel(const QString &feed);

	/* encoder helpers (shared with the settings dialog) */
	static QString defaultVideoEncoder();
	static QString defaultAudioEncoder();
	static QString composeStreamUrl(obs_data_t *settings, QString *keyOut = nullptr);
	static void applyStreamDefaults(obs_data_t *s);
	static void ensureRecDefaults(ExternalOutput *o);

signals:
	void outputsChanged();
	void outputStateChanged(const QString &id);

private:
	ExternalOutputManager();
	OBSSource sourceFor(ExternalOutput *o);
	bool startDisplay(ExternalOutput *o);
	bool ensureMix(ExternalOutput *o, QString &error);
	/* the picture an output shows, as a sharing key (see MixView) */
	QString mixKey(const ExternalOutput *o);
	void canonicalFeed(const QString &feedIn, int overlayMaskIn, QString &feed, uint32_t &mask);
	bool mixShared(const ExternalOutput *o) const;
	bool pictureInUse(const QString &key, const ExternalOutput *except);
	void restartOnNewMix(const QString &id);
	void releaseMixIfIdle(ExternalOutput *o);
	OBSEncoder createVideoEncoder(ExternalOutput *o, obs_data_t *s, const QString &suffix, QString &error);
	bool createAudioEncoders(ExternalOutput *o, obs_data_t *s, uint32_t buses, const QString &suffix,
				 std::vector<OBSEncoder> &out, QString &error, InputAudioTap *tap = nullptr);
	/* stopIt = false when the output already stopped by itself (stopping it again can crash muxers) */
	void teardownMain(ExternalOutput *o, bool graceful, bool stopIt = true);
	void teardownRec(ExternalOutput *o, bool graceful, bool stopIt = true);
	void teardown(ExternalOutput *o, bool graceful = false); /* both */
	void fail(ExternalOutput *o, const QString &error);
	void failRec(ExternalOutput *o, const QString &error);
	void retire(OBSOutput &output, std::vector<OBSEncoder> encoders, OBSService service, bool graceful,
		    std::shared_ptr<MixView> mix, bool stopIt = true, std::shared_ptr<InputAudioTap> tap = nullptr);
	void pollStats();
	static void outputStopped(void *data, calldata_t *cd);

	struct Retiring {
		OBSOutput output;
		std::vector<OBSEncoder> encoders;
		OBSService service;
		std::shared_ptr<MixView> mix; /* keeps the mix alive until the output has drained */
		std::shared_ptr<InputAudioTap> tap; /* likewise its input audio */
		qint64 deadline = 0;          /* force-stop after this */
		qint64 notBefore = 0;         /* never release sooner: output threads may still be finishing */
		bool mayStop = true;          /* false: it stopped by itself, never stop it again */
	};
	void finishRetiring(Retiring &r, bool force);

	std::vector<std::unique_ptr<ExternalOutput>> m_outputs;
	/* shared renders and encoders, alive while an output or recorder uses them */
	QHash<QString, std::weak_ptr<MixView>> m_mixPool;
	QHash<QString, OBSWeakEncoder> m_encoderPool;
	OBSEncoder pooledEncoder(const QString &key);
	std::vector<Retiring> m_retiring;
	QTimer m_statsTimer;
};

#define OUTPUTS (ExternalOutputManager::instance())
