/*
 * Tallyfox Studio - debug report
 */
#include "debug-log.hpp"
#include "ui/obs-display.hpp"
#include "activity-log.hpp"
#include <QTime>
#include "engine.hpp"
#include "outputs.hpp"
#include "device-audio.hpp"
#include "calls.hpp"
#include "api-server.hpp"
#include "global-audio.hpp"
#include "triggers.hpp"
#include "plugin-support.h"

#include <obs-module.h>
#include <obs-frontend-api.h>
#include <util/platform.h>
#include <QApplication>
#include <QClipboard>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSysInfo>
#include <QSet>

namespace DebugLog {

/* lines of the OBS log to keep: the startup header (versions, plugins, video
 * settings) and the most recent part (what just went wrong) */
static constexpr int kHeadLines = 250;
/* the previous session: its end is what led up to a crash */
static constexpr int kPrevHeadLines = 120;
static constexpr int kPrevTailLines = 400;
/* a crash report starts with the crashed thread's stack, which is what matters */
static constexpr int kCrashLines = 400;

/* a folder of OBS's own config (logs, crashes): two levels above plugin_config/<module> */
static QDir obsConfigSubdir(const char *name, bool *ok)
{
	char *cfg = obs_module_config_path("");
	QString dir = cfg ? QString::fromUtf8(cfg) : QString();
	bfree(cfg);
	QDir d(QDir::cleanPath(dir + "/../.."));
	*ok = !dir.isEmpty() && d.cd(QString::fromUtf8(name));
	return d;
}

/* newest first */
static QFileInfoList newestFiles(const char *subdir, int count)
{
	bool ok = false;
	QDir d = obsConfigSubdir(subdir, &ok);
	if (!ok)
		return {};
	QFileInfoList files = d.entryInfoList({"*.txt"}, QDir::Files, QDir::Time);
	return files.mid(0, count);
}

/* the start (versions, plugins, settings) and the end (what went wrong) of a text file */
static QString excerpt(const QString &path, int headLines, int tailLines)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
		return "(could not read " + QFileInfo(path).fileName() + ")\n";
	QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
	if (lines.size() <= headLines + tailLines)
		return lines.join('\n');
	QStringList out = lines.mid(0, headLines);
	out << QStringLiteral("... (%1 lines skipped) ...").arg(lines.size() - headLines - tailLines);
	out << lines.mid(lines.size() - tailLines);
	return out.join('\n');
}

/* OBS log lines are "HH:MM:SS.mmm: text": seconds since midnight, or -1 */
static int lineSeconds(const QString &line)
{
	if (line.size() < 13 || line[2] != ':' || line[5] != ':' || line[8] != '.')
		return -1;
	bool a, b, c;
	const int h = line.mid(0, 2).toInt(&a), m = line.mid(3, 2).toInt(&b), sec = line.mid(6, 2).toInt(&c);
	return a && b && c ? h * 3600 + m * 60 + sec : -1;
}

/* the startup header, then every line of the last few minutes; a line that only
 * repeats the one before it (e.g. a device that keeps failing) is counted, not copied */
static QString recentExcerpt(const QString &path, int headLines, int minutes)
{
	QFile f(path);
	if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
		return "(could not read " + QFileInfo(path).fileName() + ")\n";
	const QStringList lines = QString::fromUtf8(f.readAll()).split('\n');
	const QTime now = QTime::currentTime();
	const int nowSec = now.hour() * 3600 + now.minute() * 60 + now.second();
	const int window = minutes * 60 + 5;
	/* first line inside the window: a line with no time stamp belongs with the one before */
	qsizetype start = lines.size();
	for (qsizetype i = lines.size() - 1; i >= 0; i--) {
		const int t = lineSeconds(lines[i]);
		if (t < 0)
			continue;
		const int age = ((nowSec - t) % 86400 + 86400) % 86400;
		if (age > window)
			break;
		start = i;
	}
	QStringList out = lines.mid(0, std::min<qsizetype>(headLines, start));
	if (start > headLines)
		out << QStringLiteral("... (%1 earlier lines skipped: only the last %2 minutes follow) ...")
			       .arg(start - headLines)
			       .arg(minutes);
	QString prevText;
	int repeats = 0;
	auto flush = [&]() {
		if (repeats > 0)
			out << QStringLiteral("      (the line above repeated %1 more times)").arg(repeats);
		repeats = 0;
	};
	for (qsizetype i = start; i < lines.size(); i++) {
		const QString &l = lines[i];
		const QString text = lineSeconds(l) >= 0 ? l.mid(14) : l;
		if (!text.isEmpty() && text == prevText) {
			repeats++;
			continue;
		}
		flush();
		out << l;
		prevText = text;
	}
	flush();
	return out.join('\n');
}

/* this session's log, the one before it (which ends where a crash happened), and the
 * newest crash report if OBS wrote one since that earlier session began (Windows) */
static QString obsLogs()
{
	QString r;
	QFileInfoList logs = newestFiles("logs", 2);
	if (logs.isEmpty())
		return "\n===== OBS log =====\n(OBS log file not found)\n";
	if (logs.size() > 1) {
		r += "\n===== previous OBS session (" + logs[1].fileName() + ") =====\n";
		r += excerpt(logs[1].absoluteFilePath(), kPrevHeadLines, kPrevTailLines);
	}
	QFileInfoList crashes = newestFiles("crashes", 1);
	/* a crash ends the previous session: its report is written as that log stops growing */
	const QFileInfo &prev = logs.size() > 1 ? logs[1] : logs[0];
	if (!crashes.isEmpty() && crashes.first().lastModified() >= prev.lastModified().addSecs(-120)) {
		r += "\n===== OBS crash report (" + crashes.first().fileName() + ") =====\n";
		r += excerpt(crashes.first().absoluteFilePath(), kCrashLines, 0);
	}
	r += "\n===== OBS log, this session (" + logs[0].fileName() + ") =====\n";
	r += recentExcerpt(logs[0].absoluteFilePath(), kHeadLines, ActivityLog::kKeepMinutes);
	return r;
}

/* every secret Tallyfox knows about, so it can be masked wherever it appears */
static QSet<QString> collectSecrets()
{
	QSet<QString> s;
	auto add = [&s](const QString &v) {
		if (v.trimmed().size() >= 4)
			s.insert(v.trimmed());
	};
	ExternalOutputManager *om = ExternalOutputManager::instance();
	for (int i = 0; i < om->count(); i++) {
		ExternalOutput *o = om->at(i);
		for (const char *k : {"key", "bearer_token", "passphrase", "password", "streamid", "username"})
			add(QString::fromUtf8(obs_data_get_string(o->settings, k)));
	}
	for (int i = 0; i < ENGINE->inputCount(); i++) {
		Input *in = ENGINE->inputAt(i);
		if (!Calls::isCall(in))
			continue;
		Calls::Info c = Calls::info(in);
		add(c.id);
		add(c.password);
		add(c.returnToken);
	}
	/* obs_frontend_get_streaming_service() does not add a reference: do not release it */
	obs_service_t *svc = obs_frontend_get_streaming_service();
	if (svc) {
		OBSDataAutoRelease ss = obs_service_get_settings(svc);
		for (const char *k : {"key", "bearer_token", "password", "username"})
			add(QString::fromUtf8(obs_data_get_string(ss, k)));
	}
	return s;
}

static QString redact(QString text)
{
	for (const QString &secret : collectSecrets())
		text.replace(secret, "***");
	/* anything that looks like a secret in a URL or setting */
	static const QRegularExpression urlSecrets(
		"((?:passphrase|password|streamid|key|token|auth|secret)=)[^&\\s\"']+",
		QRegularExpression::CaseInsensitiveOption);
	text.replace(urlSecrets, "\\1***");
	static const QRegularExpression bearer("(Bearer\\s+)\\S+", QRegularExpression::CaseInsensitiveOption);
	text.replace(bearer, "\\1***");
	/* the user's home folder (their account name) */
	const QString home = QDir::homePath();
	if (home.size() > 3) {
		text.replace(home, "~");
		text.replace(QDir::toNativeSeparators(home), "~");
	}
	return text;
}

static QString stateSection()
{
	QString r;
	auto line = [&r](const QString &s) { r += s + '\n'; };
	auto *e = ENGINE;
	line(QStringLiteral("Tallyfox Studio %1, OBS %2, Qt %3").arg(PLUGIN_VERSION, obs_get_version_string(), qVersion()));
	line(QStringLiteral("System: %1 (%2), CPU arch %3")
		     .arg(QSysInfo::prettyProductName(), QSysInfo::kernelVersion(), QSysInfo::currentCpuArchitecture()));
	obs_video_info ovi;
	if (obs_get_video_info(&ovi))
		line(QStringLiteral("Video: %1x%2 base, %3x%4 output, %5/%6 fps")
			     .arg(ovi.base_width)
			     .arg(ovi.base_height)
			     .arg(ovi.output_width)
			     .arg(ovi.output_height)
			     .arg(ovi.fps_num)
			     .arg(ovi.fps_den));
	{
		/* is Program being drawn on time? (late frames make fades and moves look choppy) */
		const uint32_t total = obs_get_total_frames(), lagged = obs_get_lagged_frames();
		line(QStringLiteral("Rendering: %1 frames, %2 late (%3%), average %4 ms per frame; %5")
			     .arg(QString::number(total), QString::number(lagged),
				  QString::number(total ? 100.0 * lagged / total : 0.0, 'f', 2),
				  QString::number(obs_get_average_frame_time_ns() / 1e6, 'f', 2),
				  OMDisplay::describeAll()));
		video_t *v = obs_get_video();
		if (v)
			line(QStringLiteral("Video output: %1 frames, %2 skipped")
				     .arg(QString::number(video_output_get_total_frames(v)),
					  QString::number(video_output_get_skipped_frames(v))));
	}
	line(QStringLiteral("Report made: %1").arg(QDateTime::currentDateTime().toString(Qt::ISODate)));
	line(QString());

	ApiServer::Settings as = API_SERVER->settings();
	line(QStringLiteral("Web API: HTTP %1 port %2, TCP %3 port %4, localhost only %5, last error: %6")
		     .arg(as.httpEnabled ? "on" : "off")
		     .arg(as.httpPort)
		     .arg(as.tcpEnabled ? "on" : "off")
		     .arg(as.tcpPort)
		     .arg(as.localhostOnly ? "yes" : "no")
		     .arg(API_SERVER->lastError().isEmpty() ? "none" : API_SERVER->lastError()));
	line(QStringLiteral("OBS: streaming %1, recording %2, virtual cam %3")
		     .arg(obs_frontend_streaming_active() ? "on" : "off")
		     .arg(obs_frontend_recording_active() ? "on" : "off")
		     .arg(obs_frontend_virtualcam_active() ? "on" : "off"));
	for (const QString &l : GlobalAudio::describe())
		line(l);
	line(QString());

	if (!e->isInitialized()) {
		line("Engine: not initialized");
		return r;
	}
	auto title = [e](const QString &key) {
		Input *in = key.isEmpty() ? nullptr : e->inputByKey(key);
		return in ? in->title : QStringLiteral("-");
	};
	line(QStringLiteral("Program: %1 | Preview: %2 | FTB: %3 | Transitioning: %4")
		     .arg(title(e->programKey()), title(e->previewKey()), e->isFadedToBlack() ? "on" : "off",
			  e->isTransitioning() ? "yes" : "no"));
	for (int i = 0; i < kTransitionButtons; i++)
		line(QStringLiteral("Transition %1: %2, %3 ms").arg(i + 1).arg(e->transitionSlot(i).type).arg(e->transitionSlot(i).durationMs));
	for (int ch = 0; ch < e->overlayChannelCount(); ch++) {
		const OverlayChannel &oc = e->overlay(ch);
		line(QStringLiteral("Overlay %1: %2 (%3, %4)").arg(ch + 1).arg(title(oc.inputKey), oc.pip ? "PIP" : "fullscreen", oc.type));
	}
	line(QString());

	if (TRIGGERS->count()) {
		line(QStringLiteral("Triggers (%1):").arg(TRIGGERS->count()));
		for (int i = 0; i < TRIGGERS->count(); i++) {
			Trigger *t = TRIGGERS->at(i);
			QStringList steps;
			for (const auto &a : t->actions) {
				QString s = a.function;
				QString args;
				if (!a.input.isEmpty())
					args += "input " + (a.input.startsWith('$') ? a.input : title(a.input));
				if (!a.value.isEmpty())
					args += (args.isEmpty() ? "" : ", ") + QStringLiteral("value ") + a.value;
				if (a.delayMs > 0)
					args += (args.isEmpty() ? "" : ", ") + QStringLiteral("after %1 ms").arg(a.delayMs);
				steps << (args.isEmpty() ? s : s + " (" + args + ")");
			}
			line(QStringLiteral("  %1 [%2] on %3%4%5 -> %6")
				     .arg(t->name, t->enabled ? "on" : "off", t->event,
					  t->input.isEmpty() ? QString() : ", input " + title(t->input),
					  t->conditions.isEmpty() ? QString()
								  : QStringLiteral(", %1 condition(s)").arg(t->conditions.size()),
					  steps.isEmpty() ? QStringLiteral("nothing") : steps.join(", ")));
		}
		line(QString());
	}
	line(QStringLiteral("Inputs (%1):").arg(e->inputCount()));
	for (int i = 0; i < e->inputCount(); i++) {
		Input *in = e->inputAt(i);
		line(QStringLiteral("  %1. %2 [%3] %4 vol %5% buses %6%7")
			     .arg(i + 1)
			     .arg(in->title, in->typeId(), e->isMuted(in->key) ? "muted" : "unmuted")
			     .arg(e->volumePercent(in->key), 0, 'f', 0)
			     .arg(OpenMixEngine::busMaskString(in->audioBuses),
				  QString(in->audioAlwaysOn ? " always-on" : " AFV") +
					  (in->overlayAudio ? " overlay-audio" : "") +
					  /* OBS's own monitoring (Advanced Audio Properties) plays it out of the
					   * monitoring device whatever Tallyfox's headphones do */
					  (obs_source_get_monitoring_type(in->source) == OBS_MONITORING_TYPE_MONITOR_ONLY
						   ? " OBS-MONITOR-ONLY"
					   : obs_source_get_monitoring_type(in->source) == OBS_MONITORING_TYPE_MONITOR_AND_OUTPUT
						   ? " OBS-MONITOR-AND-OUTPUT"
						   : "")));
		if (Calls::isCall(in)) {
			Calls::Info c = Calls::info(in);
			OBSDataAutoRelease s = obs_source_get_settings(in->source);
			line(QStringLiteral("     call: guest id %1, password %2, return token %3, armed %4")
				     .arg(c.id, c.password.isEmpty() ? "none" : "set", c.returnToken.isEmpty() ? "MISSING" : "set",
					  Calls::isReturnArmed(in->key) ? "yes" : "no"));
			line("     host view: " + QString::fromUtf8(obs_data_get_string(s, "url")));
			line("     invite link: " + Calls::guestInviteUrl(c));
			line("     return publish: " + Calls::returnPublishUrl(c));
			line("     return status: " + Calls::returnStatus(in->key).replace('\n', " / "));
		}
	}
	line(QString());

	ExternalOutputManager *om = ExternalOutputManager::instance();
	line(QStringLiteral("Outputs (%1):").arg(om->count()));
	for (int i = 0; i < om->count(); i++) {
		ExternalOutput *o = om->at(i);
		QString detail;
		if (o->kind == "stream")
			detail = QStringLiteral(" %1 %2").arg(QString::fromUtf8(obs_data_get_string(o->settings, "protocol")),
							       ExternalOutputManager::composeStreamUrl(o->settings));
		line(QStringLiteral("  %1. %2 [%3%4] feed %5, %6, %7 kbps, status: %8")
			     .arg(i + 1)
			     .arg(o->name, o->kind, detail, ExternalOutputManager::feedLabel(o->feed),
				  om->isActive(o->id) ? (om->isReconnecting(o->id) ? "reconnecting" : "active") : "stopped")
			     .arg(qRound(o->kbps))
			     .arg(om->statusText(o->id)));
		if (!o->lastError.isEmpty())
			line("     last error: " + o->lastError);
		if (om->isRecording(o->id) || !om->recordingStatusText(o->id).isEmpty())
			line("     recording: " + om->recordingStatusText(o->id));
		line(QStringLiteral("     encoder %1 %2 kbps, audio %3")
			     .arg(QString::fromUtf8(obs_data_get_string(o->settings, "venc")))
			     .arg(obs_data_get_int(o->settings, "bitrate"))
			     .arg(QString::fromUtf8(obs_data_get_string(o->settings, "aenc"))));
		if (ExternalOutputManager::supportsAudio(o->kind))
			line("     audio source: " + ExternalOutputManager::audioLabel(o));
		if (o->kind == "display")
			line(QStringLiteral("     sound device: %1, screen format: %2")
				     .arg(QString::fromUtf8(obs_data_get_string(o->settings, "audio_device_name")),
					  QString::fromUtf8(obs_data_get_string(o->settings, "screen_mode"))));
		if (o->deviceAudio)
			line("     sound: " + o->deviceAudio->stats());
	}
	return r;
}

/* every open window: what could be in front of, or blocking, the Tallyfox window */
QString windowsSection()
{
	QString r = "\nWindows (front-most state as the report was made):\n";
	auto name = [](const QWidget *w) {
		return w ? QStringLiteral("%1 '%2'").arg(QString::fromUtf8(w->metaObject()->className()), w->windowTitle())
			 : QStringLiteral("none");
	};
	r += "  active window: " + name(QApplication::activeWindow()) + "\n";
	r += "  modal dialog: " + name(QApplication::activeModalWidget()) + "\n";
	r += "  popup: " + name(QApplication::activePopupWidget()) + "\n";
	r += "  holding the mouse: " + name(QWidget::mouseGrabber()) + "\n";
	r += QStringLiteral("  mouse buttons Qt thinks are down: %1\n").arg((int)QApplication::mouseButtons());
	for (QWidget *w : QApplication::topLevelWidgets()) {
		if (!w->isVisible())
			continue;
		const QRect g = w->geometry();
		r += QStringLiteral("  - %1%2%3%4 at %5,%6 %7x%8 opacity %9\n")
			     .arg(name(w))
			     .arg(w->isModal() ? QStringLiteral(" [modal]") : QString())
			     .arg(w->isActiveWindow() ? QStringLiteral(" [active]") : QString())
			     .arg(w->isFullScreen() ? QStringLiteral(" [full screen]") : QString())
			     .arg(g.x())
			     .arg(g.y())
			     .arg(g.width())
			     .arg(g.height())
			     .arg(w->windowOpacity(), 0, 'f', 2);
	}
	return r;
}

QString buildReport()
{
	QString r = "===== Tallyfox Studio debug report =====\n";
	r += stateSection();
	r += windowsSection();
	r += QStringLiteral("\n===== What happened in Tallyfox, last %1 minutes =====\n").arg(ActivityLog::kKeepMinutes);
	r += ActivityLog::enabled() ? ActivityLog::recent()
				    : QStringLiteral("(Debug mode is off, so nothing was recorded. Turn it on in Help → Debug Mode, "
						     "then copy the log again after the problem happens.)\n");
	r += obsLogs();
	r += "\n===== end =====\n";
	return redact(r);
}

void copyToClipboard(QWidget *parent)
{
	const QString r = buildReport();
	QApplication::clipboard()->setText(r);
	obs_log(LOG_INFO, "Debug report copied to the clipboard (%d characters)", (int)r.size());
	QMessageBox::information(parent, "Debug log copied",
				 QStringLiteral("The debug log (%1 KB) is on the clipboard: paste it into the chat.\n\n"
						"Stream keys, tokens and passwords are masked.")
					 .arg((r.size() + 1023) / 1024));
}

void saveToFile(QWidget *parent)
{
	const QString dir = QStandardPaths::writableLocation(QStandardPaths::DesktopLocation);
	const QString name = QStringLiteral("tallyfox-debug-%1.txt").arg(QDateTime::currentDateTime().toString("yyyyMMdd-HHmmss"));
	QString path = QFileDialog::getSaveFileName(parent, "Save Debug Log", QDir(dir).filePath(name), "Text (*.txt)");
	if (path.isEmpty())
		return;
	QFile f(path);
	if (!f.open(QIODevice::WriteOnly | QIODevice::Text)) {
		QMessageBox::warning(parent, "Save Debug Log", "Could not write " + path);
		return;
	}
	f.write(buildReport().toUtf8());
}

} // namespace DebugLog
