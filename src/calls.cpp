/*
 * Tallyfox Studio - remote guests ("calls")
 */
#include "calls.hpp"
#include "engine.hpp"
#include "outputs.hpp"
#include "plugin-support.h"

#include <obs.hpp>
#include <QRandomGenerator>
#include <QSet>
#include <QTimer>
#include <cstring>
#include <QUrl>

namespace Calls {

static const char *kId = "openmix_call_id";
static const char *kPass = "openmix_call_password";
static const char *kReturn = "openmix_call_return";
static const char *kReturnOutput = "openmix_call_return_output";
static const char *kGuest = "openmix_call_guest";
static const char *kKind = "openmix_call_kind";
static const char *kFront = "openmix_phone_front";
static const char *kQuality = "openmix_phone_quality";

static QString enc(const QString &v)
{
	return QString::fromUtf8(QUrl::toPercentEncoding(v));
}

bool isCall(const Input *in)
{
	if (!in || !in->source)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	return *obs_data_get_string(s, kId) != '\0';
}

bool isPhone(const Input *in)
{
	if (!in || !in->source)
		return false;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	return strcmp(obs_data_get_string(s, kKind), "phone") == 0;
}

Info info(const Input *in)
{
	Info c;
	if (!in || !in->source)
		return c;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	c.id = QString::fromUtf8(obs_data_get_string(s, kId));
	c.password = QString::fromUtf8(obs_data_get_string(s, kPass));
	c.returnToken = QString::fromUtf8(obs_data_get_string(s, kReturn));
	c.returnOutput = QString::fromUtf8(obs_data_get_string(s, kReturnOutput));
	c.guestName = QString::fromUtf8(obs_data_get_string(s, kGuest));
	c.kind = QString::fromUtf8(obs_data_get_string(s, kKind));
	c.frontCamera = obs_data_get_bool(s, kFront);
	c.quality = (int)obs_data_get_int(s, kQuality);
	return c;
}

QString newToken(int length)
{
	static const char alphabet[] = "abcdefghjkmnpqrstuvwxyz23456789";
	QString t;
	auto *rng = QRandomGenerator::system();
	for (int i = 0; i < length; i++)
		t += QChar::fromLatin1(alphabet[rng->bounded((int)sizeof(alphabet) - 1)]);
	return t;
}

QString hostViewUrl(const Info &c)
{
	/* what OBS shows: just the guest, full frame, no VDO.Ninja controls, best audio */
	QString u = "https://vdo.ninja/?view=" + enc(c.id) + "&cleanoutput&proaudio";
	if (c.kind == "phone")
		u += "&videobitrate=" + QString::number(c.quality == 0 ? 8000 : 4000); /* a camera: ask for quality */
	if (!c.password.isEmpty())
		u += "&password=" + enc(c.password);
	return u;
}

QString guestInviteUrl(const Info &c)
{
	/* &whip: this same page also receives Tallyfox's return feed and plays it full size;
	 * &minipreview keeps the guest's own camera as a small picture in the corner */
	QString u = "https://vdo.ninja/?push=" + enc(c.id) + "&webcam&proaudio&autostart";
	if (c.kind == "phone") {
		/* a camera, not a guest: the back camera (or the selfie one), 1080p or 720p */
		u += c.frontCamera ? "&facing=user" : "&facing=environment";
		u += c.quality == 0 ? "&quality=0" : "&quality=1";
		if (!c.guestName.isEmpty())
			u += "&label=" + enc(c.guestName);
		if (!c.password.isEmpty())
			u += "&password=" + enc(c.password);
		return u;
	}
	if (!c.returnToken.isEmpty())
		u += "&whip=" + enc(c.returnToken) + "&minipreview";
	if (!c.guestName.isEmpty())
		u += "&label=" + enc(c.guestName);
	if (!c.password.isEmpty()) {
		u += "&password=" + enc(c.password);
		/* A password makes VDO.Ninja refuse unencrypted incoming connections, and a WHIP
		 * publisher (OBS) cannot encrypt its signalling, so the page answered OBS with an
		 * error instead of SDP. &unsafe lets this page accept that one connection; the
		 * guest's camera is still only viewable with the password. */
		if (!c.returnToken.isEmpty())
			u += "&unsafe";
	}
	return u;
}

QString returnViewUrl(const Info &c)
{
	if (c.returnToken.isEmpty())
		return QString();
	return "https://vdo.ninja/?whip=" + enc(c.returnToken);
}

QString returnPublishUrl(const Info &c)
{
	/* VDO.Ninja's relay routes by the token in the path (also sent as the bearer token) */
	return "https://whip.vdo.ninja/" + enc(c.returnToken);
}

void applySourceSettings(obs_data_t *s, const Info &c)
{
	obs_video_info ovi;
	uint32_t cx = 1920, cy = 1080;
	if (obs_get_video_info(&ovi)) {
		cx = ovi.base_width;
		cy = ovi.base_height;
	}
	obs_data_set_string(s, "url", hostViewUrl(c).toUtf8().constData());
	obs_data_set_int(s, "width", cx);
	obs_data_set_int(s, "height", cy);
	obs_data_set_int(s, "fps", 30);
	obs_data_set_bool(s, "reroute_audio", true); /* guest audio into Tallyfox's mixer */
	obs_data_set_bool(s, "shutdown", false);     /* stay connected when not on air */
	obs_data_set_bool(s, "restart_when_active", false);
	obs_data_set_string(s, kId, c.id.toUtf8().constData());
	obs_data_set_string(s, kPass, c.password.toUtf8().constData());
	obs_data_set_string(s, kReturn, c.returnToken.toUtf8().constData());
	obs_data_set_string(s, kReturnOutput, c.returnOutput.toUtf8().constData());
	obs_data_set_string(s, kGuest, c.guestName.toUtf8().constData());
	obs_data_set_string(s, kKind, c.kind.toUtf8().constData());
	obs_data_set_bool(s, kFront, c.frontCamera);
	obs_data_set_int(s, kQuality, c.quality);
}

QString createReturnFeed(const QString &inputKey, const QString &feed, int bus, bool start, bool mixMinus)
{
	Input *in = ENGINE->inputByKey(inputKey);
	if (!in)
		return QString();
	Info c = info(in);
	if (c.kind == "phone")
		return QString(); /* a camera has no return feed */
	ExternalOutputManager *om = ExternalOutputManager::instance();
	if (!c.returnOutput.isEmpty() && om->byId(c.returnOutput))
		return c.returnOutput;
	if (c.returnToken.isEmpty())
		c.returnToken = newToken(16);

	QString id = om->add("stream", "Return to " + in->title);
	ExternalOutput *o = om->byId(id);
	if (!o)
		return QString();
	obs_data_set_string(o->settings, "protocol", "whip");
	obs_data_set_string(o->settings, "server", returnPublishUrl(c).toUtf8().constData());
	obs_data_set_bool(o->settings, "call_return", true);
	obs_data_set_bool(o->settings, "call_armed", start);
	obs_data_set_string(o->settings, "key", c.returnToken.toUtf8().constData());
	obs_data_set_int(o->settings, "audio_bus", std::clamp(bus, 0, kAudioBuses - 1));
	obs_data_set_bool(o->settings, "mix_minus", mixMinus);
	obs_data_set_string(o->settings, "aenc", "ffmpeg_opus");
	obs_data_set_int(o->settings, "abitrate", 128);
	obs_data_set_int(o->settings, "bframes", 0);
	/* a return feed is for the guest to follow the show, not broadcast quality */
	obs_data_set_int(o->settings, "bitrate", 2500);
	obs_data_set_int(o->settings, "keyint_sec", 1);
	/* 720p: lighter for the guest's browser and connection, and plenty to follow the show */
	obs_data_set_int(o->settings, "scale_cx", 1280);
	obs_data_set_int(o->settings, "scale_cy", 720);
	obs_data_set_int(o->settings, "call_defaults", 2);
	obs_data_set_bool(o->settings, "reconnect", true);
	om->setFeed(id, feed.isEmpty() ? QStringLiteral("program") : feed);

	c.returnOutput = id;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	obs_data_set_string(s, kReturn, c.returnToken.toUtf8().constData());
	obs_data_set_string(s, kReturnOutput, id.toUtf8().constData());
	obs_source_update(in->source, s);
	om->applySettings(id);
	if (start)
		om->start(id); /* fails until the guest's page is open; the watchdog retries */
	return id;
}

void buildMixMinus(const QString &inputKey, int bus)
{
	if (bus <= 0 || bus >= kAudioBuses)
		return; /* never touch Master */
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!in)
			continue;
		ENGINE->setAudioBus(in->key, bus, in->key != inputKey);
	}
}

void reconnect(const QString &inputKey)
{
	Input *in = ENGINE->inputByKey(inputKey);
	if (!in)
		return;
	Info c = info(in);
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	obs_data_set_string(s, "url", hostViewUrl(c).toUtf8().constData());
	obs_source_update(in->source, s);
	/* force a reload even when the url did not change */
	obs_properties_t *props = obs_source_properties(in->source);
	if (props) {
		if (obs_property_t *p = obs_properties_get(props, "refreshnocache"))
			obs_property_button_clicked(p, in->source);
		obs_properties_destroy(props);
	}
}

void hangUp(const QString &inputKey)
{
	Input *in = ENGINE->inputByKey(inputKey);
	if (!in)
		return;
	setReturnArmed(inputKey, false);
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	obs_data_set_string(s, "url", "about:blank");
	obs_source_update(in->source, s);
}

void ensureReturnToken(Input *in)
{
	if (!isCall(in) || isPhone(in))
		return;
	OBSDataAutoRelease s = obs_source_get_settings(in->source);
	if (*obs_data_get_string(s, kReturn) != '\0')
		return;
	obs_data_set_string(s, kReturn, newToken(16).toUtf8().constData());
}

static ExternalOutput *returnOutput(const QString &inputKey)
{
	Input *in = ENGINE->inputByKey(inputKey);
	if (!in)
		return nullptr;
	const Info c = info(in);
	return c.returnOutput.isEmpty() ? nullptr : ExternalOutputManager::instance()->byId(c.returnOutput);
}

void setReturnArmed(const QString &inputKey, bool armed)
{
	ExternalOutput *o = returnOutput(inputKey);
	if (!o)
		return;
	obs_data_set_bool(o->settings, "call_armed", armed);
	ExternalOutputManager *om = ExternalOutputManager::instance();
	if (armed && !om->isActive(o->id))
		om->start(o->id);
	else if (!armed && om->isActive(o->id))
		om->stop(o->id);
}

bool isReturnArmed(const QString &inputKey)
{
	ExternalOutput *o = returnOutput(inputKey);
	return o && obs_data_get_bool(o->settings, "call_armed");
}

QString returnStatus(const QString &inputKey)
{
	ExternalOutput *o = returnOutput(inputKey);
	if (!o)
		return QStringLiteral("No return feed");
	ExternalOutputManager *om = ExternalOutputManager::instance();
	if (om->isActive(o->id)) {
		const QString st = om->statusText(o->id);
		return st.isEmpty() ? QStringLiteral("Connected") : st;
	}
	if (!obs_data_get_bool(o->settings, "call_armed"))
		return QStringLiteral("Off");
	QString s = QStringLiteral("Waiting for the guest to open the invite link (trying again every few seconds). "
				   "The guest needs the current link from this window.");
	if (!o->lastError.isEmpty())
		s += QStringLiteral("\nLast attempt: ") + o->lastError;
	return s;
}

/* a call or phone input is being removed: end the call now (the page could otherwise keep
 * its connection for as long as anything still holds the source) and remove its return feed,
 * which would otherwise keep streaming the show (and its private mix-minus) to the old link */
static void endCallOf(const QString &inputKey, bool keepSource)
{
	Input *in = ENGINE->inputByKey(inputKey);
	if (!isCall(in) || keepSource)
		return; /* keepSource: the source (and with it the call) moves to another input */
	const Info c = info(in);
	ExternalOutputManager *om = ExternalOutputManager::instance();
	if (!c.returnOutput.isEmpty() && om->byId(c.returnOutput)) {
		if (om->isActive(c.returnOutput))
			om->stop(c.returnOutput);
		om->remove(c.returnOutput);
		obs_log(LOG_INFO, "Call '%s' removed: its return feed is removed too", in->title.toUtf8().constData());
	}
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "url", "about:blank");
	obs_source_update(in->source, s);
}

/* return feeds whose call input is gone (removed before Tallyfox cleaned them up) */
static void removeOrphanReturnFeeds()
{
	ExternalOutputManager *om = ExternalOutputManager::instance();
	QSet<QString> used;
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (isCall(in))
			used.insert(info(in).returnOutput);
	}
	QStringList orphans;
	for (int i = 0; i < om->count(); i++) {
		ExternalOutput *o = om->at(i);
		if (o && obs_data_get_bool(o->settings, "call_return") && !used.contains(o->id))
			orphans << o->id;
	}
	for (const QString &id : orphans) {
		if (ExternalOutput *o = om->byId(id))
			obs_log(LOG_INFO, "Removing '%s': its call input no longer exists", o->name.toUtf8().constData());
		if (om->isActive(id))
			om->stop(id);
		om->remove(id);
	}
}

static QTimer *g_watchdog = nullptr;

void startWatchdog()
{
	if (g_watchdog)
		return;
	g_watchdog = new QTimer();
	g_watchdog->setInterval(4000);
	QObject::connect(ENGINE, &OpenMixEngine::inputAboutToBeRemoved, ENGINE, endCallOf, Qt::DirectConnection);
	QObject::connect(g_watchdog, &QTimer::timeout, []() {
		if (!ENGINE->isInitialized())
			return;
		static int ticks = 0;
		if (++ticks == 3) /* once, a few seconds after the project has loaded */
			removeOrphanReturnFeeds();
		ExternalOutputManager *om = ExternalOutputManager::instance();
		for (int i = 0; i < ENGINE->inputCount(); i++) {
			Input *in = ENGINE->inputAt(i);
			if (!isCall(in))
				continue;
			const Info c = info(in);
			ExternalOutput *o = c.returnOutput.isEmpty() ? nullptr : om->byId(c.returnOutput);
			if (!o || !obs_data_get_bool(o->settings, "call_armed") || om->isActive(o->id))
				continue;
			if (obs_data_get_int(o->settings, "call_defaults") < 2) {
				/* return feeds made before the 720p default */
				obs_data_set_int(o->settings, "scale_cx", 1280);
				obs_data_set_int(o->settings, "scale_cy", 720);
				obs_data_set_int(o->settings, "call_defaults", 2);
			}
			/* calls made before this fix saved the bare relay URL */
			const QByteArray want = returnPublishUrl(c).toUtf8();
			if (strcmp(obs_data_get_string(o->settings, "server"), want.constData()) != 0)
				obs_data_set_string(o->settings, "server", want.constData());
			om->start(o->id);
		}
	});
	g_watchdog->start();
}

void stopWatchdog()
{
	delete g_watchdog;
	g_watchdog = nullptr;
}

} // namespace Calls
