#include "settings.hpp"
#include <algorithm>
#include <obs-module.h>
#include <util/platform.h>
#include <obs.hpp>

OpenMixSettings &OpenMixSettings::get()
{
	static OpenMixSettings s;
	return s;
}

void OpenMixSettings::load()
{
	char *path = obs_module_config_path("settings.json");
	if (!path)
		return;
	OBSDataAutoRelease d = obs_data_create_from_json_file_safe(path, "bak");
	bfree(path);
	if (!d)
		return;
	obs_data_set_default_bool(d, "open_on_startup", true);
	obs_data_set_default_bool(d, "take_over_program", true);
	openOnStartup = obs_data_get_bool(d, "open_on_startup");
	takeOverProgram = obs_data_get_bool(d, "take_over_program");
	hideObsWindow = obs_data_get_bool(d, "hide_obs_window");
	windowGeometry = QByteArray::fromBase64(obs_data_get_string(d, "geometry"));
	mainSplitter = QByteArray::fromBase64(obs_data_get_string(d, "main_splitter"));
	mixerPoppedOut = obs_data_get_bool(d, "mixer_popped_out");
	mixerWindowGeometry = QByteArray::fromBase64(obs_data_get_string(d, "mixer_window_geometry"));
	switcherHidden = QString::fromUtf8(obs_data_get_string(d, "switcher_hidden"));
	obs_data_set_default_int(d, "thumbnail_fps", 20);
	obs_data_set_default_bool(d, "pause_hidden_previews", true);
	obs_data_set_default_bool(d, "pause_covered_previews", true);
	thumbnailFps = (int)obs_data_get_int(d, "thumbnail_fps");
	pauseHiddenPreviews = obs_data_get_bool(d, "pause_hidden_previews");
	pauseCoveredPreviews = obs_data_get_bool(d, "pause_covered_previews");
	pauseAllWhileFullscreen = obs_data_get_bool(d, "pause_all_while_fullscreen");
	obsGlobalAudio = (int)obs_data_get_int(d, "obs_global_audio");
	recentProjects.clear();
	OBSDataArrayAutoRelease recent = obs_data_get_array(d, "recent_projects");
	for (size_t i = 0; i < obs_data_array_count(recent); i++) {
		OBSDataAutoRelease o = obs_data_array_item(recent, i);
		recentProjects << QString::fromUtf8(obs_data_get_string(o, "path"));
	}
	projectFiles.clear();
	OBSDataAutoRelease files = obs_data_get_obj(d, "project_files");
	for (obs_data_item_t *item = obs_data_first(files); item; obs_data_item_next(&item))
		projectFiles.insert(QString::fromUtf8(obs_data_item_get_name(item)),
				    QString::fromUtf8(obs_data_item_get_string(item)));
	lastProjectDir = QString::fromUtf8(obs_data_get_string(d, "last_project_dir"));
	obs_data_set_default_bool(d, "update_check", true);
	obs_data_set_default_bool(d, "update_auto_install", true);
	updateCheck = obs_data_get_bool(d, "update_check");
	updateAutoInstall = obs_data_get_bool(d, "update_auto_install");
	updateSkipVersion = QString::fromUtf8(obs_data_get_string(d, "update_skip_version"));
	lastRunVersion = QString::fromUtf8(obs_data_get_string(d, "last_run_version"));
	ndiDontAsk = obs_data_get_bool(d, "ndi_dont_ask");
	debugMode = obs_data_get_bool(d, "debug_mode");
	if (obs_data_has_user_value(d, "auto_gain_target"))
		autoGainTarget = std::clamp((int)obs_data_get_int(d, "auto_gain_target"), -40, -6);
	if (obs_data_has_user_value(d, "auto_gain_max_boost"))
		autoGainMaxBoost = std::clamp((int)obs_data_get_int(d, "auto_gain_max_boost"), 0, 30);
	if (obs_data_has_user_value(d, "auto_gain_max_cut"))
		autoGainMaxCut = std::clamp((int)obs_data_get_int(d, "auto_gain_max_cut"), 0, 30);
	auto num = [&](const char *name, int &v, int lo, int hi) {
		if (obs_data_has_user_value(d, name))
			v = std::clamp((int)obs_data_get_int(d, name), lo, hi);
	};
	num("duck_amount", duckAmount, 1, 40);
	num("duck_threshold", duckThreshold, -60, -10);
	num("duck_attack_ms", duckAttackMs, 10, 2000);
	num("duck_hold_ms", duckHoldMs, 0, 5000);
	num("duck_release_ms", duckReleaseMs, 50, 5000);
	{
		const QString devs = QString::fromUtf8(obs_data_get_string(d, "midi_devices"));
		midiDevices = devs.isEmpty() ? QStringList() : devs.split('\n');
	}
	obs_data_set_default_bool(d, "midi_feedback", true);
	obs_data_set_default_bool(d, "midi_pickup", true);
	midiFeedback = obs_data_get_bool(d, "midi_feedback");
	midiPickup = obs_data_get_bool(d, "midi_pickup");
}

void OpenMixSettings::save() const
{
	char *dir = obs_module_config_path("");
	if (dir) {
		os_mkdirs(dir);
		bfree(dir);
	}
	char *path = obs_module_config_path("settings.json");
	if (!path)
		return;
	OBSDataAutoRelease d = obs_data_create();
	obs_data_set_bool(d, "open_on_startup", openOnStartup);
	obs_data_set_bool(d, "take_over_program", takeOverProgram);
	obs_data_set_bool(d, "hide_obs_window", hideObsWindow);
	obs_data_set_string(d, "geometry", windowGeometry.toBase64().constData());
	obs_data_set_string(d, "main_splitter", mainSplitter.toBase64().constData());
	obs_data_set_bool(d, "mixer_popped_out", mixerPoppedOut);
	obs_data_set_string(d, "mixer_window_geometry", mixerWindowGeometry.toBase64().constData());
	obs_data_set_string(d, "switcher_hidden", switcherHidden.toUtf8().constData());
	obs_data_set_int(d, "thumbnail_fps", thumbnailFps);
	obs_data_set_bool(d, "pause_hidden_previews", pauseHiddenPreviews);
	obs_data_set_bool(d, "pause_covered_previews", pauseCoveredPreviews);
	obs_data_set_bool(d, "pause_all_while_fullscreen", pauseAllWhileFullscreen);
	obs_data_set_int(d, "obs_global_audio", obsGlobalAudio);
	OBSDataArrayAutoRelease recent = obs_data_array_create();
	for (const QString &r : recentProjects) {
		OBSDataAutoRelease o = obs_data_create();
		obs_data_set_string(o, "path", r.toUtf8().constData());
		obs_data_array_push_back(recent, o);
	}
	obs_data_set_array(d, "recent_projects", recent);
	OBSDataAutoRelease files = obs_data_create();
	for (auto it = projectFiles.begin(); it != projectFiles.end(); ++it)
		obs_data_set_string(files, it.key().toUtf8().constData(), it.value().toUtf8().constData());
	obs_data_set_obj(d, "project_files", files);
	obs_data_set_string(d, "last_project_dir", lastProjectDir.toUtf8().constData());
	obs_data_set_bool(d, "update_check", updateCheck);
	obs_data_set_bool(d, "update_auto_install", updateAutoInstall);
	obs_data_set_string(d, "update_skip_version", updateSkipVersion.toUtf8().constData());
	obs_data_set_string(d, "last_run_version", lastRunVersion.toUtf8().constData());
	obs_data_set_bool(d, "ndi_dont_ask", ndiDontAsk);
	obs_data_set_bool(d, "debug_mode", debugMode);
	obs_data_set_int(d, "auto_gain_target", autoGainTarget);
	obs_data_set_int(d, "auto_gain_max_boost", autoGainMaxBoost);
	obs_data_set_int(d, "auto_gain_max_cut", autoGainMaxCut);
	obs_data_set_int(d, "duck_amount", duckAmount);
	obs_data_set_int(d, "duck_threshold", duckThreshold);
	obs_data_set_int(d, "duck_attack_ms", duckAttackMs);
	obs_data_set_int(d, "duck_hold_ms", duckHoldMs);
	obs_data_set_int(d, "duck_release_ms", duckReleaseMs);
	obs_data_set_string(d, "midi_devices", midiDevices.join('\n').toUtf8().constData());
	obs_data_set_bool(d, "midi_feedback", midiFeedback);
	obs_data_set_bool(d, "midi_pickup", midiPickup);
	obs_data_save_json_safe(d, path, "tmp", "bak");
	bfree(path);
}
