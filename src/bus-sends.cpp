/*
 * Tallyfox Studio - per-bus levels (see bus-sends.hpp)
 */

#include "bus-sends.hpp"

#include <media-io/audio-io.h>
#include <QByteArray>

#include <cstring>
#include <set>

static std::atomic<float> s_busGain[BusSends::kBuses] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
static std::mutex s_allMutex;
static std::set<BusSends *> s_all;

static const char *sendName(void *)
{
	return "Tallyfox Bus Send";
}

static void *sendCreate(obs_data_t *, obs_source_t *source)
{
	return source; /* nothing of its own: audio is pushed in by BusSends */
}

static void sendDestroy(void *) {}

void BusSends::registerSource()
{
	obs_source_info info = {};
	info.id = kSourceId;
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_CAP_DISABLED | OBS_SOURCE_DO_NOT_DUPLICATE;
	info.get_name = sendName;
	info.create = sendCreate;
	info.destroy = sendDestroy;
	obs_register_source(&info);
}

bool BusSends::canSend(obs_source_t *input)
{
	if (!input)
		return false;
	const uint32_t flags = obs_source_get_output_flags(input);
	/* only sources that push their own audio reach audio capture callbacks; scenes and other
	 * composite sources mix their children instead */
	return (flags & OBS_SOURCE_AUDIO) && !(flags & OBS_SOURCE_COMPOSITE) && !isSend(input);
}

bool BusSends::isSend(obs_source_t *source)
{
	return source && strcmp(obs_source_get_unversioned_id(source), kSourceId) == 0;
}

void BusSends::setBusGain(int bus, float mul)
{
	if (bus < 0 || bus >= kBuses)
		return;
	s_busGain[bus] = mul;
	std::lock_guard<std::mutex> lock(s_allMutex);
	for (BusSends *s : s_all)
		s->refreshVolumes();
}

BusSends::BusSends(obs_source_t *input) : m_input(input)
{
	for (auto &l : m_level)
		l = 1.0f;
	signal_handler_t *sh = obs_source_get_signal_handler(input);
	m_volumeSignal.Connect(sh, "volume", volumeChanged, this);
	m_syncSignal.Connect(sh, "audio_sync", syncChanged, this);
	obs_source_add_audio_capture_callback(input, captured, this);
	std::lock_guard<std::mutex> lock(s_allMutex);
	s_all.insert(this);
}

BusSends::~BusSends()
{
	{
		std::lock_guard<std::mutex> lock(s_allMutex);
		s_all.erase(this);
	}
	obs_source_remove_audio_capture_callback(m_input, captured, this);
	m_volumeSignal.Disconnect();
	m_syncSignal.Disconnect();
	setRouting(0);
}

std::vector<int> BusSends::setRouting(uint32_t buses)
{
	std::vector<int> added;
	OBSSource dropped[kBuses];
	{
		std::lock_guard<std::mutex> lock(m_mutex);
		for (int b = 0; b < kBuses; b++) {
			const bool want = buses & (1u << b);
			if (want && !m_send[b]) {
				const QByteArray name = QByteArray(obs_source_get_name(m_input)) + " -> bus " +
							QByteArray::number(b);
				OBSSourceAutoRelease s = obs_source_create_private(kSourceId, name.constData(), nullptr);
				if (!s)
					continue;
				obs_source_set_audio_mixers(s, 1u << b);
				obs_source_set_sync_offset(s, obs_source_get_sync_offset(m_input));
				m_send[b] = s.Get();
				added.push_back(b);
			} else if (!want && m_send[b]) {
				dropped[b] = m_send[b];
				m_send[b] = nullptr;
			}
		}
		m_mask = buses;
	}
	/* outside the lock: leaving the scenes waits for nothing on the audio thread */
	for (auto &d : dropped)
		if (d)
			obs_source_remove(d);
	refreshVolumes();
	return added;
}

bool BusSends::owns(obs_source_t *source) const
{
	if (!source)
		return false;
	std::lock_guard<std::mutex> lock(m_mutex);
	for (const auto &s : m_send)
		if (s.Get() == source)
			return true;
	return false;
}

void BusSends::setLevel(int bus, float mul)
{
	if (bus < 0 || bus >= kBuses)
		return;
	m_level[bus] = mul;
	refreshVolumes();
}

void BusSends::refreshVolumes(float fader)
{
	if (fader < 0.0f)
		fader = obs_source_get_volume(m_input);
	std::lock_guard<std::mutex> lock(m_mutex);
	for (int b = 0; b < kBuses; b++)
		if (m_send[b])
			obs_source_set_volume(m_send[b], fader * m_level[b] * s_busGain[b]);
}

void BusSends::volumeChanged(void *param, calldata_t *cd)
{
	/* sent before OBS stores the new level: take it from the signal */
	static_cast<BusSends *>(param)->refreshVolumes((float)calldata_float(cd, "volume"));
}

void BusSends::syncChanged(void *param, calldata_t *cd)
{
	auto *self = static_cast<BusSends *>(param);
	const int64_t offset = calldata_int(cd, "offset"); /* sent before OBS stores it */
	std::lock_guard<std::mutex> lock(self->m_mutex);
	for (auto &s : self->m_send)
		if (s)
			obs_source_set_sync_offset(s, offset);
}

/* audio thread of the input: copy its audio to each send, same timestamps */
void BusSends::captured(void *param, obs_source_t *, const struct audio_data *data, bool muted)
{
	auto *self = static_cast<BusSends *>(param);
	if (!data || !data->frames)
		return;
	obs_audio_info oai;
	if (!obs_get_audio_info(&oai))
		return;

	obs_source_audio a = {};
	a.format = AUDIO_FORMAT_FLOAT_PLANAR;
	a.speakers = oai.speakers;
	a.samples_per_sec = oai.samples_per_sec;
	a.frames = data->frames;
	a.timestamp = data->timestamp;

	thread_local std::vector<float> silence;
	const size_t channels = get_audio_channels(oai.speakers);
	if (muted) {
		if (silence.size() < data->frames)
			silence.assign(data->frames, 0.0f);
		for (size_t c = 0; c < channels && c < MAX_AV_PLANES; c++)
			a.data[c] = reinterpret_cast<const uint8_t *>(silence.data());
	} else {
		for (size_t c = 0; c < channels && c < MAX_AV_PLANES; c++)
			a.data[c] = data->data[c];
	}

	std::lock_guard<std::mutex> lock(self->m_mutex);
	for (auto &s : self->m_send)
		if (s)
			obs_source_output_audio(s, &a);
}
