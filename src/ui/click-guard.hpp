#pragma once

/* Repairs a lost mouse release. Seen on macOS: a press reaches a button (it shows pressed)
 * but the release never arrives, so the click never happens and every later click in the
 * window gets stuck the same way until the window is reopened. The guard watches
 * presses and, when the system says the mouse button is up but Qt never saw the release,
 * delivers the release itself. */
namespace ClickGuard {
void install();
}
