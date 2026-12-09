/*
 * Tallyfox Studio - keyboard shortcuts & global hotkeys
 */
#include "shortcuts.hpp"
#include "functions.hpp"
#include "engine.hpp"
#include "plugin-support.h"

#include <QShortcut>
#include <QWidget>

static ShortcutManager *g_shortcuts = nullptr;

ShortcutManager *ShortcutManager::instance()
{
	if (!g_shortcuts)
		g_shortcuts = new ShortcutManager();
	return g_shortcuts;
}

void ShortcutManager::destroyInstance()
{
	if (g_shortcuts) {
		g_shortcuts->unregisterObsHotkeys();
		delete g_shortcuts;
		g_shortcuts = nullptr;
	}
}

void ShortcutManager::loadDefaults()
{
	m_list.clear();
	m_list.append({"Return", "Cut", "", "", ""});
	m_list.append({"Space", "Transition1", "", "", ""});
	m_list.append({"Ctrl+B", "FadeToBlack", "", "", ""});
	for (int i = 1; i <= 9; i++) {
		m_list.append({QString::number(i), "PreviewInput", QString::number(i), "", ""});
		m_list.append({QStringLiteral("Ctrl+%1").arg(i), "CutDirect", QString::number(i), "", ""});
	}
	for (int ch = 1; ch <= kMaxOverlayChannels; ch++)
		m_list.append({QStringLiteral("F%1").arg(ch), QStringLiteral("OverlayInput%1").arg(ch), "", "", ""});
	m_list.append({"Ctrl+0", "OverlayInputAllOff", "", "", ""});
	rebind();
	emit changed();
}

void ShortcutManager::setList(const QVector<Shortcut> &l)
{
	m_list = l;
	rebind();
	emit changed();
}

void ShortcutManager::attach(QWidget *window)
{
	m_window = window;
	rebind();
}

void ShortcutManager::rebind()
{
	for (QShortcut *s : m_bound)
		s->deleteLater();
	m_bound.clear();
	if (!m_window)
		return;
	for (const Shortcut &sc : m_list) {
		QKeySequence seq(sc.keys, QKeySequence::PortableText);
		if (seq.isEmpty())
			continue;
		auto *qs = new QShortcut(seq, m_window);
		qs->setContext(Qt::WindowShortcut);
		Shortcut copy = sc;
		QObject::connect(qs, &QShortcut::activated, [copy]() {
			FunctionCall c;
			c.name = copy.function;
			c.input = copy.input;
			c.value = copy.value;
			c.duration = copy.duration;
			FunctionResult r = FUNCTIONS.execute(c);
			if (!r.ok)
				obs_log(LOG_WARNING, "Shortcut %s: %s", copy.keys.toUtf8().constData(),
					r.message.toUtf8().constData());
		});
		m_bound.append(qs);
	}
}

void ShortcutManager::save(obs_data_t *data) const
{
	OBSDataArrayAutoRelease arr = obs_data_array_create();
	for (const Shortcut &s : m_list) {
		OBSDataAutoRelease d = obs_data_create();
		obs_data_set_string(d, "keys", s.keys.toUtf8().constData());
		obs_data_set_string(d, "function", s.function.toUtf8().constData());
		obs_data_set_string(d, "input", s.input.toUtf8().constData());
		obs_data_set_string(d, "value", s.value.toUtf8().constData());
		obs_data_set_string(d, "duration", s.duration.toUtf8().constData());
		obs_data_array_push_back(arr, d);
	}
	obs_data_set_array(data, "shortcuts", arr);
	obs_data_set_bool(data, "shortcuts_saved", true);
}

void ShortcutManager::load(obs_data_t *data)
{
	if (!data || !obs_data_get_bool(data, "shortcuts_saved")) {
		loadDefaults();
		return;
	}
	m_list.clear();
	OBSDataArrayAutoRelease arr = obs_data_get_array(data, "shortcuts");
	for (size_t i = 0; i < obs_data_array_count(arr); i++) {
		OBSDataAutoRelease d = obs_data_array_item(arr, i);
		m_list.append({QString::fromUtf8(obs_data_get_string(d, "keys")),
			       QString::fromUtf8(obs_data_get_string(d, "function")),
			       QString::fromUtf8(obs_data_get_string(d, "input")),
			       QString::fromUtf8(obs_data_get_string(d, "value")),
			       QString::fromUtf8(obs_data_get_string(d, "duration"))});
	}
	rebind();
	emit changed();
}

/* ------------------------------------------------------------------ */
/* global OBS hotkeys                                                 */

struct HotkeyDef {
	QString name, desc, function, input;
};
static QVector<HotkeyDef> g_hotkeyDefs;

static void runHotkey(int index)
{
	if (index < 0 || index >= g_hotkeyDefs.size())
		return;
	FUNCTIONS.execute(g_hotkeyDefs[index].function, g_hotkeyDefs[index].input);
}

static void obsHotkeyCallback(void *data, obs_hotkey_id, obs_hotkey_t *, bool pressed)
{
	if (!pressed)
		return;
	int index = (int)(intptr_t)data;
	QMetaObject::invokeMethod(SHORTCUTS, [index]() { runHotkey(index); }, Qt::QueuedConnection);
}

void ShortcutManager::registerObsHotkeys()
{
	if (!m_hotkeys.isEmpty())
		return;
	g_hotkeyDefs.clear();
	g_hotkeyDefs.append({"OpenMix.Cut", "Tallyfox: Cut", "Cut", ""});
	for (int i = 1; i <= kTransitionButtons; i++)
		g_hotkeyDefs.append({QStringLiteral("OpenMix.Transition%1").arg(i),
				     QStringLiteral("Tallyfox: Transition %1").arg(i), QStringLiteral("Transition%1").arg(i),
				     ""});
	g_hotkeyDefs.append({"OpenMix.FTB", "Tallyfox: Fade to Black", "FadeToBlack", ""});
	g_hotkeyDefs.append({"OpenMix.PreviewNext", "Tallyfox: Preview next input", "PreviewInputNext", ""});
	g_hotkeyDefs.append({"OpenMix.PreviewPrev", "Tallyfox: Preview previous input", "PreviewInputPrevious", ""});
	for (int ch = 1; ch <= kMaxOverlayChannels; ch++)
		g_hotkeyDefs.append({QStringLiteral("OpenMix.Overlay%1").arg(ch),
				     QStringLiteral("Tallyfox: Overlay %1 on/off (its last input)").arg(ch),
				     QStringLiteral("OverlayInput%1").arg(ch), ""});
	g_hotkeyDefs.append({"OpenMix.OverlayAllOff", "Tallyfox: All overlays off", "OverlayInputAllOff", ""});
	for (int i = 1; i <= 20; i++) {
		g_hotkeyDefs.append({QStringLiteral("OpenMix.Preview%1").arg(i),
				     QStringLiteral("Tallyfox: Preview input %1").arg(i), "PreviewInput",
				     QString::number(i)});
		g_hotkeyDefs.append({QStringLiteral("OpenMix.CutTo%1").arg(i),
				     QStringLiteral("Tallyfox: Cut to input %1").arg(i), "CutDirect", QString::number(i)});
	}
	for (int i = 0; i < g_hotkeyDefs.size(); i++) {
		const auto &d = g_hotkeyDefs[i];
		obs_hotkey_id id = obs_hotkey_register_frontend(d.name.toUtf8().constData(), d.desc.toUtf8().constData(),
								 obsHotkeyCallback, (void *)(intptr_t)i);
		m_hotkeys.append({id, d.name, d.function, d.input});
	}
}

void ShortcutManager::unregisterObsHotkeys()
{
	for (auto &h : m_hotkeys)
		obs_hotkey_unregister(h.id);
	m_hotkeys.clear();
}

void ShortcutManager::saveObsHotkeys(obs_data_t *data) const
{
	OBSDataAutoRelease hk = obs_data_create();
	for (auto &h : m_hotkeys) {
		OBSDataArrayAutoRelease a = obs_hotkey_save(h.id);
		obs_data_set_array(hk, h.name.toUtf8().constData(), a);
	}
	obs_data_set_obj(data, "obs_hotkeys", hk);
}

void ShortcutManager::loadObsHotkeys(obs_data_t *data)
{
	OBSDataAutoRelease hk = obs_data_get_obj(data, "obs_hotkeys");
	if (!hk)
		return;
	for (auto &h : m_hotkeys) {
		OBSDataArrayAutoRelease a = obs_data_get_array(hk, h.name.toUtf8().constData());
		if (a)
			obs_hotkey_load(h.id, a);
	}
}
