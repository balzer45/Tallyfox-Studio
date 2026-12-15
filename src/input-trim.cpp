#include "input-trim.hpp"
#include "engine.hpp"

#include <obs.h>
#include <media-io/audio-io.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstring>
#include <string>

#include "plugin-support.h"

namespace InputTrim {
namespace {

struct TrimFilter {
	std::atomic<float> targetMul{1.0f};
	std::atomic<int> in{kBoth};
	std::atomic<int> out{kBoth};
	float cur = 1.0f; /* audio thread only */
};

const char *getName(void *)
{
	return "Tallyfox Input Trim";
}

void *create(obs_data_t *, obs_source_t *)
{
	return new TrimFilter;
}

void destroy(void *data)
{
	delete static_cast<TrimFilter *>(data);
}

obs_audio_data *filterAudio(void *data, obs_audio_data *audio)
{
	auto *f = static_cast<TrimFilter *>(data);
	if (!audio || !audio->frames)
		return audio;
	static const size_t channels = audio_output_get_channels(obs_get_audio());
	const float target = f->targetMul.load(std::memory_order_relaxed);
	const int inMask = f->in.load(std::memory_order_relaxed);
	const int outMask = f->out.load(std::memory_order_relaxed);
	const uint32_t n = audio->frames;

	/* the gain glides to a new value over one block, so moving the slider doesn't click */
	const float g0 = f->cur, g1 = target;
	f->cur = target;
	const float step = (g1 - g0) / (float)n;
	auto gainAt = [&](uint32_t i) {
		return g0 == g1 ? g1 : g0 + step * (float)(i + 1);
	};

	float *l = channels >= 1 ? reinterpret_cast<float *>(audio->data[0]) : nullptr;
	float *r = channels >= 2 ? reinterpret_cast<float *>(audio->data[1]) : nullptr;
	const bool matrix = !(inMask == kBoth && outMask == kBoth);
	if (l && r && matrix) {
		/* one signal from the channels taken in, sent to the sides ticked out */
		for (uint32_t i = 0; i < n; i++) {
			float s;
			if (inMask == kBoth)
				s = 0.5f * (l[i] + r[i]);
			else if (inMask == kLeft)
				s = l[i];
			else if (inMask == kRight)
				s = r[i];
			else
				s = 0.0f;
			s *= gainAt(i);
			l[i] = (outMask & kLeft) ? s : 0.0f;
			r[i] = (outMask & kRight) ? s : 0.0f;
		}
	} else if (l && !r && matrix && (inMask & kLeft) == 0) {
		/* a mono output with the left (only) channel switched off */
		std::fill(l, l + n, 0.0f);
	} else if (g0 != 1.0f || g1 != 1.0f) {
		for (size_t ch = 0; ch < 2 && ch < channels; ch++) {
			float *s = reinterpret_cast<float *>(audio->data[ch]);
			if (s)
				for (uint32_t i = 0; i < n; i++)
					s[i] *= gainAt(i);
		}
	}
	/* surround channels (5.1, 7.1 output) get the gain too, untouched otherwise */
	if (g0 != 1.0f || g1 != 1.0f)
		for (size_t ch = 2; ch < channels && ch < MAX_AV_PLANES; ch++) {
			float *s = reinterpret_cast<float *>(audio->data[ch]);
			if (s)
				for (uint32_t i = 0; i < n; i++)
					s[i] *= gainAt(i);
		}
	return audio;
}

} // namespace

void registerType()
{
	obs_source_info info = {};
	info.id = kFilterId;
	info.type = OBS_SOURCE_TYPE_FILTER;
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_CAP_DISABLED; /* hidden from OBS's filter list */
	info.get_name = getName;
	info.create = create;
	info.destroy = destroy;
	info.filter_audio = filterAudio;
	obs_register_source(&info);
}

void apply(Input *in)
{
	if (!in || !in->source)
		return;
	in->trimDb = (float)std::clamp((double)in->trimDb, 0.0, kMaxDb);
	in->chIn &= kBoth;
	in->chOut &= kBoth;
	const bool needed = in->trimDb > 0.001f || in->chIn != kBoth || in->chOut != kBoth;
	if (!(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
		return;
	OBSSourceAutoRelease existing = obs_source_get_filter_by_name(in->source, kFilterName);
	if (!needed) {
		if (existing)
			obs_source_filter_remove(in->source, existing);
		in->trimFilter = nullptr;
		return;
	}
	if (existing) {
		in->trimFilter = existing.Get();
	} else {
		OBSSourceAutoRelease f = obs_source_create_private(kFilterId, kFilterName, nullptr);
		if (!f) {
			obs_log(LOG_WARNING, "Input gain: could not create the filter");
			return;
		}
		obs_source_filter_add(in->source, f);
		in->trimFilter = f.Get();
	}
	/* near the top: the input's own EQ / compressor / gate see the gained signal. Auto gain
	 * stays first so that it does not cancel out the gain set here. */
	obs_source_filter_set_order(in->source, in->trimFilter, OBS_ORDER_MOVE_TOP);
	if (in->autoGainFilter)
		obs_source_filter_set_order(in->source, in->autoGainFilter, OBS_ORDER_MOVE_TOP);
	auto *f = static_cast<TrimFilter *>(obs_obj_get_data(in->trimFilter));
	if (f) {
		f->targetMul.store((float)std::pow(10.0, in->trimDb / 20.0), std::memory_order_relaxed);
		f->in.store(in->chIn, std::memory_order_relaxed);
		f->out.store(in->chOut, std::memory_order_relaxed);
	}
}

bool isTrimFilter(obs_source_t *filter)
{
	const char *id = filter ? obs_source_get_unversioned_id(filter) : nullptr;
	return id && strcmp(id, kFilterId) == 0;
}

const char *maskName(int mask)
{
	switch (mask & kBoth) {
	case kLeft:
		return "L";
	case kRight:
		return "R";
	case kBoth:
		return "LR";
	default:
		return "None";
	}
}

int parseMask(const char *text)
{
	if (!text)
		return -1;
	std::string t;
	for (const char *p = text; *p; p++)
		if (!std::isspace((unsigned char)*p) && *p != ',' && *p != '+' && *p != '/')
			t += (char)std::toupper((unsigned char)*p);
	if (t == "L" || t == "LEFT")
		return kLeft;
	if (t == "R" || t == "RIGHT")
		return kRight;
	if (t == "LR" || t == "RL" || t == "BOTH" || t == "STEREO" || t == "LEFTRIGHT")
		return kBoth;
	if (t == "NONE" || t == "OFF" || t.empty())
		return 0;
	return -1;
}

} // namespace InputTrim
