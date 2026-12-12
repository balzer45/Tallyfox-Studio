/*
 * Tallyfox Studio - jingle pad
 */
#include "jingles.hpp"
#include "engine.hpp"
#include "media-files.hpp"
#include "plugin-support.h"

#include <obs.hpp>
#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cstring>

namespace Jingles {

static const char *kPad = "openmix_jingles";
static QHash<QString, int> g_playing; /* pad input -> slot it plays */

QString Slot::label() const
{
	return name.isEmpty() ? QFileInfo(file).completeBaseName() : name;
}

bool isPad(const Input *in)
{
	if (!in || !in->source || strcmp(obs_source_get_unversioned_id(in->source), "ffmpeg_source") != 0)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	return obs_data_has_user_value(s, kPad);
}

Input *first()
{
	for (int i = 0; i < ENGINE->inputCount(); i++)
		if (isPad(ENGINE->inputAt(i)))
			return ENGINE->inputAt(i);
	return nullptr;
}

QVector<Slot> pads(const Input *in)
{
	QVector<Slot> v(kSlots);
	if (!isPad(in))
		return v;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const QJsonArray a = QJsonDocument::fromJson(QByteArray(obs_data_get_string(s, kPad))).array();
	for (int i = 0; i < kSlots && i < a.size(); i++) {
		const QJsonObject o = a[i].toObject();
		v[i].file = o["file"].toString();
		v[i].name = o["name"].toString();
	}
	return v;
}

static QByteArray toJson(const QVector<Slot> &v)
{
	QJsonArray a;
	for (const Slot &s : v)
		a.append(QJsonObject{{"file", s.file}, {"name", s.name}});
	return QJsonDocument(a).toJson(QJsonDocument::Compact);
}

void setSlot(const QString &key, int slot, const Slot &sl)
{
	Input *in = ENGINE->inputByKey(key);
	if (!isPad(in) || slot < 0 || slot >= kSlots)
		return;
	QVector<Slot> v = pads(in);
	v[slot] = sl;
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, kPad, toJson(v).constData());
	obs_source_update(in->source, s);
	emit ENGINE->inputUpdated(key);
}

int playing(const QString &key)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in || obs_source_media_get_state(in->source) != OBS_MEDIA_STATE_PLAYING)
		return -1;
	return g_playing.value(key, -1);
}

static QStringList expand(const QStringList &paths)
{
	QStringList out;
	for (const QString &p : paths) {
		const QFileInfo fi(p);
		if (fi.isDir()) {
			QStringList files;
			for (const QFileInfo &f : QDir(p).entryInfoList(QDir::Files))
				if (MediaFiles::kindOf(f.filePath()) == MediaFiles::Kind::Audio ||
				    MediaFiles::kindOf(f.filePath()) == MediaFiles::Kind::Video)
					files << f.filePath();
			QCollator col;
			col.setNumericMode(true);
			std::sort(files.begin(), files.end(),
				  [&](const QString &a, const QString &b) { return col.compare(a, b) < 0; });
			out << files;
		} else if (fi.isFile()) {
			out << fi.filePath();
		}
	}
	return out;
}

QString create(const QString &title, const QStringList &paths)
{
	QVector<Slot> v(kSlots);
	const QStringList files = expand(paths);
	for (int i = 0; i < kSlots && i < files.size(); i++)
		v[i].file = files[i];
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_bool(s, "is_local_file", true);
	obs_data_set_string(s, "local_file", "");
	obs_data_set_bool(s, "looping", false);
	obs_data_set_bool(s, "restart_on_activate", false); /* plays when a pad is pressed, not on air */
	obs_data_set_bool(s, "close_when_inactive", false);
	obs_data_set_bool(s, "clear_on_media_end", true);
	obs_data_set_string(s, kPad, toJson(v).constData());
	const QString key = ENGINE->createInput("ffmpeg_source", title, s);
	if (!key.isEmpty())
		ENGINE->setAudioAlwaysOn(key, true); /* heard whether or not its picture is on air */
	return key;
}

bool play(const QString &key, int slot, QString *error)
{
	Input *in = ENGINE->inputByKey(key);
	if (!isPad(in) || slot < 0 || slot >= kSlots) {
		if (error)
			*error = "No such jingle";
		return false;
	}
	if (playing(key) == slot) { /* pressed again: stop */
		stop(key);
		return true;
	}
	const Slot sl = pads(in)[slot];
	if (sl.file.isEmpty() || !QFileInfo(sl.file).isFile()) {
		if (error)
			*error = sl.file.isEmpty() ? QStringLiteral("Pad %1 is empty").arg(slot + 1)
						   : "File not found: " + sl.file;
		return false;
	}
	g_playing[key] = slot;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	const bool same = QString::fromUtf8(obs_data_get_string(s, "local_file")) == sl.file;
	if (!same) {
		MediaFiles::applyMediaFileSettings(s, sl.file, MediaFiles::kindOf(sl.file) == MediaFiles::Kind::Video);
		obs_data_set_bool(s, "looping", false);
		obs_data_set_bool(s, "restart_on_activate", false);
		obs_data_set_bool(s, "close_when_inactive", false);
		obs_data_set_bool(s, "clear_on_media_end", true);
		obs_source_update(in->source, s); /* opens and plays the new file */
	} else {
		obs_source_media_restart(in->source);
	}
	emit ENGINE->inputUpdated(key);
	return true;
}

void stop(const QString &key)
{
	Input *in = ENGINE->inputByKey(key);
	if (!in)
		return;
	g_playing.remove(key);
	obs_source_media_stop(in->source);
	emit ENGINE->inputUpdated(key);
}

int findSlot(const Input *in, const QString &v)
{
	bool ok = false;
	const int n = v.trimmed().toInt(&ok);
	if (ok)
		return n >= 1 && n <= kSlots ? n - 1 : -1;
	const QVector<Slot> s = pads(in);
	const QString want = v.trimmed();
	if (want.isEmpty())
		return -1;
	for (int i = 0; i < kSlots; i++)
		if (!s[i].file.isEmpty() && s[i].label().compare(want, Qt::CaseInsensitive) == 0)
			return i;
	/* "Goal horn" finds "02 Goal horn" */
	for (int i = 0; i < kSlots; i++)
		if (!s[i].file.isEmpty() && s[i].label().contains(want, Qt::CaseInsensitive))
			return i;
	return -1;
}

void init()
{
	static bool done = false;
	if (done)
		return;
	done = true;
	/* the pads light while a clip plays: tell the screens when it ends */
	QObject::connect(ENGINE, &OpenMixEngine::inputAboutToBeRemoved, ENGINE,
			 [](const QString &key, bool) { g_playing.remove(key); });
	QObject::connect(ENGINE, &OpenMixEngine::mediaEnded, ENGINE, [](const QString &key) {
		if (g_playing.remove(key))
			emit ENGINE->inputUpdated(key);
	});
}

} // namespace Jingles
