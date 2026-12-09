#include "input-audio-tap.hpp"
#include "plugin-support.h"

#include <util/platform.h>
#include <util/util_uint64.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {
constexpr uint64_t kStartLatencyNs = 100000000ULL; /* 100 ms: most sources deliver well within this */
constexpr uint64_t kMaxLatencyNs = 1000000000ULL;  /* never run more than 1 s behind */
constexpr int64_t kClockJumpNs = 2000000000LL;     /* source clock this far off: re-map it */
} // namespace

std::shared_ptr<InputAudioTap> InputAudioTap::create(obs_source_t *source, bool followFader, const QString &name,
						     QString &error)
{
	if (!source) {
		error = "No input to take audio from";
		return nullptr;
	}
	if (!(obs_source_get_output_flags(source) & OBS_SOURCE_AUDIO)) {
		error = QStringLiteral("Input \"%1\" has no audio").arg(QString::fromUtf8(obs_source_get_name(source)));
		return nullptr;
	}
	obs_audio_info oai;
	if (!obs_get_audio_info(&oai)) {
		error = "OBS audio is not running";
		return nullptr;
	}

	std::shared_ptr<InputAudioTap> t(new InputAudioTap());
	t->m_source = source;
	t->m_follow = followFader;
	t->m_rate = oai.samples_per_sec;
	t->m_channels = get_audio_channels(oai.speakers);
	t->m_name = name;
	t->m_buf.resize(t->m_channels);
	t->m_latencyNs = kStartLatencyNs;

	QByteArray n = ("Tallyfox input audio: " + name).toUtf8();
	audio_output_info info = {};
	info.name = n.constData();
	info.samples_per_sec = oai.samples_per_sec;
	info.format = AUDIO_FORMAT_FLOAT_PLANAR;
	info.speakers = oai.speakers;
	info.input_callback = &InputAudioTap::render;
	info.input_param = t.get();
	if (audio_output_open(&t->m_audio, &info) != AUDIO_OUTPUT_SUCCESS || !t->m_audio) {
		t->m_audio = nullptr;
		error = "Could not open an audio stream for the input";
		return nullptr;
	}
	obs_source_add_audio_capture_callback(source, &InputAudioTap::captured, t.get());
	obs_log(LOG_INFO, "Input audio tap for '%s' opened (%s fader)", n.constData(),
		followFader ? "following its" : "before the");
	return t;
}

InputAudioTap::~InputAudioTap()
{
	/* stop new audio first; removal waits for a callback in progress */
	if (m_source)
		obs_source_remove_audio_capture_callback(m_source, &InputAudioTap::captured, this);
	if (m_audio)
		audio_output_close(m_audio); /* joins the audio thread */
	m_audio = nullptr;
}

void InputAudioTap::lateBy(uint64_t ns)
{
	/* audio arrived after its block was already handed out: run further behind */
	if (m_holdTicks > 0 || m_latencyNs >= kMaxLatencyNs)
		return;
	uint64_t block = util_mul_div64(AUDIO_OUTPUT_FRAMES, 1000000000ULL, m_rate);
	int ticks = (int)std::min<uint64_t>((ns + block - 1) / block + 1, 10);
	m_holdTicks = ticks;
	m_latencyNs += block * (uint64_t)ticks;
	obs_log(LOG_INFO, "Input audio tap '%s': audio arrived late, now running %d ms behind",
		m_name.toUtf8().constData(), (int)(m_latencyNs / 1000000));
}

void InputAudioTap::captured(void *param, obs_source_t *source, const struct audio_data *data, bool muted)
{
	auto *t = static_cast<InputAudioTap *>(param);
	if (!data || !data->frames)
		return;
	const int64_t now = (int64_t)os_gettime_ns();
	float gain = 1.0f;
	if (t->m_follow)
		gain = (muted || !t->m_gate.load()) ? 0.0f : obs_source_get_volume(source);

	std::lock_guard<std::mutex> lock(t->m_mutex);
	if (!t->m_started)
		return; /* the timeline starts with the first block */

	/* sources mostly stamp audio with the system clock; one that does not (or
	 * jumps, e.g. a looping file) is re-mapped, as OBS itself does */
	int64_t ts = (int64_t)data->timestamp + t->m_clockAdjust;
	if (!t->m_haveAdjust || std::llabs(ts - now) > kClockJumpNs) {
		int64_t raw = (int64_t)data->timestamp;
		t->m_clockAdjust = std::llabs(raw - now) > kClockJumpNs ? now - raw : 0;
		t->m_haveAdjust = true;
		ts = raw + t->m_clockAdjust;
	}
	ts += obs_source_get_sync_offset(source);

	int64_t rel = ts - (int64_t)t->m_outTs;
	int64_t idx = (int64_t)std::llround((double)rel * t->m_rate / 1e9);
	int64_t frames = (int64_t)data->frames;
	int64_t skip = 0;
	if (idx < 0) {
		t->lateBy((uint64_t)(-rel));
		skip = -idx;
		if (skip >= frames)
			return;
		idx = 0;
	}
	if (idx > (int64_t)t->m_rate * 3)
		return; /* far in the future: nothing sensible to do with it */

	size_t need = (size_t)(idx + frames - skip);
	for (size_t ch = 0; ch < t->m_channels; ch++) {
		std::vector<float> &b = t->m_buf[ch];
		if (b.size() < need)
			b.resize(need, 0.0f);
		const float *src = (ch < MAX_AV_PLANES) ? reinterpret_cast<const float *>(data->data[ch]) : nullptr;
		float *dst = b.data() + idx;
		if (!src) {
			std::fill(dst, dst + (frames - skip), 0.0f);
			continue;
		}
		src += skip;
		const int64_t n = frames - skip;
		const float g0 = t->m_lastGain;
		if (g0 == gain && gain == 1.0f)
			std::memcpy(dst, src, sizeof(float) * (size_t)n);
		else if (g0 == gain)
			for (int64_t i = 0; i < n; i++)
				dst[i] = src[i] * gain;
		else
			for (int64_t i = 0; i < n; i++)
				dst[i] = src[i] * (g0 + (gain - g0) * (float)(i + 1) / (float)n);
	}
	t->m_lastGain = gain;
}

bool InputAudioTap::render(void *param, uint64_t startTs, uint64_t, uint64_t *newTs, uint32_t,
			   struct audio_output_data *mixes)
{
	auto *t = static_cast<InputAudioTap *>(param);
	std::lock_guard<std::mutex> lock(t->m_mutex);
	if (!t->m_started) {
		t->m_baseTs = startTs - t->m_latencyNs;
		t->m_outFrames = 0;
		t->m_outTs = t->m_baseTs;
		t->m_started = true;
		return false;
	}
	if (t->m_holdTicks > 0) {
		/* skipping a block lets real time pull ahead of the output timeline */
		t->m_holdTicks--;
		return false;
	}

	const size_t n = AUDIO_OUTPUT_FRAMES;
	for (size_t ch = 0; ch < t->m_channels; ch++) {
		std::vector<float> &b = t->m_buf[ch];
		size_t avail = std::min(b.size(), n);
		if (avail && mixes[0].data[ch])
			std::memcpy(mixes[0].data[ch], b.data(), sizeof(float) * avail);
		b.erase(b.begin(), b.begin() + (ptrdiff_t)avail);
	}
	*newTs = t->m_outTs;
	t->m_outFrames += n;
	t->m_outTs = t->m_baseTs + util_mul_div64(t->m_outFrames, 1000000000ULL, t->m_rate);
	return true;
}
