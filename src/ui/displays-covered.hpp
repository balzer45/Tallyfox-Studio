/*
 * Tallyfox Studio - can Tallyfox see another program's fullscreen window on this system?
 * Windows and macOS: yes. Linux: on X11 (when built with xcb), not on Wayland.
 */
#pragma once

#if !defined(_WIN32) && !defined(__APPLE__)
#include <obs-nix-platform.h>
#endif

inline bool coveredScreenSupported()
{
#if defined(_WIN32) || defined(__APPLE__)
	return true;
#elif defined(OPENMIX_HAVE_XCB)
	return obs_get_nix_platform() == OBS_NIX_PLATFORM_X11_EGL;
#else
	return false;
#endif
}
