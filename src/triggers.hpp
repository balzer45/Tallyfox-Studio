/*
 * Tallyfox Studio - triggers
 *
 * A trigger is:   WHEN <event> [for input X]  IF <conditions>  DO <actions>
 * Actions are any registered function (see functions.hpp) with an optional
 * delay before each step, so a single trigger can run a whole sequence.
 */
#pragma once

#include <obs.hpp>
#include <QObject>
#include <QString>
#include <QVector>
#include <QTimer>
#include <QTime>
#include <QHash>
#include <memory>

struct TriggerAction {
	int delayMs = 0; /* wait this long before running the step */
	QString function;
	QString input; /* may be "$trigger" = the input that fired the trigger */
	QString value;
	QString duration;
};

struct TriggerCondition {
	/* ProgramIs, ProgramIsNot, PreviewIs, PreviewIsNot, OverlayActive,
	 * OverlayInactive, Streaming, NotStreaming, Recording, NotRecording,
	 * VariableEquals, VariableNotEquals, TimeBetween */
	QString type;
	QString arg1;
	QString arg2;
};

struct Trigger {
	QString id;
	QString name;
	bool enabled = true;
	/* see TriggerManager::eventTypes() */
	QString event = "TransitionIn";
	QString input;  /* input key filter, empty = any input */
	QString param;  /* event parameter: seconds, HH:mm:ss, dB, channel, variable name ... */
	QString param2; /* secondary parameter (e.g. hold time ms) */
	QVector<TriggerCondition> conditions;
	QVector<TriggerAction> actions;
	/* the operator wins: an "it finished" event (MediaEnded, ListEnded) for an input someone
	 * took off air is skipped, and steps still waiting are dropped once Program changes by
	 * other means */
	bool yieldToOperator = true;

	/* runtime */
	obs_hotkey_id hotkey = OBS_INVALID_HOTKEY_ID;
	QTimer *timer = nullptr;
	qint64 lastFiredMs = 0;
	qint64 levelSinceMs = 0;
	bool levelLatched = false;
	OBSDataArray hotkeyData;
};

struct EventType {
	QString id;
	QString label;
	bool usesInput;
	QString paramHint;
	QString param2Hint;
};

struct ConditionType {
	QString id;
	QString group;
	QString label;
};

class TriggerManager : public QObject {
	Q_OBJECT
public:
	static TriggerManager *instance();
	static void destroyInstance();

	static QVector<EventType> eventTypes();
	static QVector<ConditionType> conditionTypes();
	static QString eventGroup(const QString &eventId); /* heading for the event list */

	/* how an input is on air: as the Program input, on an overlay channel, as an enabled
	 * layer of either (any combination) */
	enum AirWay { AirProgram = 1, AirOverlay = 2, AirLayer = 4, AirAny = 7 };
	int airState(const QString &key) const;

	int count() const { return (int)m_triggers.size(); }
	Trigger *at(int i) { return (i >= 0 && i < count()) ? m_triggers[i].get() : nullptr; }
	Trigger *byId(const QString &id);
	Trigger *byName(const QString &name);
	Trigger *resolve(const QString &ref); /* id, name or number (1-based) */
	void setEnabled(const QString &id, bool on);

	QString add(const Trigger &t);
	void update(const QString &id, const Trigger &t);
	void remove(const QString &id);
	void insertAt(const Trigger &t, int index); /* undo of a removal */

	/* fire a trigger manually (FireTrigger function, UI test button) */
	bool fire(const QString &idOrName, const QString &inputKey = QString());

	/* called by the plugin for frontend events */
	void onFrontendEvent(int event);
	void onStartup();

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void clear();

signals:
	void triggersChanged();
	void triggerFired(const QString &id, const QString &name);

private:
	TriggerManager();
	void connectEngine();
	void dispatch(const QString &event, const QString &inputKey, const QString &param = QString());
	bool conditionsMet(const Trigger &t) const;
	void run(Trigger *t, const QString &inputKey);
	void arm(Trigger *t);
	void disarm(Trigger *t);
	void pollLevels();
	/* inputs taken off air (out of Program / off their overlay) and not back on since */
	QHash<QString, bool> m_takenOff;
	QHash<QString, int> m_airState; /* AirWay bits per input on air */
	void updateAirState(bool silent = false); /* silent: just note it (project loaded) */

	std::vector<std::unique_ptr<Trigger>> m_triggers;
	QTimer m_clock;      /* 1 s: time-of-day triggers */
	QTimer m_levelPoll;  /* 50 ms: audio level triggers */
	QTime m_lastClock;
};

#define TRIGGERS (TriggerManager::instance())
