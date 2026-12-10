/*
 * Tallyfox Studio - automatic gain for inputs
 *
 * A "Tallyfox Auto Gain" gain filter is put first in the input's filters, and a slow
 * controller moves it so the input's level (after its filters, before its fader) sits
 * at the target set in Settings -> Audio. It rises slowly, falls faster, cuts at once
 * when peaks get near 0 dBFS, and holds still in pauses so silence isn't pumped up.
 */
#pragma once

#include <atomic>
#include <memory>

struct Input;

/* written by the audio thread, read by the controller */
struct AutoGainMeter {
	std::atomic<float> meanSquare{0.0f}; /* short-term (about 0.4 s), with the auto gain taken out, pre-fader */
	std::atomic<float> peak{0.0f};       /* highest sample since the controller last looked */
	std::atomic<bool> fresh{false};      /* audio arrived since the controller last looked */
	std::atomic<float> gainLin{1.0f};    /* the auto gain applied now (linear), to measure the input before it */
};

namespace AutoGain {

constexpr const char *kFilterName = "Tallyfox Auto Gain";

/* turn it on or off for an input (adds / removes the filter and the measuring callback) */
void setEnabled(Input *in, bool on);
/* stop measuring before the input goes away */
void release(Input *in);
/* one controller step for an input that has it on; dt in seconds */
void step(Input *in, double dt);

} // namespace AutoGain
