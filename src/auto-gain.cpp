#include "auto-gain.hpp"
#include "engine.hpp"
#include "settings.hpp"

#include <obs.h>
#include <media-io/audio-io.h>

#include <algorithm>
#include <cmath>

#include "plugin-support.h"

namespace AutoGain {
namespace {

/* how the gain moves (dB per second) */
constexpr double kRiseDbPerSec = 3.0;  /* slowly up, so a pause or a quiet word isn't chased */
constexpr double kFallDbPerSec = 10.0; /* faster down when it gets loud */
constexpr double kLevelTimeSec = 1.5;  /* the incoming level is averaged over about this long */
constexpr double kGateDb = -55.0;      /* below this (after the gain) it's a pause: hold */
constexpr double kPeakCeilingDb = -1.0; /* peaks above this are pulled down at once */

double toDb(double v)
{
	return v > 1e-10 ? 20.0 * std::log10(v) : -200.0;
}

uint32_t sampleRate()
{
	obs_audio_info ai;
	return obs_get_audio_info(&ai) ? ai.samples_per_sec : 48000;
}

/* audio thread: short-term mean square of the loudest channel, and the peak */
void captured(void *param, obs_source_t *, const struct audio_data *data, bool)
{
	auto *m = static_cast<AutoGainMeter *>(param);
	if (!data || !data->frames)
		return;
	float peak = 0.0f;
	double ms = 0.0;
	for (int ch = 0; ch < MAX_AV_PLANES; ch++) {
		const float *s = reinterpret_cast<const float *>(data->data[ch]);
		if (!s)
			continue;
		double sum = 0.0;
		for (uint32_t i = 0; i < data->frames; i++) {
			const float v = s[i];
			sum += (double)v * v;
			peak = std::max(peak, std::fabs(v));
		}
		ms = std::max(ms, sum / data->frames);
	}
	/* measure what comes in, not what the gain made of it: otherwise the meter's memory
	 * still holds audio from before the last gain change and the controller overshoots */
	const double g = m->gainLin.load(std::memory_order_relaxed);
	if (g > 0.0)
		ms /= g * g;
	static const double rate = sampleRate();
	/* about 0.4 s of memory, whatever the buffer size */
	const double a = 1.0 - std::exp(-(double)data->frames / (rate * 0.4));
	const float prev = m->meanSquare.load(std::memory_order_relaxed);
	/* the first block seeds it, so it doesn't start from silence */
	m->meanSquare.store((float)(prev <= 0.0f ? ms : prev + a * (ms - prev)), std::memory_order_relaxed);
	float p = m->peak.load(std::memory_order_relaxed);
	while (peak > p && !m->peak.compare_exchange_weak(p, peak, std::memory_order_relaxed)) {
	}
	m->fresh.store(true, std::memory_order_relaxed);
}

void applyGain(Input *in, float db)
{
	if (!in->autoGainFilter)
		return;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_double(s, "db", db);
	obs_source_update(in->autoGainFilter, s);
	if (in->autoGainMeter)
		in->autoGainMeter->gainLin.store((float)std::pow(10.0, db / 20.0), std::memory_order_relaxed);
}

} // namespace

void setEnabled(Input *in, bool on)
{
	if (!in || !in->source)
		return;
	if (!(obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
		on = false;
	in->autoGain = on;
	OBSSourceAutoRelease existing = obs_source_get_filter_by_name(in->source, kFilterName);
	if (on) {
		if (existing) {
			/* from a saved project: carry on from the gain it had */
			in->autoGainFilter = existing.Get();
			OBSDataAutoRelease s = obs_source_get_settings(existing);
			in->autoGainDb = (float)obs_data_get_double(s, "db");
		} else {
			OBSDataAutoRelease s = obs_data_create();
			obs_data_set_double(s, "db", 0.0);
			OBSSourceAutoRelease f = obs_source_create_private("gain_filter", kFilterName, s);
			if (!f) {
				obs_log(LOG_WARNING, "Auto gain: OBS's Gain filter isn't available");
				in->autoGain = false;
				return;
			}
			obs_source_filter_add(in->source, f);
			/* first in the chain (top of OBS's filter list): your compressor / limiter
			 * filters still come after it */
			obs_source_filter_set_order(in->source, f, OBS_ORDER_MOVE_TOP);
			in->autoGainFilter = f.Get();
			in->autoGainDb = 0.0f;
		}
		in->autoGainLevelKnown = false;
		if (!in->autoGainMeter) {
			in->autoGainMeter = std::make_shared<AutoGainMeter>();
			obs_source_add_audio_capture_callback(in->source, captured, in->autoGainMeter.get());
		}
		in->autoGainMeter->gainLin.store((float)std::pow(10.0, in->autoGainDb / 20.0), std::memory_order_relaxed);
	} else {
		release(in);
		if (existing)
			obs_source_filter_remove(in->source, existing);
		in->autoGainFilter = nullptr;
		in->autoGainDb = 0.0f;
	}
}

void release(Input *in)
{
	if (in && in->autoGainMeter) {
		obs_source_remove_audio_capture_callback(in->source, captured, in->autoGainMeter.get());
		in->autoGainMeter.reset();
	}
}

void step(Input *in, double dt)
{
	if (!in || !in->autoGain || !in->autoGainMeter || !in->autoGainFilter)
		return;
	AutoGainMeter &m = *in->autoGainMeter;
	if (!m.fresh.exchange(false, std::memory_order_relaxed))
		return; /* no audio (stopped media, unplugged device): hold */
	const OpenMixSettings &st = OpenMixSettings::get();
	const double target = st.autoGainTarget;
	const double maxBoost = st.autoGainMaxBoost, maxCut = st.autoGainMaxCut;

	/* the meter measures the input before the auto gain */
	const double inDb = 10.0 * std::log10(std::max(1e-20, (double)m.meanSquare.load(std::memory_order_relaxed)));
	const double outDb = inDb + in->autoGainDb;
	const double peakDb = toDb(m.peak.exchange(0.0f, std::memory_order_relaxed));
	double gain = in->autoGainDb;

	/* never let peaks go over the ceiling: pull down at once */
	if (peakDb > kPeakCeilingDb && gain > -maxCut) {
		gain = std::max(-maxCut, gain - (peakDb - kPeakCeilingDb));
	} else if (outDb > kGateDb) {
		/* speech / music: follow the incoming level and steer it to the target */
		if (!in->autoGainLevelKnown) {
			in->autoGainLevel = inDb;
			in->autoGainLevelKnown = true;
		} else {
			in->autoGainLevel += (inDb - in->autoGainLevel) * std::min(1.0, dt / kLevelTimeSec);
		}
		const double want = std::clamp(target - in->autoGainLevel, -maxCut, maxBoost);
		if (want > gain)
			gain = std::min(want, gain + kRiseDbPerSec * dt);
		else
			gain = std::max(want, gain - kFallDbPerSec * dt);
	}
	/* (a pause: hold the gain where it is) */
	gain = std::clamp(gain, -maxCut, maxBoost);
	if (std::fabs(gain - in->autoGainDb) >= 0.05) {
		in->autoGainDb = (float)gain;
		applyGain(in, in->autoGainDb);
	}
}

} // namespace AutoGain
