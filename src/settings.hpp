/*
 * Tallyfox Studio - application-wide settings (not tied to a scene collection)
 */
#pragma once

#include <QByteArray>
#include <QString>

struct OpenMixSettings {
	bool openOnStartup = true;    /* show the switcher when OBS starts */
	bool takeOverProgram = true;  /* make OBS program = Tallyfox output on load */
	bool hideObsWindow = false;   /* minimise the OBS window when Tallyfox opens */
	QByteArray windowGeometry;

	/* performance: previews only (outputs, streams and recordings are never affected) */
	int thumbnailFps = 20;              /* input bar + monitor wall tiles; 0 = every frame */
	bool pauseHiddenPreviews = true;    /* minimised / hidden windows */
	bool pauseCoveredPreviews = true;   /* screens covered by another app's fullscreen window (Windows) */
	bool pauseAllWhileFullscreen = false; /* every preview while a fullscreen app/game is in front */

	/* OBS's own audio devices (Desktop Audio, Mic/Aux): see GlobalAudio::Mode */
	int obsGlobalAudio = 0;

	static OpenMixSettings &get();
	void load();
	void save() const;
};
