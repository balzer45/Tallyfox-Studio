#include "settings.hpp"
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
	obs_data_set_default_int(d, "thumbnail_fps", 20);
	obs_data_set_default_bool(d, "pause_hidden_previews", true);
	obs_data_set_default_bool(d, "pause_covered_previews", true);
	thumbnailFps = (int)obs_data_get_int(d, "thumbnail_fps");
	pauseHiddenPreviews = obs_data_get_bool(d, "pause_hidden_previews");
	pauseCoveredPreviews = obs_data_get_bool(d, "pause_covered_previews");
	pauseAllWhileFullscreen = obs_data_get_bool(d, "pause_all_while_fullscreen");
	obsGlobalAudio = (int)obs_data_get_int(d, "obs_global_audio");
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
	obs_data_set_int(d, "thumbnail_fps", thumbnailFps);
	obs_data_set_bool(d, "pause_hidden_previews", pauseHiddenPreviews);
	obs_data_set_bool(d, "pause_covered_previews", pauseCoveredPreviews);
	obs_data_set_bool(d, "pause_all_while_fullscreen", pauseAllWhileFullscreen);
	obs_data_set_int(d, "obs_global_audio", obsGlobalAudio);
	obs_data_save_json_safe(d, path, "tmp", "bak");
	bfree(path);
}
