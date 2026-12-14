#include "ducking.hpp"
#include "engine.hpp"
#include "settings.hpp"

#include <obs.h>
#include <obs-module.h>
#include <media-io/audio-io.h>

#include <algorithm>
#include <atomic>
#include <cmath>

#include "plugin-support.h"

namespace Ducking {
namespace {

struct DuckFilter {
	obs_source_t *self = nullptr;
	std::atomic<float> targetDb{0.0f};
	std::atomic<float> attackDbPerSec{100.0f};
	std::atomic<float> releaseDbPerSec{12.0f};
	std::atomic<float> nowDb{0.0f}; /* for the mixer strip */
	float cur = 0.0f;               /* audio thread only */
};

const char *getName(void *)
{
	return "Tallyfox Ducking";
}

void *create(obs_data_t *, obs_source_t *source)
{
	auto *f = new DuckFilter;
	f->self = source;
	return f;
}

void destroy(void *data)
{
	delete static_cast<DuckFilter *>(data);
}

inline float dbToMul(float db)
{
	return db <= -95.0f ? 0.0f : std::pow(10.0f, db / 20.0f);
}

obs_audio_data *filterAudio(void *data, obs_audio_data *audio)
{
	auto *f = static_cast<DuckFilter *>(data);
	if (!audio || !audio->frames)
		return audio;
	const float target = f->targetDb.load(std::memory_order_relaxed);
	const float from = f->cur;
	if (from == target && target == 0.0f)
		return audio; /* not ducked: untouched */
	static const uint32_t rate = audio_output_get_sample_rate(obs_get_audio());
	static const size_t channels = audio_output_get_channels(obs_get_audio());
	const float secs = (float)audio->frames / (float)(rate ? rate : 48000);
	float to = target;
	if (target < from)
		to = std::max(target, from - f->attackDbPerSec.load(std::memory_order_relaxed) * secs);
	else if (target > from)
		to = std::min(target, from + f->releaseDbPerSec.load(std::memory_order_relaxed) * secs);
	f->cur = to;
	f->nowDb.store(to, std::memory_order_relaxed);

	const float g0 = dbToMul(from), g1 = dbToMul(to);
	const float step = (g1 - g0) / (float)audio->frames;
	for (size_t ch = 0; ch < channels && ch < MAX_AV_PLANES; ch++) {
		float *s = reinterpret_cast<float *>(audio->data[ch]);
		if (!s)
			continue;
		if (g0 == g1) {
			for (uint32_t i = 0; i < audio->frames; i++)
				s[i] *= g1;
		} else {
			float g = g0;
			for (uint32_t i = 0; i < audio->frames; i++) {
				g += step;
				s[i] *= g;
			}
		}
	}
	return audio;
}

DuckFilter *filterData(const Input *in)
{
	return in && in->duckFilter ? static_cast<DuckFilter *>(obs_obj_get_data(in->duckFilter)) : nullptr;
}

} // namespace

void registerType()
{
	obs_source_info info = {};
	info.id = kFilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	/* hidden from OBS's filter list: Tallyfox puts it on and takes it off */
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_CAP_DISABLED;
	info.get_name = getName;
	info.create = create;
	info.destroy = destroy;
	info.filter_audio = filterAudio;
	obs_register_source(&info);
}

QString roleName(DuckRole role)
{
	switch (role) {
	case DuckRole::Music:
		return QStringLiteral("Music");
	case DuckRole::Voice:
		return QStringLiteral("Voice");
	default:
		return QStringLiteral("Off");
	}
}

int parseRole(const QString &text)
{
	const QString t = text.trimmed().toLower();
	if (t == "off" || t == "none" || t == "0" || t == "false" || t.isEmpty())
		return (int)DuckRole::Off;
	if (t == "music" || t == "ducked" || t == "duck" || t == "1" || t == "bed")
		return (int)DuckRole::Music;
	if (t == "voice" || t == "talker" || t == "mic" || t == "trigger" || t == "2" || t == "speech")
		return (int)DuckRole::Voice;
	return -1;
}

void setRole(Input *in, DuckRole role)
{
	if (!in || !in->source)
		return;
	if (!(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
		role = DuckRole::Off;
	in->duckRole = role;
	OBSSourceAutoRelease existing = obs_source_get_filter_by_name(in->source, kFilterName);
	if (role == DuckRole::Music) {
		if (existing) {
			in->duckFilter = existing.Get();
		} else {
			OBSSourceAutoRelease f = obs_source_create_private(kFilterId, kFilterName, nullptr);
			if (!f) {
				obs_log(LOG_WARNING, "Ducking: could not create the filter");
				in->duckRole = DuckRole::Off;
				return;
			}
			obs_source_filter_add(in->source, f);
			/* last in the chain: after the input's own EQ / compressor */
			obs_source_filter_set_order(in->source, f, OBS_ORDER_MOVE_BOTTOM);
			in->duckFilter = f.Get();
		}
	} else {
		if (existing)
			obs_source_filter_remove(in->source, existing);
		in->duckFilter = nullptr;
	}
}

void setDucked(Input *in, bool ducked)
{
	DuckFilter *f = filterData(in);
	if (!f)
		return;
	const OpenMixSettings &st = OpenMixSettings::get();
	const float amount = (float)std::clamp(st.duckAmount, 1, 60);
	f->attackDbPerSec.store(amount * 1000.0f / (float)std::max(10, st.duckAttackMs), std::memory_order_relaxed);
	f->releaseDbPerSec.store(amount * 1000.0f / (float)std::max(10, st.duckReleaseMs), std::memory_order_relaxed);
	f->targetDb.store(ducked ? -amount : 0.0f, std::memory_order_relaxed);
}

float currentDb(const Input *in)
{
	const DuckFilter *f = filterData(in);
	return f ? f->nowDb.load(std::memory_order_relaxed) : 0.0f;
}

bool isDuckingFilter(obs_source_t *filter)
{
	const char *id = filter ? obs_source_get_unversioned_id(filter) : nullptr;
	return id && strcmp(id, kFilterId) == 0;
}

} // namespace Ducking
