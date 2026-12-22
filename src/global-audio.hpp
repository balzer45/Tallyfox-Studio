/*
 * Tallyfox Studio - OBS's global audio devices (Settings → Audio: Desktop Audio, Mic/Aux)
 *
 * OBS mixes these into every track by default, and Tallyfox's buses M and A-E are OBS's
 * tracks 1-6, so without care Desktop Audio lands in every mix-minus bus. When Desktop
 * Audio records the same device the headphones play on, whatever you listen to is
 * recorded again and sent to callers. This keeps OBS's Desktop Audio devices to the buses
 * chosen in Tallyfox Settings → Audio (Mic/Aux is left alone) and finds that loop.
 */
#pragma once

#include <QString>
#include <QStringList>
#include <cstdint>

namespace GlobalAudio {

enum Mode { MasterOnly = 0, AllBuses = 1, Off = 2 };

/* start the 2 s check that keeps OBS's global devices on the chosen buses */
void start();
void stop();
/* apply the setting now; restore = the user just changed it, so put back what it allows */
void apply(bool restore = false);

/* a source in an Tallyfox mix that records the headphone (monitoring) device, or "" */
struct Loop {
	QString sourceName;
	QString deviceName;
	uint32_t buses = 0;
	bool found() const { return !sourceName.isEmpty(); }
};
Loop findLoop();

/* once per session, when headphone listening starts and there is a loop: explain it */
void warnIfLoop();

/* lines for the debug report */
QStringList describe();

/* OBS's "Low latency audio buffering mode" (Settings → Advanced → Audio): a fixed 20 ms buffer,
 * so one late source can't delay every meter, the headphones and the outputs by up to a second.
 * The saved setting is read when OBS starts; running() is what this session uses. */
bool lowLatencySaved();
void setLowLatencySaved(bool on);
bool lowLatencyRunning();

/* how far OBS's audio buffering has grown this session (ms; 0 until OBS reports it) and the
 * source that made it grow. It only grows, until OBS restarts; everything heard after the mix
 * (Master and bus meters, headphones on a bus, outputs) runs that far behind the picture.
 * Read from OBS's log line as it is written: a pointer check per log line, nothing more. */
void watchBuffering();
void unwatchBuffering();
int bufferingMs();
QString bufferingSource();

} // namespace GlobalAudio
