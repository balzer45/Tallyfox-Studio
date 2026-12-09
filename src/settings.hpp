/*
 * OpenMix Studio - application-wide settings (not tied to a scene collection)
 */
#pragma once

#include <QByteArray>
#include <QString>

struct OpenMixSettings {
	bool openOnStartup = true;    /* show the switcher when OBS starts */
	bool takeOverProgram = true;  /* make OBS program = OpenMix output on load */
	bool hideObsWindow = false;   /* minimise the OBS window when OpenMix opens */
	QByteArray windowGeometry;

	static OpenMixSettings &get();
	void load();
	void save() const;
};
