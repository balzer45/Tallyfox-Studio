/*
 * Tallyfox Studio - List inputs (see playlist.hpp)
 */
#include "playlist.hpp"
#include "engine.hpp"
#include "media-files.hpp"

#include <QDir>
#include <QFileInfo>
#include <QFileSystemWatcher>
#include <QPointer>
#include <algorithm>

static Playlists *s_instance = nullptr;

/* private settings of a List */
static const char *kMarker = "tallyfox_list";
static const char *kItems = "list";
static const char *kIndex = "index";
static const char *kAutoNext = "auto_next";
static const char *kAutoFirst = "auto_first";
static const char *kFolder = "folder";

QString ListItem::name() const
{
	return QFileInfo(path).completeBaseName();
}

/* what a List's activate / deactivate signals carry */
struct ListSignalCtx {
	QString key;
};

/* a List's source, and its signals */
struct Playlists::Runtime {
	using Ctx = ListSignalCtx;
	OBSWeakSource weak;
	Ctx *ctx = nullptr;
};

/* signals come from OBS's threads: hand them to the UI thread */
static void sendActive(void *data, bool on)
{
	const QString key = static_cast<ListSignalCtx *>(data)->key;
	QPointer<Playlists> guard(s_instance);
	if (!guard)
		return;
	QMetaObject::invokeMethod(
		guard.data(),
		[guard, key, on]() {
			if (guard)
				guard->activated(key, on);
		},
		Qt::QueuedConnection);
}
static void onActivate(void *data, calldata_t *)
{
	sendActive(data, true);
}
static void onDeactivate(void *data, calldata_t *)
{
	sendActive(data, false);
}

Playlists *Playlists::instance()
{
	if (!s_instance)
		s_instance = new Playlists();
	return s_instance;
}

void Playlists::destroyInstance()
{
	delete s_instance;
	s_instance = nullptr;
}

Playlists::Playlists()
{
	m_watcher = new QFileSystemWatcher(this);
	connect(ENGINE, &OpenMixEngine::airLiveChanged, this,
		[this](const QString &key, bool live) { activated(key, live, true); });
	m_folderTimer.setSingleShot(true);
	m_folderTimer.setInterval(1000); /* a copy in progress changes the folder many times */
	connect(m_watcher, &QFileSystemWatcher::directoryChanged, this, [this](const QString &dir) {
		m_dirtyFolders.insert(dir);
		m_folderTimer.start();
	});
	connect(&m_folderTimer, &QTimer::timeout, this, [this]() {
		const QSet<QString> dirs = m_dirtyFolders;
		m_dirtyFolders.clear();
		for (const QString &dir : dirs)
			for (const QString &key : m_folderOf.value(dir).split(',', Qt::SkipEmptyParts))
				syncFolder(key);
	});
	m_probeTimer.setInterval(100);
	connect(&m_probeTimer, &QTimer::timeout, this, &Playlists::probeTick);
}

Playlists::~Playlists()
{
	for (Runtime *rt : m_rt) {
		OBSSourceAutoRelease src = obs_weak_source_get_source(rt->weak);
		if (src) {
			signal_handler_t *sh = obs_source_get_signal_handler(src);
			signal_handler_disconnect(sh, "activate", onActivate, rt->ctx);
			signal_handler_disconnect(sh, "deactivate", onDeactivate, rt->ctx);
		}
		delete rt->ctx;
		delete rt;
	}
	m_rt.clear();
	m_probe = nullptr;
}

/* ---------------------------------------------------------------- reading */

static obs_data_t *privOf(const Input *in)
{
	return in && in->source ? obs_source_get_private_settings(in->source) : nullptr;
}

bool Playlists::isList(const Input *in)
{
	if (!in || !in->source || in->typeId() != "ffmpeg_source")
		return false;
	OBSDataAutoRelease p = privOf(in);
	return p && obs_data_get_bool(p, kMarker);
}

bool Playlists::isList(const QString &key)
{
	return isList(ENGINE->inputByKey(key));
}

OBSDataAutoRelease Playlists::priv(const QString &key) const
{
	Input *in = ENGINE->inputByKey(key);
	if (!isList(in))
		return nullptr;
	return privOf(in);
}

QVector<ListItem> Playlists::items(const QString &key) const
{
	QVector<ListItem> out;
	OBSDataAutoRelease p = priv(key);
	if (!p)
		return out;
	OBSDataArrayAutoRelease arr = obs_data_get_array(p, kItems);
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease o = obs_data_array_item(arr, i);
		ListItem it;
		it.path = QString::fromUtf8(obs_data_get_string(o, "path"));
		it.on = !obs_data_has_user_value(o, "on") || obs_data_get_bool(o, "on");
		it.durMs = obs_data_has_user_value(o, "dur") ? obs_data_get_int(o, "dur") : -1;
		it.exists = QFileInfo::exists(it.path);
		out.push_back(it);
	}
	return out;
}

int Playlists::count(const QString &key) const
{
	OBSDataAutoRelease p = priv(key);
	if (!p)
		return 0;
	OBSDataArrayAutoRelease arr = obs_data_get_array(p, kItems);
	return (int)obs_data_array_count(arr);
}

int Playlists::current(const QString &key) const
{
	OBSDataAutoRelease p = priv(key);
	if (!p)
		return -1;
	const int n = count(key);
	const int i = (int)obs_data_get_int(p, kIndex);
	return n == 0 ? -1 : std::clamp(i, 0, n - 1);
}

static bool playable(const ListItem &it)
{
	return it.on && it.exists;
}

int Playlists::firstIndex(const QString &key) const
{
	const QVector<ListItem> list = items(key);
	for (int i = 0; i < list.size(); i++)
		if (playable(list[i]))
			return i;
	return -1;
}

int Playlists::nextIndex(const QString &key) const
{
	const QVector<ListItem> list = items(key);
	const int cur = current(key);
	for (int i = cur + 1; i < list.size(); i++)
		if (playable(list[i]))
			return i;
	Input *in = ENGINE->inputByKey(key);
	if (in && in->loop)
		for (int i = 0; i <= cur && i < list.size(); i++)
			if (playable(list[i]))
				return i;
	return -1;
}

int Playlists::previousIndex(const QString &key) const
{
	const QVector<ListItem> list = items(key);
	const int cur = current(key);
	for (int i = cur - 1; i >= 0; i--)
		if (playable(list[i]))
			return i;
	Input *in = ENGINE->inputByKey(key);
	if (in && in->loop)
		for (int i = (int)list.size() - 1; i >= cur && i >= 0; i--)
			if (playable(list[i]))
				return i;
	return -1;
}

int64_t Playlists::listRemaining(const QString &key) const
{
	Input *in = ENGINE->inputByKey(key);
	const QVector<ListItem> list = items(key);
	const int cur = current(key);
	if (!in || cur < 0)
		return -1;
	int64_t total = 0;
	const int64_t dur = obs_source_media_get_duration(in->source);
	if (dur <= 0)
		return -1;
	total += std::max<int64_t>(0, dur - obs_source_media_get_time(in->source));
	if (!autoNext(key))
		return total; /* Auto Next off: the list stops when this clip does */
	for (int i = cur + 1; i < list.size(); i++) {
		if (!playable(list[i]))
			continue;
		if (list[i].durMs < 0)
			return -1;
		total += list[i].durMs;
	}
	return total;
}

QString Playlists::folder(const QString &key) const
{
	OBSDataAutoRelease p = priv(key);
	return p ? QString::fromUtf8(obs_data_get_string(p, kFolder)) : QString();
}

bool Playlists::autoNext(const QString &key) const
{
	OBSDataAutoRelease p = priv(key);
	return p && (!obs_data_has_user_value(p, kAutoNext) || obs_data_get_bool(p, kAutoNext));
}

bool Playlists::autoFirst(const QString &key) const
{
	OBSDataAutoRelease p = priv(key);
	return p && obs_data_get_bool(p, kAutoFirst);
}

/* ---------------------------------------------------------------- writing */

void Playlists::store(const QString &key, const QVector<ListItem> &list)
{
	OBSDataAutoRelease p = priv(key);
	if (!p)
		return;
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const ListItem &it : list) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "path", it.path.toUtf8().constData());
		obs_data_set_bool(o, "on", it.on);
		if (it.durMs >= 0)
			obs_data_set_int(o, "dur", it.durMs);
		obs_data_array_push_back(arr, o);
	}
	obs_data_set_array(p, kItems, arr);
}

void Playlists::setCurrent(const QString &key, int index)
{
	OBSDataAutoRelease p = priv(key);
	if (p)
		obs_data_set_int(p, kIndex, index);
}

static void changed(Playlists *self, const QString &key)
{
	emit self->listChanged(key);
	emit ENGINE->inputUpdated(key); /* saved, tiles refreshed */
}

void Playlists::setAutoNext(const QString &key, bool on)
{
	OBSDataAutoRelease p = priv(key);
	if (!p)
		return;
	obs_data_set_bool(p, kAutoNext, on);
	changed(this, key);
}

void Playlists::setAutoFirst(const QString &key, bool on)
{
	OBSDataAutoRelease p = priv(key);
	if (!p)
		return;
	obs_data_set_bool(p, kAutoFirst, on);
	changed(this, key);
	/* off air now: have the first item ready */
	Input *in = ENGINE->inputByKey(key);
	if (on && in && !obs_source_active(in->source)) {
		const int f = firstIndex(key);
		if (f >= 0 && f != current(key))
			load(key, f, false);
	}
}

/* media files of a folder, sorted by name like the file browser */
static QStringList mediaIn(const QString &dir)
{
	QStringList out;
	const QFileInfoList files = QDir(dir).entryInfoList(QDir::Files | QDir::Readable,
							    QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);
	for (const QFileInfo &f : files) {
		const MediaFiles::Kind k = MediaFiles::kindOf(f.absoluteFilePath());
		if (k == MediaFiles::Kind::Video || k == MediaFiles::Kind::Audio)
			out << f.absoluteFilePath();
	}
	return out;
}

void Playlists::addFiles(const QString &key, const QStringList &files, int at)
{
	QVector<ListItem> list = items(key);
	if (!priv(key) || files.isEmpty())
		return;
	const bool wasEmpty = list.isEmpty();
	int cur = current(key);
	if (at < 0 || at > list.size())
		at = (int)list.size();
	QVector<ListItem> add;
	for (const QString &f : files) {
		const QFileInfo fi(f);
		if (fi.isDir()) {
			for (const QString &m : mediaIn(fi.absoluteFilePath()))
				add.push_back({m});
			continue;
		}
		const MediaFiles::Kind k = MediaFiles::kindOf(fi.absoluteFilePath());
		if (k == MediaFiles::Kind::Video || k == MediaFiles::Kind::Audio)
			add.push_back({fi.absoluteFilePath()});
	}
	if (add.isEmpty())
		return;
	for (int i = 0; i < add.size(); i++)
		list.insert(at + i, add[i]);
	if (!wasEmpty && at <= cur)
		cur += (int)add.size();
	store(key, list);
	setCurrent(key, std::max(cur, 0));
	queueProbes(add);
	if (wasEmpty)
		load(key, std::max(firstIndex(key), 0), false);
	changed(this, key);
}

void Playlists::addFolder(const QString &key, const QString &dir)
{
	addFiles(key, mediaIn(dir));
	if (folder(key).isEmpty())
		setFolder(key, dir);
}

void Playlists::removeAt(const QString &key, int index)
{
	QVector<ListItem> list = items(key);
	if (index < 0 || index >= list.size())
		return;
	int cur = current(key);
	list.removeAt(index);
	store(key, list);
	if (list.isEmpty()) {
		setCurrent(key, 0);
		if (Input *in = ENGINE->inputByKey(key))
			obs_source_media_stop(in->source);
	} else if (index < cur) {
		setCurrent(key, cur - 1);
	} else if (index == cur) {
		/* the loaded clip is gone from the list: it plays on, and its neighbour is next */
		setCurrent(key, std::min(cur, (int)list.size() - 1));
	}
	changed(this, key);
}

void Playlists::clear(const QString &key)
{
	if (!priv(key))
		return;
	store(key, {});
	setCurrent(key, 0);
	if (Input *in = ENGINE->inputByKey(key))
		obs_source_media_stop(in->source);
	changed(this, key);
}

void Playlists::move(const QString &key, int from, int to)
{
	QVector<ListItem> list = items(key);
	if (from < 0 || from >= list.size() || to < 0 || to >= list.size() || from == to)
		return;
	int cur = current(key);
	list.move(from, to);
	if (cur == from)
		cur = to;
	else if (from < cur && to >= cur)
		cur--;
	else if (from > cur && to <= cur)
		cur++;
	store(key, list);
	setCurrent(key, cur);
	changed(this, key);
}

void Playlists::setChecked(const QString &key, int index, bool on)
{
	QVector<ListItem> list = items(key);
	if (index < 0 || index >= list.size() || list[index].on == on)
		return;
	list[index].on = on;
	store(key, list);
	changed(this, key);
	/* off air with Auto First: keep the first checked item ready */
	Input *in = ENGINE->inputByKey(key);
	if (autoFirst(key) && in && !obs_source_active(in->source)) {
		const int f = firstIndex(key);
		if (f >= 0 && f != current(key))
			load(key, f, false);
	}
}

void Playlists::setFolder(const QString &key, const QString &dir)
{
	OBSDataAutoRelease p = priv(key);
	if (!p)
		return;
	obs_data_set_string(p, kFolder, dir.isEmpty() ? "" : QDir::cleanPath(dir).toUtf8().constData());
	watch(key);
	if (!dir.isEmpty())
		syncFolder(key);
	changed(this, key);
}

/* ---------------------------------------------------------------- creating */

static void listSourceSettings(obs_data_t *s)
{
	obs_data_set_bool(s, "is_local_file", true);
	obs_data_set_bool(s, "looping", false); /* the list loops, not the clip */
	obs_data_set_bool(s, "restart_on_activate", true);
	obs_data_set_bool(s, "close_when_inactive", false);
	obs_data_set_bool(s, "clear_on_media_end", false); /* hold the last frame until the next clip */
}

QString Playlists::createList(const QString &title, const QStringList &files, const QString &dir)
{
	OBSDataAutoRelease s = obs_data_create();
	listSourceSettings(s);
	obs_data_set_bool(s, "hw_decode", true);
	OBSSourceAutoRelease src = obs_source_create_private("ffmpeg_source", title.toUtf8().constData(), s);
	if (!src)
		return QString();
	{
		OBSDataAutoRelease p = obs_source_get_private_settings(src);
		obs_data_set_bool(p, kMarker, true);
		obs_data_set_bool(p, kAutoNext, true);
		obs_data_set_bool(p, kAutoFirst, false);
	}
	const QString key = ENGINE->addInput(src, title);
	if (key.isEmpty())
		return key;
	sync();
	addFiles(key, files);
	if (!dir.isEmpty())
		setFolder(key, dir);
	return key;
}

bool Playlists::makeList(const QString &key)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in || in->typeId() != "ffmpeg_source" || isList(in))
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const QString file = QString::fromUtf8(obs_data_get_string(s, "local_file"));
	listSourceSettings(s);
	obs_source_update(in->source, s);
	{
		OBSDataAutoRelease p = obs_source_get_private_settings(in->source);
		obs_data_set_bool(p, kMarker, true);
		obs_data_set_bool(p, kAutoNext, true);
	}
	sync();
	if (!file.isEmpty()) {
		store(key, {{file}});
		setCurrent(key, 0);
		queueProbes(items(key));
	}
	changed(this, key);
	return true;
}

/* ---------------------------------------------------------------- playing */

void Playlists::load(const QString &key, int index, bool play)
{
	Input *in = ENGINE->inputByKey(key);
	const QVector<ListItem> list = items(key);
	if (!in || index < 0 || index >= list.size())
		return;
	setCurrent(key, index);
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const QByteArray path = QDir::toNativeSeparators(list[index].path).toUtf8();
	const bool same = QString::fromUtf8(obs_data_get_string(s, "local_file")) == QString::fromUtf8(path);
	if (!same) {
		obs_data_set_string(s, "local_file", path.constData());
		listSourceSettings(s);
		/* with its own going-live settings Tallyfox plays and pauses it: it opens at once */
		obs_data_set_bool(s, "restart_on_activate", !in->airManaged());
		obs_source_update(in->source, s); /* opens the file; plays at once while on air */
	}
	if (play && same) {
		obs_source_media_restart(in->source);
	} else if (play && !obs_source_active(in->source) && !in->airManaged()) {
		/* off air the new file only opens; start it once OBS applied the change (next frame) */
		QPointer<Playlists> guard(this);
		QTimer::singleShot(100, this, [guard, key, index]() {
			Input *i2 = ENGINE->inputByKey(key);
			if (guard && i2 && guard->current(key) == index &&
			    obs_source_media_get_state(i2->source) != OBS_MEDIA_STATE_PLAYING)
				obs_source_media_restart(i2->source);
		});
	}
	emit listChanged(key);
	emit ENGINE->inputUpdated(key);
}

void Playlists::select(const QString &key, int index, bool play)
{
	if (play)
		ENGINE->noteOperatorPlay(key); /* chosen to play: not held paused off air */
	load(key, index, play);
}

bool Playlists::next(const QString &key)
{
	const int n = nextIndex(key);
	if (n < 0)
		return false;
	load(key, n, true);
	return true;
}

bool Playlists::previous(const QString &key)
{
	const int n = previousIndex(key);
	if (n < 0) { /* nothing before it: from the top of this clip */
		if (Input *in = ENGINE->inputByKey(key))
			obs_source_media_restart(in->source);
		return false;
	}
	load(key, n, true);
	return true;
}

void Playlists::mediaEnded(const QString &key)
{
	Input *in = ENGINE->inputByKey(key);
	if (!isList(in))
		return;
	/* a stale end (the next clip was loaded in the meantime) */
	if (obs_source_media_get_state(in->source) != OBS_MEDIA_STATE_ENDED)
		return;
	const int n = nextIndex(key); /* -1: nothing after this one (and not looping) */
	/* with Auto Next off the list stops here, so this is its end too */
	if (n < 0 || !autoNext(key))
		emit listEnded(key);
	if (!autoNext(key))
		return;
	if (n >= 0) {
		load(key, n, true);
		return;
	}
	/* the end of the list: with Auto First, be ready at the top for next time */
	if (autoFirst(key)) {
		const int f = firstIndex(key);
		if (f >= 0 && f != current(key) && !obs_source_active(in->source))
			load(key, f, false);
	}
}

/* going to output / off air */
void Playlists::activated(const QString &key, bool on, bool fromEngine)
{
	Input *in = ENGINE->inputByKey(key);
	if (!isList(in) || !autoFirst(key))
		return;
	/* with its own going-live settings, live is Program, an overlay or a layer (not Preview) */
	if (in->airManaged() != fromEngine)
		return;
	const int f = firstIndex(key);
	if (f < 0)
		return;
	if (on) {
		/* normally already there (cued when it went off air); the list may have changed */
		if (f != current(key))
			load(key, f, true);
	} else if (f != current(key)) {
		load(key, f, false);
	}
}

/* ---------------------------------------------------------------- runtime */

void Playlists::sync()
{
	QSet<QString> lists;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (isList(in))
			lists.insert(in->key);
	}
	/* gone, or a different source now */
	for (auto it = m_rt.begin(); it != m_rt.end();) {
		Runtime *rt = it.value();
		OBSSourceAutoRelease src = obs_weak_source_get_source(rt->weak);
		Input *in = ENGINE->inputByKey(it.key());
		if (lists.contains(it.key()) && src && in && in->source.Get() == src.Get()) {
			++it;
			continue;
		}
		if (src) {
			signal_handler_t *sh = obs_source_get_signal_handler(src);
			signal_handler_disconnect(sh, "activate", onActivate, rt->ctx);
			signal_handler_disconnect(sh, "deactivate", onDeactivate, rt->ctx);
		}
		delete rt->ctx;
		delete rt;
		it = m_rt.erase(it);
	}
	for (const QString &key : lists) {
		if (m_rt.contains(key))
			continue;
		Input *in = ENGINE->inputByKey(key);
		auto *rt = new Runtime();
		OBSWeakSourceAutoRelease weak = obs_source_get_weak_source(in->source);
		rt->weak = weak.Get();
		rt->ctx = new Runtime::Ctx{key};
		signal_handler_t *sh = obs_source_get_signal_handler(in->source);
		signal_handler_connect(sh, "activate", onActivate, rt->ctx);
		signal_handler_connect(sh, "deactivate", onDeactivate, rt->ctx);
		m_rt.insert(key, rt);
		queueProbes(items(key));
		if (!folder(key).isEmpty())
			syncFolder(key);
	}
	/* folders to follow */
	m_folderOf.clear();
	const QStringList dirs = m_watcher->directories();
	if (!dirs.isEmpty())
		m_watcher->removePaths(dirs);
	for (const QString &key : lists)
		watch(key);
}

void Playlists::watch(const QString &key)
{
	/* rebuild the folder -> lists map for this key */
	for (auto it = m_folderOf.begin(); it != m_folderOf.end(); ++it) {
		QStringList keys = it.value().split(',', Qt::SkipEmptyParts);
		keys.removeAll(key);
		it.value() = keys.join(',');
	}
	const QString dir = folder(key);
	if (dir.isEmpty() || !QFileInfo(dir).isDir())
		return;
	QStringList keys = m_folderOf.value(dir).split(',', Qt::SkipEmptyParts);
	if (!keys.contains(key))
		keys << key;
	m_folderOf.insert(dir, keys.join(','));
	if (!m_watcher->directories().contains(dir))
		m_watcher->addPath(dir);
}

/* the folder's files now: add new ones in name order, drop deleted ones */
void Playlists::syncFolder(const QString &key)
{
	const QString dir = folder(key);
	if (dir.isEmpty() || !QFileInfo(dir).isDir())
		return;
	const QStringList files = mediaIn(dir);
	QVector<ListItem> list = items(key);
	const int cur = current(key);
	const QString curPath = cur >= 0 && cur < list.size() ? list[cur].path : QString();
	bool any = false;

	QSet<QString> names; /* by file name, so a project's bundled copies count as present */
	for (const ListItem &it : list)
		names.insert(QFileInfo(it.path).fileName());
	QVector<ListItem> added;
	for (const QString &f : files) {
		const QString name = QFileInfo(f).fileName();
		if (names.contains(name))
			continue;
		/* before the first item of this folder that sorts after it */
		int at = (int)list.size();
		for (int i = 0; i < list.size(); i++) {
			const QFileInfo fi(list[i].path);
			if (QDir::cleanPath(fi.absolutePath()) == dir &&
			    QString::localeAwareCompare(fi.fileName().toLower(), name.toLower()) > 0) {
				at = i;
				break;
			}
		}
		list.insert(at, ListItem{f});
		added.push_back(ListItem{f});
		names.insert(name);
		any = true;
	}
	for (int i = (int)list.size() - 1; i >= 0; i--) {
		const QFileInfo fi(list[i].path);
		if (QDir::cleanPath(fi.absolutePath()) == dir && !fi.exists() && list[i].path != curPath) {
			list.removeAt(i);
			any = true;
		}
	}
	if (!any)
		return;
	const bool wasEmpty = curPath.isEmpty();
	int newCur = 0;
	for (int i = 0; i < list.size(); i++)
		if (list[i].path == curPath) {
			newCur = i;
			break;
		}
	store(key, list);
	setCurrent(key, newCur);
	queueProbes(added);
	if (wasEmpty && !list.isEmpty())
		load(key, std::max(firstIndex(key), 0), false);
	changed(this, key);
}

/* ---------------------------------------------------------------- lengths */

void Playlists::queueProbes(const QVector<ListItem> &list)
{
	for (const ListItem &it : list)
		if (it.durMs < 0 && it.exists && !m_probeDone.contains(it.path) && !m_probeQueue.contains(it.path) &&
		    it.path != m_probePath)
			m_probeQueue << it.path;
	if (!m_probe)
		probeNext();
}

void Playlists::probeNext()
{
	m_probe = nullptr;
	m_probePath.clear();
	if (m_probeQueue.isEmpty()) {
		m_probeTimer.stop();
		return;
	}
	m_probePath = m_probeQueue.takeFirst();
	m_probeDone.insert(m_probePath);
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_bool(s, "is_local_file", true);
	obs_data_set_string(s, "local_file", QDir::toNativeSeparators(m_probePath).toUtf8().constData());
	obs_data_set_bool(s, "restart_on_activate", false); /* open it now */
	obs_data_set_bool(s, "close_when_inactive", false);
	obs_data_set_bool(s, "hw_decode", false);
	OBSSourceAutoRelease src = obs_source_create_private("ffmpeg_source", "Tallyfox list length", s);
	m_probe = src.Get();
	m_probeTicks = 0;
	if (!m_probe) {
		probeNext();
		return;
	}
	m_probeTimer.start();
}

void Playlists::probeTick()
{
	if (!m_probe) {
		probeNext();
		return;
	}
	const int64_t d = obs_source_media_get_duration(m_probe);
	if (d > 0) {
		recordDuration(m_probePath, d);
		probeNext();
	} else if (++m_probeTicks > 50) { /* 5 s: no length (a stream, or not a media file) */
		probeNext();
	}
}

void Playlists::recordDuration(const QString &path, int64_t ms)
{
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!isList(in))
			continue;
		QVector<ListItem> list = items(in->key);
		bool hit = false;
		for (ListItem &it : list)
			if (it.path == path && it.durMs != ms) {
				it.durMs = ms;
				hit = true;
			}
		if (hit) {
			store(in->key, list);
			emit listChanged(in->key);
		}
	}
}
