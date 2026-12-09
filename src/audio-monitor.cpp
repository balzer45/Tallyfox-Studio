/*
 * OpenMix Studio - headphone monitoring (see audio-monitor.hpp)
 */
#include "audio-monitor.hpp"
#include "engine.hpp"

#include <obs-module.h>
#include <util/platform.h>
#include <QPointer>
#include <algorithm>

/* ---------------------------------------------------------------- source type */

static const char *listenGetName(void *)
{
	return "OpenMix Headphones";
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
	s_instance->shutdown();
	delete s_instance;
	s_instance = nullptr;
}

AudioMonitor::AudioMonitor() : m_levels(std::make_shared<AudioLevels>()) {}

AudioMonitor::~AudioMonitor()
{
	shutdown();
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

bool AudioMonitor::ensureSource()
{
	if (m_listen)
		return true;

	obs_audio_info ai = {};
	if (obs_get_audio_info(&ai)) {
		m_rate = ai.samples_per_sec;
		m_speakers = ai.speakers;
	}
	m_channels = (uint32_t)get_audio_channels(m_speakers);
	if (m_channels == 0)
		m_channels = 2;

	OBSSourceAutoRelease src = obs_source_create_private("openmix_listen", "OpenMix Headphones", nullptr);
	if (!src) {
		blog(LOG_WARNING, "[OpenMix] could not create the headphone source");
		return false;
	}
	obs_source_set_audio_mixers(src, 0); /* never in a mix, only on the monitoring device */
	obs_source_set_monitoring_type(src, OBS_MONITORING_TYPE_MONITOR_ONLY);
	obs_source_set_volume(src, m_volume);
	obs_source_inc_active(src); /* the monitor only plays sources that are active */
	m_listen = src.Get();

	m_meter = obs_volmeter_create(OBS_FADER_LOG);
	obs_volmeter_attach_source(m_meter, m_listen);
	obs_volmeter_add_callback(m_meter, headphoneMeterCallback, m_levels.get());
	return true;
}

/* ---------------------------------------------------------------- audio paths */

void AudioMonitor::busAudio(void *param, size_t, struct audio_data *data)
{
	static_cast<AudioMonitor *>(param)->push(data);
}

void AudioMonitor::captureAudio(void *param, obs_source_t *, const struct audio_data *data, bool)
{
	/* pre-fader listen: heard even when the source is muted or off air */
	static_cast<AudioMonitor *>(param)->push(data);
}

void AudioMonitor::push(const struct audio_data *data)
{
	if (!data || !data->frames)
		return;
	std::lock_guard<std::mutex> lock(m_pushMutex);
	if (!m_listen)
		return;

	obs_source_audio a = {};
	for (uint32_t c = 0; c < m_channels && c < MAX_AV_PLANES; c++)
		a.data[c] = data->data[c];
	a.frames = data->frames;
	a.speakers = m_speakers;
	a.format = AUDIO_FORMAT_FLOAT_PLANAR;
	a.samples_per_sec = m_rate;
	a.timestamp = os_gettime_ns();
	obs_source_output_audio(m_listen, &a);
}

void AudioMonitor::detach()
{
	if (m_bus >= 0) {
		obs_remove_raw_audio_callback((size_t)m_bus, busAudio, this);
		m_bus = -1;
	}
	if (m_captured) {
		OBSSourceAutoRelease src = obs_weak_source_get_source(m_captured);
		if (src)
			obs_source_remove_audio_capture_callback(src, captureAudio, this);
		m_captured = nullptr;
	}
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

void AudioMonitor::listen(const QString &target)
{
	detach();
	m_target.clear();

	if (!target.isEmpty() && ensureSource()) {
		if (target.startsWith("bus:")) {
			bool ok = false;
			int bus = target.mid(4).toInt(&ok);
			if (ok && bus >= 0 && bus < MAX_AUDIO_MIXES) {
				obs_add_raw_audio_callback((size_t)bus, nullptr, busAudio, this);
				m_bus = bus;
				m_target = target;
			}
		} else {
			OBSSource src = sourceForTarget(target);
			if (src && (obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO)) {
				obs_source_add_audio_capture_callback(src, captureAudio, this);
				OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(src);
				m_captured = weak.Get();
				m_target = target;
			} else if (src) {
				/* no audio: remember the choice so it comes back if the source gets audio later */
				m_target = target;
			}
		}
	}

	if (m_target.isEmpty()) {
		m_levels->peakL = m_levels->peakR = m_levels->magL = m_levels->magR = -100.0f;
	}
	emit changed();
}

void AudioMonitor::toggle(const QString &target)
{
	listen(isListening(target) ? QString() : target);
}

void AudioMonitor::reapply()
{
	if (m_target.isEmpty())
		return;
	if (m_target.startsWith("bus:")) {
		if (m_bus >= 0)
			return;
	} else {
		/* only re-attach if the input's source was replaced, removed or came back */
		OBSSource src = sourceForTarget(m_target);
		OBSSourceAutoRelease cur = m_captured ? obs_weak_source_get_source(m_captured) : nullptr;
		if (src && cur && cur.Get() == src.Get())
			return;
	}
	listen(m_target);
}

void AudioMonitor::shutdown()
{
	detach();
	{
		std::lock_guard<std::mutex> lock(m_pushMutex);
		if (m_meter) {
			obs_volmeter_remove_callback(m_meter, headphoneMeterCallback, m_levels.get());
			obs_volmeter_detach_source(m_meter);
			obs_volmeter_destroy(m_meter);
			m_meter = nullptr;
		}
		if (m_listen) {
			obs_source_dec_active(m_listen);
			m_listen = nullptr;
		}
	}
	m_levels->peakL = m_levels->peakR = m_levels->magL = m_levels->magR = -100.0f;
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
	return describe(m_target);
}

/* ---------------------------------------------------------------- level / device */

void AudioMonitor::setVolume(float mul)
{
	m_volume = std::clamp(mul, 0.0f, 1.0f);
	if (m_listen)
		obs_source_set_volume(m_listen, m_volume);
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
	obs_data_set_string(data, "listen", m_target.toUtf8().constData());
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
	if (m_listen)
		obs_source_set_volume(m_listen, m_volume);
	listen(QString::fromUtf8(obs_data_get_string(data, "listen")));
}
