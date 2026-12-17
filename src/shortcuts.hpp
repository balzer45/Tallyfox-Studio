/*
 * Tallyfox Studio - keyboard shortcuts (shortcut table)
 */
#pragma once

#include <QObject>
#include <QString>
#include <QVector>
#include <QKeySequence>
#include <obs.hpp>

class QWidget;
class QShortcut;

struct Shortcut {
	QString keys; /* QKeySequence portable text */
	QString function;
	QString input;
	QString value;
	QString duration;
};

/* true while someone types into a text field of OBS or Tallyfox (OBS's hotkeys read the keyboard
 * directly, so a key typed there would also fire one) */
bool typingIntoText();

class ShortcutManager : public QObject {
	Q_OBJECT
public:
	static ShortcutManager *instance();
	static void destroyInstance();

	QVector<Shortcut> &list() { return m_list; }
	void setList(const QVector<Shortcut> &l);
	void attach(QWidget *window); /* (re)bind QShortcuts on this window */
	void loadDefaults();

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);

	/* global OBS hotkeys (configurable in OBS Settings > Hotkeys) */
	void registerObsHotkeys();
	void unregisterObsHotkeys();
	void saveObsHotkeys(obs_data_t *data) const;
	void loadObsHotkeys(obs_data_t *data);

signals:
	void changed();

private:
	ShortcutManager() = default;
	void rebind();
	QVector<Shortcut> m_list;
	QVector<QShortcut *> m_bound;
	QWidget *m_window = nullptr;
	struct HK {
		obs_hotkey_id id;
		QString name;
		QString function;
		QString input;
	};
	QVector<HK> m_hotkeys;
};

#define SHORTCUTS (ShortcutManager::instance())
