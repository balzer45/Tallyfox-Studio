/*
 * OpenMix Studio - headphone monitoring
 *
 * One hidden "OpenMix Headphones" audio source is played on OBS's audio monitoring
 * device. It is fed either with
 *   - a whole audio bus (Master, A-E): the mix exactly as it goes to the outputs, or
 *   - one input / OBS source, pre-fader (PFL / solo): heard even when it is off air.
 * Only one thing is listened to at a time, like the headphone selector on a desk.
 */
#pragma once

#include <obs.hpp>
#include <QObject>
#include <QString>
#include <QList>
#include <QPair>
#include <atomic>
#include <memory>
#include <mutex>

struct AudioLevels;

class AudioMonitor : public QObject {
	Q_OBJECT
public:
	static AudioMonitor *instance();
	static void destroyInstance();
	static void registerSourceType(); /* from obs_module_load */

	/* target: "bus:<0-5>", "input:<key>", "obs:<uuid>", or "" (off) */
	void listen(const QString &target);
	void toggle(const QString &target); /* listen, or off if already listening to it */
	void off() { listen(QString()); }
	QString target() const { return m_target; }
	bool isListening(const QString &target) const { return !m_target.isEmpty() && m_target == target; }
	QString describe() const; /* "Bus A", "Input 3: Camera (PFL)", "Off" */
	static QString describe(const QString &target);

	void setVolume(float mul); /* headphone level, 0..1 (x OBS monitoring) */
	float volume() const { return m_volume; }

	static QList<QPair<QString, QString>> devices(); /* (name, id) */
	void setDevice(const QString &name, const QString &id);
	QString deviceId() const;
	QString deviceName() const;

	std::shared_ptr<AudioLevels> levels() const { return m_levels; } /* what the headphones get */

	void reapply();   /* after inputs were removed or reloaded */
	void shutdown();  /* stop everything (scene collection cleanup / exit) */
	void save(obs_data_t *data) const;
	void load(obs_data_t *data);

signals:
	void changed();

private:
	AudioMonitor();
	~AudioMonitor() override;
	bool ensureSource();
	void detach();
	static void busAudio(void *param, size_t mixIdx, struct audio_data *data);
	static void captureAudio(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	void push(const struct audio_data *data);

	OBSSource m_listen;            /* the headphone source (monitor only, kept active) */
	obs_volmeter_t *m_meter = nullptr;
	std::shared_ptr<AudioLevels> m_levels;
	QString m_target;
	int m_bus = -1;                /* raw-audio callback attached for this mix */
	OBSWeakSource m_captured;      /* source whose audio is captured (PFL) */
	std::mutex m_pushMutex;
	float m_volume = 1.0f;
	QString m_devName, m_devId;    /* empty: leave OBS's own monitoring device */
	uint32_t m_channels = 2, m_rate = 48000;
	enum speaker_layout m_speakers = SPEAKERS_STEREO;
};

#define AUDIOMON AudioMonitor::instance()
