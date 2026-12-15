/*
 * Tallyfox Studio - the small settings gear on buttons that have a right-click menu
 *
 * A gear sits on the left of the button; clicking it opens the same menu or settings window
 * as a right-click, so the settings can be found without knowing about the right mouse button.
 */
#pragma once

#include <QIcon>

class QAbstractButton;
class QToolButton;

namespace SettingsGear {

QIcon icon(int size = 14);

/* puts the gear on `button`; clicking it sends the button a right-click (context menu) event.
 * padText: move the button's text right so the gear does not cover it. */
QToolButton *attach(QAbstractButton *button, bool padText = true);

} // namespace SettingsGear
