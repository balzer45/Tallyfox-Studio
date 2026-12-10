#pragma once

/* "Tallyfox Program" input: the Program picture as a source, so it can be layered,
 * put on overlays or sent to other outputs. Put inside Program itself, it shows the
 * previous frame (a video-feedback effect, as in vMix) instead of recursing. */

#include <obs.h>

#define TALLYFOX_PROGRAM_SOURCE_ID "tallyfox_program"

namespace ProgramSource {
void registerType();
/* the scene whose picture the inputs show (nullptr when the engine shuts down) */
void setProgram(obs_source_t *program);
} // namespace ProgramSource
