/*
 * Tallyfox Studio - text that grows when there's room.
 *
 * A "container" (a Tallyfox window, an input tile, a mixer strip) has a scale. Its own
 * stylesheet is set by whoever owns it, already scaled; the widgets inside it get their
 * inline font sizes and fixed sizes multiplied by the scale of the nearest container,
 * now and whenever they are shown (so widgets created later follow too).
 *
 * Tallyfox's own dialogs and windows (any window under the main window, and the monitor
 * windows) scale with how much bigger they are than when they opened. The main window
 * manages its own scale (OpenMixWindow::applyWindowScale).
 */
#pragma once

#include <QString>

class QWidget;

namespace TextScale {

/* font-size, min-/max-width/height in px (and font-size in pt) times k */
QString scaleCss(const QString &css, double k);
/* only the rules of css that set those, with just those declarations, times k:
 * a small sheet that makes a container's text bigger than its parent's */
QString extractScaled(const QString &css, double k);
/* make c a container with scale k and stylesheet css (already scaled); rescales the
 * widgets inside it (not inside nested containers) */
void setContainerScale(QWidget *c, double k, const QString &css);
/* the scale of the nearest container (1 if none) */
double scaleOf(const QWidget *w);
/* the fader cap: a mixer fader's handle handleW px wide */
QString faderCss(int handleW);

void install(); /* watches Tallyfox windows being shown */
void uninstall();

} // namespace TextScale
