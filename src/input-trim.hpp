/*
 * Tallyfox Studio - input gain (trim) and channel controls
 *
 * Each audio input can get up to +20 dB of extra gain (the small Gain slider on its mixer strip)
 * and can choose its channels: take only the left, only the right or both input channels, and
 * send them to the left and/or right of the stereo output (the In L R / Out L R boxes).
 *
 * Both are one hidden "Tallyfox Input Trim" filter near the top of the input's filters (after
 * Auto gain, before the input's own filters). An input left at 0 dB with both channels in and
 * out has no filter at all.
 */
#pragma once

#include <cstdint>

struct Input;
typedef struct obs_source obs_source_t;

namespace InputTrim {

constexpr const char *kFilterId = "tallyfox_input_trim";
constexpr const char *kFilterName = "Tallyfox Input Trim";
constexpr double kMaxDb = 20.0;
constexpr int kLeft = 1, kRight = 2, kBoth = 3;

void registerType();

/* applies in->trimDb, in->chIn and in->chOut (adds, updates or removes the filter) */
void apply(Input *in);
/* true for our filter (Copy / Paste Properties skip it) */
bool isTrimFilter(obs_source_t *filter);
/* "L", "R", "LR" or "None" */
const char *maskName(int mask);
int parseMask(const char *text); /* -1 if not understood */

} // namespace InputTrim
