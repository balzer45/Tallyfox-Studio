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
 *   replay   - instant replay buffer: the last seconds of a picture in memory, saved on demand
 *
 * Each output gets its own obs_view, so every output can carry a different
 * feed. The only limit is the number of physical ports and GPU/CPU headroom.
 */
#pragma once

#include <obs.hpp>
#include <util/platform.h>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <vector>
#include <memory>

class QWidget;
class QScreen;

/* the GPU mix an output (and its recorder) renders from; destroyed with the last user */
class InputAudioTap;
class DeviceAudioOut;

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
	/* display kind: its sound on a device of its own ("audio_device"), the screen format it
	 * switched to ("screen_mode") and whether its screen is disconnected right now */
	std::unique_ptr<DeviceAudioOut> deviceAudio;
	QString soundNote;  /* why there is no sound now, "" when it plays or none was asked for */
	qint64 soundCheckMs = 0;
	QString soundLagNote; /* the sound plays noticeably late (OBS delivers unevenly) */
	qint64 soundStatsMs = 0; /* debug mode: last logged how the sound keeps up */
	QString modeScreen; /* the screen whose format it holds (ScreenMode::acquire) */
	QString modeNote;   /* the screen format couldn't be set, or only nearly */
	bool screenGone = false;
	ExternalOutput();
	~ExternalOutput();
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
	QString recPath;          /* the file being recorded (recorder outputs too) */
	QString renameTo;         /* a new name for that file, given while it records: applied when it ends */
	qint64 recStartMs = 0;
	QString recError;
	/* a recording that stopped by itself restarts into a new file (see recoverRecording) */
	bool recRecoverPending = false;  /* this output's recorder */
	bool mainRecoverPending = false; /* a "record" output itself */
	std::vector<qint64> recRecoveries; /* when it recovered lately: gives up after too many */
	qint64 recFreeBytes = -1;          /* free space where it records (-1 = unknown) */
	/* watchdog: the file must keep growing while OBS keeps handing the recorder data */
	qint64 recWatchFileSize = -1;
	uint64_t recWatchOutBytes = 0;
	qint64 recWatchSinceMs = 0;
	QString diskWarning() const;       /* "only 3.2 GB free" when the disk is nearly full */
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

	/* the external outputs (SDI, display, NDI, stream...): recorders are not among them
	 * (see recorders()), so numbers are the ones shown in the External Outputs list */
	int count() const;
	ExternalOutput *at(int i);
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
	/* outputs that hold OBS's video (running, recording, keeping a mix, or still stopping):
	 * OBS's video settings can only change while this is empty. Instant replay buffers are
	 * listed in replays instead: pauseReplays() can let go of them for the change. */
	QStringList videoUsers(QStringList *replays = nullptr) const;
	/* stops every running replay buffer and releases it now; returns their ids */
	QStringList pauseReplays();
	void resumeReplays(const QStringList &ids);
	bool isReconnecting(const QString &id);

	/* recording of each output (its own mix, encoder and audio buses) */
	bool startRecording(const QString &id);
	void stopRecording(const QString &id);
	bool isRecording(const QString &id);
	QString recordingStatusText(const QString &id);
	/* every output ticked "Include in MultiCorder", the input recordings and the extra
	 * recordings ticked */
	void startMultiCorder();
	void stopMultiCorder();
	bool multiCorderActive();

	/* The Record button: like MultiCorder, but for one output - the one chosen in its
	 * settings (right-click), recorded through that output's own recording. "obs" = OBS's
	 * own recording (Program, OBS's settings). Saved with the project. */
	static constexpr const char *kRecordObs = "obs";
	QString recordTarget() const { return m_recordTarget; }
	void setRecordTarget(const QString &target);
	/* the target, choosing one when none is set (or its output was deleted): a Program
	 * recorder output if there is one, otherwise a new one */
	QString resolveRecordTarget(bool create);
	bool recordButtonActive();
	bool startRecordButton(QString *error = nullptr);
	void stopRecordButton();
	QString recordButtonFile(); /* the file the Record button is writing now */
	/* why a recording isn't running as it should (cut off and being restarted, or stopped by
	 * itself): "" when all is well. Starting it again clears it. */
	QString recordingProblem(const QString &id);
	QString recordButtonProblem();
	/* a new name (no folder, no extension) for the file the Record button is recording, given
	 * while it records and applied the moment the file is finished. "" = keep the name. */
	bool setRecordButtonName(const QString &name);
	QString recordButtonName();
	void obsRecordingEvent(bool started); /* OBS's own recording started / stopped */
	QString multiCorderProblem();
	QString recordTargetLabel(); /* "Program recording", "OBS recording"...*/
	/* the same as an id for remote controls: "program", "clean", "input:<key>", "obs", "output:<id>"… */
	QString recordTargetFeed();
	/* Recorders ("record" kind) are not external outputs: each has a role.
	 *   "button"  the Record button's recorder (its feed is what Record records)
	 *   "iso"     an input's own recording in MultiCorder (its picture and isolated audio)
	 *   "iso_settings"  never runs: holds the settings every input recording uses
	 *   "extra"   another recording in MultiCorder (Clean, Multiview...)
	 *   "motion"  a nanny cam's clips, started when it sees motion (never part of MultiCorder) */
	static QString recorderRole(const ExternalOutput *o);
	std::vector<ExternalOutput *> recorders(const QString &role);
	QString recordButtonRecorder(bool create); /* its id ("" when none and !create) */
	ExternalOutput *isoRecorderFor(const QString &inputKey);
	/* "motion": a nanny cam's clips (motion.cpp), recorded with the input recordings' settings */
	ExternalOutput *motionRecorderFor(const QString &inputKey, bool create);
	void removeMotionRecorder(const QString &inputKey);
	void setInputIso(const QString &inputKey, bool on);
	QString isoSettingsId(); /* created when first needed */
	QString addExtraRecording(const QString &feed, const QString &name);
	/* MultiCorder: every item is a recorder using its one set of file and quality settings
	 * (the "iso_settings" recorder): inputs ("iso"), pictures and outputs ("extra", feed
	 * "program", "clean"... or "output:<id>"). For an external output, "in MultiCorder" means
	 * its output:<id> recorder is ticked. */
	bool inMultiCorder(const ExternalOutput *o) const;
	void setInMultiCorder(const QString &id, bool on);
	ExternalOutput *multiRecorderFor(const QString &feed) const; /* the extra recorder for a feed */
	bool feedInMultiCorder(const QString &feed) const;
	void setFeedInMultiCorder(const QString &feed, const QString &name, bool on);
	/* gives every MultiCorder recorder that isn't recording the shared settings now */
	void syncMultiRecorders();
	static bool supportsAudio(const QString &kind);
	/* the output sends sound now / when started (a display output only with a sound device) */
	static bool carriesAudio(const ExternalOutput *o);
	uint32_t busesInUse() const; /* buses whose audio an output carries (bit 0 = Master) */
	/* the input whose audio an output carries alone, or "" for a bus */
	static QString audioInputKey(const ExternalOutput *o);
	static QString audioLabel(const ExternalOutput *o); /* "Bus A", "Input 3: Mic" ... */
	/* External (SDI / HDMI / display / NDI) and the Stream button's internet outputs
	 * (RTMP / SRT / RIST / custom FFmpeg URL) are two groups: the External button, its
	 * dialog and StartExternal… handle the first, the Stream button the second */
	enum class Group { External, Stream, All };
	static bool isStreamKind(const QString &kind) { return kind == "stream" || kind == "ffmpeg"; }
	static bool inGroup(const ExternalOutput *o, Group g);
	void startAll(Group g = Group::External);
	void stopAll(Group g = Group::External);
	bool anyActive(Group g = Group::External);

	/* The Stream button: starts every stream output ticked "Start with the Stream button"
	 * and (when ticked) OBS's own stream (OBS Settings → Stream); stops them all. */
	bool streamButtonActive();
	bool startStreamButton(QString *error = nullptr);
	void stopStreamButton();
	static bool withStreamButton(const ExternalOutput *o);
	void setWithStreamButton(const QString &id, bool on);
	bool streamUsesObs() const { return m_streamUsesObs; }
	void setStreamUsesObs(bool on);
	/* call when OBS's own stream starts or stops: emits streamingChanged on a change */
	void checkStreaming();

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

	/* recording file names. The "target" setting is a template: {name} {date} {time};
	 * empty = the default name in the default folder, a folder = the default name in it.
	 * With "number" set, a number at the end of the name counts up after each recording. */
	static constexpr const char *kDefaultFileName = "{name} - {date} - {time}";
	static QString defaultRecordFolder();
	static QString defaultRecordTarget();
	/* the file the next recording with these settings would write */
	static QString previewTarget(obs_data_t *s, const QString &name);

	/* instant replay buffers ("replay" kind) */
	bool saveReplay(const QString &id); /* write the buffer to a file: replaySaved follows */
	static QString replayFolder();

signals:
	void streamingChanged(bool on); /* the Stream button went live / stopped */
	void replaySaved(const QString &id, const QString &path);
	void outputsChanged();
	void outputStateChanged(const QString &id);
	void recordingRenamed(const QString &from, const QString &to);

private:
	QString m_recordTarget;
	QString m_obsRenameTo; /* setRecordButtonName for OBS's own recording */
	bool renameFinished(QString &path, const QString &name);
	void renameObsRecording(QString path, const QString &name, int tries);
	bool m_streamUsesObs = true;
	bool m_streamWasActive = false;
	void syncIsoRecorder(ExternalOutput *o); /* name and settings from the input and iso_settings */
	void syncExtraRecorder(ExternalOutput *o); /* settings from iso_settings, audio from its output */
	void migrateRecorders();
	ExternalOutputManager();
	OBSSource sourceFor(ExternalOutput *o);
	bool needsBacking(const ExternalOutput *o);
	static void setViewFeed(MixView *mix, bool backed, obs_source_t *feed);
	bool startDisplay(ExternalOutput *o);
	QScreen *displayScreen(const ExternalOutput *o) const;
	void startDisplaySound(ExternalOutput *o);
	void applyScreenMode(ExternalOutput *o, QScreen *screen);
	void releaseScreenMode(ExternalOutput *o);
	void followScreens(); /* screens added / removed / changed: display outputs follow theirs */
	void checkDisplaySound(qint64 now);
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
		    std::shared_ptr<MixView> mix, bool stopIt = true, std::shared_ptr<InputAudioTap> tap = nullptr,
		    const QString &recordedPath = QString(), const QString &renameTo = QString());
	void pollStats();
	struct RecordTarget {
		QString path;
		QString nextTemplate; /* numbering: the file name to use after this one */
		qint64 number = -1;
	};
	static RecordTarget nextTarget(obs_data_t *s, const QString &name, bool isFile);
	static void commitTarget(obs_data_t *s, const RecordTarget &t);
	void recoverRecording(ExternalOutput *o, bool isRec, const QString &why, bool stillRunning = false);
	void watchRecordings(qint64 now);
	static void outputStopped(void *data, calldata_t *cd);
	static void replaySavedSignal(void *data, calldata_t *cd);

	struct Retiring {
		OBSOutput output;
		std::vector<OBSEncoder> encoders;
		OBSService service;
		std::shared_ptr<MixView> mix; /* keeps the mix alive until the output has drained */
		std::shared_ptr<InputAudioTap> tap; /* likewise its input audio */
		qint64 deadline = 0;          /* force-stop after this */
		qint64 notBefore = 0;         /* never release sooner: output threads may still be finishing */
		bool mayStop = true;          /* false: it stopped by itself, never stop it again */
		bool wasActive = false;       /* running when it was let go of (stopped then, if mayStop) */
		QString recordedPath;         /* a recorder's file: removed if not one frame reached it */
		QString renameTo;             /* new name for that file, once it is finished */
		int renameTries = 0;
		bool lateNoted = false;       /* logged that it is taking long to finish its file */
		int hungPid = 0;              /* its recorder process, as last looked at (OBS before 31) */
		unsigned long long hungCpu = 0;
	};
	void finishRetiring(Retiring &r, bool force);
	static bool rescueHungWriter(Retiring &r);

	std::vector<std::unique_ptr<ExternalOutput>> m_outputs;
	/* shared renders and encoders, alive while an output or recorder uses them */
	QHash<QString, std::weak_ptr<MixView>> m_mixPool;
	QHash<QString, OBSWeakEncoder> m_encoderPool;
	OBSEncoder pooledEncoder(const QString &key);
	std::vector<Retiring> m_retiring;
	qint64 m_lastDiskCheckMs = 0;
	QTimer m_statsTimer;
	/* while any output runs: no display or system sleep, and no App Nap on macOS */
	void keepAwake(bool on);
	os_inhibit_t *m_sleepInhibit = nullptr;
	os_performance_token_t *m_perfToken = nullptr;
	bool m_keepingAwake = false;
	qint64 m_lastAwakeNudgeMs = 0;
};

#define OUTPUTS (ExternalOutputManager::instance())

/* a recording's running time, HH:mm:ss (and past 24 hours too, as 25:03:10) */
inline QString elapsedText(qint64 ms)
{
	const qint64 s = ms > 0 ? ms / 1000 : 0;
	return QStringLiteral("%1:%2:%3")
		.arg(s / 3600, 2, 10, QLatin1Char('0'))
		.arg((s / 60) % 60, 2, 10, QLatin1Char('0'))
		.arg(s % 60, 2, 10, QLatin1Char('0'));
}
