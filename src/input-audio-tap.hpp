#pragma once

/*
 * InputAudioTap: one input's audio, on its own, for an output.
 *
 * OBS has six audio mixes and Tallyfox uses all of them for buses M and A-E,
 * so an output that wants a single input's audio gets a private audio_t:
 * the input's audio (after its filters) is captured with an audio capture
 * callback, placed on a timeline by its timestamps, and handed to that
 * audio_t a little behind real time. Encoders and raw outputs (NDI, DeckLink)
 * use the audio_t exactly like OBS's own audio.
 */

#include <obs.h>
#include <obs.hpp>
#include <media-io/audio-io.h>

#include <QString>

#include <atomic>
#include <memory>
#include <mutex>
#include <vector>

class InputAudioTap {
public:
	/* followFader: apply the input's volume and mute; otherwise the audio is
	 * taken before the fader and is always on (like a pre-fader aux send). */
	static std::shared_ptr<InputAudioTap> create(obs_source_t *source, bool followFader, const QString &name,
						     QString &error);
	~InputAudioTap();

	InputAudioTap(const InputAudioTap &) = delete;
	InputAudioTap &operator=(const InputAudioTap &) = delete;

	audio_t *audio() const { return m_audio; }
	bool followsFader() const { return m_follow; }
	/* follow mode: whether the input is heard now (live, or always-on) */
	void setGate(bool open) { m_gate.store(open); }

private:
	InputAudioTap() = default;

	static void captured(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	static bool render(void *param, uint64_t startTs, uint64_t endTs, uint64_t *newTs, uint32_t mixers,
			   struct audio_output_data *mixes);
	void lateBy(uint64_t ns);

	OBSSource m_source;
	audio_t *m_audio = nullptr;
	bool m_follow = false;
	std::atomic<bool> m_gate{true};
	float m_lastGain = 1.0f; /* ramps gain changes over one packet (no clicks) */
	uint32_t m_rate = 48000;
	size_t m_channels = 2;
	QString m_name;

	std::mutex m_mutex;
	/* m_buf[ch][0] is the sample at m_outTs, the start of the next block handed out */
	std::vector<std::vector<float>> m_buf;
	bool m_started = false;
	uint64_t m_baseTs = 0;     /* timestamp of the first block */
	uint64_t m_outFrames = 0;  /* frames handed out so far */
	uint64_t m_outTs = 0;      /* = m_baseTs + m_outFrames in ns */
	uint64_t m_latencyNs = 0;  /* how far behind real time the output runs */
	int m_holdTicks = 0;       /* blocks to skip to grow the latency */
	int64_t m_clockAdjust = 0; /* source clock -> system clock */
	bool m_haveAdjust = false;
};
