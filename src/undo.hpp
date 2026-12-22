/*
 * Tallyfox Studio - undo / redo
 *
 * One list of the edits made to the show: inputs added, removed, renamed and moved, layers, an
 * input's settings, the mixer (faders, mutes, buses, gain...), transition and overlay channel
 * settings, triggers and nanny cam settings. Live switching (cuts, transitions, overlays going
 * on and off air, Preview) is never undone: undoing it would change what is on air.
 *
 * Edits are recorded where the engine applies them, so the mixer, the settings windows,
 * Companion and MIDI all undo the same way. What a trigger does is not recorded (it is the
 * show running, not an edit), nor what undo and redo themselves change.
 */
#pragma once

#include <QObject>
#include <QString>
#include <functional>

namespace Undo {

/* records an edit. mergeKey: edits with the same key in a row, less than 1.5 s apart, are one
 * step (a fader being dragged) */
void push(const QString &text, std::function<void()> undo, std::function<void()> redo,
	  const QString &mergeKey = QString());
/* whether an edit made now should be recorded */
bool recording();

bool canUndo();
bool canRedo();
QString undoText(); /* "Fader: Mic 1" */
QString redoText();
bool undo();
bool redo();
void clear();    /* a project was opened or closed */
void shutdown(); /* OBS is closing */

/* edits made while one of these exists are not recorded (loading, triggers running) */
class Pause {
public:
	Pause();
	~Pause();
	Pause(const Pause &) = delete;
	Pause &operator=(const Pause &) = delete;
};

/* everything recorded while one of these exists is one step (removing an input also takes its
 * triggers; duplicating sets a dozen things). text: the step's name, or the first edit's */
class Group {
public:
	explicit Group(const QString &text = QString());
	~Group();
	Group(const Group &) = delete;
	Group &operator=(const Group &) = delete;
};

class Notifier : public QObject {
	Q_OBJECT
signals:
	void changed(); /* something was recorded, undone or redone */
};
Notifier *notifier();

} // namespace Undo
