# OpenMix Studio

A vMix-style live production switcher built on top of OBS Studio (macOS first,
also builds for Windows and Linux).

OpenMix runs inside OBS as a plugin and opens its own full-screen switcher window,
so you work in a vMix-style layout: Preview on the left, Output on the right,
transitions and the T-bar in the middle, input thumbnails along the bottom and an
audio mixer on the right. OBS handles the parts it already does well: capture,
the GPU compositor, encoding, streaming and recording, NDI (through DistroAV) and
Blackmagic SDI.

```
┌──────────── PREVIEW ────────────┐ Quick Play ┌──────────── OUTPUT ─────────────┐
│                                 │    CUT     │                                 │
│                                 │ Fade  ▾ ms │                                 │
│                                 │ Merge ▾ ms │                                 │
│                                 │ Slide ▾ ms │ T                               │
│                                 │ Wipe  ▾ ms │ |                               │
│                                 │    FTB     │ |                               │
└─────────────────────────────────┘            └─────────────────────────────────┘
 OVERLAY [ 1: Lower Third ][ 2: Logo ][ 3 ][ 4 ][All Off]
 ┌1 Camera 1┐┌2 Camera 2┐┌3 NDI Guest┐┌4 Lower 3rd┐ …            │ MASTER │ mixer │
 │▒▒▒▒▒▒▒▒▒▒││▒▒▒▒▒▒▒▒▒▒││▒▒▒▒▒▒▒▒▒▒▒││▒▒▒▒▒▒▒▒▒▒▒│              │  ▮▮    │ ▮ ▮ ▮ │
 │✕ QuickPlay Cut Loop Audio  Overlay 1 2 3 4 │                   │        │       │
 [Add Input] [Record] [External] [Stream] [Virtual Cam] [Multiview] [Triggers] … FPS  12:00:00
```

## Features

| vMix concept | OpenMix |
|---|---|
| Inputs with live thumbnails and tally (green = preview, red = live, orange = overlay) | ✅ Click = preview, double-click = settings, right-click = full menu |
| **NDI inputs** | ✅ Via the DistroAV plugin. The Add Input dialog lists NDI sources on the network |
| SDI/HDMI capture | ✅ Blackmagic DeckLink, UVC/USB cameras, capture cards |
| Video, image, slideshow, playlist, browser, colour, title/text, SRT/RTMP/RTSP stream inputs, desktop/window/audio capture | ✅ Plus any other OBS source type through "Other…" |
| **Multi-view layers per input** | ✅ 10 layers per input, each showing another input with position, size, crop and presets (PiP, split, quarter…). Changes apply live |
| Preview / Program, Quick Play, Cut, 4 transition buttons, T-bar | ✅ Effects: Fade, Swipe (Merge), Slide, Luma Wipe, Stinger, Fade-to-colour, Cut, plus any installed OBS transition, each with its own duration |
| **Overlay channels** with their own fade or cut transitions | ✅ 4 by default, configurable up to 8, each with its own effect and duration |
| Fade to Black | ✅ |
| Audio mixer, mute, audio-follows-video / always-on, meters | ✅ |
| **External outputs, unlimited SDI** | ✅ Any number of DeckLink SDI outputs, limited only by the physical ports. **Each output can carry a different feed**: Program, clean Program (no overlays), Overlays only (fill + key for an external keyer), Preview, Multiview, or any single input as an ISO |
| NDI outputs | ✅ Unlimited, same feed choices |
| MultiCorder / ISO recording, SRT out | ✅ "Recorder / Stream" outputs record any feed to a file or send it over SRT, RTMP or UDP |
| Multiview | ✅ Fullscreen on any screen, or as an output feed |
| **Triggers** (OnTransitionIn/Out, OnOverlay, OnCompletion…) | ✅ **WHEN** event **IF** conditions **DO** a sequence of actions with delays, see below |
| Shortcuts | ✅ Shortcut table in the window, plus global OBS hotkeys (and anything OBS can bind) |
| Web Controller | ✅ `http://<computer>:8088/`, works on phones and tablets |
| vMix HTTP API (`/api/?Function=…`) and TCP API (port 8099: `FUNCTION`, `XML`, `TALLY`, `SUBSCRIBE TALLY/ACTS`) | ✅ Same function names and XML layout, so Bitfocus Companion, Stream Deck vMix plugins and vMix tally lights can control OpenMix |
| Scripting | ✅ OBS Lua/Python scripts can call any function through `proc_handler` `openmix_function` |
| Streaming / Recording / Virtual camera | ✅ Uses OBS's own outputs, which carry the OpenMix program |
| Autosave | ✅ Every change is saved into the OBS scene collection |

### Triggers: "just about anything"

A trigger is **WHEN** an event happens (optionally for one input), **IF** all of its
conditions are true, **DO** a list of steps. Each step can wait a number of
milliseconds first, then runs any of the 120+ functions.

* **Events:** input to program, input leaves program, input to preview, overlay in/out
  (any channel or a specific one), media ended, media started, audio above a
  threshold, audio below a threshold (silence detection, with a hold time), every
  N seconds, a time of day, startup, an OBS hotkey (so MIDI controllers and Stream
  Decks work too), streaming or recording started/stopped, Fade to Black on/off, a
  variable changed, or manual (fired from the API or another trigger).
* **Conditions:** program/preview is or isn't an input, input is or isn't on an
  overlay, streaming/recording or not, variable equals or doesn't, time between,
  faded to black or not.
* **Steps:** any function: switch, transition, overlays, layers, audio fades, media
  control, set text, image or URL, set any OBS source setting, enable or disable
  filters, start/stop/route outputs, streaming, recording, replay buffer,
  snapshots, variables, fire another trigger, HTTP webhooks (GET/POST), run a
  program (local only by default), press any OBS hotkey, switch OBS scenes, write
  to the log.
* **Placeholders in values:** `{input}` `{inputnumber}` `{program}` `{preview}` `{time}` `{date}`
  `{var:name}` `$trigger`

Example: *"When Camera 2 goes live and we're not streaming → bring the logo in on
overlay 2 → wait 600 ms → set the lower third to 'Now live: input {program}'."*

## Installing on macOS

1. Install **OBS Studio 31 or newer**.
2. Install **DistroAV** (and the NDI Runtime it asks for) to get NDI input and output:
   https://github.com/DistroAV/DistroAV
3. Install **Blackmagic Desktop Video** for DeckLink / UltraStudio SDI input and output.
4. Install OpenMix (`openmix-studio-<version>-macos-universal.pkg`, built by CI;
   see below), or copy `openmix-studio.plugin` into
   `~/Library/Application Support/obs-studio/plugins/`.
5. Start OBS. The OpenMix window opens automatically; it's also under **Tools → OpenMix Studio**.

> **Video format:** resolution and frame rate come from **OBS Settings → Video**.
> SDI outputs start only when the DeckLink mode's frame rate matches it (for example,
> 1080p29.97 in OBS → "1080p29.97" mode on the card).

## Building

### macOS `.pkg` via GitHub Actions (easiest)

Push this folder to a GitHub repository. The included workflows (based on the
official obs-plugintemplate) build signed-ready packages for **macOS (universal)**,
Windows and Ubuntu on every push. Download them from the run's *Artifacts*. Pushing
a tag like `0.1.0` creates a GitHub Release.

### macOS locally

Requires Xcode 16+ and CMake 3.28+.

```sh
cmake --preset macos
cmake --build --preset macos
# result: build_macos/RelWithDebInfo/openmix-studio.plugin
cp -R build_macos/RelWithDebInfo/openmix-studio.plugin ~/Library/Application\ Support/obs-studio/plugins/
```

The preset downloads the matching OBS sources and prebuilt dependencies listed in
`buildspec.json`.

### Linux (Ubuntu 24.04)

```sh
sudo apt install -t noble-backports libobs-dev obs-studio
sudo apt install qt6-base-dev qt6-base-private-dev cmake build-essential
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
mkdir -p ~/.config/obs-studio/plugins/openmix-studio/bin/64bit
cp build/openmix-studio.so ~/.config/obs-studio/plugins/openmix-studio/bin/64bit/
```

## Remote control

```
http://localhost:8088/                              web controller
http://localhost:8088/api                           XML state (vMix schema)
http://localhost:8088/api/?Function=Cut&Input=2
http://localhost:8088/api/?Function=OverlayInput1In&Input=Lower%20Third
http://localhost:8088/api/?Function=SetLayer&Input=1&Value=1,3
http://localhost:8088/api/?Function=SetOutputSource&Value=2,Camera%203   (SDI out 2 → ISO of Camera 3)
http://localhost:8088/functions                     list of every function
```

TCP (port 8099): `FUNCTION Cut Input=2`, `XML`, `TALLY`, `SUBSCRIBE TALLY`,
`SUBSCRIBE ACTS`, `QUIT`.

In Bitfocus Companion, add the **vMix** module and point it at this computer.

OBS Lua script:

```lua
local cd = calldata_create()
calldata_set_string(cd, "function", "Transition1")
calldata_set_string(cd, "input", "3")
proc_handler_call(obs_get_proc_handler(), "openmix_function", cd)
calldata_destroy(cd)
```

Security: `RunCommand` is refused over the network unless you enable it under
Settings → Web API. Tick "Only accept connections from this computer" if the
switcher is on an untrusted network.

## How it works

```
OBS program ──► "OpenMix Program" scene (public, so stream/record/vcam use it)
                 ├─ audio bus (off-canvas): inputs set to "audio always on"
                 ├─ T1…T4 transition sources (only the active one visible) ─► input composite
                 ├─ overlay channel 1…8 transition sources ─► input composite / empty
                 └─ FTB transition ─► black / empty
Input composite = private scene: [primary source] + [layer 1…10 = other inputs' sources]
Clean feed      = private scene sharing T1…T4 + FTB (no overlays)
Overlays only   = private scene sharing the overlay transitions (transparent elsewhere)
External output = obs_view (own GPU mix of any feed) ─► decklink_output / ndi_output / ffmpeg_output
```

| File | Purpose |
|---|---|
| `src/engine.*` | Inputs, layers, preview/program, transitions, T-bar, overlays, FTB, audio, tally, multiview, persistence |
| `src/functions.*` | Function registry (vMix function names), shared by UI, shortcuts, triggers and the APIs |
| `src/outputs.*` | Unlimited SDI / NDI / recorder outputs, each with its own feed |
| `src/triggers.*` | Trigger engine (events, conditions, step sequences, timers, level detection, hotkeys) |
| `src/shortcuts.*` | Keyboard shortcut table + global OBS hotkeys |
| `src/api-server.*` | HTTP + TCP API server (background thread, commands run on the UI thread) |
| `src/ui/*` | Switcher window, input tiles, mixer, projector, dialogs |

## Status and known limitations

Tested inside OBS 30.2 on Linux: switching, transitions, T-bar, overlays, layers,
FTB, triggers (including delayed steps and timers), save and restore, the HTTP and
TCP APIs, multiview, and four simultaneous per-feed outputs recorded at once. It
builds cleanly with GCC and Clang using the macOS warning set.

Not yet tested here, because the build machine has no hardware or Mac:

* **SDI out/in on real DeckLink hardware** and **NDI with DistroAV** (they use the
  same per-output pipeline as the recorder outputs, which were tested);
* the macOS build itself. CI builds it, but the first run on a Mac should be
  checked.

Not included (yet), compared with vMix: built-in GT title designer (use text,
image or browser inputs, or the OBS title plugins), instant replay with slow-motion
(the OBS replay buffer is wired in), vMix Call, PTZ control, data sources, audio
buses A–G, and saving overlay state across restarts.

## License

GPL-2.0-or-later (same as OBS Studio). OpenMix is not affiliated with vMix or
StudioCoast; "vMix" is used only to describe API compatibility.
