/*
 * Tallyfox Studio - OBS's video settings from inside Tallyfox (see video-settings.hpp)
 */
#include "video-settings.hpp"

#include "engine.hpp"
#include "outputs.hpp"
#include "plugin-support.h"

#include <QRegularExpression>
#include <obs-frontend-api.h>
#include <obs.h>
#include <util/config-file.h>

namespace VideoSettings {

namespace {

/* OBS Settings > Video's "Common FPS Values", by the names OBS stores */
struct Common {
	const char *name;
	uint32_t num, den;
};
const Common kCommon[] = {{"10", 10, 1},     {"20", 20, 1},          {"24 NTSC", 24000, 1001},
			  {"25 PAL", 25, 1}, {"29.97", 30000, 1001}, {"30", 30, 1},
			  {"48", 48, 1},     {"50 PAL", 50, 1},      {"59.94", 60000, 1001},
			  {"60", 60, 1}};

const char *scaleName(obs_scale_type t)
{
	switch (t) {
	case OBS_SCALE_BILINEAR:
		return "bilinear";
	case OBS_SCALE_LANCZOS:
		return "lanczos";
	case OBS_SCALE_AREA:
		return "area";
	default:
		return "bicubic";
	}
}

struct Saved {
	uint64_t baseW, baseH, outW, outH, fpsType, fpsInt, fpsNum, fpsDen;
	QString fpsCommon, scale;
};

Saved read(config_t *c)
{
	Saved s;
	s.baseW = config_get_uint(c, "Video", "BaseCX");
	s.baseH = config_get_uint(c, "Video", "BaseCY");
	s.outW = config_get_uint(c, "Video", "OutputCX");
	s.outH = config_get_uint(c, "Video", "OutputCY");
	s.fpsType = config_get_uint(c, "Video", "FPSType");
	s.fpsInt = config_get_uint(c, "Video", "FPSInt");
	s.fpsNum = config_get_uint(c, "Video", "FPSNum");
	s.fpsDen = config_get_uint(c, "Video", "FPSDen");
	s.fpsCommon = QString::fromUtf8(config_get_string(c, "Video", "FPSCommon"));
	s.scale = QString::fromUtf8(config_get_string(c, "Video", "ScaleType"));
	return s;
}

void write(config_t *c, const Saved &s)
{
	config_set_uint(c, "Video", "BaseCX", s.baseW);
	config_set_uint(c, "Video", "BaseCY", s.baseH);
	config_set_uint(c, "Video", "OutputCX", s.outW);
	config_set_uint(c, "Video", "OutputCY", s.outH);
	config_set_uint(c, "Video", "FPSType", s.fpsType);
	config_set_uint(c, "Video", "FPSInt", s.fpsInt);
	config_set_uint(c, "Video", "FPSNum", s.fpsNum);
	config_set_uint(c, "Video", "FPSDen", s.fpsDen);
	config_set_string(c, "Video", "FPSCommon", s.fpsCommon.toUtf8().constData());
	config_set_string(c, "Video", "ScaleType", s.scale.toUtf8().constData());
	config_save_safe(c, "tmp", nullptr);
}

} // namespace

QString fpsText(uint32_t num, uint32_t den)
{
	if (!den)
		return QStringLiteral("?");
	if (num % den == 0)
		return QString::number(num / den);
	return QString::number((double)num / den, 'f', 3).remove(QRegularExpression("0+$"));
}

Format current()
{
	Format f;
	obs_video_info ovi = {};
	if (!obs_get_video_info(&ovi))
		return f;
	f.baseW = ovi.base_width;
	f.baseH = ovi.base_height;
	f.outW = ovi.output_width;
	f.outH = ovi.output_height;
	f.fpsNum = ovi.fps_num;
	f.fpsDen = ovi.fps_den ? ovi.fps_den : 1;
	f.scale = QString::fromUtf8(scaleName(ovi.scale_type));
	return f;
}

QStringList busy(QStringList *restarts)
{
	QStringList why;
	if (obs_frontend_streaming_active())
		why << QStringLiteral("OBS is streaming");
	if (obs_frontend_recording_active())
		why << QStringLiteral("OBS is recording");
	if (obs_frontend_virtualcam_active())
		why << QStringLiteral("the Virtual Camera is on");
	if (obs_frontend_replay_buffer_active())
		why << QStringLiteral("OBS's replay buffer is on");
	QStringList replays;
	for (const QString &n : OUTPUTS->videoUsers(&replays))
		why << n;
	if (restarts)
		*restarts = replays;
	if (why.isEmpty() && replays.isEmpty() && obs_video_active())
		why << QStringLiteral("an output from another plugin");
	return why;
}

bool apply(const Format &f, QString *error)
{
	auto fail = [error](const QString &m) {
		if (error)
			*error = m;
		return false;
	};
	if (f == current())
		return true;
	auto okSize = [](uint32_t v) {
		return v >= 32 && v <= 16384 && v % 2 == 0;
	};
	if (!okSize(f.baseW) || !okSize(f.baseH) || !okSize(f.outW) || !okSize(f.outH))
		return fail(QStringLiteral("Sizes must be even numbers from 32 to 16384."));
	if (!f.fpsNum || !f.fpsDen || (double)f.fpsNum / f.fpsDen > 240.0)
		return fail(QStringLiteral("The frame rate must be between 1 and 240."));
	const QStringList why = busy();
	if (!why.isEmpty())
		return fail(QStringLiteral("OBS can only change its video while nothing is using it. Stop these "
					   "first:\n  • %1")
				    .arg(why.join(QStringLiteral("\n  • "))));
	config_t *cfg = obs_frontend_get_profile_config();
	if (!cfg)
		return fail(QStringLiteral("OBS's profile settings are not available."));

	const Saved before = read(cfg);
	Saved next = before;
	next.baseW = f.baseW;
	next.baseH = f.baseH;
	next.outW = f.outW;
	next.outH = f.outH;
	next.scale = f.scale;
	/* store the rate the way OBS Settings > Video shows it best */
	next.fpsType = 2; /* fraction */
	next.fpsNum = f.fpsNum;
	next.fpsDen = f.fpsDen;
	for (const Common &c : kCommon)
		if ((uint64_t)c.num * f.fpsDen == (uint64_t)f.fpsNum * c.den) {
			next.fpsType = 0;
			next.fpsCommon = QString::fromUtf8(c.name);
		}
	if (next.fpsType == 2 && f.fpsNum % f.fpsDen == 0) {
		next.fpsType = 1; /* integer */
		next.fpsInt = f.fpsNum / f.fpsDen;
	}
	const QStringList paused = OUTPUTS->pauseReplays(); /* their buffers start over */
	write(cfg, next);
	obs_frontend_reset_video();

	const Format now = current();
	if (now.baseW != f.baseW || now.baseH != f.baseH || now.outW != f.outW || now.outH != f.outH ||
	    (uint64_t)now.fpsNum * f.fpsDen != (uint64_t)f.fpsNum * now.fpsDen) {
		write(cfg, before); /* keep OBS's settings matching what it runs */
		obs_frontend_reset_video();
		OUTPUTS->resumeReplays(paused);
		return fail(QStringLiteral("OBS did not accept the new video settings (see the OBS log)."));
	}
	obs_log(LOG_INFO, "Video set to %ux%u (output %ux%u), %s fps, %s scaling", f.baseW, f.baseH, f.outW, f.outH,
		fpsText(f.fpsNum, f.fpsDen).toUtf8().constData(), f.scale.toUtf8().constData());
	ENGINE->refitCanvas();
	OUTPUTS->resumeReplays(paused);
	return true;
}

} // namespace VideoSettings
