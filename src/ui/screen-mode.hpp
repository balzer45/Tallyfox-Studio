#pragma once

/*
 * Tallyfox Studio - the format (resolution and refresh rate) of the screen a display output
 * fills.
 *
 * A screen used as an output normally keeps whatever the system's display settings give it.
 * Broadcast gear and wireless HDMI links want one standard, steady format, so a display output
 * can switch its screen to the project's format (or a chosen one) while it runs; the screen's
 * own setting comes back when the output stops, and when OBS quits.
 *
 * macOS: CoreGraphics, changed for Tallyfox only (macOS restores it if OBS ends unexpectedly).
 * Windows: a temporary display mode (also undone when OBS ends). Linux: not offered; set the
 * screen in the system's display settings.
 */

#include <QList>
#include <QString>

class QScreen;

namespace ScreenMode {

struct Mode {
	int width = 0; /* pixels sent to the screen */
	int height = 0;
	double hz = 0;
	bool valid() const { return width > 0 && height > 0; }
	QString key() const;   /* "1920x1080@59.94": how it is saved */
	QString label() const; /* "1920×1080 @ 59.94 Hz" */
	static Mode fromKey(const QString &key);
};

bool supported();
/* Windows: keep the system and its displays from going idle for the next while (call it every
 * 30 s or so while outputs run). Windows keeps one awake setting per thread, which OBS's own
 * keep-awake also sets and clears on the same thread: this nudge never clears OBS's, nor OBS
 * ours. Elsewhere it does nothing (libobs' sleep inhibitor is used instead). */
void nudgeAwake();
/* every format the screen offers, largest first */
QList<Mode> modes(QScreen *screen);
Mode current(QScreen *screen);
/* the project's format: OBS's output size and frame rate */
Mode project();
/* setting: "" = the system's, "project", or a key. Finds the screen's mode for it: the same
 * size at the frame rate (or twice it). false + why when the screen can't show it. */
bool resolve(QScreen *screen, const QString &setting, Mode &out, QString &why);

/* Switch the screen to the mode until release(); outputs sharing a screen share the switch.
 * Returns an error, or empty. */
QString acquire(QScreen *screen, const Mode &mode);
/* the screen goes back to the format it had before the first acquire */
void release(const QString &screenName);

} // namespace ScreenMode
