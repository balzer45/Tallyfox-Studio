/*
 * Tallyfox Studio - a live production switcher for OBS Studio
 * Copyright (C) 2026
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 */
#include <obs-module.h>
#include <cstring>
#include <obs-frontend-api.h>
#include <obs.hpp>

#include <QMainWindow>
#include <QPointer>
#include <QTimer>
#include <QFileInfo>
#include <QFile>
#include <QDir>

#include "plugin-support.h"
#include "undo.hpp"
#include "engine.hpp"
#include "bus-sends.hpp"
#include "functions.hpp"
#include "outputs.hpp"
#include "calls.hpp"
#include "replay.hpp"
#include "motion.hpp"
#include "jingles.hpp"
#include "triggers.hpp"
#include "shortcuts.hpp"
#include "api-server.hpp"
#include "settings.hpp"
#include "ui/text-scale.hpp"
#include "ui/main-window.hpp"
#include "ndi-setup.hpp"
#include <QApplication>
#include "ui/dialogs.hpp"
#include "ui/monitor-window.hpp"
#include "global-audio.hpp"
#include "audio-monitor.hpp"
#include "playlist.hpp"
#include "updater.hpp"
#include "whip-sender.hpp"
#include "program-source.hpp"
#include "mix-source.hpp"
#include "input-delay.hpp"
#include "ducking.hpp"
#include "production-clock.hpp"
#include "midi.hpp"
#include "title-source.hpp"
#include "data-sources.hpp"
#include "tsl-output.hpp"
#include "ptz.hpp"
#include "device-watch.hpp"

OBS_DECLARE_MODULE()
OBS_MODULE_USE_DEFAULT_LOCALE(PLUGIN_NAME, "en-US")

MODULE_EXPORT const char *obs_module_description(void)
{
	return "Tallyfox Studio: live production switcher (inputs with layers, overlay channels, "
	       "T-bar transitions, triggers, unlimited SDI/NDI outputs, Companion-compatible API).";
}

static QPointer<OpenMixWindow> g_window;
static QTimer *g_autosave = nullptr;

/* autosave: any Tallyfox change schedules an OBS project save */
static void scheduleSave()
{
	if (g_autosave && ENGINE->isInitialized())
		g_autosave->start();
}
static bool g_loadedFromCollection = false;
static bool g_exiting = false;

static void showWindow()
{
	if (g_exiting)
		return;
	if (!ENGINE->isInitialized())
		ENGINE->initialize();
	if (!g_window) {
		TextScale::install(); /* Tallyfox's windows: text grows when there's room */
		/* top-level window (no parent) so it gets its own taskbar/dock entry */
		g_window = new OpenMixWindow(nullptr);
		const QByteArray &geo = OpenMixSettings::get().windowGeometry;
		if (!geo.isEmpty())
			g_window->restoreGeometry(geo);
	}
	g_window->show();
	g_window->raise();
	g_window->activateWindow();
	if (OpenMixSettings::get().hideObsWindow) {
		auto *main = static_cast<QMainWindow *>(obs_frontend_get_main_window());
		/* run OBS in the background: hide its window entirely (no taskbar
		 * button, its preview stops drawing); closing Tallyfox quits OBS */
		if (main && main->isVisible())
			main->hide();
	}
}

static void saveCallback(obs_data_t *save_data, bool saving, void *)
{
	if (saving) {
		if (!ENGINE->isInitialized())
			return;
		OBSDataAutoRelease d = obs_data_create();
		ENGINE->save(d);
		OUTPUTS->save(d);
		TRIGGERS->save(d);
		DATASOURCES->save(d);
		TSL->save(d);
		PTZ->save(d);
		SHORTCUTS->save(d);
		SHORTCUTS->saveObsHotkeys(d);
		MIDI->save(d);
		PRODCLOCK->save(d);
		API_SERVER->save(d);
		obs_data_set_obj(save_data, "openmix", d);
		return;
	}

	/* loading a scene collection */
	Undo::Pause noUndo;
	OBSDataAutoRelease d = save_data ? obs_data_get_obj(save_data, "openmix") : nullptr;
	ENGINE->initialize();
	ENGINE->load(d);
	if (d) {
		OUTPUTS->load(d);
		TRIGGERS->load(d);
		DATASOURCES->load(d);
		TSL->load(d);
		PTZ->load(d);
	}
	MIXES->resolveAll(); /* each Mix input shows its saved Program */
	SHORTCUTS->load(d);
	if (d)
		SHORTCUTS->loadObsHotkeys(d);
	PRODCLOCK->load(d);
	MIDI->load(d); /* also opens the MIDI controllers picked in Settings */
	OBSDataAutoRelease empty = obs_data_create();
	API_SERVER->load(d ? d.Get() : empty.Get());
	g_loadedFromCollection = true;
}

/* Nothing is heard locally until something is picked in Tallyfox's
 * headphones: turn off OBS's own audio monitoring on every source, which OBS
 * otherwise restores from the scene collection. */
static void monitoringOff(obs_source_t *src)
{
	if (!src || !(obs_source_get_output_flags(src) & OBS_SOURCE_AUDIO))
		return;
	const char *name = obs_source_get_name(src);
	if (obs_source_get_monitoring_type(src) != OBS_MONITORING_TYPE_NONE) {
		obs_source_set_monitoring_type(src, OBS_MONITORING_TYPE_NONE);
		blog(LOG_INFO, "[tallyfox] Turned off OBS audio monitoring on '%s' (startup)", name);
	}
	if (strcmp(obs_source_get_unversioned_id(src), "browser_source") == 0) {
		OBSDataAutoRelease st = obs_source_get_settings(src);
		if (!obs_data_get_bool(st, "reroute_audio"))
			blog(LOG_INFO,
			     "[tallyfox] Browser source '%s' plays its sound straight to the computer "
			     "(\"Control audio via OBS\" is off)",
			     name);
	}
}

static void monitoringOffOnLoad()
{
	/* OBS's own sources, then Tallyfox's inputs (private, so not enumerated) */
	obs_enum_sources(
		[](void *, obs_source_t *src) {
			monitoringOff(src);
			return true;
		},
		nullptr);
	for (int i = 0; i < ENGINE->inputCount(); i++)
		if (auto *in = ENGINE->inputAt(i))
			monitoringOff(in->source);
}

static void afterCollectionLoaded()
{
	/* NDI inputs without DistroAV: offer to install it (once OBS has settled) */
	QTimer::singleShot(4000, qApp, []() { NdiSetup::checkCollection(); });
	Calls::startWatchdog();
	GlobalAudio::start();
	/* a camera plugged into another port since last time */
	DeviceWatch::checkSoon(3000);
	if (!ENGINE->isInitialized()) {
		/* brand-new scene collection: OBS did not call our load callback */
		ENGINE->initialize();
		ENGINE->load(nullptr);
		SHORTCUTS->load(nullptr);
		OBSDataAutoRelease empty = obs_data_create();
		API_SERVER->load(empty);
	}
	monitoringOffOnLoad();
	if (OpenMixSettings::get().takeOverProgram) {
		/* the frontend restores its own current scene right after loading,
		 * so take over on the next event-loop pass */
		QTimer::singleShot(0, []() {
			if (ENGINE->isInitialized())
				ENGINE->takeOverProgram();
		});
	}
	/* monitor walls and headphones from last time */
	MONITORS->restore();
	Undo::clear(); /* a project just opened: nothing to undo yet */
}

static void frontendEvent(enum obs_frontend_event event, void *)
{
	switch (event) {
	case OBS_FRONTEND_EVENT_FINISHED_LOADING:
		DeviceWatch::start();
		afterCollectionLoaded();
		OpenMixWindow::connectUpdatePrompts();
		UPDATER->startup();
		TRIGGERS->onStartup();
		if (OpenMixSettings::get().openOnStartup)
			QTimer::singleShot(0, []() { showWindow(); });
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CHANGED:
		afterCollectionLoaded();
		break;
	case OBS_FRONTEND_EVENT_SCENE_COLLECTION_CLEANUP:
		if (g_autosave)
			g_autosave->stop();
		MONITORS->collectionCleanup();
		Calls::stopWatchdog();
		Motion::shutdown();
		OUTPUTS->shutdown();
		TRIGGERS->clear();
		DATASOURCES->clear();
		TSL->clear();
		PTZ->clear();
		ENGINE->shutdown();
		break;
	case OBS_FRONTEND_EVENT_EXIT:
		g_exiting = true;
		UPDATER->onObsExit(); /* installs a downloaded update */
		DeviceWatch::stop();
		if (g_autosave)
			g_autosave->stop();
		MONITORS->closeAll();
		if (g_window) {
			OpenMixSettings::get().windowGeometry = g_window->saveGeometry();
			OpenMixSettings::get().save();
			delete g_window;
		}
		TextScale::uninstall();
		API_SERVER->stop();
		Calls::stopWatchdog();
		Motion::shutdown();
		OUTPUTS->shutdown();
		TRIGGERS->clear();
		DATASOURCES->clear();
		TSL->clear();
		PTZ->clear();
		SHORTCUTS->unregisterObsHotkeys();
		MIDI->shutdown();
		ProductionClock::destroyInstance();
		ENGINE->shutdown();
		Undo::shutdown();
		break;
	case OBS_FRONTEND_EVENT_STREAMING_STARTED:
	case OBS_FRONTEND_EVENT_STREAMING_STOPPED:
	case OBS_FRONTEND_EVENT_RECORDING_STARTED:
	case OBS_FRONTEND_EVENT_RECORDING_STOPPED:
		if (event == OBS_FRONTEND_EVENT_RECORDING_STARTED || event == OBS_FRONTEND_EVENT_RECORDING_STOPPED)
			OUTPUTS->obsRecordingEvent(event == OBS_FRONTEND_EVENT_RECORDING_STARTED);
		TRIGGERS->onFrontendEvent(event);
		if (g_window)
			g_window->refreshStatus();
		break;
	case OBS_FRONTEND_EVENT_VIRTUALCAM_STARTED:
	case OBS_FRONTEND_EVENT_VIRTUALCAM_STOPPED:
		if (g_window)
			g_window->refreshStatus();
		break;
	default:
		break;
	}
}

/* lets OBS Lua/Python scripts drive Tallyfox:
 *   local cd = calldata_create()
 *   calldata_set_string(cd, "function", "Cut")
 *   calldata_set_string(cd, "input", "2")
 *   proc_handler_call(obs_get_proc_handler(), "openmix_function", cd)
 */
static void procFunction(void *, calldata_t *cd)
{
	FunctionCall c;
	const char *s;
	if (calldata_get_string(cd, "function", &s) && s)
		c.name = QString::fromUtf8(s);
	if (calldata_get_string(cd, "input", &s) && s)
		c.input = QString::fromUtf8(s);
	if (calldata_get_string(cd, "value", &s) && s)
		c.value = QString::fromUtf8(s);
	if (calldata_get_string(cd, "duration", &s) && s)
		c.duration = QString::fromUtf8(s);
	/* scripts run on the UI thread in OBS; be safe if not */
	QMetaObject::invokeMethod(
		ENGINE, [c]() { FUNCTIONS.execute(c, CallOrigin::Local); }, Qt::AutoConnection);
	calldata_set_bool(cd, "queued", true);
}

/* Settings from before the rename to Tallyfox live in .../plugin_config/openmix-studio:
 * copy them over once, the first time Tallyfox starts without its own. */
static void migrateOldConfig()
{
	char *cfg = obs_module_config_path("");
	if (!cfg)
		return;
	QDir newDir(QString::fromUtf8(cfg));
	bfree(cfg);
	/* cleanPath: the new folder may not exist yet, so ".." cannot go through it */
	QDir oldDir(QDir::cleanPath(newDir.absolutePath() + QStringLiteral("/../openmix-studio")));
	if (!oldDir.exists() || newDir.exists(QStringLiteral("settings.json")))
		return;
	newDir.mkpath(QStringLiteral("."));
	int copied = 0;
	for (const QFileInfo &fi : oldDir.entryInfoList(QDir::Files))
		if (!newDir.exists(fi.fileName()) && QFile::copy(fi.absoluteFilePath(), newDir.absoluteFilePath(fi.fileName())))
			copied++;
	if (copied)
		obs_log(LOG_INFO, "Copied %d settings file(s) from the OpenMix Studio settings folder", copied);
}

bool obs_module_load(void)
{
	/* the same plugin under its old name: running both would fight over the same
	 * scene collection data, scenes and API ports */
	if (obs_get_module("openmix-studio")) {
		obs_log(LOG_ERROR, "OpenMix Studio (the old name of this plugin) is also installed. Not loading "
				   "Tallyfox Studio: delete the 'openmix-studio' plugin and restart OBS.");
		return false;
	}
	migrateOldConfig();
	AudioMonitor::registerSourceType();
	registerTallyfoxWhipOutput();
	ProgramSource::registerType();
	Mixes::registerSource();
	BusSends::registerSource();
	TitleSource::registerSource();
	InputDelay::registerType();
	Ducking::registerType();
	InputTrim::registerType();
	obs_log(LOG_INFO, "Tallyfox Studio loaded (version %s)", PLUGIN_VERSION);
	OpenMixSettings::get().load();

	/* instantiate singletons on the UI thread */
	ENGINE;
	OUTPUTS;
	TRIGGERS;
	AUDIOMON;
	PLAYLISTS;
	(void)FUNCTIONS;
	API_SERVER;
	Calls::startWatchdog();
	Replay::init();
	Jingles::init();
	Motion::init();

	g_autosave = new QTimer();
	g_autosave->setSingleShot(true);
	g_autosave->setInterval(2000);
	QObject::connect(g_autosave, &QTimer::timeout, []() {
		if (ENGINE->isInitialized() && !g_exiting)
			obs_frontend_save();
	});
	QObject::connect(ENGINE, &OpenMixEngine::inputsChanged, scheduleSave);
	QObject::connect(ENGINE, &OpenMixEngine::inputUpdated, scheduleSave);
	QObject::connect(ENGINE, &OpenMixEngine::transitionSettingsChanged, scheduleSave);
	QObject::connect(ENGINE, &OpenMixEngine::transitionStarted, scheduleSave);
	QObject::connect(ENGINE, &OpenMixEngine::overlayChanged, scheduleSave);
	QObject::connect(TRIGGERS, &TriggerManager::triggersChanged, scheduleSave);
	QObject::connect(OUTPUTS, &ExternalOutputManager::outputsChanged, scheduleSave);
	QObject::connect(SHORTCUTS, &ShortcutManager::changed, scheduleSave);
	/* a listened-to input may have been removed or rebuilt */
	QObject::connect(ENGINE, &OpenMixEngine::inputsChanged, AUDIOMON, &AudioMonitor::reapply);
	QObject::connect(ENGINE, &OpenMixEngine::inputUpdated, AUDIOMON, &AudioMonitor::reapply);
	/* List inputs */
	QObject::connect(ENGINE, &OpenMixEngine::inputsChanged, PLAYLISTS, &Playlists::sync);
	QObject::connect(ENGINE, &OpenMixEngine::stateLoaded, PLAYLISTS, &Playlists::sync);
	QObject::connect(ENGINE, &OpenMixEngine::inputDuplicated, PLAYLISTS, [](const QString &, const QString &) {
		PLAYLISTS->sync();
	});
	QObject::connect(ENGINE, &OpenMixEngine::mediaEnded, PLAYLISTS, &Playlists::mediaEnded);

	GlobalAudio::watchBuffering(); /* notices OBS's audio buffering growing (sound late) */
	obs_frontend_add_tools_menu_item("Tallyfox Studio", [](void *) { showWindow(); }, nullptr);
	obs_frontend_add_event_callback(frontendEvent, nullptr);
	obs_frontend_add_save_callback(saveCallback, nullptr);
	SHORTCUTS->registerObsHotkeys();

	proc_handler_add(obs_get_proc_handler(),
			 "void openmix_function(in string function, in string input, in string value, "
			 "in string duration, out bool queued)",
			 procFunction, nullptr);
	return true;
}

void obs_module_unload(void)
{
	obs_frontend_remove_event_callback(frontendEvent, nullptr);
	obs_frontend_remove_save_callback(saveCallback, nullptr);
	if (g_window)
		delete g_window;
	delete g_autosave;
	g_autosave = nullptr;
	releaseNdiBrowser();
	MonitorManager::destroyInstance();
	GlobalAudio::stop();
	GlobalAudio::unwatchBuffering();
	AudioMonitor::destroyInstance();
	Playlists::destroyInstance();
	ApiServer::destroyInstance();
	TriggerManager::destroyInstance();
	DataSourceManager::destroyInstance();
	TslOutput::destroyInstance();
	Ptz::destroyInstance();
	Mixes::destroyInstance();
	ExternalOutputManager::destroyInstance();
	ShortcutManager::destroyInstance();
	MidiManager::destroyInstance();
	OpenMixEngine::destroyInstance();
	obs_log(LOG_INFO, "Tallyfox Studio unloaded");
}
