/*
 * Tallyfox Studio - the production clock
 */
#include "production-clock.hpp"
#include "outputs.hpp"
#include "engine.hpp"
#include "title-source.hpp"

#include <obs-frontend-api.h>
#include <obs.hpp>

#include <QDateTime>
#include <QRegularExpression>
#include <QStringList>

#include <algorithm>
#include <cmath>

static ProductionClock *s_instance = nullptr;

ProductionClock *ProductionClock::instance()
{
	if (!s_instance)
		s_instance = new ProductionClock();
	return s_instance;
}

void ProductionClock::destroyInstance()
{
	delete s_instance;
	s_instance = nullptr;
}

ProductionClock::ProductionClock()
{
	/* auto start: only looks at the outputs when a mode other than Manual is picked */
	m_poll.setInterval(500);
	connect(&m_poll, &QTimer::timeout, this, &ProductionClock::pollAuto);
}

qint64 ProductionClock::nowMs()
{
	return QDateTime::currentMSecsSinceEpoch();
}

qint64 ProductionClock::showMsLocked(qint64 now) const
{
	return m_showAcc + (m_showRunning ? std::max<qint64>(0, now - m_showStartedAt) : 0);
}

qint64 ProductionClock::segElapsedLocked(qint64 now) const
{
	return m_segAcc + (m_segRunning ? std::max<qint64>(0, now - m_segStartedAt) : 0);
}

/* ------------------------------------------------------------ reading */

ProductionClock::Phase ProductionClock::Snapshot::targetPhase() const
{
	if (!hasTarget)
		return Phase::Normal;
	if (toTargetMs < 0)
		return Phase::Over;
	if (toTargetMs <= (qint64)targetWarnSec * 1000)
		return Phase::Warning;
	return Phase::Normal;
}

ProductionClock::Phase ProductionClock::Snapshot::segPhase() const
{
	if (segLengthMs <= 0)
		return Phase::Normal; /* stopwatch */
	if (segRemainMs < 0)
		return Phase::Over;
	if (segRemainMs <= (qint64)segWarnSec * 1000)
		return Phase::Warning;
	return Phase::Normal;
}

ProductionClock::Snapshot ProductionClock::snapshot() const
{
	Snapshot s;
	const qint64 now = nowMs();
	std::lock_guard<std::mutex> lk(m_m);
	s.nowMs = now;
	s.showMs = showMsLocked(now);
	s.showRunning = m_showRunning;
	s.autoStart = m_auto;
	s.hasTarget = m_target.isValid();
	s.target = m_target;
	s.targetName = m_targetName;
	s.targetWarnSec = m_targetWarn;
	if (s.hasTarget) {
		/* the nearest time the target comes round: within 12 hours either side of now */
		const QDateTime nowDt = QDateTime::fromMSecsSinceEpoch(now);
		QDateTime t(nowDt.date(), m_target);
		qint64 diff = t.toMSecsSinceEpoch() - now;
		const qint64 half = 12LL * 3600 * 1000;
		if (diff > half)
			t = t.addDays(-1);
		else if (diff < -half)
			t = t.addDays(1);
		s.toTargetMs = t.toMSecsSinceEpoch() - now;
	}
	s.segLengthMs = m_segLength;
	s.segElapsedMs = segElapsedLocked(now);
	s.segRemainMs = m_segLength - s.segElapsedMs;
	s.segRunning = m_segRunning;
	s.segName = m_segName;
	s.segWarnSec = m_segWarn;
	s.clock24 = m_clock24;
	return s;
}

QStringList ProductionClock::itemIds()
{
	return {"time", "show", "target", "targetName", "segment", "segmentName"};
}

const char *ProductionClock::itemName(const QString &id)
{
	if (id == "show")
		return "Show timer";
	if (id == "target")
		return "Time to target (Off air…)";
	if (id == "targetName")
		return "Target name and time";
	if (id == "segment")
		return "Segment timer";
	if (id == "segmentName")
		return "Segment name";
	return "Time of day";
}

QString ProductionClock::formatDuration(qint64 ms, const QString &fmt, bool roundUp)
{
	const bool neg = ms < 0;
	if (neg)
		ms = -ms;
	const qint64 secs = roundUp ? (ms + 999) / 1000 : ms / 1000;
	const qint64 h = secs / 3600, m = (secs / 60) % 60, sec = secs % 60;
	auto two = [](qint64 v) {
		return QString::number(v).rightJustified(2, '0');
	};
	QString out;
	if (fmt.contains("hh", Qt::CaseInsensitive))
		out = two(h) + ":" + two(m) + ":" + two(sec);
	else if (fmt.contains("mm", Qt::CaseInsensitive))
		out = two(secs / 60) + ":" + two(sec);
	else if (h > 0)
		out = QString::number(h) + ":" + two(m) + ":" + two(sec);
	else
		out = two(m) + ":" + two(sec);
	return neg ? "-" + out : out;
}

qint64 ProductionClock::parseDuration(const QString &text)
{
	QString t = text.trimmed().toLower();
	if (t.isEmpty())
		return -1;
	static const QRegularExpression unit("^(\\d+(?:\\.\\d+)?)\\s*(h|m|min|s|sec)$");
	const auto um = unit.match(t);
	if (um.hasMatch()) {
		const double v = um.captured(1).toDouble();
		const QString u = um.captured(2);
		const double mul = u == "h" ? 3600000.0 : u.startsWith('m') ? 60000.0 : 1000.0;
		return (qint64)std::llround(v * mul);
	}
	const QStringList parts = t.split(':');
	if (parts.size() > 3)
		return -1;
	qint64 total = 0;
	for (const QString &p : parts) {
		bool ok = false;
		const qint64 v = p.trimmed().toLongLong(&ok);
		if (!ok || v < 0)
			return -1;
		total = total * 60 + v;
	}
	return total * 1000;
}

bool ProductionClock::parseTimeOfDay(const QString &text, QTime *out)
{
	const QString t = text.trimmed();
	for (const char *f : {"H:mm:ss", "H:mm", "h:mm:ss AP", "h:mm AP", "h:mmAP", "h AP", "hAP", "HHmm"}) {
		const QTime v = QTime::fromString(t, QString::fromLatin1(f));
		if (v.isValid()) {
			*out = v;
			return true;
		}
		const QTime lo = QTime::fromString(t.toUpper(), QString::fromLatin1(f));
		if (lo.isValid()) {
			*out = lo;
			return true;
		}
	}
	return false;
}

QString ProductionClock::text(const QString &item, const QString &fmt, Phase *phase) const
{
	const Snapshot s = snapshot();
	if (phase)
		*phase = Phase::Normal;
	if (item == "show")
		return formatDuration(s.showMs, fmt, false);
	if (item == "target") {
		if (!s.hasTarget)
			return QStringLiteral("--:--");
		if (phase)
			*phase = s.targetPhase();
		return s.toTargetMs >= 0 ? formatDuration(s.toTargetMs, fmt, true)
					 : "+" + formatDuration(-s.toTargetMs, fmt, false);
	}
	if (item == "targetName") {
		if (!s.hasTarget)
			return s.targetName;
		const QString t = s.target.toString(s.clock24 ? QStringLiteral("HH:mm") : QStringLiteral("h:mm AP"));
		return s.targetName.isEmpty() ? t : s.targetName + " " + t;
	}
	if (item == "segment") {
		if (phase)
			*phase = s.segPhase();
		if (s.segLengthMs <= 0)
			return formatDuration(s.segElapsedMs, fmt, false);
		return s.segRemainMs >= 0 ? formatDuration(s.segRemainMs, fmt, true)
					  : "+" + formatDuration(-s.segRemainMs, fmt, false);
	}
	if (item == "segmentName")
		return s.segName;
	/* time of day */
	const QString f = fmt.isEmpty() ? (s.clock24 ? QStringLiteral("HH:mm:ss") : QStringLiteral("h:mm:ss AP")) : fmt;
	return QDateTime::fromMSecsSinceEpoch(s.nowMs).toString(f);
}

/* ------------------------------------------------------------ show timer */

void ProductionClock::showStart()
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		if (m_showRunning)
			return;
		m_showStartedAt = nowMs();
		m_showRunning = true;
	}
	blog(LOG_INFO, "[Tallyfox] production clock: show timer started");
	emit changed();
}

void ProductionClock::showStop()
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		if (!m_showRunning)
			return;
		m_showAcc = showMsLocked(nowMs());
		m_showRunning = false;
	}
	blog(LOG_INFO, "[Tallyfox] production clock: show timer stopped");
	emit changed();
}

void ProductionClock::showReset()
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_showAcc = 0;
		m_showStartedAt = nowMs();
	}
	emit changed();
}

void ProductionClock::setAutoStart(AutoStart a)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		if (m_auto == a)
			return;
		m_auto = a;
	}
	m_autoWasLive = false;
	if (a == AutoStart::Manual) {
		m_poll.stop();
	} else {
		/* already live when it is picked: start now, as if it had just gone live */
		pollAuto();
		m_poll.start();
	}
	emit changed();
}

void ProductionClock::pollAuto()
{
	AutoStart a;
	{
		std::lock_guard<std::mutex> lk(m_m);
		a = m_auto;
	}
	if (a == AutoStart::Manual)
		return;
	const bool stream = (a == AutoStart::Stream || a == AutoStart::StreamOrRecord) &&
			    obs_frontend_streaming_active();
	const bool rec = (a == AutoStart::Record || a == AutoStart::StreamOrRecord) && OUTPUTS->recordButtonActive();
	const bool live = stream || rec;
	if (live == m_autoWasLive)
		return;
	m_autoWasLive = live;
	if (live) {
		showReset();
		showStart();
	} else {
		showStop();
	}
}

/* ------------------------------------------------------------ target */

void ProductionClock::setTarget(const QTime &t)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_target = t.isValid() ? QTime(t.hour(), t.minute(), t.second()) : QTime();
	}
	emit changed();
}

void ProductionClock::setTargetName(const QString &name)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_targetName = name.trimmed();
	}
	emit changed();
}

void ProductionClock::setTargetWarn(int sec)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_targetWarn = std::clamp(sec, 0, 24 * 3600);
	}
	emit changed();
}

/* ------------------------------------------------------------ segment */

void ProductionClock::segStart()
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		if (m_segRunning)
			return;
		m_segStartedAt = nowMs();
		m_segRunning = true;
	}
	emit changed();
}

void ProductionClock::segPause()
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		if (!m_segRunning)
			return;
		m_segAcc = segElapsedLocked(nowMs());
		m_segRunning = false;
	}
	emit changed();
}

void ProductionClock::segReset()
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_segAcc = 0;
		m_segRunning = false;
	}
	emit changed();
}

void ProductionClock::setSegLength(qint64 ms)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_segLength = std::clamp<qint64>(ms, 0, 24LL * 3600 * 1000);
		m_segAcc = 0;
		m_segRunning = false;
	}
	emit changed();
}

void ProductionClock::segAdjust(qint64 ms)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		if (m_segLength <= 0) {
			/* stopwatch: more time on it (never below 0) */
			m_segAcc += std::max<qint64>(ms, -segElapsedLocked(nowMs()));
		} else {
			m_segLength = std::clamp<qint64>(m_segLength + ms, 1000, 24LL * 3600 * 1000);
		}
	}
	emit changed();
}

void ProductionClock::setSegName(const QString &name)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_segName = name.trimmed();
	}
	emit changed();
}

void ProductionClock::setSegWarn(int sec)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_segWarn = std::clamp(sec, 0, 24 * 3600);
	}
	emit changed();
}

void ProductionClock::setClock24(bool on)
{
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_clock24 = on;
	}
	emit changed();
}

/* ------------------------------------------------------------ project */

void ProductionClock::save(obs_data_t *data) const
{
	OBSDataAutoRelease o = obs_data_create();
	{
		std::lock_guard<std::mutex> lk(m_m);
		obs_data_set_int(o, "show_acc", m_showAcc);
		obs_data_set_int(o, "show_started", m_showStartedAt);
		obs_data_set_bool(o, "show_running", m_showRunning);
		obs_data_set_int(o, "auto", (int)m_auto);
		obs_data_set_string(o, "target",
				    m_target.isValid() ? m_target.toString("HH:mm:ss").toUtf8().constData() : "");
		obs_data_set_string(o, "target_name", m_targetName.toUtf8().constData());
		obs_data_set_int(o, "target_warn", m_targetWarn);
		obs_data_set_int(o, "seg_length", m_segLength);
		obs_data_set_int(o, "seg_acc", m_segAcc);
		obs_data_set_int(o, "seg_started", m_segStartedAt);
		obs_data_set_bool(o, "seg_running", m_segRunning);
		obs_data_set_string(o, "seg_name", m_segName.toUtf8().constData());
		obs_data_set_int(o, "seg_warn", m_segWarn);
		obs_data_set_bool(o, "clock24", m_clock24);
	}
	obs_data_set_obj(data, "production_clock", o);
}

void ProductionClock::load(obs_data_t *data)
{
	OBSDataAutoRelease o = data ? obs_data_get_obj(data, "production_clock") : nullptr;
	AutoStart a = AutoStart::Manual;
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_showAcc = 0;
		m_showStartedAt = 0;
		m_showRunning = false;
		m_target = QTime();
		m_targetName = QStringLiteral("Off air");
		m_targetWarn = 300;
		m_segLength = 5 * 60 * 1000;
		m_segAcc = 0;
		m_segStartedAt = 0;
		m_segRunning = false;
		m_segName.clear();
		m_segWarn = 30;
		m_clock24 = true;
		if (o) {
			m_showAcc = std::max<qint64>(0, obs_data_get_int(o, "show_acc"));
			m_showStartedAt = obs_data_get_int(o, "show_started");
			m_showRunning = obs_data_get_bool(o, "show_running");
			a = (AutoStart)std::clamp((int)obs_data_get_int(o, "auto"), 0, 3);
			m_target = QTime::fromString(QString::fromUtf8(obs_data_get_string(o, "target")), "HH:mm:ss");
			if (obs_data_has_user_value(o, "target_name"))
				m_targetName = QString::fromUtf8(obs_data_get_string(o, "target_name"));
			if (obs_data_has_user_value(o, "target_warn"))
				m_targetWarn = (int)obs_data_get_int(o, "target_warn");
			if (obs_data_has_user_value(o, "seg_length"))
				m_segLength = std::max<qint64>(0, obs_data_get_int(o, "seg_length"));
			m_segAcc = obs_data_get_int(o, "seg_acc");
			m_segStartedAt = obs_data_get_int(o, "seg_started");
			m_segRunning = obs_data_get_bool(o, "seg_running");
			m_segName = QString::fromUtf8(obs_data_get_string(o, "seg_name"));
			if (obs_data_has_user_value(o, "seg_warn"))
				m_segWarn = (int)obs_data_get_int(o, "seg_warn");
			if (obs_data_has_user_value(o, "clock24"))
				m_clock24 = obs_data_get_bool(o, "clock24");
		}
	}
	/* auto start: a show still live after a restart keeps its time (no reset) */
	bool running;
	{
		std::lock_guard<std::mutex> lk(m_m);
		m_auto = a;
		running = m_showRunning;
	}
	m_autoWasLive = running && a != AutoStart::Manual;
	if (a == AutoStart::Manual)
		m_poll.stop();
	else
		m_poll.start();
	emit changed();
}

/* ------------------------------------------------------------ input */

QString ProductionClock::createInput(const QString &preset, const QString &title)
{
	if (!TitleDoc::presetNames().contains(preset))
		return QString();
	obs_video_info ovi = {};
	obs_get_video_info(&ovi);
	const TitleDoc d = TitleDoc::preset(preset, (int)ovi.base_width, (int)ovi.base_height);
	OBSDataAutoRelease s = obs_data_create();
	obs_data_set_string(s, "doc", d.toJson().toUtf8().constData());
	return ENGINE->createInput(TALLYFOX_TITLE_SOURCE_ID,
				   title.isEmpty() ? QStringLiteral("Production Clock") : title, s);
}
