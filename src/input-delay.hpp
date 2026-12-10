#pragma once
#include <obs.h>

#define TALLYFOX_DELAY_FILTER_ID "tallyfox_delay_filter"
#define TALLYFOX_DELAY_FILTER_NAME "Tallyfox Delay"

/* Per-input delay: video through a Tallyfox filter (frames held on the GPU, up to
 * kMaxVideoDelayMs), audio through OBS's own sync offset. */
namespace InputDelay {
constexpr int kMaxVideoDelayMs = 10000;
constexpr int kMaxAudioDelayMs = 20000;

void registerType();
int videoMs(obs_source_t *source);
void setVideoMs(obs_source_t *source, int ms); /* 0 removes the filter */
int audioMs(obs_source_t *source);
void setAudioMs(obs_source_t *source, int ms);
/* frames of delay at the current frame rate (vMix's frameDelay) */
int msToFrames(int ms);
int framesToMs(int frames);
/* approximate GPU memory the video delay needs, in MB */
int estimateMB(obs_source_t *source, int ms);
} // namespace InputDelay
