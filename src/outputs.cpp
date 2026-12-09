/*
 * OpenMix Studio - external outputs (SDI via DeckLink, NDI via DistroAV)
 */
#include "outputs.hpp"
#include "engine.hpp"
#include "plugin-support.h"

#include <QUuid>
#include <QDir>
#include <QFileInfo>
#include <QDateTime>
#include <QRegularExpression>
#include <QStandardPaths>

static ExternalOutputManager *g_outputs = nullptr;

ExternalOutputManager *ExternalOutputManager::instance()
{
	if (!g_outputs)
		g_outputs = new ExternalOutputManager();
	return g_outputs;
}

void ExternalOutputManager::destroyInstance()
{
	if (g_outputs) {
		g_outputs->shutdown();
		delete g_outputs;
		g_outputs = nullptr;
	}
}

ExternalOutputManager::ExternalOutputManager()
{
	/* keep "preview" / per-input outputs pointed at the right thing */
	connect(ENGINE, &OpenMixEngine::tallyChanged, this, &ExternalOutputManager::refreshFeeds);
	connect(ENGINE, &OpenMixEngine::inputsChanged, this, &ExternalOutputManager::refreshFeeds);
}

static bool outputTypeExists(const char *id)
{
	const char *t;
	for (size_t i = 0; obs_enum_output_types(i, &t); i++)
		if (strcmp(t, id) == 0)
			return true;
	return false;
}

bool ExternalOutputManager::decklinkAvailable()
{
	return outputTypeExists("decklink_output");
}

bool ExternalOutputManager::ffmpegAvailable()
{
	return outputTypeExists("ffmpeg_output");
}

bool ExternalOutputManager::ndiAvailable()
{
	return outputTypeExists("ndi_output");
}

QString ExternalOutputManager::feedLabel(const QString &feed)
{
	if (feed == "program")
		return "Program";
	if (feed == "clean")
		return "Program (clean, no overlays)";
	if (feed == "preview")
		return "Preview";
	if (feed == "multiview")
		return "Multiview";
	if (feed == "overlays")
		return "Overlays only (key/fill)";
	if (feed.startsWith("input:")) {
		QString key = feed.mid(6);
		int idx = ENGINE->indexOf(key);
		Input *in = ENGINE->inputByKey(key);
		return in ? QStringLiteral("Input %1: %2").arg(idx + 1).arg(in->title) : QStringLiteral("(missing input)");
	}
	return feed;
}

ExternalOutput *ExternalOutputManager::byId(const QString &id)
{
	for (auto &o : m_outputs)
		if (o->id == id)
			return o.get();
	return nullptr;
}

ExternalOutput *ExternalOutputManager::resolve(const QString &ref)
{
	bool ok = false;
	int n = ref.trimmed().toInt(&ok);
	if (ok)
		return at(n - 1);
	if (ExternalOutput *o = byId(ref))
		return o;
	for (auto &o : m_outputs)
		if (o->name.compare(ref.trimmed(), Qt::CaseInsensitive) == 0)
			return o.get();
	return nullptr;
}

QString ExternalOutputManager::add(const QString &kind, const QString &name)
{
	auto o = std::make_unique<ExternalOutput>();
	o->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
	o->kind = kind;
	o->name = name;
	OBSDataAutoRelease s = obs_data_create();
	if (kind == "ndi") {
		obs_data_set_string(s, "ndi_name", name.toUtf8().constData());
		obs_data_set_bool(s, "uses_video", true);
		obs_data_set_bool(s, "uses_audio", true);
	} else if (kind == "ffmpeg") {
		/* ISO recorder / SRT-RTMP sender, encoded by FFmpeg inside OBS */
		QString dir = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
		if (dir.isEmpty())
			dir = QDir::homePath();
		QString path = dir + "/OpenMix {name} {date} {time}.mkv";
		obs_data_set_string(s, "target", path.toUtf8().constData());
		obs_data_set_string(s, "format_name", "matroska");
		obs_data_set_string(s, "video_encoder", "libx264");
		obs_data_set_int(s, "video_bitrate", 12000);
		obs_data_set_string(s, "video_settings", "preset=veryfast");
		obs_data_set_string(s, "audio_encoder", "aac");
		obs_data_set_int(s, "audio_bitrate", 192);
		obs_data_set_int(s, "gop_size", 60);
	}
	o->settings = s.Get();
	QString id = o->id;
	m_outputs.push_back(std::move(o));
	emit outputsChanged();
	return id;
}

void ExternalOutputManager::remove(const QString &id)
{
	for (size_t i = 0; i < m_outputs.size(); i++) {
		if (m_outputs[i]->id == id) {
			teardown(m_outputs[i].get());
			m_outputs.erase(m_outputs.begin() + i);
			emit outputsChanged();
			return;
		}
	}
}

obs_source_t *ExternalOutputManager::sourceForFeed(const QString &feed)
{
	if (!ENGINE->isInitialized())
		return nullptr;
	if (feed == "program")
		return ENGINE->masterSource();
	if (feed == "clean")
		return ENGINE->cleanSource();
	if (feed == "preview")
		return ENGINE->previewSource();
	if (feed == "multiview")
		return ENGINE->multiviewSource();
	if (feed == "overlays")
		return ENGINE->overlaysSource();
	if (feed.startsWith("input:")) {
		Input *in = ENGINE->inputByKey(feed.mid(6));
		return in ? in->sceneSource() : nullptr;
	}
	return ENGINE->masterSource();
}

void ExternalOutputManager::setFeed(const QString &id, const QString &feed)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return;
	o->feed = feed;
	if (o->view)
		obs_view_set_source(o->view, 0, sourceForFeed(feed));
	emit outputStateChanged(id);
}

void ExternalOutputManager::refreshFeeds()
{
	for (auto &o : m_outputs) {
		if (!o->view)
			continue;
		obs_source_t *want = sourceForFeed(o->feed);
		OBSSourceAutoRelease cur = obs_view_get_source(o->view, 0);
		if (cur.Get() != want)
			obs_view_set_source(o->view, 0, want);
	}
}

bool ExternalOutputManager::start(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return false;
	if (o->output && obs_output_active(o->output))
		return true;
	teardown(o);

	const char *type = o->kind == "ndi" ? "ndi_output" : o->kind == "ffmpeg" ? "ffmpeg_output" : "decklink_output";
	if (o->kind == "ffmpeg") {
		/* expand {name} {date} {time} in the file name / URL for every start */
		QString target = QString::fromUtf8(obs_data_get_string(o->settings, "target"));
		QDateTime now = QDateTime::currentDateTime();
		QString safeName = o->name;
		safeName.replace(QRegularExpression("[\\\\/:*?\"<>|]"), "_");
		target.replace("{name}", safeName);
		target.replace("{date}", now.toString("yyyy-MM-dd"));
		target.replace("{time}", now.toString("HH-mm-ss"));
		obs_data_set_string(o->settings, "url", target.toUtf8().constData());
		if (!target.contains("://"))
			QDir().mkpath(QFileInfo(target).absolutePath());
	}
	if (!outputTypeExists(type)) {
		o->lastError = o->kind == "ndi"      ? "NDI output not available - install the DistroAV plugin."
			       : o->kind == "ffmpeg" ? "FFmpeg output not available in this OBS build."
						     : "DeckLink output not available - install Blackmagic Desktop Video.";
		emit outputStateChanged(id);
		return false;
	}

	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi)) {
		o->lastError = "Video not initialised";
		return false;
	}

	o->view = obs_view_create();
	obs_view_set_source(o->view, 0, sourceForFeed(o->feed));
	o->video = obs_view_add2(o->view, &ovi);
	if (!o->video) {
		o->lastError = "Could not create a video mix for this output";
		teardown(o);
		emit outputStateChanged(id);
		return false;
	}

	QByteArray name = QStringLiteral("OpenMix Output: %1").arg(o->name).toUtf8();
	if (o->kind == "ndi" && !obs_data_has_user_value(o->settings, "ndi_name"))
		obs_data_set_string(o->settings, "ndi_name", o->name.toUtf8().constData());
	OBSOutputAutoRelease out = obs_output_create(type, name.constData(), o->settings, nullptr);
	if (!out) {
		o->lastError = "Could not create output";
		teardown(o);
		emit outputStateChanged(id);
		return false;
	}
	o->output = out.Get();
	obs_output_set_media(o->output, o->video, obs_get_audio());

	if (!obs_output_start(o->output)) {
		const char *err = obs_output_get_last_error(o->output);
		o->lastError = err ? QString::fromUtf8(err)
				   : (o->kind == "decklink"
					      ? "Failed to start. Check the device is free and that the selected mode's "
						"frame rate matches OBS (Settings > Video)."
					      : "Failed to start.");
		obs_log(LOG_WARNING, "External output '%s' failed: %s", o->name.toUtf8().constData(),
			o->lastError.toUtf8().constData());
		teardown(o);
		emit outputStateChanged(id);
		return false;
	}
	o->lastError.clear();
	obs_log(LOG_INFO, "External output '%s' started (%s)", o->name.toUtf8().constData(), type);
	emit outputStateChanged(id);
	return true;
}

void ExternalOutputManager::teardown(ExternalOutput *o)
{
	if (o->output) {
		if (obs_output_active(o->output))
			obs_output_stop(o->output);
		o->output = nullptr;
	}
	if (o->view) {
		obs_view_set_source(o->view, 0, nullptr);
		if (o->video)
			obs_view_remove(o->view);
		obs_view_destroy(o->view);
	}
	o->view = nullptr;
	o->video = nullptr;
}

void ExternalOutputManager::stop(const QString &id)
{
	ExternalOutput *o = byId(id);
	if (!o)
		return;
	teardown(o);
	emit outputStateChanged(id);
}

bool ExternalOutputManager::isActive(const QString &id)
{
	ExternalOutput *o = byId(id);
	return o && o->output && obs_output_active(o->output);
}

void ExternalOutputManager::startAll()
{
	for (auto &o : m_outputs)
		start(o->id);
}

void ExternalOutputManager::stopAll()
{
	for (auto &o : m_outputs)
		stop(o->id);
}

bool ExternalOutputManager::anyActive()
{
	for (auto &o : m_outputs)
		if (isActive(o->id))
			return true;
	return false;
}

void ExternalOutputManager::applySettings(const QString &id)
{
	if (isActive(id)) {
		stop(id);
		start(id);
	}
	emit outputsChanged();
}

void ExternalOutputManager::shutdown()
{
	for (auto &o : m_outputs)
		teardown(o.get());
	m_outputs.clear();
}

void ExternalOutputManager::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (auto &o : m_outputs) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_string(d, "id", o->id.toUtf8().constData());
		obs_data_set_string(d, "name", o->name.toUtf8().constData());
		obs_data_set_string(d, "kind", o->kind.toUtf8().constData());
		obs_data_set_string(d, "feed", o->feed.toUtf8().constData());
		obs_data_set_bool(d, "auto_start", o->autoStart);
		obs_data_set_obj(d, "settings", o->settings);
		obs_data_array_push_back(arr, d);
	}
	obs_data_set_array(data, "external_outputs", arr);
}

void ExternalOutputManager::load(obs_data_t *data)
{
	shutdown();
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "external_outputs");
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease d = obs_data_array_item(arr, i);
		auto o = std::make_unique<ExternalOutput>();
		o->id = QString::fromUtf8(obs_data_get_string(d, "id"));
		o->name = QString::fromUtf8(obs_data_get_string(d, "name"));
		o->kind = QString::fromUtf8(obs_data_get_string(d, "kind"));
		o->feed = QString::fromUtf8(obs_data_get_string(d, "feed"));
		o->autoStart = obs_data_get_bool(d, "auto_start");
		OBSDataAutoRelease s = obs_data_get_obj(d, "settings");
		if (!s)
			s = obs_data_create();
		o->settings = s.Get();
		if (o->id.isEmpty())
			o->id = QUuid::createUuid().toString(QUuid::WithoutBraces);
		m_outputs.push_back(std::move(o));
	}
	emit outputsChanged();
	for (auto &o : m_outputs)
		if (o->autoStart)
			start(o->id);
}
