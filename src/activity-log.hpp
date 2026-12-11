#pragma once
#include <QString>

/* A rolling record of the last minutes of what happened in Tallyfox, for the debug report:
 * clicks (press and release, which widget and window), keys, window focus, dialogs and
 * menus opening and closing, mouse grabs, functions run, tally and overlay changes and
 * Qt warnings. Typing into text fields is never recorded. */
namespace ActivityLog {
constexpr int kKeepMinutes = 10;
/* off by default: nothing is watched or kept, so it costs nothing */
void setEnabled(bool on);
bool enabled();
void note(const QString &line); /* from any thread; does nothing while off */
QString recent();               /* the kept lines, oldest first */
} // namespace ActivityLog
