/*
 * Tallyfox Studio - nanny cam: recording on motion
 *
 * An input with "Record when it sees motion" (Input::motionRec) is watched for movement, and a
 * clip is recorded each time something moves, like a doorbell camera: the recording starts when
 * motion is seen and stops a set number of seconds after the last motion. Clips use the input
 * recordings' file and quality settings (MultiCorder → Files and quality), one file per clip.
 *
 * Watching is cheap: each nanny cam is drawn into a small picture on the GPU five times a second
 * and read back (a few kilobytes), compared with a slowly updated picture of the empty scene.
 * Nothing runs while no input is a nanny cam.
 */
#pragma once

#include <QObject>
#include <QString>

struct Input;

namespace Motion {

void init();     /* once, on the UI thread, after the engine */
void shutdown(); /* stops clips and watching: before the outputs and engine shut down */

struct State {
	bool on = false;        /* it is a nanny cam */
	bool picture = false;   /* its source has a picture */
	bool watching = false;  /* it has had a picture long enough to compare */
	bool recording = false; /* a clip is being recorded */
	qint64 clipStartMs = 0;
	qint64 lastMotionMs = 0;
	int clips = 0;    /* clips recorded since Tallyfox started */
	QString lastClip; /* the last clip's file */
	QString problem;  /* why the last clip could not be recorded */
};
State state(const QString &key);

void setOn(const QString &key, bool on);
void setSensitivity(const QString &key, int sens); /* 1..10 */
void setAfterSeconds(const QString &key, int sec);

/* "● REC 0:12", "Watching"... for the input's tile; "" when it isn't a nanny cam */
QString badge(const QString &key);
/* the folder its clips go to (the input recordings' folder) */
QString clipFolder(const QString &key);

/* changed(key): a nanny cam's state or badge changed. motionStarted / motionStopped: a clip
 * started on motion / ended after the motion (the triggers' MotionStarted / MotionStopped) */
class Notifier : public QObject {
	Q_OBJECT
signals:
	void changed(const QString &key);
	void motionStarted(const QString &key);
	void motionStopped(const QString &key);
};
Notifier *notifier();

} // namespace Motion
