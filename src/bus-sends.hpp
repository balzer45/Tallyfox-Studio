#pragma once

/*
 * Tallyfox Studio - per-bus levels.
 *
 * OBS mixes a source into each of its audio tracks (Tallyfox's Master and buses A-E) at one
 * level, and the tracks have no fader. So an input that can be sent at its own level gets one
 * private "send" source per bus it is routed to: the input's audio (after its filters, balance
 * and mono) is copied to the send with the same timestamps, and the send is mixed into that one
 * track only. Its volume is input fader x send level x bus fader (0 when the bus is muted).
 *
 * The engine places each send next to its input wherever the input is heard (its own scene, the
 * always-on audio scene, and as a layer of other inputs), so a send is live, faded by
 * transitions and hidden exactly like the input. The input itself is then on no track.
 *
 * Inputs whose audio is not copyable this way (scenes, Program, Mix inputs) keep OBS's direct
 * routing and do not follow bus faders or send levels.
 */

#include <obs.hpp>

#include <atomic>
#include <mutex>
#include <vector>

class BusSends {
public:
	static constexpr int kBuses = 6; /* Master, A-E */
	static constexpr const char *kSourceId = "tallyfox_bus_send";

	static void registerSource();
	/* whether this input's audio can go through sends */
	static bool canSend(obs_source_t *input);
	static bool isSend(obs_source_t *source);
	/* a bus fader (x its mute): 1.0 = unchanged. Any thread. */
	static void setBusGain(int bus, float mul);

	explicit BusSends(obs_source_t *input);
	~BusSends();
	BusSends(const BusSends &) = delete;
	BusSends &operator=(const BusSends &) = delete;

	/* create / remove sends to match the routing (bit 0 = Master). Returns the buses whose send
	 * was just created (they still need placing in scenes). Removed sends leave every scene. */
	std::vector<int> setRouting(uint32_t buses);
	uint32_t routing() const { return m_mask; }
	obs_source_t *send(int bus) const { return bus >= 0 && bus < kBuses ? m_send[bus].Get() : nullptr; }
	bool owns(obs_source_t *source) const;

	void setLevel(int bus, float mul); /* send level, 1.0 = unchanged */
	void refreshVolumes(float fader = -1.0f); /* any thread; fader < 0: read the input's */

private:
	static void captured(void *param, obs_source_t *source, const struct audio_data *data, bool muted);
	static void volumeChanged(void *param, calldata_t *cd);
	static void syncChanged(void *param, calldata_t *cd);

	obs_source_t *m_input; /* owned by the input; this object dies first */
	uint32_t m_mask = 0;
	OBSSource m_send[kBuses];   /* changed on the UI thread under m_mutex */
	std::atomic<float> m_level[kBuses];
	mutable std::mutex m_mutex; /* m_send vs the audio thread */
	OBSSignal m_volumeSignal, m_syncSignal;
};
