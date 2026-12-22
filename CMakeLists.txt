cmake_minimum_required(VERSION 3.28...3.30)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/common/bootstrap.cmake" NO_POLICY_SCOPE)

project(${_name} VERSION ${_version})

option(ENABLE_FRONTEND_API "Use obs-frontend-api for UI functionality" ON)
option(ENABLE_QT "Use Qt functionality" ON)

include(compilerconfig)
include(defaults)
include(helpers)

add_library(${CMAKE_PROJECT_NAME} MODULE)

find_package(libobs REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::libobs)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ${CMAKE_DL_LIBS})

find_package(obs-frontend-api REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE OBS::obs-frontend-api)

find_package(Qt6 COMPONENTS Widgets Core Gui REQUIRED)
target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::Core Qt6::Widgets Qt6::Gui)
target_compile_options(
  ${CMAKE_PROJECT_NAME}
  PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
)
set_target_properties(${CMAKE_PROJECT_NAME} PROPERTIES AUTOMOC ON AUTOUIC ON AUTORCC ON)

if(WIN32)
  # winmm: MIDI controllers (midi.cpp)
  # ole32: the display output's sound (WASAPI, device-audio.cpp)
  # cfgmgr32: cameras being plugged in and out (device-watch.cpp)
  target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE ws2_32 winmm ole32 cfgmgr32)
  # keep <windows.h> from defining min/max macros (they break std::min / std::max)
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE NOMINMAX)
endif()

if(OS_LINUX)
  # obs-nix-platform.h for the native display surface
  target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE ENABLE_X11)
  # xcb: see another program's fullscreen window on X11 (pause covered previews)
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(OPENMIX_XCB QUIET IMPORTED_TARGET xcb)
  endif()
  if(OPENMIX_XCB_FOUND)
    target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE PkgConfig::OPENMIX_XCB)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE OPENMIX_HAVE_XCB)
  endif()
  # Wayland: OBS draws into a window's wl_surface, which only Qt's native interface (a private
  # Qt header, as in OBS itself) hands out. Ubuntu: qt6-base-private-dev; Arch: part of qt6-base.
  find_package(Qt6 QUIET COMPONENTS GuiPrivate)
  if(TARGET Qt6::GuiPrivate)
    target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE Qt6::GuiPrivate)
    target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE ENABLE_WAYLAND OPENMIX_HAVE_WAYLAND)
    message(STATUS "Tallyfox: Wayland support on")
  else()
    message(WARNING "Tallyfox: Qt6 GuiPrivate not found - no pictures under Wayland (install qt6-base-private-dev)")
  endif()
endif()

if(APPLE)
  # CGWindowList: see another program's fullscreen window (pause covered previews)
  # CoreMIDI: MIDI controllers (midi.cpp)
  # AudioToolbox: the display output's sound (device-audio.cpp); CoreGraphics also sets its screen format
  target_link_libraries(
    ${CMAKE_PROJECT_NAME}
    PRIVATE "$<LINK_LIBRARY:FRAMEWORK,CoreGraphics>"
            "$<LINK_LIBRARY:FRAMEWORK,CoreFoundation>"
            "$<LINK_LIBRARY:FRAMEWORK,CoreMIDI>"
            "$<LINK_LIBRARY:FRAMEWORK,AudioToolbox>"
  )
endif()

target_sources(
  ${CMAKE_PROJECT_NAME}
  PRIVATE
    src/plugin-main.cpp
    src/engine.cpp
    src/bus-sends.cpp
    src/calls.cpp
    src/debug-log.cpp
    src/calls.hpp
    src/engine.hpp
    src/functions.cpp
    src/functions.hpp
    src/outputs.cpp
    src/outputs.hpp
    src/audio-monitor.cpp
    src/audio-monitor.hpp
    src/device-audio.cpp
    src/device-watch.cpp
    src/vmix-import.cpp
    src/vmix-export.cpp
    src/device-audio.hpp
    src/global-audio.cpp
    src/global-audio.hpp
    src/input-audio-tap.cpp
    src/input-audio-tap.hpp
    src/projects.cpp
    src/projects.hpp
    src/video-settings.cpp
    src/video-settings.hpp
    src/zip-store.cpp
    src/zip-store.hpp
    src/updater.cpp
    src/updater.hpp
    src/media-files.cpp
    src/media-files.hpp
    src/auto-gain.cpp
    src/ducking.cpp
    src/input-trim.cpp
    src/production-clock.cpp
    src/midi.cpp
    src/auto-gain.hpp
    src/input-props.cpp
    src/playlist.cpp
    src/ndi-setup.cpp
    src/ndi-setup.hpp
    src/ui/list-editor.cpp
    src/input-props.hpp
    src/triggers.cpp
    src/triggers.hpp
    src/shortcuts.cpp
    src/shortcuts.hpp
    src/api-server.cpp
    src/api-server.hpp
    src/whip-sender.cpp
    src/program-source.cpp
    src/activity-log.cpp
    src/activity-log.hpp
    src/input-delay.cpp
    src/title-doc.cpp
    src/data-sources.cpp
    src/data-sources.hpp
    src/inflate.cpp
    src/tsl-output.cpp
    src/tsl-output.hpp
    src/ui/tsl-dialog.cpp
    src/ui/tsl-dialog.hpp
    src/ptz.cpp
    src/ptz.hpp
    src/ui/ptz-dialog.cpp
    src/ui/ptz-dialog.hpp
    src/audio-tools.cpp
    src/audio-tools.hpp
    src/ui/audio-tools-dialog.cpp
    src/ui/audio-tools-dialog.hpp
    src/mix-source.cpp
    src/mix-source.hpp
    src/ui/mix-window.cpp
    src/ui/mix-window.hpp
    src/inflate.hpp
    src/ui/data-sources-dialog.cpp
    src/ui/data-sources-dialog.hpp
    src/title-doc.hpp
    src/title-source.cpp
    src/title-source.hpp
    src/ui/title-studio.cpp
    src/ui/title-studio.hpp
    src/input-delay.hpp
    src/program-source.hpp
    src/whip-sender.hpp
    src/web-controller.hpp
    src/settings.cpp
    src/settings.hpp
    src/ui/obs-display.cpp
    src/ui/obs-display.hpp
    src/ui/main-window.cpp
    src/ui/text-scale.cpp
    src/ui/qr-code.cpp
    src/ui/jingle-pad.cpp
    src/replay.cpp
    src/motion.cpp
    src/undo.cpp
    src/scoreboard.cpp
    src/jingles.cpp
    src/thirdparty/qrcodegen.cpp
    src/ui/screen-cover.cpp
    src/ui/screen-mode.cpp
    src/ui/click-guard.cpp
    src/ui/settings-gear.cpp
    src/ui/prod-clock-window.cpp
    src/ui/click-guard.hpp
    src/ui/screen-cover.hpp
    src/ui/screen-mode.hpp
    src/ui/main-window.hpp
    src/ui/dialogs.cpp
    src/ui/dialogs.hpp
    src/ui/monitor-window.cpp
    src/ui/monitor-window.hpp
    src/ui/flow-layout.hpp
    src/ui/box-canvas.cpp
    src/ui/box-canvas.hpp
    src/web-thumbs.cpp
    src/web-thumbs.hpp
)

# the web controller's pages (src/web/*.html) are compiled in as byte arrays, so they can be
# edited as plain HTML (and no compiler's string-literal limit applies)
set(TALLYFOX_WEB_PAGES controller tally)
set(_web_cpp "${CMAKE_CURRENT_BINARY_DIR}/web-pages.cpp")
set(_web_src "// generated from src/web/*.html by CMakeLists.txt - do not edit\n#include <cstddef>\n")
foreach(_page IN LISTS TALLYFOX_WEB_PAGES)
  set(_file "${CMAKE_CURRENT_SOURCE_DIR}/src/web/${_page}.html")
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${_file}")
  file(READ "${_file}" _hex HEX)
  string(LENGTH "${_hex}" _len)
  math(EXPR _len "${_len} / 2")
  string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," _bytes "${_hex}")
  string(APPEND _web_src "extern const unsigned char kWebPage_${_page}[] = {${_bytes}0x00};\n")
  string(APPEND _web_src "extern const size_t kWebPage_${_page}_size = ${_len};\n")
endforeach()
file(CONFIGURE OUTPUT "${_web_cpp}" CONTENT "${_web_src}" @ONLY)
target_sources(${CMAKE_PROJECT_NAME} PRIVATE "${_web_cpp}")

target_link_libraries(${CMAKE_PROJECT_NAME} PRIVATE plugin-support)
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE src)

set_target_properties_plugin(${CMAKE_PROJECT_NAME} PROPERTIES OUTPUT_NAME ${_name})

# tallyfox-boot: a small second plugin that OBS loads just before tallyfox-studio (plugins load in
# name order). It installs a downloaded update with a progress window while OBS starts. A copy
# travels inside tallyfox-studio's data (boot/), and Tallyfox puts it next to itself in the plugins
# folder; system packages (.deb, pacman) install it directly.
add_library(tallyfox-boot MODULE src/boot/tallyfox-boot.cpp)
target_link_libraries(tallyfox-boot PRIVATE OBS::libobs Qt6::Core Qt6::Widgets Qt6::Gui)
set_target_properties(tallyfox-boot PROPERTIES PREFIX "")
target_compile_options(
  tallyfox-boot
  PRIVATE $<$<C_COMPILER_ID:Clang,AppleClang>:-Wno-quoted-include-in-framework-header -Wno-comma>
)
add_dependencies(${CMAKE_PROJECT_NAME} tallyfox-boot)
if(WIN32)
  target_compile_definitions(tallyfox-boot PRIVATE NOMINMAX)
  install(FILES "$<TARGET_FILE:tallyfox-boot>" DESTINATION "${CMAKE_PROJECT_NAME}/data/boot")
elseif(APPLE)
  set_target_properties(tallyfox-boot PROPERTIES SUFFIX "" XCODE_ATTRIBUTE_PRODUCT_NAME tallyfox-boot)
  add_custom_command(
    TARGET ${CMAKE_PROJECT_NAME}
    POST_BUILD
    COMMAND "${CMAKE_COMMAND}" -E make_directory "$<TARGET_BUNDLE_CONTENT_DIR:${CMAKE_PROJECT_NAME}>/Resources/boot"
    COMMAND
      "${CMAKE_COMMAND}" -E copy "$<TARGET_FILE:tallyfox-boot>"
      "$<TARGET_BUNDLE_CONTENT_DIR:${CMAKE_PROJECT_NAME}>/Resources/boot/tallyfox-boot"
    COMMENT "Put tallyfox-boot into the plugin bundle"
    VERBATIM
  )
else()
  install(TARGETS tallyfox-boot LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/obs-modules/plugins)
  install(TARGETS tallyfox-boot LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}/obs-plugins)
  foreach(data_root IN ITEMS obs-modules/plugins obs-plugins)
    install(
      FILES "$<TARGET_FILE:tallyfox-boot>"
      DESTINATION ${CMAKE_INSTALL_DATAROOTDIR}/obs/${data_root}/${CMAKE_PROJECT_NAME}/boot
    )
  endforeach()
endif()
