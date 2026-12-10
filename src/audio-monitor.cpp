/*
 * Tallyfox Studio - headphone monitoring (see audio-monitor.hpp)
 */
#include "audio-monitor.hpp"
#include "engine.hpp"
#include "global-audio.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <QPointer>
#include <QSignalBlocker>
#include <algorithm>

/* ---------------------------------------------------------------- source type */

static const char *listenGetName(void *)
{
	return "Tallyfox Headphones";
}

static void *listenCreate(obs_data_t *, obs_source_t *source)
{
	return source; /* nothing to keep: audio is pushed from outside */
}

static void listenDestroy(void *) {}

void AudioMonitor::registerSourceType()
{
	obs_source_info info = {};
	info.id = "openmix_listen";
	info.type = OBS_SOURCE_TYPE_INPUT;
	info.output_flags = OBS_SOURCE_AUDIO | OBS_SOURCE_DO_NOT_DUPLICATE | OBS_SOURCE_CAP_DISABLED;
	info.get_name = listenGetName;
	info.create = listenCreate;
	info.destroy = listenDestroy;
	obs_register_source(&info);
}

/* ---------------------------------------------------------------- singleton */

static AudioMonitor *s_instance = nullptr;

AudioMonitor *AudioMonitor::instance()
{
	if (!s_instance)
		s_instance = new AudioMonitor();
	return s_instance;
}

void AudioMonitor::destroyInstance()
{
	if (!s_instance)
		return;
	delete s_instance;
	s_instance = nullptr;
}

AudioMonitor::AudioMonitor() : m_levels(std::make_shared<AudioLevels>())
{
	m_levelTimer.setInterval(40);
	connect(&m_levelTimer, &QTimer::timeout, this, &AudioMonitor::updateLevels);
}

AudioMonitor::~AudioMonitor()
{
	for (auto &l : m_listeners)
		stop(l.get());
	m_listeners.clear();
}

static void headphoneMeterCallback(void *param, const float magnitude[MAX_AUDIO_CHANNELS],
				   const float peak[MAX_AUDIO_CHANNELS], const float[MAX_AUDIO_CHANNELS])
{
	auto *lv = static_cast<AudioLevels *>(param);
	lv->peakL = peak[0];
	lv->peakR = peak[1];
	lv->magL = magnitude[0];
	lv->magR = magnitude[1];
}

/* the headphone meter shows the loudest of everything being heard */
void AudioMonitor::updateLevels()
{
	float pl = -100.0f, pr = -100.0f, ml = -100.0f, mr = -100.0f;
	for (auto &l : m_listeners) {
		if (l->tapsFor >= 0) {
			updateGains(l.get());
			if (l->bus < 0) { /* heard through the taps: its level is theirs */
				float a = -100.0f, b = -100.0f, c = -100.0f, d = -100.0f;
				for (auto &t : l->taps) {
					if (t->gain.load(std::memory_order_relaxed) <= 0.0f)
						continue; /* not sending: its meter holds an old value */
					a = std::max(a, t->levels->peakL.load());
					b = std::max(b, t->levels->peakR.load());
					c = std::max(c, t->levels->magL.load());
					d = std::max(d, t->levels->magR.load());
				}
				l->levels->peakL = a;
				l->levels->peakR = b;
				l->levels->magL = c;
				l->levels->magR = d;
			}
		}
		if (!l->source)
			continue;
		pl = std::max(pl, l->levels->peakL.load());
		pr = std::max(pr, l->levels->peakR.load());
		ml = std::max(ml, l->levels->magL.load());
		mr = std::max(mr, l->levels->magR.load());
	}
	m_levels->peakL = pl;
	m_levels->peakR = pr;
	m_levels->magL = ml;
	m_levels->magR = mr;
	if (m_listeners.empty())
		m_levelTimer.stop();
}

/* ---------------------------------------------------------------- audio paths */

void AudioMonitor::busAudio(void *param, size_t, struct audio_data *data)
{
	push(static_cast<Listener *>(param), data);
}

void AudioMonitor::captureAudio(void *param, obs_source_t *, const struct audio_data *data, bool)
{
	/* pre-fader listen: heard even when the source is muted or off air */
	push(static_cast<Listener *>(param), data);
}

void AudioMonitor::push(Listener *l, const struct audio_data *data)
{
	if (!data || !data->frames)
		return;
	std::lock_guard<std::mutex> lock(l->pushMutex);
	if (!l->source)
		return;
	obs_source_audio a = {};
	if (l->gained) {
		/* a bus tap: the input as the bus has it, ramped so fader moves don't click */
		const float g1 = l->gain.load(std::memory_order_relaxed);
		const float g0 = l->rampFrom;
		l->rampFrom = g1;
		if (g0 <= 0.0f && g1 <= 0.0f)
			return; /* not on this bus right now: send nothing */
		const uint32_t n = data->frames;
		l->scratch.resize((size_t)n * l->channels);
		for (uint32_t c = 0; c < l->channels && c < MAX_AV_PLANES; c++) {
			const float *in = reinterpret_cast<const float *>(data->data[c]);
			float *out = l->scratch.data() + (size_t)c * n;
			if (!in) {
				std::fill(out, out + n, 0.0f);
			} else {
				const float step = (g1 - g0) / (float)n;
				for (uint32_t i = 0; i < n; i++)
					out[i] = in[i] * (g0 + step * (float)i);
			}
			a.data[c] = reinterpret_cast<const uint8_t *>(out);
		}
	} else {
		for (uint32_t c = 0; c < l->channels && c < MAX_AV_PLANES; c++)
			a.data[c] = data->data[c];
	}
	a.frames = data->frames;
	a.speakers = l->speakers;
	a.format = AUDIO_FORMAT_FLOAT_PLANAR;
	a.samples_per_sec = l->rate;
	a.timestamp = os_gettime_ns();
	obs_source_output_audio(l->source, &a);
}

static OBSSource sourceForTarget(const QString &target)
{
	if (target.startsWith("input:")) {
		Input *in = ENGINE->inputByKey(target.mid(6));
		return in ? in->source : OBSSource();
	}
	if (target.startsWith("obs:")) {
		OBSSourceAutoRelease src = obs_get_source_by_uuid(target.mid(4).toUtf8().constData());
		return OBSSource(src.Get());
	}
	return OBSSource();
}

static bool targetExists(const QString &target)
{
	if (target.startsWith("bus:")) {
		bool ok = false;
		int bus = target.mid(4).toInt(&ok);
		return ok && bus >= 0 && bus < kAudioBuses;
	}
	return sourceForTarget(target) != nullptr;
}

bool AudioMonitor::hook(Listener *l)
{
	if (l->target.startsWith("bus:")) {
		l->tapsFor = l->target.mid(4).toInt();
		syncTaps(l);
		return true;
	}
	OBSSource src = sourceForTarget(l->target);
	if (!src || !(obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO))
		return false;
	obs_source_add_audio_capture_callback(src, captureAudio, l);
	OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(src);
	l->captured = weak.Get();
	return true;
}

void AudioMonitor::unhook(Listener *l)
{
	for (auto &t : l->taps)
		stop(t.get());
	l->taps.clear();
	/* both removals wait for a callback in progress, so l stays valid for them */
	if (l->bus >= 0) {
		obs_remove_raw_audio_callback((size_t)l->bus, busAudio, l);
		l->bus = -1;
	}
	if (l->captured) {
		OBSSourceAutoRelease src = obs_weak_source_get_source(l->captured);
		if (src)
			obs_source_remove_audio_capture_callback(src, captureAudio, l);
		l->captured = nullptr;
	}
}

bool AudioMonitor::start(Listener *l)
{
	if (!l->source) {
		obs_audio_info ai = {};
		if (obs_get_audio_info(&ai)) {
			l->rate = ai.samples_per_sec;
			l->speakers = ai.speakers;
		}
		l->channels = (uint32_t)get_audio_channels(l->speakers);
		if (l->channels == 0)
			l->channels = 2;
		OBSSourceAutoRelease src = obs_source_create_private("openmix_listen", "Tallyfox Headphones", nullptr);
		if (!src) {
			blog(LOG_WARNING, "[Tallyfox] could not create a headphone source");
			return false;
		}
		obs_source_set_audio_mixers(src, 0); /* never in a mix, only on the monitoring device */
		/* deprecated in newer OBS (which still honours it); kept for OBS 31 */
#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#elif defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
		obs_source_set_monitoring_type(src, OBS_MONITORING_TYPE_MONITOR_ONLY);
#if defined(_MSC_VER)
#pragma warning(pop)
#elif defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
		obs_source_set_volume(src, m_volume);
		obs_source_inc_active(src); /* the monitor only plays sources that are active */
		l->meter = obs_volmeter_create(OBS_FADER_LOG);
		obs_volmeter_attach_source(l->meter, src);
		obs_volmeter_add_callback(l->meter, headphoneMeterCallback, l->levels.get());
		std::lock_guard<std::mutex> lock(l->pushMutex);
		l->source = src.Get();
	}
	hook(l);
	m_levelTimer.start();
	return true;
}

void AudioMonitor::stop(Listener *l)
{
	unhook(l);
	OBSSource src;
	{
		std::lock_guard<std::mutex> lock(l->pushMutex);
		src = l->source;
		l->source = nullptr;
	}
	if (l->meter) {
		obs_volmeter_remove_callback(l->meter, headphoneMeterCallback, l->levels.get());
		obs_volmeter_detach_source(l->meter);
		obs_volmeter_destroy(l->meter);
		l->meter = nullptr;
	}
	if (src)
		obs_source_dec_active(src);
	l->levels->peakL = l->levels->peakR = l->levels->magL = l->levels->magR = -100.0f;
}

AudioMonitor::Listener *AudioMonitor::find(const QString &target) const
{
	for (auto &l : m_listeners)
		if (l->target == target)
			return l.get();
	return nullptr;
}

/* ---------------------------------------------------------------- choosing */

void AudioMonitor::setListening(const QString &target, bool on)
{
	m_running = true;
	Listener *l = find(target);
	if (on && !l && !target.isEmpty() && targetExists(target)) {
		auto nl = std::make_unique<Listener>();
		nl->target = target;
		nl->levels = std::make_shared<AudioLevels>();
		start(nl.get());
		m_listeners.push_back(std::move(nl));
		GlobalAudio::warnIfLoop();
	} else if (!on && l) {
		stop(l);
		for (size_t i = 0; i < m_listeners.size(); i++)
			if (m_listeners[i].get() == l) {
				m_listeners.erase(m_listeners.begin() + (std::ptrdiff_t)i);
				break;
			}
	} else {
		return;
	}
	if (m_listeners.empty())
		m_levels->peakL = m_levels->peakR = m_levels->magL = m_levels->magR = -100.0f;
	emit changed();
}

void AudioMonitor::listen(const QString &target)
{
	bool had = find(target) != nullptr;
	QStringList others = targets();
	others.removeAll(target);
	const QSignalBlocker block(this);
	for (const QString &t : others)
		setListening(t, false);
	if (!target.isEmpty() && !had)
		setListening(target, true);
	m_running = true;
	if (m_listeners.empty())
		m_levels->peakL = m_levels->peakR = m_levels->magL = m_levels->magR = -100.0f;
	QMetaObject::invokeMethod(this, [this]() { emit changed(); }, Qt::QueuedConnection);
}

void AudioMonitor::toggle(const QString &target)
{
	setListening(target, !isListening(target));
}

void AudioMonitor::off()
{
	listen(QString());
}

QStringList AudioMonitor::targets() const
{
	QStringList list;
	for (auto &l : m_listeners)
		list << l->target;
	return list;
}

bool AudioMonitor::isListening(const QString &target) const
{
	return !target.isEmpty() && find(target) != nullptr;
}

void AudioMonitor::reapply()
{
	if (!m_running)
		return;
	bool changedAny = false;
	for (size_t i = 0; i < m_listeners.size();) {
		Listener *l = m_listeners[i].get();
		if (l->target.startsWith("bus:")) {
			syncTaps(l);
			i++;
			continue;
		}
		OBSSource src = sourceForTarget(l->target);
		if (!src) {
			/* the input or source was removed */
			stop(l);
			m_listeners.erase(m_listeners.begin() + (std::ptrdiff_t)i);
			changedAny = true;
			continue;
		}
		OBSSourceAutoRelease cur = l->captured ? obs_weak_source_get_source(l->captured) : nullptr;
		if (!cur || cur.Get() != src.Get()) {
			/* the input's source was replaced, or got audio */
			unhook(l);
			hook(l);
		}
		i++;
	}
	if (changedAny)
		emit changed();
}

void AudioMonitor::shutdown()
{
	for (auto &l : m_listeners)
		stop(l.get());
	m_running = false;
	m_levels->peakL = m_levels->peakR = m_levels->magL = m_levels->magR = -100.0f;
}

/* ---------------------------------------------------------------- bus taps */

/* every source that can be on a bus: the inputs, and OBS's global audio (Desktop Audio, Mic/Aux) */
static QStringList tapTargets()
{
	QStringList list;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (in && in->source && (obs_source_get_output_flags(in->source) & OBS_SOURCE_AUDIO))
			list << QStringLiteral("input:") + in->key;
	}
	for (int ch = 1; ch <= 6; ch++) {
		OBSSourceAutoRelease s = obs_get_output_source(ch);
		if (s && (obs_source_get_output_flags(s) & OBS_SOURCE_AUDIO))
			list << QStringLiteral("obs:") + QString::fromUtf8(obs_source_get_uuid(s));
	}
	return list;
}

void AudioMonitor::syncTaps(Listener *l)
{
	const QStringList want = tapTargets();
	for (size_t i = 0; i < l->taps.size();) {
		Listener *t = l->taps[i].get();
		OBSSource src = want.contains(t->target) ? sourceForTarget(t->target) : OBSSource();
		if (!src) {
			stop(t);
			l->taps.erase(l->taps.begin() + (std::ptrdiff_t)i);
			continue;
		}
		OBSSourceAutoRelease cur = t->captured ? obs_weak_source_get_source(t->captured) : nullptr;
		if (!cur || cur.Get() != src.Get()) { /* the input's source was replaced */
			unhook(t);
			hook(t);
		}
		i++;
	}
	for (const QString &target : want) {
		bool have = false;
		for (auto &t : l->taps)
			have = have || t->target == target;
		if (have)
			continue;
		auto t = std::make_unique<Listener>();
		t->target = target;
		t->levels = std::make_shared<AudioLevels>();
		t->gained = true;
		if (start(t.get()))
			l->taps.push_back(std::move(t));
	}
	updateGains(l);
}

/* an input whose audio only exists inside OBS's mix (a nested OBS scene) is on the bus */
bool AudioMonitor::needsMix(int bus)
{
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!in || !in->source || !(in->audioBuses & (1u << bus)))
			continue;
		const uint32_t f = obs_source_get_output_flags(in->source);
		if ((f & OBS_SOURCE_AUDIO) && (f & OBS_SOURCE_COMPOSITE))
			return true;
	}
	return false;
}

void AudioMonitor::updateGains(Listener *l)
{
	const int bus = l->tapsFor;
	if (bus < 0)
		return;
	/* fall back to OBS's mix (late by OBS's audio buffering, but complete) when part of the
	 * bus can't be tapped */
	const bool mix = needsMix(bus);
	if (mix && l->bus < 0) {
		obs_add_raw_audio_callback((size_t)bus, nullptr, busAudio, l);
		l->bus = bus;
		blog(LOG_INFO, "[Tallyfox] Headphones: %s has a nested OBS scene, so it is heard from OBS's mix",
		     OpenMixEngine::busLongName(bus).toUtf8().constData());
	} else if (!mix && l->bus >= 0) {
		obs_remove_raw_audio_callback((size_t)l->bus, busAudio, l);
		l->bus = -1;
	}
	for (auto &t : l->taps) {
		float g = 0.0f;
		if (!mix) {
			if (t->target.startsWith("input:")) {
				const QString key = t->target.mid(6);
				Input *in = ENGINE->inputByKey(key);
				if (in && in->source && (in->audioBuses & (1u << bus)) && ENGINE->isAudible(key))
					g = obs_source_get_volume(in->source);
			} else {
				OBSSource src = sourceForTarget(t->target);
				if (src && !obs_source_muted(src) && (obs_source_get_audio_mixers(src) & (1u << bus)))
					g = obs_source_get_volume(src);
			}
		}
		t->gain.store(g, std::memory_order_relaxed);
	}
}

/* ---------------------------------------------------------------- description */

QString AudioMonitor::describe(const QString &target)
{
	if (target.isEmpty())
		return QStringLiteral("Off");
	if (target.startsWith("bus:"))
		return OpenMixEngine::busLongName(target.mid(4).toInt());
	if (target.startsWith("input:")) {
		QString key = target.mid(6);
		Input *in = ENGINE->inputByKey(key);
		if (!in)
			return QStringLiteral("Missing input (PFL)");
		return QStringLiteral("Input %1: %2 (PFL)").arg(ENGINE->indexOf(key) + 1).arg(in->title);
	}
	if (target.startsWith("obs:")) {
		OBSSourceAutoRelease src = obs_get_source_by_uuid(target.mid(4).toUtf8().constData());
		return src ? QStringLiteral("%1 (PFL)").arg(QString::fromUtf8(obs_source_get_name(src)))
			   : QStringLiteral("Missing source (PFL)");
	}
	return target;
}

QString AudioMonitor::describe() const
{
	if (m_listeners.empty())
		return QStringLiteral("Off");
	if (m_listeners.size() == 1)
		return describe(m_listeners[0]->target);
	QStringList names;
	for (auto &l : m_listeners)
		names << describe(l->target).remove(" (PFL)");
	return QStringLiteral("%1 sources: %2").arg(m_listeners.size()).arg(names.join(", "));
}

/* ---------------------------------------------------------------- level / device */

void AudioMonitor::setVolume(float mul)
{
	m_volume = std::clamp(mul, 0.0f, 1.0f);
	for (auto &l : m_listeners) {
		if (l->source)
			obs_source_set_volume(l->source, m_volume);
		for (auto &t : l->taps)
			if (t->source)
				obs_source_set_volume(t->source, m_volume);
	}
	emit changed();
}

QList<QPair<QString, QString>> AudioMonitor::devices()
{
	QList<QPair<QString, QString>> list;
	obs_enum_audio_monitoring_devices(
		[](void *p, const char *name, const char *id) {
			static_cast<QList<QPair<QString, QString>> *>(p)->append(
				{QString::fromUtf8(name), QString::fromUtf8(id)});
			return true;
		},
		&list);
	return list;
}

void AudioMonitor::setDevice(const QString &name, const QString &id)
{
	m_devName = name;
	m_devId = id;
	if (!id.isEmpty())
		obs_set_audio_monitoring_device(name.toUtf8().constData(), id.toUtf8().constData());
	emit changed();
}

QString AudioMonitor::deviceId() const
{
	const char *name = nullptr, *id = nullptr;
	obs_get_audio_monitoring_device(&name, &id);
	return id ? QString::fromUtf8(id) : QString();
}

QString AudioMonitor::deviceName() const
{
	const char *name = nullptr, *id = nullptr;
	obs_get_audio_monitoring_device(&name, &id);
	return name ? QString::fromUtf8(name) : QString();
}

/* ---------------------------------------------------------------- persistence */

void AudioMonitor::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const QString &t : targets()) {
		OBSDataAutoRelease item = obs_data_create();
		obs_data_set_string(item, "target", t.toUtf8().constData());
		obs_data_array_push_back(arr, item);
	}
	obs_data_set_array(data, "listening", arr);
	obs_data_set_double(data, "volume", m_volume);
	obs_data_set_string(data, "device_name", m_devName.toUtf8().constData());
	obs_data_set_string(data, "device_id", m_devId.toUtf8().constData());
}

void AudioMonitor::load(obs_data_t *data)
{
	obs_data_set_default_double(data, "volume", 1.0);
	m_volume = std::clamp((float)obs_data_get_double(data, "volume"), 0.0f, 1.0f);
	QString name = QString::fromUtf8(obs_data_get_string(data, "device_name"));
	QString id = QString::fromUtf8(obs_data_get_string(data, "device_id"));
	if (!id.isEmpty()) {
		/* only switch the device if it still exists */
		for (const auto &d : devices())
			if (d.second == id) {
				setDevice(name, id);
				break;
			}
	}
	QStringList wanted;
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "listening");
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease item = obs_data_array_item(arr, i);
		wanted << QString::fromUtf8(obs_data_get_string(item, "target"));
	}
	QString old = QString::fromUtf8(obs_data_get_string(data, "listen")); /* before several */
	if (!old.isEmpty() && !wanted.contains(old))
		wanted << old;

	/* start over: the previous scene collection's listeners were stopped by shutdown() */
	{
		const QSignalBlocker block(this);
		for (auto &l : m_listeners)
			stop(l.get());
		m_listeners.clear();
		for (const QString &t : wanted)
			setListening(t, true);
	}
	m_running = true;
	emit changed();
}
