#include "device-watch.hpp"
#include "engine.hpp"
#include "plugin-support.h"

#include <obs.hpp>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QTimer>
#include <mutex>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#include <cfgmgr32.h>
#elif defined(__APPLE__)
#include <CoreFoundation/CoreFoundation.h>
#elif defined(__linux__)
#include <QDir>
#include <QFileSystemWatcher>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <unistd.h>
#endif

namespace {

struct Kind {
	const char *type;
	const char *key;
	bool reopens; /* the plugin itself reopens a device that comes back with the same ID */
};

/* camera / capture card inputs of OBS's own plugins, and the setting that names the device */
const Kind kKinds[] = {
	{"dshow_input", "video_device_id", false}, {"dshow_input", "audio_device_id", false},
	{"v4l2_input", "device_id", true},         {"macos-avcapture", "device", true},
	{"macos-avcapture-fast", "device", true},  {"av_capture_input_v2", "device", true},
	{"av_capture_input", "device", true},
};

bool watchedType(const char *id)
{
	if (!id)
		return false;
	for (const Kind &k : kKinds)
		if (strcmp(k.type, id) == 0)
			return true;
	return false;
}

struct Item {
	QString name;
	QString value;
};

#ifdef _WIN32
/* DirectShow device IDs are "<name>:<device path>" with '#' and ':' escaped */
QString dshowPath(const QString &id)
{
	qsizetype colon = id.indexOf(':');
	if (colon < 0)
		return QString();
	QString path = id.mid(colon + 1);
	path.replace("#3A", ":");
	path.replace("#22", "#");
	return path;
}

/* the device instance in a device path or interface link, the same for all its interfaces:
 * \\?\usb#vid_046d&pid_0825&mi_00#6&2a2b3c4d&0&0000#{65e8773d-...}\global */
QString deviceInstance(const QString &path)
{
	QString s = path.toLower();
	if (s.startsWith("\\\\?\\"))
		s = s.mid(4);
	qsizetype brace = s.lastIndexOf("#{");
	return brace > 0 ? s.left(brace) : s;
}
#endif

/* the device's name, from what its input saved, for one that is not connected */
QString savedName(const Kind &k, obs_data_t *settings, const QString &id)
{
	if (strncmp(k.type, "dshow", 5) == 0) {
		qsizetype colon = id.indexOf(':');
		if (colon <= 0)
			return QString();
		QString name = id.left(colon);
		name.replace("#3A", ":");
		name.replace("#22", "#");
		return name;
	}
	if (strcmp(k.key, "device") == 0)
		return QString::fromUtf8(obs_data_get_string(settings, "device_name"));
	return QString();
}

#ifdef __linux__
/* the capture devices that are connected now, the way the V4L2 plugin lists them (without
 * asking the plugin, whose list also opens the device in use and lists all its formats) */
std::vector<Item> v4l2Devices()
{
	std::vector<Item> items;
	QDir dir("/sys/class/video4linux");
	const QStringList nodes =
		dir.entryList({"video*"}, QDir::AllEntries | QDir::System | QDir::NoDotAndDotDot, QDir::Name);
	for (const QString &node : nodes) {
		QByteArray path = ("/dev/" + node).toUtf8();
		int fd = open(path.constData(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0)
			continue;
		v4l2_capability cap = {};
		if (ioctl(fd, VIDIOC_QUERYCAP, &cap) == 0) {
			uint32_t caps = (cap.capabilities & V4L2_CAP_DEVICE_CAPS) ? cap.device_caps : cap.capabilities;
			if (caps & V4L2_CAP_VIDEO_CAPTURE)
				items.push_back({QString::fromUtf8(reinterpret_cast<const char *>(cap.card)),
						 QString::fromUtf8(path)});
		}
		close(fd);
	}
	return items;
}
#endif

std::vector<Item> listItems(obs_properties_t *props, const char *key)
{
	std::vector<Item> items;
	obs_property_t *p = props ? obs_properties_get(props, key) : nullptr;
	if (!p || obs_property_get_type(p) != OBS_PROPERTY_LIST ||
	    obs_property_list_format(p) != OBS_COMBO_FORMAT_STRING)
		return items;
	size_t n = obs_property_list_item_count(p);
	for (size_t i = 0; i < n; i++) {
		/* a disabled entry is the plugin showing a device that is not connected */
		if (obs_property_list_item_disabled(p, i))
			continue;
		const char *value = obs_property_list_item_string(p, i);
		if (!value || !*value)
			continue;
		items.push_back({QString::fromUtf8(obs_property_list_item_name(p, i)), QString::fromUtf8(value)});
	}
	return items;
}

bool collectSource(void *param, obs_source_t *source)
{
	auto *list = static_cast<std::vector<OBSSource> *>(param);
	if (watchedType(obs_source_get_unversioned_id(source)) && !obs_source_removed(source))
		list->emplace_back(source);
	return true;
}

class Watcher : public QObject {
public:
	Watcher()
	{
		m_timer.setSingleShot(true);
		connect(&m_timer, &QTimer::timeout, this, &Watcher::check);
	}

	/* the system says capture devices came or went (link: which one, where it says) */
	void deviceEvent(const QString &link)
	{
#ifdef _WIN32
		if (!link.isEmpty())
			m_touched.insert(deviceInstance(link));
#else
		(void)link;
#endif
		/* devices arrive in bursts and need a moment before they can be opened */
		m_timer.start(1500);
	}

	void checkSoon(int ms) { m_timer.start(ms); }

private:
	struct Known {
		QString id;
		QString name;
	};

	void check();

	QTimer m_timer;
	QSet<QString> m_touched;       /* device instances the system named since the last check */
	QHash<QString, Known> m_known; /* source uuid|key: the device it had when last seen */
	QSet<QString> m_missing;       /* source uuid|key: its device is not connected */
};

void Watcher::check()
{
	std::vector<OBSSource> sources;
	if (ENGINE->isInitialized()) {
		for (int i = 0; i < ENGINE->inputCount(); i++) {
			Input *in = ENGINE->inputAt(i);
			if (in && in->source && watchedType(obs_source_get_unversioned_id(in->source)))
				sources.emplace_back(in->source);
		}
	}
	obs_enum_sources(collectSource, &sources);
	QSet<QString> touched;
	touched.swap(m_touched);
	if (sources.empty())
		return;

	/* what is connected now, per source type and setting ("type|key") */
	QHash<QString, std::vector<Item>> connected;
	QSet<QString> listed;
	for (const OBSSource &src : sources) {
		const char *type = obs_source_get_unversioned_id(src);
		if (listed.contains(type))
			continue;
		listed.insert(type);
#ifdef __linux__
		if (strcmp(type, "v4l2_input") == 0) {
			connected[QString(type) + "|device_id"] = v4l2Devices();
			continue;
		}
#endif
		obs_properties_t *props = obs_source_properties(src);
		for (const Kind &k : kKinds)
			if (strcmp(k.type, type) == 0)
				connected[QString(type) + "|" + k.key] = listItems(props, k.key);
		obs_properties_destroy(props);
	}

	/* first: which inputs have their device, and which lost it */
	struct Lost {
		obs_source_t *src;
		const Kind *kind;
		QString id;
		QString name;
		QString state;
	};
	std::vector<Lost> lost;
	QHash<QString, QSet<QString>> inUse; /* "type|key": IDs inputs have and that are theirs */
	QSet<obs_source_t *> reopen;
	for (const OBSSource &src : sources) {
		const char *type = obs_source_get_unversioned_id(src);
		const char *title = obs_source_get_name(src);
		OBSDataAutoRelease s = obs_source_get_settings(src);
		for (const Kind &k : kKinds) {
			if (strcmp(k.type, type) != 0)
				continue;
			if (strcmp(k.key, "audio_device_id") == 0 && !obs_data_get_bool(s, "use_custom_audio_device"))
				continue;
			const QString id = QString::fromUtf8(obs_data_get_string(s, k.key));
			if (id.isEmpty())
				continue;
			const QString list = QString(type) + "|" + k.key;
			const QString state = QString::fromUtf8(obs_source_get_uuid(src)) + "|" + k.key;

			const Item *here = nullptr;
			for (const Item &it : connected[list])
				if (it.value == id)
					here = &it;
			const Known known = m_known.value(state);
			/* the same ID now belongs to another device (Linux gives /dev/videoN to whichever
			 * camera is plugged in first) */
			const bool taken = here && known.id == id && !known.name.isEmpty() && here->name != known.name;
			if (here && !taken) {
				inUse[list].insert(id);
				m_known[state] = {id, here->name};
				const bool wasMissing = m_missing.remove(state);
				if (wasMissing)
					obs_log(LOG_INFO, "'%s': device '%s' is connected again", title,
						here->name.toUtf8().constData());
#ifdef _WIN32
				const bool replugged = touched.contains(deviceInstance(dshowPath(id)));
#else
				const bool replugged = false;
#endif
				if (!k.reopens && (wasMissing || replugged))
					reopen.insert(src);
				continue;
			}

			QString name = known.id == id ? known.name : QString();
			if (name.isEmpty())
				name = savedName(k, s, id);
			if (!m_missing.contains(state)) {
				m_missing.insert(state);
				obs_log(LOG_INFO, "'%s': device '%s' is not connected", title,
					(name.isEmpty() ? id : name).toUtf8().constData());
			}
			if (!name.isEmpty())
				lost.push_back({src, &k, id, name, state});
		}
	}

	/* then: the same device under a new ID (another USB port, a new /dev/videoN, a new unique
	 * ID), one that no other input has */
	for (const Lost &l : lost) {
		const QString list = QString(l.kind->type) + "|" + l.kind->key;
		const Item *found = nullptr;
		for (const Item &it : connected[list])
			if (it.name == l.name && it.value != l.id && !inUse[list].contains(it.value)) {
				found = &it;
				break;
			}
		if (!found)
			continue;
		obs_log(LOG_INFO, "'%s': device '%s' is connected again under a new ID, switching to it",
			obs_source_get_name(l.src), l.name.toUtf8().constData());
		OBSDataAutoRelease u = obs_data_create();
		obs_data_set_string(u, l.kind->key, found->value.toUtf8().constData());
		if (strcmp(l.kind->key, "device") == 0)
			obs_data_set_string(u, "device_name", found->name.toUtf8().constData());
		inUse[list].insert(found->value);
		m_known[l.state] = {found->value, found->name};
		m_missing.remove(l.state);
		reopen.remove(l.src); /* the new setting opens it */
		obs_source_update(l.src, u);
	}

	/* the plugin applies its settings again, which opens the device afresh */
	for (obs_source_t *src : reopen) {
		obs_log(LOG_INFO, "'%s': reopening its device", obs_source_get_name(src));
		obs_source_update(src, nullptr);
	}
}

Watcher *g_watcher = nullptr;
std::mutex g_mutex; /* g_watcher, for notifications from the system's threads */

void post(const QString &link)
{
	std::lock_guard<std::mutex> lock(g_mutex);
	if (!g_watcher)
		return;
	Watcher *w = g_watcher;
	QMetaObject::invokeMethod(w, [w, link]() { w->deviceEvent(link); }, Qt::QueuedConnection);
}

#ifdef _WIN32
/* the interface classes DirectShow cameras and capture cards appear under */
const GUID kCaptureClass = {0x65E8773D, 0x8F56, 0x11D0, {0xA3, 0xB9, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};
const GUID kVideoClass = {0x6994AD05, 0x93EF, 0x11D0, {0xA3, 0xCC, 0x00, 0xA0, 0xC9, 0x22, 0x31, 0x96}};
HCMNOTIFICATION g_notify[2] = {};

DWORD CALLBACK onDeviceNotify(HCMNOTIFICATION, PVOID, CM_NOTIFY_ACTION action, PCM_NOTIFY_EVENT_DATA data, DWORD)
{
	if ((action == CM_NOTIFY_ACTION_DEVICEINTERFACEARRIVAL || action == CM_NOTIFY_ACTION_DEVICEINTERFACEREMOVAL) &&
	    data && data->FilterType == CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE)
		post(QString::fromWCharArray(data->u.DeviceInterface.SymbolicLink));
	return ERROR_SUCCESS;
}

void startNotifications()
{
	const GUID *classes[2] = {&kCaptureClass, &kVideoClass};
	for (int i = 0; i < 2; i++) {
		CM_NOTIFY_FILTER filter = {};
		filter.cbSize = sizeof(filter);
		filter.FilterType = CM_NOTIFY_FILTER_TYPE_DEVICEINTERFACE;
		filter.u.DeviceInterface.ClassGuid = *classes[i];
		if (CM_Register_Notification(&filter, nullptr, onDeviceNotify, &g_notify[i]) != CR_SUCCESS) {
			g_notify[i] = nullptr;
			obs_log(LOG_WARNING, "Could not watch for capture devices being plugged in");
		}
	}
}

void stopNotifications()
{
	for (HCMNOTIFICATION &n : g_notify) {
		if (n)
			CM_Unregister_Notification(n);
		n = nullptr;
	}
}
#elif defined(__APPLE__)
/* AVFoundation's own notifications (the local centre is NSNotificationCenter's default one) */
void onDeviceNotify(CFNotificationCenterRef, void *, CFNotificationName, const void *, CFDictionaryRef)
{
	post(QString());
}

int g_observer; /* only its address is used, to tell our registration apart */

void startNotifications()
{
	CFNotificationCenterRef center = CFNotificationCenterGetLocalCenter();
	CFNotificationCenterAddObserver(center, &g_observer, onDeviceNotify,
					CFSTR("AVCaptureDeviceWasConnectedNotification"), nullptr,
					CFNotificationSuspensionBehaviorDeliverImmediately);
	CFNotificationCenterAddObserver(center, &g_observer, onDeviceNotify,
					CFSTR("AVCaptureDeviceWasDisconnectedNotification"), nullptr,
					CFNotificationSuspensionBehaviorDeliverImmediately);
}

void stopNotifications()
{
	CFNotificationCenterRemoveEveryObserver(CFNotificationCenterGetLocalCenter(), &g_observer);
}
#elif defined(__linux__)
QFileSystemWatcher *g_dev = nullptr;

/* /dev changes when a device node is added or removed */
void startNotifications()
{
	g_dev = new QFileSystemWatcher({"/dev"});
	QObject::connect(g_dev, &QFileSystemWatcher::directoryChanged, g_watcher,
			 [](const QString &) { post(QString()); });
}

void stopNotifications()
{
	delete g_dev;
	g_dev = nullptr;
}
#else
void startNotifications() {}
void stopNotifications() {}
#endif

} // namespace

namespace DeviceWatch {

void start()
{
	if (g_watcher)
		return;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_watcher = new Watcher();
	}
	startNotifications();
}

void stop()
{
	if (!g_watcher)
		return;
	stopNotifications();
	Watcher *w = nullptr;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		w = g_watcher;
		g_watcher = nullptr;
	}
	delete w;
}

void checkSoon(int ms)
{
	if (g_watcher)
		g_watcher->checkSoon(ms);
}

QVector<QPair<QString, QString>> connectedDevices(obs_source_t *src, const char *key)
{
	QVector<QPair<QString, QString>> out;
	if (!src || !key)
		return out;
	std::vector<Item> items;
#ifdef __linux__
	if (strcmp(obs_source_get_unversioned_id(src), "v4l2_input") == 0) {
		items = v4l2Devices();
	} else
#endif
	{
		obs_properties_t *props = obs_source_properties(src);
		items = listItems(props, key);
		obs_properties_destroy(props);
	}
	for (const Item &it : items)
		out.push_back({it.name, it.value});
	return out;
}

} // namespace DeviceWatch
