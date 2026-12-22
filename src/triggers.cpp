/*
 * Tallyfox Studio - triggers implementation
 */
#include "undo.hpp"
#include "triggers.hpp"
#include "shortcuts.hpp"
#include "playlist.hpp"
#include "motion.hpp"
#include "engine.hpp"
#include "outputs.hpp"
#include "functions.hpp"
#include "plugin-support.h"

#include <obs-frontend-api.h>
#include <QUuid>
#include <QDateTime>
#include <QPointer>
#include <cmath>

static TriggerManager *g_triggers = nullptr;

TriggerManager *TriggerManager::instance()
{
	if (!g_triggers)
		g_triggers = new TriggerManager();
	return g_triggers;
}

void TriggerManager::destroyInstance()
{
	if (g_triggers) {
		g_triggers->clear();
		delete g_triggers;
		g_triggers = nullptr;
	}
}

QVector<EventType> TriggerManager::eventTypes()
{
	return {
		{"TransitionIn", "Becomes the Program input (OnTransitionIn)", true, "", ""},
		{"TransitionOut", "Stops being the Program input (OnTransitionOut)", true, "", ""},
		{"OverlayIn", "Comes in on an overlay channel", true, "channel (blank = any)", ""},
		{"OverlayOut", "Goes out of an overlay channel", true, "channel (blank = any)", ""},
		{"LayerIn", "Appears as a layer on air (of the Program input or of an overlay)", true, "", ""},
		{"LayerOut", "Stops being a layer on air", true, "", ""},
		{"OnAir", "Goes on air in any of these ways", true, "ways (Program, Overlay, Layer; blank = any)", ""},
		{"OffAir", "Is no longer on air in any of these ways", true, "ways (Program, Overlay, Layer; blank = any)",
		 ""},
		{"PreviewIn", "Input goes to preview", true, "", ""},
		{"MediaEnded", "Media input finished playing (OnCompletion)", true, "", ""},
		{"MediaStarted", "Media input started playing", true, "", ""},
		{"ListEnded", "List finished its last ticked item (never while Loop is on); with Auto Next off, when the current clip finishes", true, "", ""},
		{"MotionStarted", "Nanny cam sees motion (its clip starts recording)", true, "", ""},
		{"MotionStopped", "Nanny cam: motion over (its clip is saved)", true, "", ""},
		{"AudioAbove", "Input audio level rises above threshold", true, "threshold dB (e.g. -30)",
		 "hold ms (e.g. 500)"},
		{"AudioBelow", "Input audio level falls below threshold (silence)", true, "threshold dB (e.g. -50)",
		 "hold ms (e.g. 3000)"},
		{"Timer", "Every N seconds", false, "interval seconds", ""},
		{"TimeOfDay", "At a time of day", false, "HH:mm:ss", ""},
		{"Startup", "When Tallyfox loads", false, "", ""},
		{"Hotkey", "OBS hotkey (bind it in OBS Settings > Hotkeys)", false, "", ""},
		{"Manual", "Only when fired (FireTrigger / API / button)", false, "", ""},
		{"StreamingStarted", "Streaming started", false, "", ""},
		{"StreamingStopped", "Streaming stopped", false, "", ""},
		{"RecordingStarted", "Recording started", false, "", ""},
		{"RecordingStopped", "Recording stopped", false, "", ""},
		{"FadeToBlackOn", "Fade to black engaged", false, "", ""},
		{"FadeToBlackOff", "Fade to black released", false, "", ""},
		{"VariableChanged", "A variable changes", false, "variable name (blank = any)",
		 "only when equal to (optional)"},
	};
}

QVector<ConditionType> TriggerManager::conditionTypes()
{
	return {
		{"ProgramIs", "On air", "Input is the Program input"},
		{"ProgramIsNot", "On air", "Input is not the Program input"},
		{"InputOnOverlay", "On air", "Input is on an overlay channel"},
		{"InputNotOnOverlay", "On air", "Input is not on an overlay channel"},
		{"InputIsLayer", "On air", "Input is a layer on air"},
		{"InputNotLayer", "On air", "Input is not a layer on air"},
		{"InputOnAir", "On air", "Input is on air in any way"},
		{"InputNotOnAir", "On air", "Input is not on air at all"},
		{"PreviewIs", "Preview", "Input is in preview"},
		{"PreviewIsNot", "Preview", "Input is not in preview"},
		{"Streaming", "Outputs", "Streaming"},
		{"NotStreaming", "Outputs", "Not streaming"},
		{"Recording", "Outputs", "Recording"},
		{"NotRecording", "Outputs", "Not recording"},
		{"FadedToBlack", "Outputs", "Faded to black"},
		{"NotFadedToBlack", "Outputs", "Not faded to black"},
		{"VariableEquals", "Variables & time", "Variable equals"},
		{"VariableNotEquals", "Variables & time", "Variable doesn't equal"},
		{"TimeBetween", "Variables & time", "Time is between"},
	};
}

QString TriggerManager::eventGroup(const QString &id)
{
	static const QHash<QString, QString> g = {
		{"TransitionIn", "On air: Program input"},   {"TransitionOut", "On air: Program input"},
		{"OverlayIn", "On air: overlay channel"},    {"OverlayOut", "On air: overlay channel"},
		{"LayerIn", "On air: layer"},                {"LayerOut", "On air: layer"},
		{"OnAir", "On air: any way"},                {"OffAir", "On air: any way"},
		{"PreviewIn", "Preview"},                    {"MediaEnded", "Media & lists"},
		{"MediaStarted", "Media & lists"},           {"ListEnded", "Media & lists"},
		{"AudioAbove", "Audio level"},               {"AudioBelow", "Audio level"},
		{"MotionStarted", "Nanny cam"},              {"MotionStopped", "Nanny cam"},
		{"Timer", "Time"},                           {"TimeOfDay", "Time"},
		{"StreamingStarted", "Streaming, recording & FTB"}, {"StreamingStopped", "Streaming, recording & FTB"},
		{"RecordingStarted", "Streaming, recording & FTB"}, {"RecordingStopped", "Streaming, recording & FTB"},
		{"FadeToBlackOn", "Streaming, recording & FTB"},    {"FadeToBlackOff", "Streaming, recording & FTB"},
	};
	return g.value(id, "Start-up, hotkeys, variables & manual");
}

/* "Program, Overlay, Layer" -> AirProgram|AirOverlay|AirLayer; blank or nothing known = all */
static int parseWays(const QString &s)
{
	int m = 0;
	QString l = s.toLower();
	if (l.contains("prog"))
		m |= TriggerManager::AirProgram;
	if (l.contains("over"))
		m |= TriggerManager::AirOverlay;
	if (l.contains("layer"))
		m |= TriggerManager::AirLayer;
	return m ? m : TriggerManager::AirAny;
}

int TriggerManager::airState(const QString &key) const
{
	return m_airState.value(key, 0);
}

/* how each input is on air now; dispatches LayerIn/Out and OnAir/OffAir for what changed */
void TriggerManager::updateAirState(bool silent)
{
	QHash<QString, int> now;
	auto addLayers = [&now](const QString &host) {
		Input *in = ENGINE->inputByKey(host);
		if (!in)
			return;
		for (const auto &l : in->layers)
			if (l.enabled && !l.inputKey.isEmpty())
				now[l.inputKey] |= AirLayer;
	};
	QString pgm = ENGINE->programKey();
	if (!pgm.isEmpty()) {
		now[pgm] |= AirProgram;
		addLayers(pgm);
	}
	for (int ch = 0; ch < ENGINE->overlayChannelCount(); ch++) {
		QString k = ENGINE->overlay(ch).inputKey;
		if (k.isEmpty())
			continue;
		now[k] |= AirOverlay;
		addLayers(k);
	}
	if (now == m_airState)
		return;
	QHash<QString, int> before = m_airState;
	m_airState = now;
	if (silent)
		return;
	QSet<QString> keys;
	for (auto it = before.cbegin(); it != before.cend(); ++it)
		keys.insert(it.key());
	for (auto it = now.cbegin(); it != now.cend(); ++it)
		keys.insert(it.key());
	for (const QString &k : keys) {
		int a = before.value(k, 0), b = now.value(k, 0);
		if (a == b)
			continue;
		if (b)
			m_takenOff.remove(k);
		else
			m_takenOff[k] = true;
		if (!(a & AirLayer) && (b & AirLayer))
			dispatch("LayerIn", k);
		else if ((a & AirLayer) && !(b & AirLayer))
			dispatch("LayerOut", k);
		QString change = QStringLiteral("%1,%2").arg(a).arg(b);
		dispatch("OnAir", k, change);
		dispatch("OffAir", k, change);
	}
}

TriggerManager::TriggerManager()
{
	connectEngine();
	connect(OUTPUTS, &ExternalOutputManager::streamingChanged, this,
		[this](bool on) { dispatch(on ? "StreamingStarted" : "StreamingStopped", QString()); });
	m_clock.setInterval(250);
	connect(&m_clock, &QTimer::timeout, this, [this]() {
		QTime now = QTime::currentTime();
		QString nowS = now.toString("HH:mm:ss");
		if (m_lastClock.isValid() && m_lastClock.toString("HH:mm:ss") == nowS)
			return;
		m_lastClock = now;
		for (auto &t : m_triggers)
			if (t->enabled && t->event == "TimeOfDay" && t->param.trimmed() == nowS)
				run(t.get(), QString());
	});
	m_clock.start();
	m_levelPoll.setInterval(50);
	connect(&m_levelPoll, &QTimer::timeout, this, &TriggerManager::pollLevels);
	m_levelPoll.start();
}

void TriggerManager::connectEngine()
{
	auto *e = ENGINE;
	/* a duplicated input gets copies of its own triggers */
	connect(e, &OpenMixEngine::inputDuplicated, this, [this](const QString &from, const QString &to) {
		std::vector<Trigger> copies;
		for (auto &t : m_triggers)
			if (t->input == from) {
				Trigger c;
				c.name = t->name;
				c.enabled = t->enabled;
				c.event = t->event;
				c.input = to;
				c.param = t->param;
				c.param2 = t->param2;
				c.conditions = t->conditions;
				c.actions = t->actions;
				c.yieldToOperator = t->yieldToOperator;
				copies.push_back(c);
			}
		Input *in = ENGINE->inputByKey(to);
		for (auto &c : copies) {
			if (in)
				c.name += " (" + in->title + ")";
			add(c);
		}
	});
	connect(e, &OpenMixEngine::transitionStarted, this, [this](const QString &in, const QString &out) {
		if (!out.isEmpty())
			dispatch("TransitionOut", out);
		if (!in.isEmpty())
			dispatch("TransitionIn", in);
	});
	connect(e, &OpenMixEngine::overlayChanged, this, [this](int ch, const QString &key, bool in) {
		dispatch(in ? "OverlayIn" : "OverlayOut", key, QString::number(ch + 1));
	});
	connect(e, &OpenMixEngine::inputsChanged, this, [this]() {
		for (auto it = m_takenOff.begin(); it != m_takenOff.end();)
			it = ENGINE->inputByKey(it.key()) ? std::next(it) : m_takenOff.erase(it);
	});
	connect(e, &OpenMixEngine::mediaEnded, this, [this](const QString &key) { dispatch("MediaEnded", key); });
	connect(PLAYLISTS, &Playlists::listEnded, this, [this](const QString &key) { dispatch("ListEnded", key); });
	connect(e, &OpenMixEngine::mediaStarted, this, [this](const QString &key) { dispatch("MediaStarted", key); });
	connect(Motion::notifier(), &Motion::Notifier::motionStarted, this,
		[this](const QString &key) { dispatch("MotionStarted", key); });
	connect(Motion::notifier(), &Motion::Notifier::motionStopped, this,
		[this](const QString &key) { dispatch("MotionStopped", key); });
	connect(e, &OpenMixEngine::ftbChanged, this,
		[this](bool on) { dispatch(on ? "FadeToBlackOn" : "FadeToBlackOff", QString()); });
	connect(e, &OpenMixEngine::variableChanged, this,
		[this](const QString &name, const QString &) { dispatch("VariableChanged", QString(), name); });
	auto lastPreview = std::make_shared<QString>();
	connect(e, &OpenMixEngine::tallyChanged, this, [this, lastPreview]() {
		updateAirState();
		QString pv = ENGINE->previewKey();
		if (pv != *lastPreview) {
			*lastPreview = pv;
			if (!pv.isEmpty())
				dispatch("PreviewIn", pv);
		}
	});
}

void TriggerManager::onFrontendEvent(int event)
{
	switch ((obs_frontend_event)event) {
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
		OUTPUTS->checkStreaming(); /* StreamingStarted / Stopped follow the Stream button */
		break;
	case OBS_FRONTEND_EVENT_RECORDING_STARTED:
		dispatch("RecordingStarted", QString());
		break;
	case OBS_FRONTEND_EVENT_RECORDING_STOPPED:
		dispatch("RecordingStopped", QString());
		break;
	default:
		break;
	}
}

void TriggerManager::onStartup()
{
	dispatch("Startup", QString());
}

Trigger *TriggerManager::byId(const QString &id)
{
	for (auto &t : m_triggers)
		if (t->id == id)
			return t.get();
	return nullptr;
}

Trigger *TriggerManager::byName(const QString &name)
{
	for (auto &t : m_triggers)
		if (t->name.compare(name, Qt::CaseInsensitive) == 0)
			return t.get();
	return nullptr;
}

static void hotkeyCallback(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed)
		return;
	QString id = static_cast<Trigger *>(data)->id;
	QMetaObject::invokeMethod(
		TRIGGERS,
		[id]() {
			if (!typingIntoText()) /* a key typed into a text field isn't a hotkey */
				TRIGGERS->fire(id);
		},
		Qt::QueuedConnection);
}

void TriggerManager::arm(Trigger *t)
{
	disarm(t);
	if (t->event == "Timer") {
		double secs = t->param.toDouble();
		if (secs > 0.05) {
			t->timer = new QTimer(this);
			t->timer->setInterval((int)(secs * 1000));
			QString id = t->id;
			connect(t->timer, &QTimer::timeout, this, [this, id]() {
				if (Trigger *tr = byId(id))
					if (tr->enabled)
						run(tr, QString());
			});
			if (t->enabled)
				t->timer->start();
		}
	} else if (t->event == "Hotkey") {
		QByteArray name = ("OpenMix.Trigger." + t->id).toUtf8();
		QByteArray desc = ("Tallyfox trigger: " + t->name).toUtf8();
		t->hotkey = obs_hotkey_register_frontend(name.constData(), desc.constData(), hotkeyCallback, t);
		if (t->hotkeyData)
			obs_hotkey_load(t->hotkey, t->hotkeyData);
	}
	t->levelLatched = false;
	t->levelSinceMs = 0;
}

void TriggerManager::disarm(Trigger *t)
{
	if (t->hotkey != OBS_INVALID_HOTKEY_ID) {
		OBSDataArrayAutoRelease d = obs_hotkey_save(t->hotkey);
		t->hotkeyData = d.Get();
		obs_hotkey_unregister(t->hotkey);
		t->hotkey = OBS_INVALID_HOTKEY_ID;
	}
	if (t->timer) {
		t->timer->stop();
		delete t->timer;
		t->timer = nullptr;
	}
}

QString TriggerManager::add(const Trigger &tIn)
{
	auto t = std::make_unique<Trigger>();
	t->id = tIn.id.isEmpty() ? QUuid::createUuid().toString(QUuid::WithoutBraces) : tIn.id;
	t->name = tIn.name.isEmpty() ? QStringLiteral("Trigger %1").arg(m_triggers.size() + 1) : tIn.name;
	t->enabled = tIn.enabled;
	t->event = tIn.event;
	t->input = tIn.input;
	t->param = tIn.param;
	t->param2 = tIn.param2;
	t->conditions = tIn.conditions;
	t->actions = tIn.actions;
	t->yieldToOperator = tIn.yieldToOperator;
	t->hotkeyData = tIn.hotkeyData;
	QString id = t->id;
	if (Undo::recording())
		Undo::push(
			"Add trigger: " + t->name, [id]() { TRIGGERS->remove(id); },
			[copy = *t, at = (int)m_triggers.size()]() { TRIGGERS->insertAt(copy, at); });
	arm(t.get());
	m_triggers.push_back(std::move(t));
	emit triggersChanged();
	return id;
}

/* undo: a removed trigger back where it was */
void TriggerManager::insertAt(const Trigger &t, int index)
{
	if (byId(t.id))
		return;
	add(t);
	index = std::clamp(index, 0, (int)m_triggers.size() - 1);
	if (index == (int)m_triggers.size() - 1)
		return;
	auto ptr = std::move(m_triggers.back());
	m_triggers.pop_back();
	m_triggers.insert(m_triggers.begin() + index, std::move(ptr));
	emit triggersChanged();
}

void TriggerManager::update(const QString &id, const Trigger &tIn)
{
	Trigger *t = byId(id);
	if (!t)
		return;
	if (Undo::recording())
		Undo::push(
			"Edit trigger: " + tIn.name, [id, was = *t]() { TRIGGERS->update(id, was); },
			[id, now = tIn]() { TRIGGERS->update(id, now); });
	disarm(t);
	t->name = tIn.name;
	t->enabled = tIn.enabled;
	t->event = tIn.event;
	t->input = tIn.input;
	t->param = tIn.param;
	t->param2 = tIn.param2;
	t->conditions = tIn.conditions;
	t->actions = tIn.actions;
	t->yieldToOperator = tIn.yieldToOperator;
	arm(t);
	emit triggersChanged();
}

void TriggerManager::remove(const QString &id)
{
	for (size_t i = 0; i < m_triggers.size(); i++) {
		if (m_triggers[i]->id == id) {
			if (Undo::recording())
				Undo::push(
					"Remove trigger: " + m_triggers[i]->name,
					[copy = *m_triggers[i], at = (int)i]() { TRIGGERS->insertAt(copy, at); },
					[id]() { TRIGGERS->remove(id); });
			disarm(m_triggers[i].get());
			m_triggers.erase(m_triggers.begin() + i);
			emit triggersChanged();
			return;
		}
	}
}

void TriggerManager::clear()
{
	for (auto &t : m_triggers)
		disarm(t.get());
	m_triggers.clear();
	m_takenOff.clear();
	emit triggersChanged();
}

Trigger *TriggerManager::resolve(const QString &ref)
{
	QString r = ref.trimmed();
	if (Trigger *t = byId(r))
		return t;
	if (Trigger *t = byName(r))
		return t;
	bool ok = false;
	int n = r.toInt(&ok); /* number as shown in the Triggers list, 1-based */
	return ok ? at(n - 1) : nullptr;
}

void TriggerManager::setEnabled(const QString &id, bool on)
{
	Trigger *t = byId(id);
	if (!t || t->enabled == on)
		return;
	Trigger copy = *t;
	copy.enabled = on;
	update(id, copy);
}

bool TriggerManager::fire(const QString &idOrName, const QString &inputKey)
{
	Trigger *t = resolve(idOrName);
	if (!t || !t->enabled)
		return false;
	run(t, inputKey.isEmpty() ? t->input : inputKey);
	return true;
}

void TriggerManager::dispatch(const QString &event, const QString &inputKey, const QString &param)
{
	/* copy ids first: actions may add/remove triggers */
	QStringList ids;
	for (auto &t : m_triggers) {
		if (!t->enabled || t->event != event)
			continue;
		if (!t->input.isEmpty() && t->input != inputKey)
			continue;
		if ((event == "OverlayIn" || event == "OverlayOut") && !t->param.trimmed().isEmpty() &&
		    t->param.trimmed() != param)
			continue;
		if (event == "OnAir" || event == "OffAir") {
			int w = parseWays(t->param);
			int a = param.section(',', 0, 0).toInt() & w, b = param.section(',', 1, 1).toInt() & w;
			if (event == "OnAir" ? (a || !b) : (!a || b))
				continue;
		}
		if (event == "VariableChanged") {
			if (!t->param.trimmed().isEmpty() && t->param.trimmed() != param)
				continue;
			if (!t->param2.isEmpty() && ENGINE->variable(param) != t->param2)
				continue;
		}
		ids << t->id;
	}
	for (const QString &id : ids)
		if (Trigger *t = byId(id))
			run(t, inputKey);
}

bool TriggerManager::conditionsMet(const Trigger &t) const
{
	for (const auto &c : t.conditions) {
		Input *in = ENGINE->resolveInput(c.arg1);
		QString key = in ? in->key : QString();
		bool ok = true;
		if (c.type == "ProgramIs")
			ok = ENGINE->programKey() == key;
		else if (c.type == "ProgramIsNot")
			ok = ENGINE->programKey() != key;
		else if (c.type == "PreviewIs")
			ok = ENGINE->previewKey() == key;
		else if (c.type == "PreviewIsNot")
			ok = ENGINE->previewKey() != key;
		else if (c.type == "InputOnOverlay")
			ok = ENGINE->isOnOverlay(key);
		else if (c.type == "InputNotOnOverlay")
			ok = !ENGINE->isOnOverlay(key);
		else if (c.type == "InputIsLayer")
			ok = airState(key) & AirLayer;
		else if (c.type == "InputNotLayer")
			ok = !(airState(key) & AirLayer);
		else if (c.type == "InputOnAir")
			ok = airState(key) != 0;
		else if (c.type == "InputNotOnAir")
			ok = airState(key) == 0;
		else if (c.type == "Streaming")
			ok = OUTPUTS->streamButtonActive();
		else if (c.type == "NotStreaming")
			ok = !OUTPUTS->streamButtonActive();
		else if (c.type == "Recording")
			ok = OUTPUTS->recordButtonActive();
		else if (c.type == "NotRecording")
			ok = !OUTPUTS->recordButtonActive();
		else if (c.type == "VariableEquals")
			ok = ENGINE->variable(c.arg1) == c.arg2;
		else if (c.type == "VariableNotEquals")
			ok = ENGINE->variable(c.arg1) != c.arg2;
		else if (c.type == "FadedToBlack")
			ok = ENGINE->isFadedToBlack();
		else if (c.type == "NotFadedToBlack")
			ok = !ENGINE->isFadedToBlack();
		else if (c.type == "TimeBetween") {
			QTime a = QTime::fromString(c.arg1, "HH:mm"), b = QTime::fromString(c.arg2, "HH:mm");
			QTime now = QTime::currentTime();
			if (a.isValid() && b.isValid())
				ok = a <= b ? (now >= a && now <= b) : (now >= a || now <= b);
		}
		if (!ok)
			return false;
	}
	return true;
}

static QString expand(const QString &s, const QString &triggerInput)
{
	if (!s.contains('$') && !s.contains('{'))
		return s;
	QString out = s;
	if (out.compare("$trigger", Qt::CaseInsensitive) == 0)
		return triggerInput;
	out.replace("$trigger", triggerInput, Qt::CaseInsensitive);
	Input *ti = ENGINE->inputByKey(triggerInput);
	out.replace("{input}", ti ? ti->title : QString());
	out.replace("{inputnumber}", ti ? QString::number(ENGINE->indexOf(ti->key) + 1) : QString());
	out.replace("{time}", QTime::currentTime().toString("HH:mm:ss"));
	out.replace("{date}", QDate::currentDate().toString(Qt::ISODate));
	Input *pv = ENGINE->inputByKey(ENGINE->previewKey());
	Input *pg = ENGINE->inputByKey(ENGINE->programKey());
	out.replace("{preview}", pv ? QString::number(ENGINE->indexOf(pv->key) + 1) : QString());
	out.replace("{program}", pg ? QString::number(ENGINE->indexOf(pg->key) + 1) : QString());
	/* {var:name} */
	qsizetype pos = 0;
	while ((pos = out.indexOf("{var:", pos)) >= 0) {
		qsizetype end = out.indexOf('}', pos);
		if (end < 0)
			break;
		QString name = out.mid(pos + 5, end - pos - 5);
		QString val = ENGINE->variable(name);
		out.replace(pos, end - pos + 1, val);
		pos += val.length();
	}
	return out;
}

struct TriggerSequence {
	QVector<TriggerAction> actions;
	QString inputKey;
	QString name;
	bool ownedByInput = false; /* a trigger that belongs to one input */
	bool yield = false;        /* drop waiting steps once Program changes by other means */
	QString program;           /* Program as this sequence left it */
};

static void execStep(const TriggerSequence &s, int i)
{
	const TriggerAction &a = s.actions[i];
	FunctionCall c;
	c.name = a.function;
	/* In an input's own trigger a blank input means that input (as in vMix),
	 * not whatever happens to be in preview: after a cut, preview holds the
	 * old program input, so "Overlay 1 In" would grab the wrong one. */
	c.input = a.input.trimmed().isEmpty() && s.ownedByInput ? s.inputKey : expand(a.input, s.inputKey);
	c.value = expand(a.value, s.inputKey);
	c.duration = a.duration;
	Undo::Pause noUndo; /* a trigger runs the show; it isn't an edit to undo */
	FunctionResult r = FUNCTIONS.execute(c, CallOrigin::Local);
	if (!r.ok)
		obs_log(LOG_WARNING, "Trigger '%s' step %d (%s): %s", s.name.toUtf8().constData(), i + 1,
			a.function.toUtf8().constData(), r.message.toUtf8().constData());
}

/* Runs steps in order; a step with a delay is scheduled on the Qt event
 * loop and the rest of the sequence continues after it. */
static void runSequence(std::shared_ptr<TriggerSequence> s, int i, QObject *ctx)
{
	for (; i < s->actions.size(); i++) {
		int delay = s->actions[i].delayMs;
		if (delay > 0) {
			s->program = ENGINE->programKey();
			QTimer::singleShot(delay, ctx, [s, i, ctx]() {
				/* someone switched Program while this step waited: they're in charge */
				if (s->yield && ENGINE->programKey() != s->program) {
					obs_log(LOG_INFO, "Trigger '%s': Program was changed while it waited; its "
							  "remaining steps (from step %d) are skipped",
						s->name.toUtf8().constData(), i + 1);
					return;
				}
				execStep(*s, i);
				runSequence(s, i + 1, ctx);
			});
			return;
		}
		execStep(*s, i);
	}
}

void TriggerManager::run(Trigger *t, const QString &inputKey)
{
	if (!conditionsMet(*t))
		return;
	/* it finished, but someone had already taken it off air: they chose what comes next */
	if (t->yieldToOperator && (t->event == "MediaEnded" || t->event == "ListEnded") &&
	    m_takenOff.value(inputKey) && !airState(inputKey)) {
		Input *in = ENGINE->inputByKey(inputKey);
		obs_log(LOG_INFO, "Trigger '%s' skipped (%s): %s was already taken off air", t->name.toUtf8().constData(),
			t->event.toUtf8().constData(), in ? in->title.toUtf8().constData() : "the input");
		return;
	}
	t->lastFiredMs = QDateTime::currentMSecsSinceEpoch();
	emit triggerFired(t->id, t->name);
	auto seq = std::make_shared<TriggerSequence>();
	seq->actions = t->actions;
	seq->inputKey = inputKey;
	seq->name = t->name;
	seq->ownedByInput = !t->input.isEmpty();
	seq->yield = t->yieldToOperator;
	{
		Input *in = ENGINE->inputByKey(inputKey);
		QStringList steps;
		for (const auto &a : t->actions)
			steps << a.function;
		obs_log(LOG_INFO, "Trigger '%s' fired (%s%s%s): %s", t->name.toUtf8().constData(),
			t->event.toUtf8().constData(), in ? ", input " : "", in ? in->title.toUtf8().constData() : "",
			steps.join(", ").toUtf8().constData());
	}
	runSequence(seq, 0, this);
}

void TriggerManager::pollLevels()
{
	qint64 now = QDateTime::currentMSecsSinceEpoch();
	for (auto &tp : m_triggers) {
		Trigger *t = tp.get();
		if (!t->enabled || (t->event != "AudioAbove" && t->event != "AudioBelow"))
			continue;
		Input *in = ENGINE->inputByKey(t->input);
		if (!in)
			continue;
		float level = std::max(in->levels->peakL.load(), in->levels->peakR.load());
		float threshold = t->param.isEmpty() ? -30.0f : t->param.toFloat();
		int hold = t->param2.isEmpty() ? 0 : t->param2.toInt();
		bool cond = t->event == "AudioAbove" ? level > threshold : level < threshold;
		if (!cond) {
			t->levelSinceMs = 0;
			t->levelLatched = false;
			continue;
		}
		if (t->levelLatched)
			continue;
		if (!t->levelSinceMs)
			t->levelSinceMs = now;
		if (now - t->levelSinceMs >= hold) {
			t->levelLatched = true; /* re-arms once the condition clears */
			run(t, in->key);
		}
	}
}

/* ------------------------------------------------------------------ */

void TriggerManager::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (auto &t : m_triggers) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_string(d, "id", t->id.toUtf8().constData());
		obs_data_set_string(d, "name", t->name.toUtf8().constData());
		obs_data_set_bool(d, "enabled", t->enabled);
		obs_data_set_string(d, "event", t->event.toUtf8().constData());
		obs_data_set_string(d, "input", t->input.toUtf8().constData());
		obs_data_set_string(d, "param", t->param.toUtf8().constData());
		obs_data_set_string(d, "param2", t->param2.toUtf8().constData());
		OBSDataArrayAutoRelease conds = obs_data_array_create();
		for (auto &c : t->conditions) {
			OBSDataAutoRelease cd = obs_data_create();
			obs_data_set_string(cd, "type", c.type.toUtf8().constData());
			obs_data_set_string(cd, "arg1", c.arg1.toUtf8().constData());
			obs_data_set_string(cd, "arg2", c.arg2.toUtf8().constData());
			obs_data_array_push_back(conds, cd);
		}
		obs_data_set_array(d, "conditions", conds);
		OBSDataArrayAutoRelease acts = obs_data_array_create();
		for (auto &a : t->actions) {
			OBSDataAutoRelease ad = obs_data_create();
			obs_data_set_int(ad, "delay", a.delayMs);
			obs_data_set_string(ad, "function", a.function.toUtf8().constData());
			obs_data_set_string(ad, "input", a.input.toUtf8().constData());
			obs_data_set_string(ad, "value", a.value.toUtf8().constData());
			obs_data_set_string(ad, "duration", a.duration.toUtf8().constData());
			obs_data_array_push_back(acts, ad);
		}
		obs_data_set_array(d, "actions", acts);
		obs_data_set_bool(d, "yield_to_operator", t->yieldToOperator);
		if (t->hotkey != OBS_INVALID_HOTKEY_ID) {
			OBSDataArrayAutoRelease hk = obs_hotkey_save(t->hotkey);
			obs_data_set_array(d, "hotkey", hk);
		}
		obs_data_array_push_back(arr, d);
	}
	obs_data_set_array(data, "triggers", arr);
}

void TriggerManager::load(obs_data_t *data)
{
	clear();
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "triggers");
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease d = obs_data_array_item(arr, i);
		Trigger t;
		t.id = QString::fromUtf8(obs_data_get_string(d, "id"));
		t.name = QString::fromUtf8(obs_data_get_string(d, "name"));
		t.enabled = obs_data_get_bool(d, "enabled");
		t.event = QString::fromUtf8(obs_data_get_string(d, "event"));
		t.input = QString::fromUtf8(obs_data_get_string(d, "input"));
		t.param = QString::fromUtf8(obs_data_get_string(d, "param"));
		t.param2 = QString::fromUtf8(obs_data_get_string(d, "param2"));
		OBSDataArrayAutoRelease conds = obs_data_get_array(d, "conditions");
		for (size_t j = 0; j < obs_data_array_count(conds); j++) {
			OBSDataAutoRelease cd = obs_data_array_item(conds, j);
			t.conditions.append({QString::fromUtf8(obs_data_get_string(cd, "type")),
					     QString::fromUtf8(obs_data_get_string(cd, "arg1")),
					     QString::fromUtf8(obs_data_get_string(cd, "arg2"))});
		}
		OBSDataArrayAutoRelease acts = obs_data_get_array(d, "actions");
		for (size_t j = 0; j < obs_data_array_count(acts); j++) {
			OBSDataAutoRelease ad = obs_data_array_item(acts, j);
			TriggerAction a;
			a.delayMs = (int)obs_data_get_int(ad, "delay");
			a.function = QString::fromUtf8(obs_data_get_string(ad, "function"));
			a.input = QString::fromUtf8(obs_data_get_string(ad, "input"));
			a.value = QString::fromUtf8(obs_data_get_string(ad, "value"));
			a.duration = QString::fromUtf8(obs_data_get_string(ad, "duration"));
			t.actions.append(a);
		}
		t.yieldToOperator = !obs_data_has_user_value(d, "yield_to_operator") ||
				    obs_data_get_bool(d, "yield_to_operator");
		OBSDataArrayAutoRelease hk = obs_data_get_array(d, "hotkey");
		t.hotkeyData = hk.Get();
		add(t);
	}
	/* what's on air in the loaded project is where we start, not a change */
	updateAirState(true);
}
