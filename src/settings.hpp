/*
 * Tallyfox Studio - application-wide settings (not tied to a scene collection)
 */
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QHash>

struct OpenMixSettings {
	bool openOnStartup = true;    /* show the switcher when OBS starts */
	bool takeOverProgram = true;  /* make OBS program = Tallyfox output on load */
	bool hideObsWindow = false;   /* minimise the OBS window when Tallyfox opens */
	QByteArray windowGeometry;
	QByteArray mainSplitter; /* Preview/Program row vs. inputs and mixer */
	bool mixerPoppedOut = false; /* the audio mixer in its own window */
	QByteArray mixerWindowGeometry;
	QString switcherHidden;  /* ids of the switcher-panel buttons hidden, comma-separated */

	/* performance: previews only (outputs, streams and recordings are never affected) */
	int thumbnailFps = 20;              /* input bar + monitor wall tiles; 0 = every frame */
	bool pauseHiddenPreviews = true;    /* minimised / hidden windows */
	bool pauseCoveredPreviews = true;   /* screens covered by another app's fullscreen window (Windows) */
	bool pauseAllWhileFullscreen = false; /* every preview while a fullscreen app/game is in front */

	/* OBS's own audio devices (Desktop Audio, Mic/Aux): see GlobalAudio::Mode */
	int obsGlobalAudio = 0;

	/* projects: File > Open Recent, and the .tallyfox file each scene collection was opened
	 * from or last saved to (File > Save writes back there) */
	QStringList recentProjects;
	QHash<QString, QString> projectFiles;
	QString lastProjectDir;

	/* updates (see updater.hpp) */
	bool updateCheck = true;       /* look for new versions at startup and every few hours */
	bool updateAutoInstall = true; /* download them and install when OBS closes */
	QString updateSkipVersion;     /* "Skip This Version" */
	bool ndiDontAsk = false;       /* "Don't Ask Again" about installing DistroAV */
	bool debugMode = false;        /* record the last minutes for the debug report (Help menu) */
	QString lastRunVersion;        /* the version that ran last time: "updated to X" once */
	/* automatic gain: where inputs with Auto gain on are held */
	int autoGainTarget = -20;   /* dBFS, short-term RMS after the input's filters */
	int autoGainMaxBoost = 18;  /* dB */
	int autoGainMaxCut = 18;    /* dB */
	/* ducking: how far Music inputs go down while a Voice input talks, and how fast */
	int duckAmount = 15;       /* dB */
	int duckThreshold = -40;   /* dBFS: a Voice input above this (after its fader) is talking */
	int duckAttackMs = 150;    /* down */
	int duckHoldMs = 800;      /* stays down this long after the talking stops */
	int duckReleaseMs = 1200;  /* back up */
	/* MIDI controllers (midi.hpp): the devices listened to, by name */
	QStringList midiDevices;
	bool midiFeedback = true; /* send fader positions back (motorised faders, LED rings) */
	bool midiPickup = true;   /* a fader takes over only once it reaches the current level */

	static OpenMixSettings &get();
	void load();
	void save() const;
};
