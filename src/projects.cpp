#include "projects.hpp"
#include "video-settings.hpp"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <obs.hpp>
#include <util/platform.h>

#include <QApplication>
#include <QCheckBox>
#include <QCursor>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <QToolTip>
#include <QVBoxLayout>
#include <functional>

#include "plugin-support.h"
#include "engine.hpp"
#include "outputs.hpp"
#include "settings.hpp"
#include "vmix-import.hpp"
#include "vmix-export.hpp"
#include "zip-store.hpp"

namespace Projects {
namespace {

constexpr const char *kProjectExt = "tallyfox";
constexpr const char *kBundleProjectName = "project.tallyfox";
const QString kBundleToken = QStringLiteral("{tallyfox-bundle}/");
constexpr int kMaxRecent = 10;
constexpr int kMaxFilesPerFolder = 2000;

bool g_busy = false;

struct BusyGuard {
	BusyGuard() { g_busy = true; }
	~BusyGuard() { g_busy = false; }
};

QString fromBstr(char *s)
{
	QString r = QString::fromUtf8(s ? s : "");
	bfree(s);
	return r;
}

QStringList collectionNames()
{
	QStringList names;
	char **list = obs_frontend_get_scene_collections();
	for (char **p = list; p && *p; p++)
		names << QString::fromUtf8(*p);
	bfree(list);
	return names;
}

QString uniqueCollectionName(const QString &wanted)
{
	QString base = wanted.trimmed();
	if (base.isEmpty())
		base = QStringLiteral("Tallyfox Project");
	const QStringList existing = collectionNames();
	auto taken = [&](const QString &n) {
		for (const QString &e : existing)
			if (e.compare(n, Qt::CaseInsensitive) == 0)
				return true;
		return false;
	};
	QString name = base;
	for (int i = 2; taken(name); i++)
		name = QStringLiteral("%1 (%2)").arg(base).arg(i);
	return name;
}

/* where OBS keeps scene collections: next to our plugin_config folder, unless global.ini moved them */
QStringList scenesDirs()
{
	QStringList dirs;
	QString obsDir;
	char *cfg = obs_module_config_path("");
	const QString pluginCfg = QDir::cleanPath(fromBstr(cfg));
	const qsizetype at = pluginCfg.lastIndexOf(QStringLiteral("/plugin_config"));
	if (at > 0)
		obsDir = pluginCfg.left(at);
	if (obsDir.isEmpty()) {
		char *p = os_get_config_path_ptr("obs-studio");
		obsDir = QDir::cleanPath(fromBstr(p));
	}
	const QString globalIni = obsDir + "/global.ini";
	if (QFileInfo::exists(globalIni)) {
		QSettings ini(globalIni, QSettings::IniFormat);
		const QString moved = ini.value("Locations/SceneCollections").toString();
		if (!moved.isEmpty())
			dirs << QDir::cleanPath(moved + "/obs-studio/basic/scenes");
	}
	dirs << obsDir + "/basic/scenes";
	dirs.removeDuplicates();
	return dirs;
}

/* the .json file OBS keeps a scene collection in (OBS matches on the "name" inside it) */
QString collectionFile(const QString &name)
{
	QString best;
	QDateTime bestTime;
	for (const QString &dir : scenesDirs()) {
		QDir d(dir);
		for (const QFileInfo &fi : d.entryInfoList({"*.json"}, QDir::Files)) {
			QString fileName;
			QFile f(fi.absoluteFilePath());
			if (f.open(QIODevice::ReadOnly)) {
				const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
				fileName = o.value("name").toString();
			}
			if (fileName.isEmpty())
				fileName = fi.completeBaseName();
			if (fileName == name && (best.isEmpty() || fi.lastModified() > bestTime)) {
				best = fi.absoluteFilePath();
				bestTime = fi.lastModified();
			}
		}
		if (!best.isEmpty())
			break;
	}
	return best;
}

bool readJsonFile(const QString &path, QJsonObject &out, QString &err)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly)) {
		err = QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(path), f.errorString());
		return false;
	}
	QJsonParseError pe;
	const QJsonDocument doc = QJsonDocument::fromJson(f.readAll(), &pe);
	if (!doc.isObject()) {
		err = QStringLiteral("%1 is not a project file (%2).").arg(QDir::toNativeSeparators(path), pe.errorString());
		return false;
	}
	out = doc.object();
	return true;
}

bool looksLikeProject(const QJsonObject &doc)
{
	return doc.contains("sources") || doc.contains("scene_order") || doc.contains("tallyfox_project");
}

bool writeFileAtomic(const QString &path, const QByteArray &data, QString &err)
{
	QSaveFile f(path);
	if (!f.open(QIODevice::WriteOnly) || f.write(data) != data.size() || !f.commit()) {
		err = QStringLiteral("%1: %2").arg(QDir::toNativeSeparators(path), f.errorString());
		return false;
	}
	return true;
}

void addRecent(const QString &path)
{
	auto &s = OpenMixSettings::get();
	const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
	s.recentProjects.removeAll(clean);
	s.recentProjects.prepend(clean);
	while (s.recentProjects.size() > kMaxRecent)
		s.recentProjects.removeLast();
	s.lastProjectDir = QFileInfo(clean).absolutePath();
	s.save();
}

void linkFile(const QString &collection, const QString &file)
{
	auto &s = OpenMixSettings::get();
	if (file.isEmpty())
		s.projectFiles.remove(collection);
	else
		s.projectFiles.insert(collection, QDir::cleanPath(QFileInfo(file).absoluteFilePath()));
	s.save();
}

void flash(QWidget *parent, const QString &text)
{
	if (!parent)
		return;
	QToolTip::showText(parent->mapToGlobal(QPoint(24, 24)), text, parent, QRect(), 4000);
}

QString startDir()
{
	const QString last = OpenMixSettings::get().lastProjectDir;
	if (!last.isEmpty() && QFileInfo(last).isDir())
		return last;
	return QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
}

QString humanSize(quint64 bytes)
{
	if (bytes >= 1024ull * 1024 * 1024)
		return QStringLiteral("%1 GB").arg(bytes / (1024.0 * 1024 * 1024), 0, 'f', 1);
	if (bytes >= 1024ull * 1024)
		return QStringLiteral("%1 MB").arg(bytes / (1024.0 * 1024), 0, 'f', 1);
	return QStringLiteral("%1 KB").arg((bytes + 1023) / 1024);
}

/* runs fn once OBS has written the current collection to disk (its save is queued) */
void afterSave(std::function<void()> fn)
{
	obs_frontend_save();
	QTimer::singleShot(400, qApp, std::move(fn));
}

void canvasHeader(QJsonObject &doc)
{
	obs_video_info ovi = {};
	QJsonObject meta;
	meta["format"] = 1;
	meta["tallyfox_version"] = QString::fromUtf8(PLUGIN_VERSION);
	meta["obs_version"] = QString::fromUtf8(obs_get_version_string());
	meta["saved"] = QDateTime::currentDateTime().toString(Qt::ISODate);
	meta["collection"] = doc.value("name").toString();
	if (obs_get_video_info(&ovi)) {
		QJsonObject canvas;
		canvas["width"] = (int)ovi.base_width;
		canvas["height"] = (int)ovi.base_height;
		canvas["fps_num"] = (int)ovi.fps_num;
		canvas["fps_den"] = (int)ovi.fps_den;
		meta["canvas"] = canvas;
	}
	doc["tallyfox_project"] = meta;
}

/* ---- media references (for bundles) ---- */

bool skipBranch(const QString &key)
{
	/* recording targets and projector windows are not media the show plays */
	return key == "external_outputs" || key == "saved_projectors";
}

bool isDeviceLike(const QString &s)
{
	static const char *prefixes[] = {"/dev/", "/proc/", "/sys/", "/run/", "\\\\.\\", "//./"};
	for (const char *p : prefixes)
		if (s.startsWith(QLatin1String(p)))
			return true;
	return false;
}

/* a setting value that names a file to bring along. Folders only count as list entries
 * ("value" of a slideshow / VLC playlist item), so a recording folder isn't bundled. */
int mediaKind(const QString &s, const QString &key)
{
	if (s.size() < 3 || s.size() > 1024 || s.contains('\n') || !QDir::isAbsolutePath(s) || isDeviceLike(s) ||
	    s.startsWith(kBundleToken))
		return 0;
	const QFileInfo fi(s);
	if (fi.isFile())
		return 1;
	if (fi.isDir() && key == "value" && QDir::cleanPath(s) != QDir::rootPath())
		return 2;
	return 0;
}

void collectMedia(const QJsonValue &v, const QString &key, QMap<QString, int> &out)
{
	if (v.isObject()) {
		const QJsonObject o = v.toObject();
		for (auto it = o.begin(); it != o.end(); ++it)
			if (!skipBranch(it.key()))
				collectMedia(it.value(), it.key(), out);
	} else if (v.isArray()) {
		const QJsonArray arr = v.toArray();
		for (const QJsonValue x : arr)
			collectMedia(x, key, out);
	} else if (v.isString()) {
		const QString s = v.toString();
		if (!out.contains(s))
			if (int k = mediaKind(s, key))
				out.insert(s, k);
	}
}

QJsonValue mapStrings(const QJsonValue &v, const QString &key, const std::function<QString(const QString &)> &fn)
{
	if (v.isObject()) {
		QJsonObject o = v.toObject();
		for (auto it = o.begin(); it != o.end(); ++it)
			if (!skipBranch(it.key()))
				it.value() = mapStrings(it.value(), it.key(), fn);
		return o;
	}
	if (v.isArray()) {
		QJsonArray a = v.toArray();
		for (int i = 0; i < a.size(); i++)
			a[i] = mapStrings(a[i], key, fn);
		return a;
	}
	if (v.isString())
		return fn(v.toString());
	return v;
}

/* ---- opening: add a new scene collection, then fill it ---- */

void checkCanvas(QWidget *parent, const QJsonObject &doc)
{
	const QJsonObject canvas = doc.value("tallyfox_project").toObject().value("canvas").toObject();
	obs_video_info ovi = {};
	if (canvas.isEmpty() || !obs_get_video_info(&ovi))
		return;
	const int w = canvas.value("width").toInt(), h = canvas.value("height").toInt();
	const int num = canvas.value("fps_num").toInt(), den = qMax(1, canvas.value("fps_den").toInt());
	if (w == (int)ovi.base_width && h == (int)ovi.base_height && (qint64)num * ovi.fps_den == (qint64)ovi.fps_num * den)
		return;
	const QString text =
		QStringLiteral("This project was made at %1x%2, %3 fps. Tallyfox is set to %4x%5, %6 fps.\n\n"
			       "Layer and overlay positions scale with the canvas either way.")
			.arg(w)
			.arg(h)
			.arg(VideoSettings::fpsText((uint32_t)num, (uint32_t)den))
			.arg(ovi.base_width)
			.arg(ovi.base_height)
			.arg(VideoSettings::fpsText(ovi.fps_num, ovi.fps_den));
	QMessageBox box(QMessageBox::Question, "Tallyfox Studio", text, QMessageBox::NoButton, parent);
	QPushButton *use = box.addButton(QStringLiteral("Switch to %1x%2, %3 fps")
						 .arg(w)
						 .arg(h)
						 .arg(VideoSettings::fpsText((uint32_t)num, (uint32_t)den)),
					 QMessageBox::AcceptRole);
	box.addButton("Keep the current format", QMessageBox::RejectRole);
	box.setDefaultButton(use);
	box.exec();
	if (box.clickedButton() != use)
		return;
	VideoSettings::Format f = VideoSettings::current();
	/* OBS's own output keeps its share of the canvas (same size stays same size) */
	const double k = f.baseW ? double(f.outW) / f.baseW : 1.0;
	f.baseW = (uint32_t)w;
	f.baseH = (uint32_t)h;
	f.outW = std::max(32u, (uint32_t)(w * k) & ~1u);
	f.outH = std::max(32u, (uint32_t)(h * k) & ~1u);
	f.fpsNum = (uint32_t)num;
	f.fpsDen = (uint32_t)den;
	QString err;
	if (!VideoSettings::apply(f, &err))
		QMessageBox::warning(parent, "Tallyfox Studio", err + "\n\nYou can switch later in Settings > Video.");
}

bool confirmLeave(QWidget *parent, const QString &what)
{
	if (!OUTPUTS->anyActive())
		return true;
	return QMessageBox::question(parent, "Tallyfox Studio",
				     QStringLiteral("%1 switches OBS to another scene collection, which stops Tallyfox's "
						    "running external outputs (SDI / NDI / SRT / recordings). OBS's own "
						    "stream and recording keep going.\n\nContinue?")
					     .arg(what)) == QMessageBox::Yes;
}

/* Adds doc as a new scene collection called (a free variant of) baseName and switches to it.
 * OBS only loads a collection file when it switches to it, and a new collection starts out
 * empty, so: create it (OBS switches to it), go back to where we were (OBS writes the empty
 * one to disk), put the project into its file, and switch to it again. */
void openDocument(QWidget *parent, QJsonObject doc, const QString &baseName, const QString &linkTo)
{
	const QString previous = fromBstr(obs_frontend_get_current_scene_collection());
	const QString name = uniqueCollectionName(baseName);
	doc["name"] = name;
	const QByteArray json = QJsonDocument(doc).toJson(QJsonDocument::Indented);

	g_busy = true;
	QApplication::setOverrideCursor(Qt::WaitCursor);
	auto fail = [parent](const QString &msg) {
		QApplication::restoreOverrideCursor();
		g_busy = false;
		obs_log(LOG_WARNING, "Opening project failed: %s", msg.toUtf8().constData());
		QMessageBox::warning(parent, "Tallyfox Studio", msg);
	};
	obs_log(LOG_INFO, "Opening project as scene collection '%s'", name.toUtf8().constData());
	if (!obs_frontend_add_scene_collection(name.toUtf8().constData())) {
		fail(QStringLiteral("OBS could not create the scene collection \"%1\".").arg(name));
		return;
	}
	QPointer<QWidget> p = parent;
	QTimer::singleShot(300, qApp, [p, previous, name, json, linkTo, doc, fail]() {
		obs_frontend_set_current_scene_collection(previous.toUtf8().constData());
		QTimer::singleShot(300, qApp, [p, previous, name, json, linkTo, doc, fail]() {
			const QString file = collectionFile(name);
			if (file.isEmpty()) {
				fail(QStringLiteral("OBS made the scene collection \"%1\" but its file couldn't be "
						    "found, so the project wasn't put into it. It's still in OBS's "
						    "Scene Collection menu (empty).")
					     .arg(name));
				return;
			}
			QString err;
			if (!writeFileAtomic(file, json, err)) {
				fail(err);
				return;
			}
			QFile::remove(file + ".bak");
			obs_frontend_set_current_scene_collection(name.toUtf8().constData());
			const QString now = fromBstr(obs_frontend_get_current_scene_collection());
			QApplication::restoreOverrideCursor();
			g_busy = false;
			if (now != name) {
				QMessageBox::warning(p, "Tallyfox Studio",
						     QStringLiteral("The project was added as the scene collection \"%1\", "
								    "but OBS didn't switch to it. Pick it from OBS's "
								    "Scene Collection menu.")
							     .arg(name));
				return;
			}
			if (!linkTo.isEmpty())
				linkFile(name, linkTo);
			obs_log(LOG_INFO, "Opened project '%s' (%s)", name.toUtf8().constData(),
				linkTo.toUtf8().constData());
			QTimer::singleShot(500, qApp, [p, doc]() { checkCanvas(p, doc); });
		});
	});
}

/* unpacks a bundle's media into a folder and returns its project with paths pointing there */
bool unpackBundle(QWidget *parent, const QString &zipPath, QJsonObject &doc, QString &folderOut)
{
	ZipReader zip;
	if (!zip.open(zipPath)) {
		QMessageBox::warning(parent, "Tallyfox Studio", zip.error());
		return false;
	}
	const ZipReader::Entry *proj = zip.find(kBundleProjectName);
	if (!proj) {
		for (const auto &e : zip.entries())
			if (!e.isDir() && !e.name.contains('/') &&
			    (e.name.endsWith(".tallyfox", Qt::CaseInsensitive) || e.name.endsWith(".json", Qt::CaseInsensitive))) {
				proj = &e;
				break;
			}
	}
	if (!proj) {
		QMessageBox::warning(parent, "Tallyfox Studio",
				     "This zip doesn't contain a Tallyfox project (project.tallyfox).");
		return false;
	}
	const QByteArray raw = zip.read(*proj);
	const QJsonDocument jd = QJsonDocument::fromJson(raw);
	if (raw.isEmpty() || !jd.isObject() || !looksLikeProject(jd.object())) {
		QMessageBox::warning(parent, "Tallyfox Studio",
				     raw.isEmpty() ? zip.error() : QStringLiteral("The bundle's project file is damaged."));
		return false;
	}
	doc = jd.object();

	/* unpacked next to the zip, in a folder named after it (no question asked: a folder picker
	 * on macOS shows no title, so it wasn't clear what it was for). If that place can't be
	 * written to, Documents/Tallyfox Projects. */
	const QString base = QFileInfo(zipPath).completeBaseName();
	QString where = QFileInfo(zipPath).absolutePath();
	{
		QFile probe(QDir(where).filePath(".tallyfox-write-test"));
		if (probe.open(QIODevice::WriteOnly)) {
			probe.close();
			probe.remove();
		} else {
			where = QDir(QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation))
					.filePath("Tallyfox Projects");
			QDir().mkpath(where);
		}
	}
	QString folder = QDir(where).filePath(base);
	for (int i = 2; QFileInfo::exists(folder) && !QDir(folder).isEmpty(); i++)
		folder = QDir(where).filePath(QStringLiteral("%1 (%2)").arg(base).arg(i));
	obs_log(LOG_INFO, "Unpacking bundle %s into %s", zipPath.toUtf8().constData(), folder.toUtf8().constData());
	if (!QDir().mkpath(folder)) {
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("Couldn't create %1.").arg(QDir::toNativeSeparators(folder)));
		return false;
	}

	QVector<const ZipReader::Entry *> media;
	quint64 total = 0;
	for (const auto &e : zip.entries()) {
		if (&e == proj || e.isDir() || !e.name.startsWith("media/"))
			continue;
		if (!ZipReader::safeName(e.name)) {
			obs_log(LOG_WARNING, "Bundle entry with an unsafe name skipped: %s", e.name.toUtf8().constData());
			continue;
		}
		media << &e;
		total += e.size;
	}
	QProgressDialog prog(QStringLiteral("Unpacking %1…").arg(base), "Cancel", 0, 1000, parent);
	prog.setWindowModality(Qt::WindowModal);
	prog.setMinimumDuration(300);
	auto tick = [&](qint64 done) {
		prog.setValue(total ? int(done * 1000.0 / total) : 0);
		return !prog.wasCanceled();
	};
	for (const ZipReader::Entry *e : media) {
		prog.setLabelText(QStringLiteral("Unpacking %1…").arg(QFileInfo(e->name).fileName()));
		if (!zip.extract(*e, QDir(folder).filePath(e->name), tick)) {
			prog.close();
			if (zip.error() != "Cancelled")
				QMessageBox::warning(parent, "Tallyfox Studio", zip.error());
			return false;
		}
	}
	prog.setValue(1000);

	const QString prefix = QDir::fromNativeSeparators(QDir(folder).absolutePath()) + "/";
	doc = mapStrings(doc, QString(), [&](const QString &s) {
		      return s.startsWith(kBundleToken) ? prefix + s.mid(kBundleToken.size()) : s;
	      }).toObject();
	folderOut = folder;
	obs_log(LOG_INFO, "Unpacked bundle %s (%d media files, %s) into %s", zipPath.toUtf8().constData(),
		(int)media.size(), humanSize(total).toUtf8().constData(), folder.toUtf8().constData());
	return true;
}

/* reads a project, bundle or OBS scene collection file; for a bundle, unpacks it first */
bool loadAny(QWidget *parent, const QString &path, QJsonObject &doc, QString &baseName, QString &linkTo)
{
	baseName = QFileInfo(path).completeBaseName();
	if (path.endsWith(".zip", Qt::CaseInsensitive)) {
		QString folder;
		if (!unpackBundle(parent, path, doc, folder))
			return false;
		/* keep an unpacked copy of the project beside its media: File > Save goes there */
		linkTo = QDir(folder).filePath(baseName + "." + kProjectExt);
		QString err;
		if (!writeFileAtomic(linkTo, QJsonDocument(doc).toJson(QJsonDocument::Indented), err))
			linkTo.clear();
		return true;
	}
	QString err;
	if (!readJsonFile(path, doc, err) || !looksLikeProject(doc)) {
		QMessageBox::warning(parent, "Tallyfox Studio",
				     err.isEmpty() ? QStringLiteral("%1 isn't a Tallyfox project or an OBS scene "
								    "collection.")
							     .arg(QDir::toNativeSeparators(path))
						   : err);
		return false;
	}
	/* a bundle's project.tallyfox opened by itself (the zip was unpacked by hand): its media
	 * paths still say {tallyfox-bundle}/; they are the media/ folder next to the file */
	const QString dir = QDir::fromNativeSeparators(QFileInfo(path).absolutePath()) + "/";
	QStringList missing;
	int fixed = 0;
	doc = mapStrings(doc, QString(), [&](const QString &s) {
		      if (!s.startsWith(kBundleToken))
			      return s;
		      const QString rest = s.mid(kBundleToken.size());
		      QString full = dir + rest;
		      if (!QFileInfo::exists(full) && QFileInfo::exists(dir + QFileInfo(rest).fileName()))
			      full = dir + QFileInfo(rest).fileName();
		      if (!QFileInfo::exists(full) && !missing.contains(rest))
			      missing << rest;
		      fixed++;
		      return full;
	      }).toObject();
	if (fixed)
		obs_log(LOG_INFO, "Project %s is from a bundle: media paths point to %s (%d not found)",
			path.toUtf8().constData(), dir.toUtf8().constData(), (int)missing.size());
	if (!missing.isEmpty())
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("This project comes from a bundle, but %1 of its media files "
						    "aren't next to it (it looks for them in the \"media\" folder beside "
						    "%2):\n\n%3\n\nOpen the bundle's .zip file instead (File > Open "
						    "Project…), or put the media folder next to the project file.")
					     .arg(missing.size())
					     .arg(QFileInfo(path).fileName(), missing.mid(0, 8).join("\n")));
	if (path.endsWith(QStringLiteral(".") + kProjectExt, Qt::CaseInsensitive))
		linkTo = path;
	return true;
}

bool currentDocument(QJsonObject &doc, QString &err)
{
	const QString name = currentName();
	const QString file = collectionFile(name);
	if (file.isEmpty()) {
		err = QStringLiteral("Couldn't find the file OBS keeps the scene collection \"%1\" in.").arg(name);
		return false;
	}
	if (!readJsonFile(file, doc, err))
		return false;
	doc["name"] = name;
	canvasHeader(doc);
	return true;
}

bool writeProject(QWidget *parent, const QString &path)
{
	QJsonObject doc;
	QString err;
	if (!currentDocument(doc, err) || !writeFileAtomic(path, QJsonDocument(doc).toJson(QJsonDocument::Indented), err)) {
		QMessageBox::warning(parent, "Tallyfox Studio", QStringLiteral("The project wasn't saved.\n\n%1").arg(err));
		return false;
	}
	linkFile(currentName(), path);
	addRecent(path);
	obs_log(LOG_INFO, "Saved project '%s' to %s", currentName().toUtf8().constData(), path.toUtf8().constData());
	flash(parent, QStringLiteral("Saved %1").arg(QFileInfo(path).fileName()));
	return true;
}

bool busyCheck(QWidget *parent)
{
	if (!g_busy)
		return false;
	QMessageBox::information(parent, "Tallyfox Studio", "A project is still being opened or saved.");
	return true;
}

/* a vMix preset or bundle: read it, make a new scene collection for it and rebuild the show
 * there with Tallyfox's own inputs */
void openVmix(QWidget *parent, const QString &path)
{
	std::shared_ptr<VmixImport::Project> proj;
	{
		BusyGuard busy;
		proj = VmixImport::load(parent, path);
	}
	if (!proj)
		return;
	addRecent(path);
	const QString name = uniqueCollectionName(VmixImport::suggestedName(*proj));
	obs_log(LOG_INFO, "Opening vMix preset %s as scene collection '%s'", path.toUtf8().constData(),
		name.toUtf8().constData());
	g_busy = true;
	if (!obs_frontend_add_scene_collection(name.toUtf8().constData())) {
		g_busy = false;
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("OBS could not create the scene collection \"%1\".").arg(name));
		return;
	}
	QPointer<QWidget> p = parent;
	QTimer::singleShot(300, qApp, [p, proj, name]() {
		g_busy = false;
		if (fromBstr(obs_frontend_get_current_scene_collection()) != name || !ENGINE->isInitialized()) {
			QMessageBox::warning(p, "Tallyfox Studio",
					     QStringLiteral("OBS didn't switch to the new scene collection \"%1\", so the "
							    "vMix preset wasn't opened into it.")
						     .arg(name));
			return;
		}
		checkCanvas(p, VmixImport::canvasDoc(*proj));
		VmixImport::build(p, *proj, true);
	});
}

} // namespace

QString currentName()
{
	return fromBstr(obs_frontend_get_current_scene_collection());
}

QString currentFile()
{
	return OpenMixSettings::get().projectFiles.value(currentName());
}

void newProject(QWidget *parent)
{
	if (busyCheck(parent) || !confirmLeave(parent, "A new project"))
		return;
	bool ok = false;
	const QString wanted = QInputDialog::getText(parent, "New Project",
						     "Name (it becomes a new OBS scene collection; the current one "
						     "stays in OBS's Scene Collection menu):",
						     QLineEdit::Normal, "Untitled Show", &ok);
	if (!ok || wanted.trimmed().isEmpty())
		return;
	const QString name = uniqueCollectionName(wanted);
	obs_log(LOG_INFO, "New project '%s'", name.toUtf8().constData());
	if (!obs_frontend_add_scene_collection(name.toUtf8().constData()))
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("OBS could not create the scene collection \"%1\".").arg(name));
}

void openProject(QWidget *parent, const QString &pathIn)
{
	if (busyCheck(parent))
		return;
	QString path = pathIn;
	if (path.isEmpty())
		path = QFileDialog::getOpenFileName(parent, "Open Project", startDir(),
						    "Projects and bundles (*.tallyfox *.zip *.vmix *.vmixZip);;"
						    "Tallyfox project (*.tallyfox);;Tallyfox bundle (*.zip);;"
						    "vMix preset or bundle, experimental (*.vmix *.vmixZip);;"
						    "OBS scene collection (*.json);;All files (*)");
	if (path.isEmpty())
		return;
	if (!QFileInfo::exists(path)) {
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("%1 no longer exists.").arg(QDir::toNativeSeparators(path)));
		OpenMixSettings::get().recentProjects.removeAll(path);
		OpenMixSettings::get().save();
		return;
	}
	if (VmixImport::isVmixFile(path)) {
		if (confirmLeave(parent, "Opening a project"))
			openVmix(parent, path);
		return;
	}
	/* already open as a scene collection? offer to just switch to it */
	const QString clean = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
	const auto &links = OpenMixSettings::get().projectFiles;
	for (auto it = links.begin(); it != links.end(); ++it) {
		if (it.value() != clean || !collectionNames().contains(it.key()))
			continue;
		if (it.key() == currentName()) {
			flash(parent, QStringLiteral("%1 is the project that's open").arg(QFileInfo(path).fileName()));
			return;
		}
		QMessageBox box(QMessageBox::Question, "Tallyfox Studio",
				QStringLiteral("%1 is already in OBS as the scene collection \"%2\".")
					.arg(QFileInfo(path).fileName(), it.key()),
				QMessageBox::Cancel, parent);
		QPushButton *sw = box.addButton("Switch to It", QMessageBox::AcceptRole);
		QPushButton *fresh = box.addButton("Open the File as a New Copy", QMessageBox::ActionRole);
		box.setDefaultButton(sw);
		box.exec();
		if (box.clickedButton() == sw) {
			if (confirmLeave(parent, "Switching projects")) {
				addRecent(path);
				obs_frontend_set_current_scene_collection(it.key().toUtf8().constData());
			}
			return;
		}
		if (box.clickedButton() != fresh)
			return;
		break;
	}
	if (!confirmLeave(parent, "Opening a project"))
		return;
	QJsonObject doc;
	QString baseName, linkTo;
	{
		BusyGuard busy;
		if (!loadAny(parent, path, doc, baseName, linkTo))
			return;
	}
	addRecent(path);
	openDocument(parent, doc, baseName, linkTo);
}

void save(QWidget *parent)
{
	if (busyCheck(parent))
		return;
	const QString file = currentFile();
	if (file.isEmpty() || !QFileInfo(file).absoluteDir().exists()) {
		saveAs(parent);
		return;
	}
	QPointer<QWidget> p = parent;
	afterSave([p, file]() { writeProject(p, file); });
}

void saveAs(QWidget *parent)
{
	if (busyCheck(parent))
		return;
	const QString current = currentFile();
	const QString suggested = !current.isEmpty() ? current
						     : QDir(startDir()).filePath(currentName() + "." + kProjectExt);
	QString path = QFileDialog::getSaveFileName(parent, "Save Project As", suggested,
						    "Tallyfox project (*.tallyfox)");
	if (path.isEmpty())
		return;
	if (!path.endsWith(QStringLiteral(".") + kProjectExt, Qt::CaseInsensitive))
		path += QStringLiteral(".") + kProjectExt;
	QPointer<QWidget> p = parent;
	afterSave([p, path]() { writeProject(p, path); });
}

void saveBundle(QWidget *parent)
{
	if (busyCheck(parent))
		return;
	QString path = QFileDialog::getSaveFileName(parent, "Save Bundle (project + all media)",
						    QDir(startDir()).filePath(currentName() + ".zip"),
						    "Tallyfox bundle (*.zip)");
	if (path.isEmpty())
		return;
	if (!path.endsWith(".zip", Qt::CaseInsensitive))
		path += ".zip";
	QPointer<QWidget> pp = parent;
	afterSave([pp, path]() {
		QWidget *parent = pp;
		BusyGuard busy;
		QJsonObject doc;
		QString err;
		if (!currentDocument(doc, err)) {
			QMessageBox::warning(parent, "Tallyfox Studio", err);
			return;
		}
		QJsonObject meta = doc.value("tallyfox_project").toObject();
		meta["bundle"] = true;
		doc["tallyfox_project"] = meta;

		/* every file the project uses -> its place in the bundle */
		QMap<QString, int> refs;
		collectMedia(doc, QString(), refs);
		QMap<QString, QString> rename;              /* setting value -> bundle path */
		QVector<QPair<QString, QString>> copies;    /* file on disk -> bundle path */
		QSet<QString> used;                         /* bundle paths, lower case */
		QHash<QString, QString> byFile;             /* canonical file -> bundle path */
		quint64 total = 0;
		auto place = [&](const QString &fileName) {
			QFileInfo fi(fileName);
			QString name = "media/" + fi.fileName();
			for (int i = 2; used.contains(name.toLower()); i++)
				name = QStringLiteral("media/%1 (%2)%3")
					       .arg(fi.completeBaseName())
					       .arg(i)
					       .arg(fi.suffix().isEmpty() ? QString() : "." + fi.suffix());
			used.insert(name.toLower());
			return name;
		};
		for (auto it = refs.begin(); it != refs.end(); ++it) {
			const QFileInfo fi(it.key());
			const QString canon = fi.canonicalFilePath();
			if (it.value() == 1) {
				if (!byFile.contains(canon)) {
					const QString name = place(it.key());
					byFile.insert(canon, name);
					copies.push_back({it.key(), name});
					total += (quint64)fi.size();
				}
				rename.insert(it.key(), byFile.value(canon));
			} else {
				/* a folder (slideshow / playlist): its files, not subfolders */
				QString dirName = "media/" + (fi.fileName().isEmpty() ? QStringLiteral("folder") : fi.fileName());
				for (int i = 2; used.contains(dirName.toLower()); i++)
					dirName = QStringLiteral("media/%1 (%2)").arg(fi.fileName()).arg(i);
				used.insert(dirName.toLower());
				int n = 0;
				for (const QFileInfo &f : QDir(it.key()).entryInfoList(QDir::Files)) {
					if (++n > kMaxFilesPerFolder)
						break;
					copies.push_back({f.absoluteFilePath(), dirName + "/" + f.fileName()});
					total += (quint64)f.size();
				}
				rename.insert(it.key(), dirName);
			}
		}
		doc = mapStrings(doc, QString(), [&](const QString &s) {
			      auto it = rename.constFind(s);
			      return it == rename.constEnd() ? s : kBundleToken + it.value();
		      }).toObject();

		ZipWriter zip;
		const QString tmp = path + ".part";
		if (!zip.open(tmp)) {
			QMessageBox::warning(parent, "Tallyfox Studio", zip.error());
			return;
		}
		const QByteArray readme =
			QStringLiteral("Tallyfox Studio bundle: \"%1\"\n\nOpen it in Tallyfox Studio with File > Open "
				       "Project. Its media (in media/) is unpacked into a folder you choose and the "
				       "project is added to OBS as a new scene collection.\n")
				.arg(currentName())
				.toUtf8();
		QProgressDialog prog(QStringLiteral("Saving bundle (%1 files, %2)…").arg(copies.size()).arg(humanSize(total)),
				     "Cancel", 0, 1000, parent);
		prog.setWindowModality(Qt::WindowModal);
		prog.setMinimumDuration(300);
		auto tick = [&](qint64 done) {
			prog.setValue(total ? int(done * 1000.0 / total) : 0);
			return !prog.wasCanceled();
		};
		bool ok = zip.addData(kBundleProjectName, QJsonDocument(doc).toJson(QJsonDocument::Indented)) &&
			  zip.addData("README.txt", readme);
		for (int i = 0; ok && i < copies.size(); i++) {
			prog.setLabelText(QStringLiteral("Saving bundle: %1 (%2 of %3)…")
						  .arg(QFileInfo(copies[i].first).fileName())
						  .arg(i + 1)
						  .arg(copies.size()));
			ok = zip.addFile(copies[i].second, copies[i].first, tick);
		}
		ok = ok && zip.finish();
		prog.close();
		if (!ok) {
			const QString why = zip.error();
			zip.abort();
			if (why != "Cancelled")
				QMessageBox::warning(parent, "Tallyfox Studio",
						     QStringLiteral("The bundle wasn't saved.\n\n%1").arg(why));
			return;
		}
		QFile::remove(path);
		if (!QFile::rename(tmp, path)) {
			QMessageBox::warning(parent, "Tallyfox Studio",
					     QStringLiteral("The bundle was written to %1 but couldn't be renamed.")
						     .arg(QDir::toNativeSeparators(tmp)));
			return;
		}
		addRecent(path);
		obs_log(LOG_INFO, "Saved bundle '%s' to %s (%d media files, %s)", currentName().toUtf8().constData(),
			path.toUtf8().constData(), (int)copies.size(), humanSize(total).toUtf8().constData());
		QMessageBox::information(parent, "Tallyfox Studio",
					 QStringLiteral("Saved the bundle with %1 media file%2 (%3):\n%4\n\n"
							"Note: it includes your outputs' settings, stream keys "
							"included.")
						 .arg(copies.size())
						 .arg(copies.size() == 1 ? "" : "s")
						 .arg(humanSize(total))
						 .arg(QDir::toNativeSeparators(path)));
	});
}

void importInputs(QWidget *parent)
{
	if (busyCheck(parent))
		return;
	if (!ENGINE->isInitialized())
		return;
	const QString path = QFileDialog::getOpenFileName(parent, "Import Inputs from Project", startDir(),
							  "Projects and bundles (*.tallyfox *.zip *.vmix *.vmixZip);;"
							  "vMix preset or bundle, experimental (*.vmix *.vmixZip);;"
							  "OBS scene collection (*.json);;All files (*)");
	if (path.isEmpty())
		return;
	if (VmixImport::isVmixFile(path)) {
		std::shared_ptr<VmixImport::Project> proj;
		{
			BusyGuard busy;
			proj = VmixImport::load(parent, path);
		}
		if (proj)
			VmixImport::build(parent, *proj, false);
		return;
	}
	QJsonObject doc;
	QString baseName, linkTo;
	{
		BusyGuard busy;
		if (!loadAny(parent, path, doc, baseName, linkTo))
			return;
	}
	const QJsonArray inputs = doc.value("modules").toObject().value("openmix").toObject().value("inputs").toArray();
	if (inputs.isEmpty()) {
		QMessageBox::information(parent, "Tallyfox Studio",
					 QStringLiteral("%1 has no Tallyfox inputs.").arg(QFileInfo(path).fileName()));
		return;
	}

	QDialog dlg(parent);
	dlg.setProperty("tallyfox", true);
	dlg.setWindowTitle("Import Inputs");
	auto *lay = new QVBoxLayout(&dlg);
	lay->addWidget(new QLabel(QStringLiteral("Inputs in %1 to add to this project (layers between the "
						 "inputs you pick come along):")
					  .arg(QFileInfo(path).fileName())));
	auto *list = new QListWidget(&dlg);
	for (int i = 0; i < inputs.size(); i++) {
		const QJsonObject o = inputs[i].toObject();
		const QString type = o.value("source").toObject().value("id").toString();
		const char *disp = obs_source_get_display_name(type.toUtf8().constData());
		auto *item = new QListWidgetItem(QStringLiteral("%1. %2  (%3)")
							 .arg(i + 1)
							 .arg(o.value("title").toString(), disp ? QString::fromUtf8(disp) : type),
						 list);
		item->setData(Qt::UserRole, o.value("key").toString());
		item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
		item->setCheckState(Qt::Checked);
	}
	lay->addWidget(list);
	auto *row = new QHBoxLayout;
	auto *all = new QPushButton("All", &dlg);
	auto *none = new QPushButton("None", &dlg);
	row->addWidget(all);
	row->addWidget(none);
	row->addStretch();
	lay->addLayout(row);
	auto setAll = [list](bool on) {
		for (int i = 0; i < list->count(); i++)
			list->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
	};
	QObject::connect(all, &QPushButton::clicked, &dlg, [setAll]() { setAll(true); });
	QObject::connect(none, &QPushButton::clicked, &dlg, [setAll]() { setAll(false); });
	auto *bb = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dlg);
	bb->button(QDialogButtonBox::Ok)->setText("Import");
	QObject::connect(bb, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
	QObject::connect(bb, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
	lay->addWidget(bb);
	dlg.resize(460, 420);
	if (dlg.exec() != QDialog::Accepted)
		return;
	QSet<QString> keys;
	for (int i = 0; i < list->count(); i++)
		if (list->item(i)->checkState() == Qt::Checked)
			keys.insert(list->item(i)->data(Qt::UserRole).toString());
	if (keys.isEmpty())
		return;

	QJsonObject wrap;
	wrap["inputs"] = inputs;
	OBSDataAutoRelease data = obs_data_create_from_json(QJsonDocument(wrap).toJson(QJsonDocument::Compact).constData());
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "inputs");
	const QStringList added = ENGINE->importInputs(arr, keys);
	obs_log(LOG_INFO, "Imported %d input(s) from %s", (int)added.size(), path.toUtf8().constData());
	if (added.size() < keys.size())
		QMessageBox::warning(parent, "Tallyfox Studio",
				     QStringLiteral("Imported %1 of %2 inputs. The others use a source type this "
						    "OBS doesn't have (a plugin may be missing).")
					     .arg(added.size())
					     .arg(keys.size()));
	else
		flash(parent, QStringLiteral("Imported %1 input%2").arg(added.size()).arg(added.size() == 1 ? "" : "s"));
}

void buildFileMenu(QMenu *file, QWidget *parent)
{
	QPointer<QWidget> p = parent;
	file->addAction("New Project…", [p]() { newProject(p); });
	file->addAction("Open Project…", QKeySequence("Ctrl+O"), parent, [p]() { openProject(p); });
	QMenu *recent = file->addMenu("Open Recent");
	QObject::connect(recent, &QMenu::aboutToShow, recent, [recent, p]() {
		recent->clear();
		const QStringList list = OpenMixSettings::get().recentProjects;
		for (int i = 0; i < list.size(); i++) {
			const QString path = list[i];
			QAction *a = recent->addAction(QStringLiteral("&%1  %2").arg((i + 1) % 10).arg(QFileInfo(path).fileName()),
						       [p, path]() { openProject(p, path); });
			a->setToolTip(QDir::toNativeSeparators(path));
			a->setStatusTip(QDir::toNativeSeparators(path));
		}
		if (list.isEmpty())
			recent->addAction("(none yet)")->setEnabled(false);
		else {
			recent->addSeparator();
			recent->addAction("Clear List", []() {
				OpenMixSettings::get().recentProjects.clear();
				OpenMixSettings::get().save();
			});
		}
	});
	file->addSeparator();
	QAction *saveAct = file->addAction("Save Project", QKeySequence("Ctrl+S"), parent, [p]() { save(p); });
	file->addAction("Save Project As…", QKeySequence("Ctrl+Shift+S"), parent, [p]() { saveAs(p); });
	file->addAction("Save Bundle (project + all media)…", parent, [p]() { saveBundle(p); });
	file->addSeparator();
	file->addAction("Import Inputs from Project…", parent, [p]() { importInputs(p); });
	file->addAction("Export to vMix (preset or bundle)…", parent, [p]() {
		if (!busyCheck(p))
			VmixExport::exportProject(p);
	});
	QObject::connect(file, &QMenu::aboutToShow, file, [saveAct]() {
		const QString f = currentFile();
		saveAct->setText(f.isEmpty() ? QStringLiteral("Save Project…")
					     : QStringLiteral("Save Project (%1)").arg(QFileInfo(f).fileName()));
	});
}

QString currentCollectionFile()
{
	return collectionFile(currentName());
}

} // namespace Projects
