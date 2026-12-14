/*
 * Tallyfox Studio - MIDI controllers
 *
 * Faders, knobs, buttons and pads of a MIDI controller (Behringer X-Touch, Korg nanoKONTROL,
 * Akai APC / MIDImix, any USB MIDI device) move Tallyfox's input faders, bus faders and T-bar,
 * or run any function. Controls are learnt: pick an action, press Learn, move the control.
 * Motorised faders (and LED rings) are sent the fader positions back.
 *
 * Devices: Linux reads the ALSA raw MIDI devices (/dev/snd/midiC*D*), macOS uses CoreMIDI,
 * Windows the Windows multimedia MIDI API: no extra software is needed.
 */
#pragma once

#include <QObject>
#include <QHash>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QVector>
#include <functional>
#include <memory>
#include <vector>

#include <obs.hpp>

enum class MidiKind { CC = 0, Note = 1, PitchBend = 2 };

/* one control: CC 7 on channel 1, note 36 on channel 10, the pitch bend of channel 1... */
struct MidiControl {
	MidiKind kind = MidiKind::CC;
	int channel = 0; /* 0-15 */
	int number = 0;  /* CC or note number; 0 for pitch bend */
	bool valid = false;

	QString text() const; /* "CC 7 · ch 1" */
	int key() const { return valid ? ((int)kind << 16) | (channel << 8) | number : -1; }
	bool operator==(const MidiControl &o) const { return key() == o.key(); }
};

enum class MidiTarget {
	InputFader = 0, /* an input's volume fader */
	BusFader = 1,   /* Master (bus 0) or bus A-E */
	TBar = 2,
	Function = 3, /* run a function when the button / pad is pressed */
};

struct MidiMapping {
	MidiControl control;
	MidiTarget target = MidiTarget::Function;
	QString input; /* InputFader: input key; Function: its Input */
	int bus = 0;   /* BusFader */
	QString function, value;
	/* runtime: fader pickup and feedback */
	bool engaged = false;
	double lastIn = -1.0;  /* the control's last position (0..1) */
	double lastSet = -1.0; /* the value it last set */
	int lastSent = -1;     /* the value last sent back to the controller */
	uint64_t lastRxNs = 0; /* when it last moved */
	bool down = false;     /* button state (CC buttons fire on the way up) */
};

class MidiBackend;

class MidiManager : public QObject {
	Q_OBJECT
public:
	static MidiManager *instance();
	static void destroyInstance();

	/* devices: names as the system shows them; only the ones ticked are opened */
	QStringList devices();
	QStringList openDevices() const { return m_open; }
	void applyDeviceSettings(); /* after Settings changed which ones are on */

	QVector<MidiMapping> mappings() const { return m_mappings; }
	void setMappings(const QVector<MidiMapping> &maps);
	static QString targetText(const MidiMapping &m); /* "Input fader: Camera 1" */

	/* the next control moved goes to `done` (and not to its mapping); empty cancels */
	void learn(std::function<void(const MidiControl &)> done);
	bool learning() const { return (bool)m_learn; }

	void save(obs_data_t *data) const;
	void load(obs_data_t *data);
	void shutdown();

	/* from the device threads: a complete message (status byte first) */
	void deliver(const QString &device, const unsigned char *msg, int len);

signals:
	void received(const MidiControl &control, double value, const QString &device);
	void devicesChanged();

private:
	MidiManager();
	~MidiManager() override;
	void drain();
	void handle(const QString &device, const MidiControl &c, double value, bool press, bool release);
	void rescan();
	void sendFeedback();
	double targetValue(const MidiMapping &m) const; /* 0..1, -1 if none */
	void applyFader(MidiMapping &m, double v);

	std::unique_ptr<MidiBackend> m_backend;
	QStringList m_known; /* the devices seen at the last scan */
	QStringList m_open;
	QVector<MidiMapping> m_mappings;
	std::function<void(const MidiControl &)> m_learn;
	QTimer m_rescan;   /* plug / unplug */
	QTimer m_feedback; /* motor faders follow Tallyfox */
	bool m_tbarFlip = false;

	struct Pending {
		QString device;
		unsigned char msg[3];
		int len;
	};
	QMutex m_mutex;
	std::vector<Pending> m_queue;
	bool m_drainQueued = false;
};

#define MIDI (MidiManager::instance())
