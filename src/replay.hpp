/*
 * Tallyfox Studio - instant replay
 *
 * A Replay input is an ordinary video-file input fed by a replay buffer (an output of kind
 * "replay" that keeps the last seconds of a picture in memory). Replay saves the buffer, loads
 * the file into the input, starts it the chosen number of seconds before the end, at the chosen
 * speed (slow motion), and optionally takes it to air, going back to the previous shot when it
 * ends. Everything about it lives in the input's own source settings ("openmix_replay_*").
 */
#pragma once

#include <QString>

struct Input;

namespace Replay {

struct Options {
	QString feed = "program"; /* what the buffer keeps: program, clean, input:<key>... */
	int bufferSec = 30;       /* how far back it can go */
	int lengthSec = 8;        /* how much a replay shows */
	int speed = 50;           /* percent: 100 = real time, 50 = half speed */
	bool toAir = true;        /* take it to air by itself (transition 1) */
	bool back = true;         /* when it ends, go back to the shot that was on air */
};

void init(); /* once, on the UI thread */

bool isReplay(const Input *in);
Options options(const Input *in);
void setOptions(const QString &key, const Options &o);
QString bufferOutput(const Input *in); /* id of its replay buffer output */

/* a new Replay input with its buffer (started); returns the input key */
QString create(const QString &title, const Options &o);

/* save the buffer and play it: lengthSec / speed < 0 = the input's own setting */
bool replay(const QString &key, int lengthSec = -1, int speed = -1, QString *error = nullptr);
/* play the last replay again from its start */
bool again(const QString &key);

QString status(const QString &key);

} // namespace Replay
