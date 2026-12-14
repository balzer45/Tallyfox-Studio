/*
 * Tallyfox Studio - automatic ducking
 *
 * An input set to "Music" is turned down while an input set to "Voice" is talking. Each Music
 * input gets a hidden "Tallyfox Ducking" filter at the end of its filters; the switcher
 * decides 20 times a second whether a Voice input is talking (heard, and its level after the
 * fader above the threshold) and the filter glides to the ducked level on the audio thread,
 * sample by sample, so the change is smooth.
 */
#pragma once

#include <QString>

struct Input;
typedef struct obs_source obs_source_t;

enum class DuckRole { Off = 0, Music = 1, Voice = 2 };

namespace Ducking {

constexpr const char *kFilterId = "tallyfox_ducking_filter";
constexpr const char *kFilterName = "Tallyfox Ducking";

void registerType();

/* "Off" / "Music" / "Voice"; parse accepts a few other words too, -1 if unknown */
QString roleName(DuckRole role);
int parseRole(const QString &text);

/* give an input its role (adds / removes the filter) */
void setRole(Input *in, DuckRole role);
/* the filter's target: ducked or not; the times come from Settings */
void setDucked(Input *in, bool ducked);
/* how far it is turned down right now (dB, 0 or negative) */
float currentDb(const Input *in);
/* true for our filter (Copy / Paste Properties skip it, like Auto gain's) */
bool isDuckingFilter(obs_source_t *filter);

} // namespace Ducking
