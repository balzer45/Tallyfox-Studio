/*
 * Tallyfox Studio - OBS's global audio devices (see global-audio.hpp)
 */
#include "global-audio.hpp"
#include <util/config-file.h>
#include <obs-frontend-api.h>
#include "engine.hpp"
#include "settings.hpp"
#include "audio-monitor.hpp"
#include "plugin-support.h"

#include <obs-module.h>
#include <obs.hpp>
#include <QMessageBox>
#include <QPointer>
#include <QTimer>
#include <algorithm>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <mmdeviceapi.h>
#endif

namespace {

/* OBS's frontend puts Desktop Audio 1-2 and Mic/Aux 1-4 on output channels 1-6 */
constexpr int kFirstGlobalChannel = 1;
constexpr int kLastGlobalChannel = 6;

QTimer *s_timer = nullptr;
bool s_warned = false;

const char *const kOutputCaptureIds[] = {"wasapi_output_capture", "pulse_output_capture",
					 "coreaudio_output_capture"};

bool isOutputCapture(obs_source_t *s)
{
	const char *id = obs_source_get_unversioned_id(s);
	if (!id)
		return false;
	for (const char *c : kOutputCaptureIds)
		if (strcmp(id, c) == 0)
			return true;
	return false;
}

#ifdef _WIN32
QString defaultRenderDeviceId()
{
	QString result;
	bool uninit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
	IMMDeviceEnumerator *en = nullptr;
	if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
				       __uuidof(IMMDeviceEnumerator), (void **)&en)) &&
	    en) {
		IMMDevice *dev = nullptr;
		if (SUCCEEDED(en->GetDefaultAudioEndpoint(eRender, eConsole, &dev)) && dev) {
			LPWSTR id = nullptr;
			if (SUCCEEDED(dev->GetId(&id)) && id) {
				result = QString::fromWCharArray(id);
				CoTaskMemFree(id);
			}
			dev->Release();
		}
		en->Release();
	}
	if (uninit)
		CoUninitialize();
	return result;
}
#endif

/* the same playback device, whichever way it is written */
QString normalizeDevice(QString id)
{
	if (id.isEmpty() || id == QLatin1String("default")) {
#ifdef _WIN32
		QString def = defaultRenderDeviceId();
		return def.isEmpty() ? QStringLiteral("default") : def.toLower();
#else
		return QStringLiteral("default");
#endif
	}
	if (id.endsWith(QLatin1String(".monitor"))) /* PulseAudio/PipeWire: "<sink>.monitor" records <sink> */
		id.chop(8);
	return id.toLower();
}

QString monitoringDevice(QString *name = nullptr)
{
	const char *n = nullptr, *id = nullptr;
	obs_get_audio_monitoring_device(&n, &id);
	if (name)
		*name = n && *n ? QString::fromUtf8(n) : QStringLiteral("Default");
	return QString::fromUtf8(id ? id : "default");
}

QString sourceDevice(obs_source_t *s)
{
	OBSDataAutoRelease st = obs_source_get_settings(s);
	return QString::fromUtf8(obs_data_get_string(st, "device_id"));
}

template<typename F> void forEachGlobal(F &&f)
{
	for (int ch = kFirstGlobalChannel; ch <= kLastGlobalChannel; ch++) {
		OBSSourceAutoRelease s = obs_get_output_source(ch);
		if (s && (obs_source_get_output_flags(s) & OBS_SOURCE_AUDIO))
			f(s.Get());
	}
}

QString busList(uint32_t mixers)
{
	QStringList b;
	for (int i = 0; i < kAudioBuses; i++)
		if (mixers & (1u << i))
			b << OpenMixEngine::busName(i);
	return b.isEmpty() ? QStringLiteral("none") : b.join(',');
}

} // namespace

void GlobalAudio::apply(bool restore)
{
	const int mode = OpenMixSettings::get().obsGlobalAudio;
	forEachGlobal([&](obs_source_t *s) {
		if (!isOutputCapture(s))
			return; /* Mic/Aux is often the host's voice, which callers should hear: leave it */
		uint32_t cur = obs_source_get_audio_mixers(s);
		uint32_t want = cur;
		if (mode == MasterOnly)
			/* off buses A-E; stays off Master if the user took it off there */
			want = restore ? 1u : (cur & 1u);
		else if (mode == Off)
			want = 0;
		else if (restore)
			want = kAllAudioBuses;
		if (want != cur) {
			obs_source_set_audio_mixers(s, want);
			obs_log(LOG_INFO, "OBS audio device '%s' now on bus(es) %s (Tallyfox Settings → Audio)",
				obs_source_get_name(s), busList(want).toUtf8().constData());
		}
	});
}

void GlobalAudio::start()
{
	(void)lowLatencyRunning(); /* OBS 30: note the setting OBS started with */
	if (s_timer)
		return;
	s_timer = new QTimer();
	s_timer->setInterval(2000);
	QObject::connect(s_timer, &QTimer::timeout, []() { apply(); });
	s_timer->start();
	apply();
}

void GlobalAudio::stop()
{
	delete s_timer;
	s_timer = nullptr;
}

GlobalAudio::Loop GlobalAudio::findLoop()
{
	Loop loop;
	QString monName;
	const QString mon = normalizeDevice(monitoringDevice(&monName));
	auto check = [&](obs_source_t *s) {
		if (loop.found() || !s || !isOutputCapture(s) || !obs_source_enabled(s) || obs_source_muted(s))
			return;
		uint32_t mixers = obs_source_get_audio_mixers(s) & kAllAudioBuses;
		if (!mixers || obs_source_get_volume(s) <= 0.0f)
			return;
		if (normalizeDevice(sourceDevice(s)) != mon)
			return;
		loop.sourceName = QString::fromUtf8(obs_source_get_name(s));
		loop.deviceName = monName;
		loop.buses = mixers;
	};
	forEachGlobal(check);
	if (ENGINE->isInitialized())
		for (int i = 0; i < ENGINE->inputCount() && !loop.found(); i++)
			if (Input *in = ENGINE->inputAt(i))
				check(in->source);
	return loop;
}

void GlobalAudio::warnIfLoop()
{
	Loop loop = findLoop();
	if (!loop.found())
		return;
	obs_log(LOG_WARNING,
		"Headphone loop: '%s' records the monitoring device '%s' and is on bus(es) %s, so what you "
		"listen to is mixed back in",
		loop.sourceName.toUtf8().constData(), loop.deviceName.toUtf8().constData(),
		busList(loop.buses).toUtf8().constData());
	if (s_warned)
		return;
	s_warned = true;
	QTimer::singleShot(0, [loop]() {
		auto *box = new QMessageBox(QMessageBox::Warning, "Tallyfox Studio - headphones",
					    QStringLiteral(
						    "<b>What you listen to is being mixed back into your show.</b><br><br>"
						    "'%1' records <b>%2</b>, the same device your headphones play on, "
						    "and it is on bus %3. So anything you put on the headphones (a "
						    "caller's mic, a bus) is recorded again and sent out, and callers "
						    "can hear themselves.<br><br>Fix it with one of these:<ul>"
						    "<li>In OBS <b>Settings → Audio → Advanced</b>, set <b>Monitoring "
						    "Device</b> to a different output than Desktop Audio (for example "
						    "your headset, if Desktop Audio is your speakers).</li>"
						    "<li>Or set <b>Desktop Audio</b> to <i>Disabled</i> in OBS "
						    "Settings → Audio, and add only the program audio you need as "
						    "Tallyfox inputs (for example Application Audio Capture).</li>"
						    "<li>Or in <b>Tallyfox Settings → Audio</b>, set OBS Desktop Audio "
						    "to <i>Off</i>.</li></ul>")
						    .arg(loop.sourceName.toHtmlEscaped(), loop.deviceName.toHtmlEscaped(),
							 busList(loop.buses)),
					    QMessageBox::Ok);
		box->setAttribute(Qt::WA_DeleteOnClose);
		box->setModal(false);
		box->show();
	});
}

static config_t *obsUserConfig()
{
#if LIBOBS_API_MAJOR_VER >= 31
	return obs_frontend_get_user_config();
#else
	return obs_frontend_get_global_config();
#endif
}

bool GlobalAudio::lowLatencySaved()
{
	config_t *c = obsUserConfig();
	return c && config_get_bool(c, "Audio", "LowLatencyAudioBuffering");
}

void GlobalAudio::setLowLatencySaved(bool on)
{
	config_t *c = obsUserConfig();
	if (!c)
		return;
	config_set_bool(c, "Audio", "LowLatencyAudioBuffering", on);
	config_save_safe(c, "tmp", nullptr);
}

bool GlobalAudio::lowLatencyRunning()
{
#if LIBOBS_API_MAJOR_VER >= 31
	obs_audio_info2 ai = {};
	return obs_get_audio_info2(&ai) && ai.fixed_buffering;
#else
	static const bool atStart = lowLatencySaved(); /* OBS 30 can't say; it read the setting at start */
	return atStart;
#endif
}

QStringList GlobalAudio::describe()
{
	QStringList out;
	out << QStringLiteral("Audio buffering: %1%2%3")
		       .arg(lowLatencyRunning() ? QStringLiteral("low latency (fixed)")
						: QStringLiteral("dynamic (grows up to 960 ms when a source is late)"),
			    lowLatencySaved() != lowLatencyRunning() ? QStringLiteral(", changes when OBS restarts")
								      : QString(),
			    bufferingMs() > 0 ? QStringLiteral(", now %1 ms (last grown by '%2')")
							.arg(QString::number(bufferingMs()), bufferingSource())
					      : QString());
	static const char *modes[] = {"Master only", "Master and all buses", "off"};
	int mode = OpenMixSettings::get().obsGlobalAudio;
	QString monName;
	QString monId = monitoringDevice(&monName);
	out << QStringLiteral("Headphones: device '%1' (%2), listening to: %3")
		       .arg(monName, monId == QLatin1String("default") ? "default" : "chosen",
			    AUDIOMON->any() ? AUDIOMON->targets().join(", ") : QStringLiteral("nothing"));
	out << QStringLiteral("OBS global audio devices (Desktop Audio setting: %1):").arg(modes[std::clamp(mode, 0, 2)]);
	bool any = false;
	forEachGlobal([&](obs_source_t *s) {
		any = true;
		out << QStringLiteral("  %1 [%2] device %3, buses %4%5%6")
			       .arg(QString::fromUtf8(obs_source_get_name(s)),
				    QString::fromUtf8(obs_source_get_unversioned_id(s)),
				    sourceDevice(s) == QLatin1String("default") ? QStringLiteral("default")
										: QStringLiteral("chosen"),
				    busList(obs_source_get_audio_mixers(s) & kAllAudioBuses),
				    obs_source_muted(s) ? QStringLiteral(", muted") : QString(),
				    obs_source_enabled(s) ? QString() : QStringLiteral(", disabled"));
	});
	if (!any)
		out << QStringLiteral("  none");
	Loop loop = findLoop();
	if (loop.found())
		out << QStringLiteral("  LOOP: '%1' records the headphone device and is on bus(es) %2")
			       .arg(loop.sourceName, busList(loop.buses));
	return out;
}

/* ---- audio buffering growth ---- */

#include <util/base.h>
#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace {
log_handler_t g_prevLog = nullptr;
void *g_prevLogParam = nullptr;
std::atomic<int> g_bufferingMs{0};
std::mutex g_bufSourceMutex;
QString g_bufSource;

void watchLog(int level, const char *format, va_list args, void *param)
{
	/* libobs: "adding %d milliseconds of audio buffering, total audio buffering is now %d
	 * milliseconds (source: %s)\n" */
	if (format && std::strstr(format, "total audio buffering is now")) {
		va_list copy;
		va_copy(copy, args);
		char line[512];
		vsnprintf(line, sizeof(line), format, copy);
		va_end(copy);
		const char *at = std::strstr(line, "is now ");
		int total = 0;
		if (at && std::sscanf(at + 7, "%d", &total) == 1 && total > g_bufferingMs.load()) {
			g_bufferingMs = total;
			if (const char *src = std::strstr(line, "(source: ")) {
				QString name = QString::fromUtf8(src + 9).trimmed();
				if (name.endsWith(')'))
					name.chop(1);
				std::lock_guard<std::mutex> lock(g_bufSourceMutex);
				g_bufSource = name;
			}
		}
	}
	if (g_prevLog)
		g_prevLog(level, format, args, param);
}
} // namespace

void GlobalAudio::watchBuffering()
{
	if (g_prevLog)
		return;
	base_get_log_handler(&g_prevLog, &g_prevLogParam);
	if (!g_prevLog)
		return;
	base_set_log_handler(watchLog, g_prevLogParam);
}

void GlobalAudio::unwatchBuffering()
{
	if (!g_prevLog)
		return;
	log_handler_t cur = nullptr;
	void *curParam = nullptr;
	base_get_log_handler(&cur, &curParam);
	if (cur == watchLog) /* another plugin hooked in after: leave the chain alone */
		base_set_log_handler(g_prevLog, g_prevLogParam);
	g_prevLog = nullptr;
}

int GlobalAudio::bufferingMs()
{
	return g_bufferingMs.load();
}

QString GlobalAudio::bufferingSource()
{
	std::lock_guard<std::mutex> lock(g_bufSourceMutex);
	return g_bufSource;
}
