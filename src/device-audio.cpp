/*
 * Tallyfox Studio - one audio mix played on a chosen sound device (see device-audio.hpp)
 */
#include "device-audio.hpp"

#include <obs-module.h>
#include <util/platform.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <future>
#include <thread>

#if defined(__APPLE__)
#include <AudioToolbox/AudioToolbox.h>
#elif defined(_WIN32)
#include <windows.h>
#include <objbase.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#else
#include <dlfcn.h>
#endif

static constexpr uint32_t kChannels = 2;

/* ---------------------------------------------------------------- devices */

QList<DeviceAudioOut::Device> DeviceAudioOut::devices()
{
	QList<Device> list;
	list.append({QStringLiteral("System default"), QStringLiteral("default")});
	obs_enum_audio_monitoring_devices(
		[](void *p, const char *name, const char *id) {
			auto *l = static_cast<QList<Device> *>(p);
			const QString i = QString::fromUtf8(id);
			if (i != "default")
				l->append({QString::fromUtf8(name), i});
			return true;
		},
		&list);
	return list;
}

bool DeviceAudioOut::deviceExists(const QString &id)
{
	if (id == "default")
		return true;
	for (const Device &d : devices())
		if (d.id == id)
			return true;
	return false;
}

QString DeviceAudioOut::deviceName(const QString &id)
{
	for (const Device &d : devices())
		if (d.id == id)
			return d.name;
	return QString();
}

/* ---------------------------------------------------------------- buffer */

void DeviceAudioOut::audioIn(void *param, size_t, struct audio_data *data)
{
	auto *self = static_cast<DeviceAudioOut *>(param);
	if (data && data->frames && data->data[0])
		self->push(reinterpret_cast<const float *>(data->data[0]), data->frames);
}

void DeviceAudioOut::push(const float *in, uint32_t frames)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const size_t cap = m_ring.size() / kChannels;
	if (frames >= cap) {
		in += (size_t)(frames - cap + 1) * kChannels;
		frames = (uint32_t)(cap - 1);
	}
	if (m_frames + frames > cap) { /* never happens with the limit below, but stay safe */
		const size_t drop = m_frames + frames - cap;
		m_head = (m_head + drop) % cap;
		m_frames -= drop;
	}
	size_t tail = (m_head + m_frames) % cap;
	for (uint32_t i = 0; i < frames;) {
		const size_t run = std::min<size_t>(frames - i, cap - tail);
		std::memcpy(m_ring.data() + tail * kChannels, in + (size_t)i * kChannels,
			    run * kChannels * sizeof(float));
		i += (uint32_t)run;
		tail = (tail + run) % cap;
	}
	m_frames += frames;
	/* How unevenly OBS hands audio over: normally a block every ~21 ms, but on a busy computer
	 * OBS's audio thread (which also feeds every audio encoder) falls behind and then catches
	 * up in a burst. The buffer must bridge the longest recent wait, so it grows to cover it
	 * (at most 200 ms) and shrinks back by 0.5 ms a second once delivery is even again. A wait
	 * of over 250 ms is a hiccup, not unevenness: it is not followed. */
	const uint64_t now = os_gettime_ns();
	if (m_lastPushNs && now > m_lastPushNs) {
		const double gapMs = (double)(now - m_lastPushNs) / 1e6;
		m_peakGapMs = std::max(m_peakGapMs - gapMs * 0.0005, gapMs < 250.0 ? gapMs : 0.0);
		const double targetMs = std::clamp(m_peakGapMs + 15.0, 45.0, 200.0);
		m_target = (uint32_t)(targetMs * (double)m_rate / 1000.0);
	}
	m_lastPushNs = now;
	if (m_frames > m_target + m_rate / 10) { /* far too full (the device stalled): skip ahead */
		const size_t drop = m_frames - m_target;
		m_head = (m_head + drop) % cap;
		m_frames -= drop;
		m_avgFill = -1.0;
		if (!m_priming) /* not while the device is still starting */
			m_skipCount++;
	}
}

int DeviceAudioOut::heldBackMs()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return (int)((uint64_t)m_target * 1000 / m_rate);
}

QString DeviceAudioOut::stats()
{
	std::lock_guard<std::mutex> lock(m_mutex);
	return QStringLiteral("buffer %1 ms (aiming for %2 ms), clock offset %3 ppm, ran dry %4x, skipped ahead %5x")
		.arg(QString::number((m_avgFill < 0.0 ? (double)m_frames : m_avgFill) * 1000.0 / (double)m_rate, 'f', 1),
		     QString::number((double)m_target * 1000.0 / (double)m_rate, 'f', 0),
		     QString::number(m_drift * 1e6, 'f', 1), QString::number(m_dryCount),
		     QString::number(m_skipCount));
}

void DeviceAudioOut::pull(float *out, uint32_t frames)
{
	std::lock_guard<std::mutex> lock(m_mutex);
	const size_t cap = m_ring.size() / kChannels;
	if (m_priming && m_frames < m_target) {
		std::fill(out, out + (size_t)frames * kChannels, 0.0f);
		return;
	}
	if (m_priming) {
		m_priming = false;
		m_avgFill = -1.0;
	}
	/* Keep the buffer at its target level by playing a tiny bit faster when it fills up (the
	 * device is slower than OBS) and slower when it empties. The level is smoothed over ~2 s
	 * (OBS hands audio over in ~21 ms blocks, so it saw-tooths). A slow, critically damped
	 * control loop (settles in a few minutes) learns the real speed difference of the two
	 * clocks (m_drift) and keeps it, so the speed never wobbles audibly. */
	const double fill = (double)m_frames;
	if (m_avgFill < 0.0) {
		m_avgFill = fill;
		m_learnHold = m_rate * 5; /* just (re)started: let the level settle before learning */
	}
	const double dt = (double)frames / (double)m_rate;
	m_avgFill += (fill - m_avgFill) * std::min(1.0, dt / 2.0);
	if (m_avgFill > (double)m_target + 0.06 * (double)m_rate && m_frames > m_target) {
		/* well over 60 ms behind for a while (the computer was too busy to feed the device):
		 * catch up at once rather than play a whole minute that much late */
		const size_t drop = m_frames - m_target;
		m_head = (m_head + drop) % cap;
		m_frames -= drop;
		m_avgFill = (double)m_frames;
		m_learnHold = m_rate * 5;
		m_skipCount++;
	}
	const double errorSec = (m_avgFill - (double)m_target) / (double)m_rate;
	/* The steady part of the error is the clocks' speed difference: learned slowly. A hiccup
	 * (OBS or the device held up for a moment) is no clock: learning pauses for a few seconds
	 * after one, and a large error counts no more than 10 ms, so it can never be learned as a
	 * big speed difference (at most 1 ppm per second). */
	if (m_target > m_learnTarget + m_rate / 1000 || m_target + m_rate / 1000 < m_learnTarget) {
		/* the level aimed for moved by over 1 ms (OBS's delivery got more or less even): the
		 * difference is no clock either, and reaching the new level takes about a minute */
		m_learnTarget = m_target;
		m_learnHold = std::max(m_learnHold, m_rate * 60);
	}
	if (m_learnHold > 0)
		m_learnHold -= std::min<uint32_t>(m_learnHold, frames);
	else
		m_drift = std::clamp(m_drift + 1e-4 * std::clamp(errorSec, -0.01, 0.01) * dt, -0.002, 0.002);
	m_ratio = std::clamp(1.0 + m_drift + 0.02 * errorSec, 0.998, 1.002);

	/* 4-point Hermite interpolation between m_prev, [head], [head+1], [head+2] */
	uint32_t n = 0;
	while (n < frames) {
		if (m_frames < 3) { /* ran dry: silence, then wait for a little audio before playing on */
			std::fill(out + (size_t)n * kChannels, out + (size_t)frames * kChannels, 0.0f);
			m_priming = true;
			m_dryCount++;
			m_pos = 0.0;
			m_prev[0] = m_prev[1] = 0.0f;
			break;
		}
		const float *x0 = m_ring.data() + m_head * kChannels;
		const float *x1 = m_ring.data() + ((m_head + 1) % cap) * kChannels;
		const float *x2 = m_ring.data() + ((m_head + 2) % cap) * kChannels;
		const float t = (float)m_pos;
		for (uint32_t c = 0; c < kChannels; c++) {
			const float xm = m_prev[c];
			const float c1 = 0.5f * (x1[c] - xm);
			const float c2 = xm - 2.5f * x0[c] + 2.0f * x1[c] - 0.5f * x2[c];
			const float c3 = 0.5f * (x2[c] - xm) + 1.5f * (x0[c] - x1[c]);
			out[(size_t)n * kChannels + c] = ((c3 * t + c2) * t + c1) * t + x0[c];
		}
		n++;
		m_pos += m_ratio;
		while (m_pos >= 1.0 && m_frames >= 3) {
			m_pos -= 1.0;
			m_prev[0] = m_ring[m_head * kChannels];
			m_prev[1] = m_ring[m_head * kChannels + 1];
			m_head = (m_head + 1) % cap;
			m_frames--;
		}
	}
}

/* ---------------------------------------------------------------- macOS */

#if defined(__APPLE__)

struct DeviceAudioOut::Backend {
	AudioQueueRef queue = nullptr;
	std::atomic<bool> stopping{false};

	static void fill(void *user, AudioQueueRef q, AudioQueueBufferRef b)
	{
		auto *self = static_cast<DeviceAudioOut *>(user);
		const UInt32 frames = b->mAudioDataBytesCapacity / (UInt32)(sizeof(float) * kChannels);
		self->pull(static_cast<float *>(b->mAudioData), frames);
		b->mAudioDataByteSize = frames * (UInt32)(sizeof(float) * kChannels);
		AudioQueueEnqueueBuffer(q, b, 0, nullptr);
	}
	static void runningChanged(void *user, AudioQueueRef q, AudioQueuePropertyID)
	{
		auto *self = static_cast<DeviceAudioOut *>(user);
		UInt32 running = 0, size = sizeof(running);
		if (AudioQueueGetProperty(q, kAudioQueueProperty_IsRunning, &running, &size) == noErr && !running &&
		    !self->m_backend->stopping)
			self->markDead(); /* the device went away */
	}

	QString start(DeviceAudioOut *self, const QString &deviceId, uint32_t rate)
	{
		AudioStreamBasicDescription desc = {};
		desc.mSampleRate = (Float64)rate;
		desc.mFormatID = kAudioFormatLinearPCM;
		desc.mFormatFlags = kAudioFormatFlagIsFloat | kAudioFormatFlagIsPacked;
		desc.mBytesPerPacket = (UInt32)(sizeof(float) * kChannels);
		desc.mFramesPerPacket = 1;
		desc.mBytesPerFrame = (UInt32)(sizeof(float) * kChannels);
		desc.mChannelsPerFrame = kChannels;
		desc.mBitsPerChannel = 32;
		OSStatus st = AudioQueueNewOutput(&desc, fill, self, nullptr, nullptr, 0, &queue);
		if (st != noErr)
			return QStringLiteral("Could not open the sound output (error %1)").arg((int)st);
		if (deviceId != "default") {
			const QByteArray uid = deviceId.toUtf8();
			CFStringRef cf = CFStringCreateWithBytes(nullptr, (const UInt8 *)uid.constData(), uid.size(),
								 kCFStringEncodingUTF8, false);
			st = AudioQueueSetProperty(queue, kAudioQueueProperty_CurrentDevice, &cf, sizeof(cf));
			CFRelease(cf);
			if (st != noErr)
				return QStringLiteral("The sound device is not available (error %1)").arg((int)st);
		}
		/* say plainly that this is left + right: without it some HDMI devices put it all on one side */
		AudioChannelLayout layout = {};
		layout.mChannelLayoutTag = kAudioChannelLayoutTag_Stereo;
		AudioQueueSetProperty(queue, kAudioQueueProperty_ChannelLayout, &layout, sizeof(layout));
		AudioQueueAddPropertyListener(queue, kAudioQueueProperty_IsRunning, runningChanged, self);
		const UInt32 bytes = (UInt32)(sizeof(float) * kChannels * (rate / 100)); /* 10 ms each */
		for (int i = 0; i < 3; i++) {
			AudioQueueBufferRef b = nullptr;
			if (AudioQueueAllocateBuffer(queue, bytes, &b) != noErr)
				return QStringLiteral("Could not open the sound output (no buffer)");
			fill(self, queue, b);
		}
		st = AudioQueueStart(queue, nullptr);
		if (st != noErr)
			return QStringLiteral("Could not start the sound output (error %1)").arg((int)st);
		return QString();
	}
	void stop()
	{
		if (!queue)
			return;
		stopping = true;
		AudioQueueStop(queue, true);
		AudioQueueDispose(queue, true);
		queue = nullptr;
	}
};

/* ---------------------------------------------------------------- Windows */

#elif defined(_WIN32)

template<class T> static void releaseCom(T *&p)
{
	if (p) {
		p->Release();
		p = nullptr;
	}
}

struct DeviceAudioOut::Backend {
	std::thread thread;
	std::atomic<bool> stopping{false};

	void run(DeviceAudioOut *self, QString deviceId, uint32_t rate, std::promise<QString> started)
	{
		const HRESULT coInit = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		IMMDeviceEnumerator *en = nullptr;
		IMMDevice *dev = nullptr;
		IAudioClient *client = nullptr;
		IAudioRenderClient *render = nullptr;
		HANDLE event = CreateEventW(nullptr, FALSE, FALSE, nullptr);
		QString error;
		UINT32 bufFrames = 0;
		HRESULT hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
					      __uuidof(IMMDeviceEnumerator), reinterpret_cast<void **>(&en));
		if (SUCCEEDED(hr))
			hr = deviceId == "default" ? en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)
						   : en->GetDevice(reinterpret_cast<LPCWSTR>(deviceId.utf16()), &dev);
		if (FAILED(hr))
			error = "The sound device is not available";
		if (error.isEmpty()) {
			hr = dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr,
					   reinterpret_cast<void **>(&client));
			WAVEFORMATEX wf = {};
			wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
			wf.nChannels = (WORD)kChannels;
			wf.nSamplesPerSec = rate;
			wf.wBitsPerSample = 32;
			wf.nBlockAlign = (WORD)(kChannels * sizeof(float));
			wf.nAvgBytesPerSec = rate * wf.nBlockAlign;
			/* Windows converts to the device's own format and rate */
			if (SUCCEEDED(hr))
				hr = client->Initialize(AUDCLNT_SHAREMODE_SHARED,
							AUDCLNT_STREAMFLAGS_EVENTCALLBACK |
								AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
								AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY,
							300000 /* 30 ms */, 0, &wf, nullptr);
			if (SUCCEEDED(hr))
				hr = client->SetEventHandle(event);
			if (SUCCEEDED(hr))
				hr = client->GetBufferSize(&bufFrames);
			if (SUCCEEDED(hr))
				hr = client->GetService(__uuidof(IAudioRenderClient),
							reinterpret_cast<void **>(&render));
			if (SUCCEEDED(hr))
				hr = client->Start();
			if (FAILED(hr))
				error = QStringLiteral("Could not open the sound device (0x%1)")
						.arg(QString::number((unsigned long)hr, 16));
		}
		started.set_value(error);
		while (error.isEmpty() && !stopping) {
			WaitForSingleObject(event, 200);
			if (stopping)
				break;
			UINT32 padding = 0;
			hr = client->GetCurrentPadding(&padding);
			BYTE *data = nullptr;
			const UINT32 room = SUCCEEDED(hr) && bufFrames > padding ? bufFrames - padding : 0;
			if (SUCCEEDED(hr) && room > 0) {
				hr = render->GetBuffer(room, &data);
				if (SUCCEEDED(hr)) {
					self->pull(reinterpret_cast<float *>(data), room);
					hr = render->ReleaseBuffer(room, 0);
				}
			}
			if (FAILED(hr)) { /* unplugged, or the device was changed */
				self->markDead();
				break;
			}
		}
		if (client)
			client->Stop();
		releaseCom(render);
		releaseCom(client);
		releaseCom(dev);
		releaseCom(en);
		if (event)
			CloseHandle(event);
		if (SUCCEEDED(coInit))
			CoUninitialize();
	}
	QString start(DeviceAudioOut *self, const QString &deviceId, uint32_t rate)
	{
		std::promise<QString> started;
		std::future<QString> result = started.get_future();
		thread = std::thread(&Backend::run, this, self, deviceId, rate, std::move(started));
		return result.get();
	}
	void stop()
	{
		stopping = true;
		if (thread.joinable())
			thread.join();
	}
};

/* ---------------------------------------------------------------- Linux */

#else

namespace {
/* the parts of <pulse/simple.h> used here (a stable C interface) */
struct PaSampleSpec {
	int format; /* PA_SAMPLE_FLOAT32LE = 5 */
	uint32_t rate;
	uint8_t channels;
};
struct PaBufferAttr {
	uint32_t maxlength, tlength, prebuf, minreq, fragsize;
};
using PaSimpleNew = void *(*)(const char *, const char *, int, const char *, const char *, const PaSampleSpec *,
			      const void *, const PaBufferAttr *, int *);
using PaSimpleWrite = int (*)(void *, const void *, size_t, int *);
using PaSimpleFree = void (*)(void *);

struct Pulse {
	void *lib = nullptr;
	PaSimpleNew create = nullptr;
	PaSimpleWrite write = nullptr;
	PaSimpleFree destroy = nullptr;
	bool load()
	{
		if (lib)
			return true;
		lib = dlopen("libpulse-simple.so.0", RTLD_NOW | RTLD_LOCAL);
		if (!lib)
			return false;
		create = reinterpret_cast<PaSimpleNew>(dlsym(lib, "pa_simple_new"));
		write = reinterpret_cast<PaSimpleWrite>(dlsym(lib, "pa_simple_write"));
		destroy = reinterpret_cast<PaSimpleFree>(dlsym(lib, "pa_simple_free"));
		if (create && write && destroy)
			return true;
		dlclose(lib);
		lib = nullptr;
		return false;
	}
};
Pulse g_pulse; /* kept loaded once used */
} // namespace

struct DeviceAudioOut::Backend {
	std::thread thread;
	void *stream = nullptr;
	std::atomic<bool> stopping{false};

	QString start(DeviceAudioOut *self, const QString &deviceId, uint32_t rate)
	{
		if (!g_pulse.load())
			return QStringLiteral("Sound needs PulseAudio or PipeWire (libpulse-simple was not found)");
		PaSampleSpec spec = {5, rate, (uint8_t)kChannels};
		const uint32_t bytes40ms = (uint32_t)(rate / 25 * kChannels * sizeof(float));
		PaBufferAttr attr = {UINT32_MAX, bytes40ms, UINT32_MAX, UINT32_MAX, UINT32_MAX};
		const QByteArray dev = deviceId.toUtf8();
		int err = 0;
		stream = g_pulse.create(nullptr, "Tallyfox Studio", 1 /* playback */,
					deviceId == "default" ? nullptr : dev.constData(), "Display output", &spec,
					nullptr, &attr, &err);
		if (!stream)
			return QStringLiteral("Could not open the sound device (PulseAudio error %1)").arg(err);
		thread = std::thread([this, self, rate]() {
			std::vector<float> buf((size_t)(rate / 100) * kChannels); /* 10 ms */
			while (!stopping) {
				self->pull(buf.data(), (uint32_t)(buf.size() / kChannels));
				int e = 0; /* blocks while the server's buffer is full: paced by the device */
				if (g_pulse.write(stream, buf.data(), buf.size() * sizeof(float), &e) < 0) {
					self->markDead();
					break;
				}
			}
		});
		return QString();
	}
	void stop()
	{
		stopping = true;
		if (thread.joinable())
			thread.join();
		if (stream)
			g_pulse.destroy(stream);
		stream = nullptr;
	}
};

#endif

/* ---------------------------------------------------------------- open / close */

std::unique_ptr<DeviceAudioOut> DeviceAudioOut::open(audio_t *audio, size_t mixIdx, const QString &deviceId,
						     QString &error)
{
	if (!audio || deviceId.isEmpty()) {
		error = "No sound to play";
		return nullptr;
	}
	std::unique_ptr<DeviceAudioOut> d(new DeviceAudioOut());
	d->m_audio = audio;
	d->m_mix = mixIdx;
	d->m_deviceId = deviceId;
	d->m_rate = audio_output_get_sample_rate(audio);
	if (d->m_rate == 0)
		d->m_rate = 48000;
	/* OBS hands over audio in blocks of 1024 frames (21 ms at 48 kHz) */
	d->m_target = d->m_rate * 45 / 1000;
	d->m_ring.assign((size_t)d->m_rate * kChannels, 0.0f); /* 1 s */
	d->m_backend = std::make_unique<Backend>();
	error = d->m_backend->start(d.get(), deviceId, d->m_rate);
	if (!error.isEmpty())
		return nullptr; /* the destructor stops what was started */
	audio_convert_info conv = {};
	conv.samples_per_sec = d->m_rate;
	conv.format = AUDIO_FORMAT_FLOAT;
	conv.speakers = SPEAKERS_STEREO;
	if (!audio_output_connect(audio, mixIdx, &conv, audioIn, d.get())) {
		error = "Could not take the audio mix";
		return nullptr;
	}
	d->m_connected = true;
	return d;
}

DeviceAudioOut::~DeviceAudioOut()
{
	if (m_connected)
		audio_output_disconnect(m_audio, m_mix, audioIn, this); /* waits for a callback in progress */
	if (m_backend)
		m_backend->stop();
}
