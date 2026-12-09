/*
 * OpenMix Studio - external outputs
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
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <vector>
#include <memory>

class QWidget;

struct ExternalOutput {
	QString id;
	QString name;
	QString kind = "decklink"; /* decklink | display | ndi | stream | record | ffmpeg */
	/* "program" | "clean" | "preview" | "multiview" | "overlays" | "input:<key>" | "obs:<uuid>" */
	QString feed = "program";
	/* overlay channels shown on this output, bit n = channel n+1; -1 = the feed's default
	 * (all for Program / Overlays-only, none for Clean / Preview / inputs / OBS sources) */
	int overlayMask = -1;
	OBSData settings; /* output / encoder settings */
	bool autoStart = false;

	/* runtime */
	obs_view_t *view = nullptr;
	video_t *video = nullptr;
	OBSOutput output;
	OBSEncoder videoEncoder;
	OBSEncoder audioEncoder;
	OBSService service;
	QPointer<QWidget> window; /* display kind */
	QString lastError;
	uint64_t lastBytes = 0;
	qint64 lastStatsMs = 0;
	double kbps = 0.0;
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
	void startAll();
	void stopAll();
	bool anyActive();

	/* call when preview changes / inputs removed */
	void refreshFeeds();

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void shutdown();

	/* overlay mask actually in effect for an output (resolves -1) */
	uint32_t effectiveOverlayMask(const ExternalOutput *o) const;
	static uint32_t defaultOverlayMask(const QString &feed);
	static bool feedSupportsOverlays(const QString &feed);

	QString statusText(const QString &id);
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

signals:
	void outputsChanged();
	void outputStateChanged(const QString &id);

private:
	ExternalOutputManager();
	OBSSource sourceFor(ExternalOutput *o);
	bool startDisplay(ExternalOutput *o);
	bool createView(ExternalOutput *o);
	bool createEncoders(ExternalOutput *o, QString &error);
	void teardown(ExternalOutput *o, bool graceful = false);
	void fail(ExternalOutput *o, const QString &error);
	void pollStats();
	static void outputStopped(void *data, calldata_t *cd);

	struct Retiring {
		OBSOutput output;
		OBSEncoder videoEncoder, audioEncoder;
		OBSService service;
		obs_view_t *view = nullptr;
		qint64 deadline = 0;
	};
	void finishRetiring(Retiring &r, bool force);

	std::vector<std::unique_ptr<ExternalOutput>> m_outputs;
	std::vector<Retiring> m_retiring;
	QTimer m_statsTimer;
};

#define OUTPUTS (ExternalOutputManager::instance())
