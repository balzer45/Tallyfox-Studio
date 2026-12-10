/*
 * Tallyfox Studio - NDI needs the DistroAV plugin (and the NDI Runtime it uses).
 *
 * When a scene collection uses NDI sources, filters or outputs but OBS has no NDI source type
 * (DistroAV isn't installed, or it is but the NDI Runtime is missing so it didn't load),
 * Tallyfox says so and offers to download and start both installers: the NDI Runtime from NDI
 * (ndi.link) and DistroAV's latest release from GitHub. The installers are the vendors' own
 * and ask before installing; OBS must be restarted afterwards.
 */
#pragma once

#include <QString>

class QWidget;

namespace NdiSetup {

/* true if OBS can make NDI sources (DistroAV loaded with the NDI Runtime) */
bool available();
/* true if the current scene collection uses NDI but OBS can't make NDI sources (set by checkCollection) */
bool needed();
/* after a scene collection loaded: ask once per session if it needs NDI and it isn't there.
 * Waits for other dialogs (e.g. the update report) to close, and shows over the Tallyfox window. */
void checkCollection();
/* the dialog itself: explains, then downloads and opens the installers */
void offerInstall(QWidget *parent, const QString &why);

} // namespace NdiSetup
