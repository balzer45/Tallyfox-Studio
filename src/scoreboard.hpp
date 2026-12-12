/*
 * Tallyfox Studio - scoreboards
 *
 * A scoreboard is a designed title (the "Scoreboard" template, or any title with fields named
 * Score1 and Score2; Team1, Team2, Period and a countdown named Clock are optional). These helpers
 * change its scores and period; the clock is the title's countdown (Start/Pause/SetCountdown).
 */
#pragma once

#include <QString>

struct Input;

namespace Scoreboard {

bool isScoreboard(const Input *in);
Input *first(); /* the first scoreboard input, or nullptr */

struct State {
	QString team1, team2, period, clock;
	int score1 = 0, score2 = 0;
	bool hasPeriod = false, hasClock = false, clockRunning = false;
};
State state(const Input *in);

bool addScore(Input *in, int team, int delta); /* team 1 or 2 */
bool setScore(Input *in, int team, int score);
bool reset(Input *in); /* scores 0, period 1, clock back to its length */
bool setPeriod(Input *in, const QString &text);
bool nextPeriod(Input *in, int delta = 1); /* 1st -> 2nd, Q1 -> Q2, 1 -> 2 */
bool setTeam(Input *in, int team, const QString &name);

/* a new scoreboard input (not on air) */
QString create(const QString &title, const QString &team1, const QString &team2, int clockMinutes,
	       const QString &period);

} // namespace Scoreboard
