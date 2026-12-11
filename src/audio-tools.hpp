/*
 * Tallyfox Studio - per-input audio tools (noise suppression, gate, EQ, compressor, limiter)
 *
 * Each tool is one of OBS's own audio filters on the input's source, named "Tallyfox <tool>",
 * so it is saved with the input and costs nothing until it is turned on.
 */
#pragma once

#include <QString>
#include <obs.h>

namespace AudioTools {

enum Tool { NoiseSuppression, Gate, EQ, Compressor, Limiter, Count };

const char *filterId(Tool t);   /* the OBS filter id */
QString filterName(Tool t);     /* "Tallyfox EQ"... */
QString toolName(Tool t);       /* "EQ", "Compressor"... (also the function Value) */
bool toolFromName(const QString &name, Tool &out);

bool isOn(obs_source_t *src, Tool t);
bool anyOn(obs_source_t *src);
/* creates the filter with sensible defaults the first time */
void setOn(obs_source_t *src, Tool t, bool on);
/* the filter's settings, or the defaults when it doesn't exist yet; caller releases */
obs_data_t *settings(obs_source_t *src, Tool t);
/* creates the filter (left off) if needed */
void update(obs_source_t *src, Tool t, obs_data_t *changes);
/* noise suppression, gate, compressor and limiter tuned for a speaking voice */
void applyVoicePreset(obs_source_t *src);

}
