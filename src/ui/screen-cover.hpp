#pragma once
class QWidget;
class QScreen;

/* Fill a whole screen with a window (display outputs, projectors, monitor walls).
 * Windows / Linux: ordinary full screen. macOS: a borderless window above the menu bar
 * instead of native full screen, which moves the window to its own Space with an
 * animation and, closed or restarted mid-animation, can leave an invisible window
 * over Tallyfox that swallows every click. */
namespace ScreenCover {
void cover(QWidget *w, QScreen *screen);
void uncover(QWidget *w); /* back to a normal window */
bool covering(const QWidget *w);
} // namespace ScreenCover
