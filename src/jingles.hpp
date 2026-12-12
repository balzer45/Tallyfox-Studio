/*
 * Tallyfox Studio - jingle pad
 *
 * A Jingles input is a video/audio-file input with a pad of up to 16 clips (stings, sound effects,
 * short videos). Pressing a pad plays that clip on the input: its sound goes to the mix through the
 * input's own fader (audio always on), and a video clip can be put on air like any input. A new
 * pad cuts the one playing; pressing the playing pad again stops it. The pad lives in the input's
 * own source settings ("openmix_jingles").
 */
#pragma once

#include <QString>
#include <QVector>

struct Input;

namespace Jingles {

constexpr int kSlots = 16;

struct Slot {
	QString file;
	QString name; /* empty = the file's name */
	QString label() const;
};

void init(); /* once, on the UI thread */

bool isPad(const Input *in);
Input *first();                       /* the first jingle pad, or nullptr */
QVector<Slot> pads(const Input *in); /* always kSlots long */
void setSlot(const QString &key, int slot, const Slot &s);
int playing(const QString &key); /* slot playing now, -1 = none */

/* a new pad with these files in its first slots (folders: their audio and video files) */
QString create(const QString &title, const QStringList &paths);

bool play(const QString &key, int slot, QString *error = nullptr); /* slot from 0; again = stop */
void stop(const QString &key);

/* "3" (from 1) or a pad name -> slot from 0, -1 if none */
int findSlot(const Input *in, const QString &numberOrName);

} // namespace Jingles
