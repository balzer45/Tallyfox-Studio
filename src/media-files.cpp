#include "media-files.hpp"
#include "engine.hpp"

#include <obs.h>

#include <QDir>
#include <QFileInfo>
#include <QMimeDatabase>
#include <QSet>

namespace MediaFiles {
namespace {

const QStringList kVideo = {"mp4", "m4v", "mov", "mkv", "webm", "avi", "flv", "ts",  "mts", "m2ts",
			    "mpg", "mpeg", "mxf", "wmv", "ogv", "3gp", "hevc", "h264", "y4m", "dv"};
const QStringList kAudio = {"mp3", "wav", "aac", "m4a", "flac", "ogg", "oga", "opus", "wma", "aif", "aiff", "caf", "ac3"};
/* what OBS's image source reads (GIFs animate) */
const QStringList kImage = {"png", "jpg", "jpeg", "jfif", "bmp", "tga", "gif", "webp", "psd", "jxr"};
const QStringList kWeb = {"html", "htm"};
const QStringList kText = {"txt"};

bool typeAvailable(const char *id)
{
	const char *t;
	for (size_t i = 0; obs_enum_input_types(i, &t); i++)
		if (strcmp(t, id) == 0)
			return true;
	return false;
}

QString firstType(std::initializer_list<const char *> ids)
{
	for (const char *id : ids)
		if (typeAvailable(id))
			return QString::fromUtf8(id);
	return QString();
}

QString patterns(const QStringList &exts)
{
	QStringList p;
	for (const QString &e : exts)
		p << "*." + e;
	return p.join(' ');
}

void canvasSize(obs_data_t *s)
{
	obs_video_info ovi;
	if (obs_get_video_info(&ovi)) {
		obs_data_set_int(s, "width", ovi.base_width);
		obs_data_set_int(s, "height", ovi.base_height);
	}
}

/* [{"value": path, "hidden": false, "selected": false}], the list format of the slideshow
 * and VLC sources */
void setFileList(obs_data_t *s, const char *key, const QStringList &items)
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const QString &p : items) {
		OBSDataAutoRelease it = obs_data_create();
		obs_data_set_string(it, "value", QDir::toNativeSeparators(p).toUtf8().constData());
		obs_data_set_bool(it, "hidden", false);
		obs_data_set_bool(it, "selected", false);
		obs_data_array_push_back(arr, it);
	}
	obs_data_set_array(s, key, arr);
}

QString make(const QString &type, const QString &title, obs_data_t *s)
{
	return type.isEmpty() ? QString() : ENGINE->createInput(type, title, s);
}

QString addFile(const QString &path, Kind k, QString &why)
{
	const QFileInfo fi(path);
	const QString title = fi.completeBaseName().isEmpty() ? fi.fileName() : fi.completeBaseName();
	const QByteArray file = QDir::toNativeSeparators(fi.absoluteFilePath()).toUtf8();
	OBSDataAutoRelease s = obs_data_create();
	QString type;
	switch (k) {
	case Kind::Video:
	case Kind::Audio:
		type = "ffmpeg_source";
		applyMediaFileSettings(s, fi.absoluteFilePath(), k == Kind::Video);
		break;
	case Kind::Image:
		type = "image_source";
		obs_data_set_string(s, "file", file.constData());
		break;
	case Kind::Web:
		type = firstType({"browser_source"});
		if (type.isEmpty()) {
			why = "the Browser source isn't installed in this OBS";
			return QString();
		}
		obs_data_set_bool(s, "is_local_file", true);
		obs_data_set_string(s, "local_file", file.constData());
		obs_data_set_bool(s, "reroute_audio", true);
		canvasSize(s);
		break;
	case Kind::Text: {
		type = firstType({"text_gdiplus_v3", "text_gdiplus_v2", "text_gdiplus", "text_ft2_source_v2",
				  "text_ft2_source"});
		if (type.isEmpty()) {
			why = "no text source in this OBS";
			return QString();
		}
		OBSDataAutoRelease font = obs_data_create();
		obs_data_set_string(font, "face", "Arial");
		obs_data_set_int(font, "size", 72);
		obs_data_set_obj(s, "font", font);
		if (type.startsWith("text_gdiplus")) {
			obs_data_set_bool(s, "read_from_file", true);
			obs_data_set_string(s, "file", file.constData());
		} else {
			obs_data_set_bool(s, "from_file", true);
			obs_data_set_string(s, "text_file", file.constData());
		}
		obs_data_set_bool(s, "outline", true);
		break;
	}
	default:
		why = "not a picture, video, music, web page or text file";
		return QString();
	}
	QString key = make(type, title, s);
	if (key.isEmpty())
		why = "OBS couldn't create the input";
	return key;
}

/* a folder: pictures -> slideshow; videos / music -> VLC playlist, or one input each */
QStringList addFolder(const QString &dir, QString &why)
{
	QStringList images, media;
	const QFileInfoList files =
		QDir(dir).entryInfoList(QDir::Files | QDir::Readable, QDir::Name | QDir::IgnoreCase | QDir::LocaleAware);
	for (const QFileInfo &f : files) {
		Kind k = kindOf(f.absoluteFilePath());
		if (k == Kind::Image)
			images << f.absoluteFilePath();
		else if (k == Kind::Video || k == Kind::Audio)
			media << f.absoluteFilePath();
	}
	const QString title = QFileInfo(dir).fileName();
	OBSDataAutoRelease s = obs_data_create();
	if (!images.isEmpty() && images.size() >= media.size()) {
		QString type = firstType({"slideshow_v2", "slideshow"});
		if (type.isEmpty()) {
			why = "the Image Slide Show source isn't installed in this OBS";
			return {};
		}
		setFileList(s, "files", {dir});
		obs_data_set_int(s, "slide_time", 8000);
		obs_data_set_string(s, "transition", "fade");
		obs_data_set_bool(s, "loop", true);
		canvasSize(s);
		QString key = make(type, title, s);
		if (key.isEmpty())
			why = "OBS couldn't create the slideshow";
		return key.isEmpty() ? QStringList() : QStringList{key};
	}
	if (media.isEmpty()) {
		why = "no pictures, videos or music in it";
		return {};
	}
	if (typeAvailable("vlc_source")) {
		setFileList(s, "playlist", {dir});
		obs_data_set_bool(s, "loop", true);
		QString key = make("vlc_source", title, s);
		if (key.isEmpty())
			why = "OBS couldn't create the playlist";
		return key.isEmpty() ? QStringList() : QStringList{key};
	}
	QStringList keys;
	for (const QString &f : media) {
		QString w;
		QString key = addFile(f, kindOf(f), w);
		if (!key.isEmpty())
			keys << key;
	}
	return keys;
}

} // namespace

Kind kindOf(const QString &path)
{
	const QFileInfo fi(path);
	if (fi.isDir())
		return Kind::Folder;
	const QString ext = fi.suffix().toLower();
	if (ext == "tallyfox")
		return Kind::Project;
	if (kVideo.contains(ext))
		return Kind::Video;
	if (kAudio.contains(ext))
		return Kind::Audio;
	if (kImage.contains(ext))
		return Kind::Image;
	if (kWeb.contains(ext))
		return Kind::Web;
	if (kText.contains(ext))
		return Kind::Text;
	/* an unusual extension: go by what's inside */
	static QMimeDatabase db;
	const QString mime = db.mimeTypeForFile(fi, QMimeDatabase::MatchContent).name();
	if (mime.startsWith("video/"))
		return Kind::Video;
	if (mime.startsWith("audio/"))
		return Kind::Audio;
	if (mime.startsWith("image/"))
		return kImage.contains(db.mimeTypeForName(mime).preferredSuffix()) ? Kind::Image : Kind::Unknown;
	return Kind::Unknown;
}

QString kindName(Kind k)
{
	switch (k) {
	case Kind::Video:
		return "Video";
	case Kind::Audio:
		return "Audio";
	case Kind::Image:
		return "Image";
	case Kind::Web:
		return "Web page";
	case Kind::Text:
		return "Text";
	case Kind::Project:
		return "Project";
	case Kind::Folder:
		return "Folder";
	case Kind::Unknown:
		break;
	}
	return "Unknown";
}

QString videoPatterns()
{
	return patterns(kVideo);
}
QString imagePatterns()
{
	return patterns(kImage);
}
QString audioPatterns()
{
	return patterns(kAudio);
}

void applyMediaFileSettings(obs_data_t *s, const QString &path, bool video)
{
	obs_data_set_bool(s, "is_local_file", true);
	obs_data_set_string(s, "local_file", QDir::toNativeSeparators(path).toUtf8().constData());
	obs_data_set_bool(s, "restart_on_activate", true);
	obs_data_set_bool(s, "close_when_inactive", false);
	if (video)
		obs_data_set_bool(s, "hw_decode", true);
}

Result addPaths(const QStringList &paths, int insertAt)
{
	Result r;
	for (const QString &raw : paths) {
		const QString path = QFileInfo(raw).absoluteFilePath();
		const QString name = QFileInfo(path).fileName();
		if (!QFileInfo::exists(path)) {
			r.skipped << name + ": not found";
			continue;
		}
		const Kind k = kindOf(path);
		QString why;
		QStringList made;
		if (k == Kind::Project) {
			r.projects << path;
			continue;
		} else if (k == Kind::Folder) {
			made = addFolder(path, why);
		} else {
			QString key = addFile(path, k, why);
			if (!key.isEmpty())
				made << key;
		}
		if (made.isEmpty())
			r.skipped << name + ": " + why;
		r.keys << made;
	}
	if (insertAt >= 0)
		for (int i = 0; i < r.keys.size(); i++)
			ENGINE->moveInput(r.keys[i], insertAt + i);
	return r;
}

} // namespace MediaFiles
