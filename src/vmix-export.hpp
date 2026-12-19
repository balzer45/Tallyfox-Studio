/*
 * Tallyfox Studio - writes the open project as a vMix preset (.vmix) or bundle (.vmixZip)
 *
 * The reverse of vmix-import: a translation for people moving a show to vMix. The Tallyfox
 * project stays the real save; what vMix can't hold is listed in a report.
 */
#pragma once

class QWidget;

namespace VmixExport {
/* asks where to write it (.vmix or .vmixZip), writes it and shows what came over */
void exportProject(QWidget *parent);
} // namespace VmixExport
