/*
 * OpenMix Studio - external outputs
 *
 * Any number of SDI (Blackmagic DeckLink) and NDI outputs. Each output gets
 * its own obs_view, so every output can carry a different feed: Program,
 * clean Program (no overlays), Preview, Multiview or any single input.
 * The only limit is the number of physical SDI ports / GPU headroom.
 */
#pragma once

#include <obs.hpp>
#include <QObject>
#include <QString>
#include <vector>
#include <memory>

struct ExternalOutput {
	QString id;
	QString name;
	QString kind = "decklink"; /* "decklink" | "ndi" | "ffmpeg" (ISO record / SRT / RTMP) */
	/* "program" | "clean" | "preview" | "multiview" | "input:<key>" */
	QString feed = "program";
	OBSData settings; /* passed to the obs output (device_hash, mode_id, keyer / ndi_name ...) */
	bool autoStart = false;

	/* runtime */
	obs_view_t *view = nullptr;
	video_t *video = nullptr;
	OBSOutput output;
	QString lastError;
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
	void applySettings(const QString &id); /* restart if running */

	bool start(const QString &id);
	void stop(const QString &id);
	bool isActive(const QString &id);
	void startAll();
	void stopAll();
	bool anyActive();

	/* call when preview changes / inputs removed */
	void refreshFeeds();

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void shutdown();

	static bool decklinkAvailable();
	static bool ndiAvailable();
	static bool ffmpegAvailable();
	static QString feedLabel(const QString &feed);

signals:
	void outputsChanged();
	void outputStateChanged(const QString &id);

private:
	ExternalOutputManager();
	obs_source_t *sourceForFeed(const QString &feed);
	void teardown(ExternalOutput *o);
	std::vector<std::unique_ptr<ExternalOutput>> m_outputs;
};

#define OUTPUTS (ExternalOutputManager::instance())
