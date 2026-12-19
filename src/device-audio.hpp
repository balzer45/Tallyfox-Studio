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
 * The device's clock and OBS's run at very slightly different speeds (typically 10-200 parts per
 * million, so 0.4-9 s apart over 12 hours). A short buffer (45 ms; longer while OBS delivers
 * its audio unevenly, as on a very busy computer) sits between them, and
 * the audio is played a tiny bit faster or slower to keep that buffer level, at most 0.2 %:
 * far below anything audible, and without the clicks of dropping or padding audio. Dropping /
 * padding only remains as a last resort (a stalled device, a hiccup of several hundred ms).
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
	/* for the debug report: buffer level, the clocks' measured speed difference, dropouts */
	QString stats();
	/* how long the sound waits in the buffer now, about (45 ms, more while OBS is uneven) */
	int heldBackMs();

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
	uint32_t m_target = 0;     /* the buffer level aimed for: 45 ms, more while OBS delivers unevenly */
	uint64_t m_lastPushNs = 0;
	double m_peakGapMs = 0.0;  /* longest recent wait between two deliveries from OBS */
	/* clock-drift correction: the read position moves `ratio` source frames per played frame */
	double m_pos = 0.0;        /* fraction of the way from the frame at m_head to the next */
	double m_avgFill = -1.0;   /* smoothed buffer level in frames (-1: measure afresh) */
	double m_ratio = 1.0;
	double m_drift = 0.0;      /* learned speed difference of the two clocks */
	uint32_t m_learnHold = 0;  /* frames to wait (after a restart) before learning again */
	uint32_t m_learnTarget = 0; /* m_target when learning last resumed */
	uint64_t m_dryCount = 0;   /* times it ran dry while playing (silence was played) */
	uint64_t m_skipCount = 0;  /* times it was far too full and skipped ahead */
	float m_prev[2] = {0.0f, 0.0f}; /* the frame before m_head, for the interpolation */

	std::unique_ptr<Backend> m_backend;
};
