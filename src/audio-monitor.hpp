/*
 * Tallyfox Studio - headphone monitoring
 *
 * Any number of things can be sent to the headphones (OBS's audio monitoring device) at once,
 * like routing to a bus:
 *   - a whole audio bus (Master, A-E): the mix exactly as it goes to the outputs, or
 *   - an input / OBS source, pre-fader (PFL / solo): heard even when it is off air or muted.
 * Each one gets its own hidden "Tallyfox Headphones" source that plays on the monitoring
 * device, so the device mixes them.
 */
#pragma once

#include <obs.hpp>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QList>
#include <QPair>
#include <QTimer>
#include <memory>
#include <mutex>
#include <vector>

struct AudioLevels;

class AudioMonitor : public QObject {
	Q_OBJECT
public:
	static AudioMonitor *instance();
	static void destroyInstance();
	static void registerSourceType(); /* from obs_module_load */

	/* target: "bus:<0-5>", "input:<key>", "obs:<uuid>" */
	void listen(const QString &target);                /* only this ("" = off) */
	void setListening(const QString &target, bool on); /* add / remove one */
	void toggle(const QString &target);                /* add, or remove if already on */
	void off();                                        /* nothing */
	QStringList targets() const;
	bool isListening(const QString &target) const;
	bool any() const { return !m_listeners.empty(); }
	QString describe() const; /* "Off", "Bus A", "Input 3: Camera (PFL)", "3 sources: ..." */
	static QString describe(const QString &target);

	void setVolume(float mul); /* headphone level, 0..1 */
	float volume() const { return m_volume; }

	static QList<QPair<QString, QString>> devices(); /* (name, id) */
	void setDevice(const QString &name, const QString &id);
	QString deviceId() const;
	QString deviceName() const;

	std::shared_ptr<AudioLevels> levels() const { return m_levels; } /* loudest of what is heard */

	void reapply();  /* after inputs were added, removed or rebuilt */
	void shutdown(); /* stop everything (scene collection cleanup / exit); the choice is kept */
	void save(obs_data_t *data) const;
	void load(obs_data_t *data);

signals:
	void changed();

private:
	struct Listener {
		QString target;
		OBSSource source;       /* plays on the monitoring device (monitor only, kept active) */
		obs_volmeter_t *meter = nullptr;
		std::shared_ptr<AudioLevels> levels;
		int bus = -1;           /* raw-audio callback attached for this mix */
		OBSWeakSource captured; /* source whose audio is captured (PFL) */
		std::mutex pushMutex;
		uint32_t channels = 2, rate = 48000;
		enum speaker_layout speakers = SPEAKERS_STEREO;
	};

	AudioMonitor();
	~AudioMonitor() override;
	bool hook(Listener *l);    /* attach the audio callback for its target */
	void unhook(Listener *l);
	bool start(Listener *l);   /* create its playback source, then hook */
	void stop(Listener *l);
	Listener *find(const QString &target) const;
	void updateLevels();
	static void busAudio(void *param, size_t mixIdx, struct audio_data *data);
	static void captureAudio(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	static void push(Listener *l, const struct audio_data *data);

	std::vector<std::unique_ptr<Listener>> m_listeners;
	std::shared_ptr<AudioLevels> m_levels;
	QTimer m_levelTimer;
	bool m_running = true; /* false between shutdown() and reapply()/load() */
	float m_volume = 1.0f;
	QString m_devName, m_devId; /* empty: leave OBS's own monitoring device */
};

#define AUDIOMON AudioMonitor::instance()
