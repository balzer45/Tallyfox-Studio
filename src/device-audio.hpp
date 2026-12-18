#pragma once

/*
 * Tallyfox Studio - plays one audio mix on a sound device of the computer's choosing.
 *
 * OBS has one monitoring device for the whole program (Tallyfox's headphones), so an HDMI /
 * display output that should carry its own sound plays it here instead: a bus (or one input's
 * audio) from an audio_t, always as plain stereo, on the device chosen for that output.
 *
 * macOS: AudioQueue. Windows: WASAPI (shared mode). Linux: PulseAudio / PipeWire, loaded when
 * needed (libpulse-simple), so nothing new is required to build or run Tallyfox.
 *
 * The device's clock and OBS's drift apart slowly: a short buffer (about 45 ms) absorbs that,
 * dropping or padding a little audio when it runs too full or empty, like OBS's monitor does.
 */

#include <obs.h>
#include <media-io/audio-io.h>

#include <QList>
#include <QString>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class DeviceAudioOut {
public:
	struct Device {
		QString name;
		QString id; /* "default" = the system's default output */
	};
	/* sound outputs, the system default first (same ids as OBS's monitoring device list) */
	static QList<Device> devices();
	static bool deviceExists(const QString &id);
	static QString deviceName(const QString &id);

	/* mixIdx: the bus (OBS's own audio) or 0 for an input tap's private audio */
	static std::unique_ptr<DeviceAudioOut> open(audio_t *audio, size_t mixIdx, const QString &deviceId,
						    QString &error);
	~DeviceAudioOut();
	DeviceAudioOut(const DeviceAudioOut &) = delete;
	DeviceAudioOut &operator=(const DeviceAudioOut &) = delete;

	/* false once the device has gone away (unplugged, the screen turned off) */
	bool alive() const { return !m_dead.load(); }
	QString deviceId() const { return m_deviceId; }

	struct Backend;

private:
	DeviceAudioOut() = default;
	static void audioIn(void *param, size_t mixIdx, struct audio_data *data);
	void push(const float *interleaved, uint32_t frames);

public:
	/* the device asks for `frames` stereo frames; silence while (re)filling. Any thread. */
	void pull(float *out, uint32_t frames);
	void markDead() { m_dead = true; }

private:
	audio_t *m_audio = nullptr;
	size_t m_mix = 0;
	bool m_connected = false;
	QString m_deviceId;
	uint32_t m_rate = 48000;
	std::atomic<bool> m_dead{false};

	std::mutex m_mutex;
	std::vector<float> m_ring; /* stereo frames, interleaved */
	size_t m_head = 0;         /* first frame */
	size_t m_frames = 0;       /* frames held */
	bool m_priming = true;     /* playing silence until enough is buffered */
	uint32_t m_primeFrames = 0, m_maxFrames = 0, m_keepFrames = 0;

	std::unique_ptr<Backend> m_backend;
};
