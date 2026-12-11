/*
 * Tallyfox Studio - the title source (GT-style titles designed in Tallyfox)
 */
#pragma once

#include <obs.h>
#include <QString>
#include "title-doc.hpp"

#define TALLYFOX_TITLE_SOURCE_ID "tallyfox_title"

namespace TitleSource {
void registerSource();
bool isTitle(obs_source_t *src);
TitleDoc doc(obs_source_t *src);
void setDoc(obs_source_t *src, const TitleDoc &doc); /* saved with the source */
QString docJson(const TitleDoc &doc);

/* play the in or out animation now (TitleBeginAnimation) */
void beginAnimation(obs_source_t *src, bool in);
/* longest out animation in ms (delay + duration), 0 if none */
int outDurationMs(obs_source_t *src);

/* countdowns: element index, or -1 for every countdown in the title */
enum class Countdown { Start, Stop, Pause, Set, Adjust };
bool countdown(obs_source_t *src, int element, Countdown cmd, qint64 ms = 0);
bool countdownRunning(obs_source_t *src, int element);
/* the text each element shows right now (clock and countdown included) */
QString textNow(obs_source_t *src, int element);
}
