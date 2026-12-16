/*
 * Tallyfox Studio - OBS's video settings (canvas size, output size, scaling filter, frame rate)
 * from inside Tallyfox.
 *
 * They are OBS's own settings (the current OBS profile, the same as OBS Settings > Video), so
 * both places always agree. Changing them resets OBS's video, which OBS only allows while
 * nothing is streaming, recording or outputting; Tallyfox then fits its inputs, layers,
 * overlays, transitions and multiview to the new canvas.
 */
#pragma once

#include <QString>
#include <QStringList>
#include <cstdint>

namespace VideoSettings {

struct Format {
	uint32_t baseW = 1920, baseH = 1080; /* canvas */
	uint32_t outW = 1920, outH = 1080;   /* OBS's own stream / recording size */
	uint32_t fpsNum = 30, fpsDen = 1;
	QString scale = QStringLiteral("bicubic"); /* bilinear | bicubic | lanczos | area */
	bool operator==(const Format &o) const
	{
		return baseW == o.baseW && baseH == o.baseH && outW == o.outW && outH == o.outH &&
		       (uint64_t)fpsNum * o.fpsDen == (uint64_t)o.fpsNum * fpsDen && scale == o.scale;
	}
	bool operator!=(const Format &o) const { return !(*this == o); }
};

/* what OBS is running now */
Format current();
/* what keeps OBS from changing its video right now (empty: free to change). Instant replay
 * buffers don't block: they are listed in restarts, paused for the change and started again. */
QStringList busy(QStringList *restarts = nullptr);
/* writes OBS's profile and resets its video; false (with why) if it could not */
bool apply(const Format &f, QString *error);
QString fpsText(uint32_t num, uint32_t den);

} // namespace VideoSettings
