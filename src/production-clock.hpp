/*
 * Tallyfox Studio - the production clock
 *
 * One clock for the whole show:
 *   time of day
 *   show timer     how long the show has been on (starts by hand, or by itself when streaming /
 *                  recording starts)
 *   target         a time of day to count down to ("Off air 20:00"), then counts the overrun
 *   segment        a countdown for the current segment ("Interview 5:00"), then counts the
 *                  overrun; a length of 0 makes it a stopwatch
 * Shown in the Production Clock window and the status bar, and in titles (the "Production
 * clock" element, and the Production Clock input) so it can be routed to any output.
 *
 * The state lives on the UI thread; text() and snapshot() may be called from any thread.
 * Times use the wall clock so a running timer carries on after OBS restarts.
 */
#pragma once

#include <QObject>
#include <QString>
#include <QTime>
#include <QTimer>
#include <mutex>

#include <obs.h>

class ProductionClock : public QObject {
	Q_OBJECT
public:
	static ProductionClock *instance();
	static void destroyInstance();

	enum class AutoStart { Manual = 0, Stream = 1, Record = 2, StreamOrRecord = 3 };
	enum class Phase { Normal = 0, Warning = 1, Over = 2 };

	struct Snapshot {
		qint64 nowMs = 0;
		/* show timer */
		qint64 showMs = 0;
		bool showRunning = false;
		AutoStart autoStart = AutoStart::Manual;
		/* target: toTargetMs > 0 before it, < 0 after it */
		bool hasTarget = false;
		QTime target;
		QString targetName;
		qint64 toTargetMs = 0;
		int targetWarnSec = 300;
		/* segment: remainMs < 0 = over; a stopwatch (lengthMs 0) counts elapsedMs */
		qint64 segLengthMs = 0;
		qint64 segElapsedMs = 0;
		qint64 segRemainMs = 0;
		bool segRunning = false;
		QString segName;
		int segWarnSec = 30;
		bool clock24 = true;

		Phase targetPhase() const;
		Phase segPhase() const;
	};
	Snapshot snapshot() const;

	/* what a "Production clock" title element shows: time, show, target, targetName,
	 * segment, segmentName. fmt: the time-of-day format for "time" (empty = the clock's own
	 * 12/24 hour setting), "hh:mm:ss" / "mm:ss" / "" (hours only when needed) for timers */
	static QStringList itemIds();
	static const char *itemName(const QString &id);
	QString text(const QString &item, const QString &fmt, Phase *phase = nullptr) const;

	/* "1:05:30", "04:59", "-00:30" ... */
	static QString formatDuration(qint64 ms, const QString &fmt, bool roundUp);
	/* "5:00", "90", "1:30:00", "5m", "90s" -> ms; -1 when it cannot be read */
	static qint64 parseDuration(const QString &text);
	static bool parseTimeOfDay(const QString &text, QTime *out);

	/* show timer */
	void showStart();
	void showStop();
	void showReset();
	void setAutoStart(AutoStart a);

	/* target time of day; an invalid time clears it */
	void setTarget(const QTime &t);
	void setTargetName(const QString &name);
	void setTargetWarn(int sec);

	/* segment */
	void segStart();
	void segPause();
	void segReset();              /* back to its length, stopped */
	void setSegLength(qint64 ms); /* also resets */
	void segAdjust(qint64 ms);    /* more (or less) time left */
	void setSegName(const QString &name);
	void setSegWarn(int sec);

	void setClock24(bool on);

	/* a new Production Clock input (a title from the "Production clock" or
	 * "Production clock (corner)" template); its key, or "" */
	static QString createInput(const QString &preset, const QString &title = QString());

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);

signals:
	void changed(); /* a start, stop, reset or setting: not every second */

private:
	ProductionClock();
	void pollAuto();
	static qint64 nowMs();
	qint64 showMsLocked(qint64 now) const;
	qint64 segElapsedLocked(qint64 now) const;

	mutable std::mutex m_m;
	/* show timer: accumulated + (now - startedAt) while running */
	qint64 m_showAcc = 0, m_showStartedAt = 0;
	bool m_showRunning = false;
	AutoStart m_auto = AutoStart::Manual;
	bool m_autoWasLive = false;
	/* target */
	QTime m_target;
	QString m_targetName = QStringLiteral("Off air");
	int m_targetWarn = 300;
	/* segment */
	qint64 m_segLength = 5 * 60 * 1000, m_segAcc = 0, m_segStartedAt = 0;
	bool m_segRunning = false;
	QString m_segName;
	int m_segWarn = 30;
	bool m_clock24 = true;

	QTimer m_poll;
};

#define PRODCLOCK (ProductionClock::instance())
