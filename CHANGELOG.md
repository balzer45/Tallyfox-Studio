# Tallyfox Studio changes

Each release's section below is also its patch notes on GitHub and in the in-app update
window (Help → Check for Updates… → Show Details…).

## 0.41.0

- **Undo / Redo.** ↶ and ↷ in the bottom bar, Ctrl+Z / Ctrl+Shift+Z (⌘ on a Mac, also in the popped-out mixer), and `Undo` / `Redo` functions for shortcuts and Companion. They undo edits: adding, removing, duplicating, renaming and moving inputs, layers, input settings, the mixer (a fader drag is one step), triggers, transitions and overlay settings. Live switching (cuts, transitions, overlays going on and off air) is never undone. Opening a project starts a fresh history.
- **Sound running late is now shown.** When a late source makes OBS hold all the sound back (up to about a second, until OBS restarts), so the Master and bus meters, the headphones and the stream run behind the picture, a yellow **⚠ Sound … ms late** button appears in the bottom bar. Clicking it names the source and turns on low-latency audio for the next start, which keeps the delay away. The debug report shows the delay too.
- **Smoother title animations.** Titles now move on the video frame's own clock, so every frame steps by the same amount and Program, Preview and the multiview agree. Tickers and wipes move by fractions of a pixel instead of jumping a whole pixel. Clocks and countdowns no longer hold up a video frame while their new time is drawn.
- **Debug report: rendering timing.** The report now says how many frames were drawn late and how long each takes on average, and how many input previews are drawing every frame, to track down choppy motion on Program.
- **Layer tally without the dashed border.** An input that is only on air as a layer of another input now shows just its tinted name (green in Preview, red in Program).
- **Quick Play removed from input tiles.** The row under each input is now × / Cut / Audio. Quick Play is still the button between Preview and Output and a function for shortcuts, triggers and Companion.
- **vMix import (experimental): audio follows video.** Each input's Auto Mixing setting now carries over for every kind of input: on becomes audio-follows-video, off becomes always on. Audio devices and calls with no setting stay always on, as in vMix.
- **vMix import (experimental): overlay positions.** Overlay channels now come over fullscreen or as a PIP box at vMix's position and size. Stinger overlays, opacity, borders, 3D rotation and auto-hide have no Tallyfox equivalent and are listed in the import report.

## 0.40.0

### Changed
- **The audio mixer's faders and meters are readable at any window size.** On a smaller window, the strips used to be cut off: the meters and faders were squeezed to a sliver, and mute, AFV and the bus buttons could only be reached by scrolling. Now the meter and fader get all the height that is left, and every fader starts and ends at the same height, Master's and the buses' included. The fader cap stays in proportion to its track.
- Each input strip is now, top to bottom: the input's number and name, the meter and fader, the level numbers, mute and AFV side by side, the bus buttons, and **FX · 🎧 · ⋯**.
- **Gain, auto gain, ducking and L / R channels moved into the strip's ⋯ button.** These are set now and then, not during the show. While any of them is on, a line under the strip's name shows it (for example "Gain +6 · Auto +2.1 · Music", lit amber while the music is turned down) and ⋯ is outlined. Right-click a strip for the same menu.
- A media input's strip shows play / pause and the time left on one line. Restart and the rest of the controls are on its tile.

## 0.39.0

### Added
- **Nanny cam: a camera that records when it sees motion, like a doorbell camera.** Add Input → *Nanny cam (records on motion)*. When something moves in the picture it records a clip, and the clip ends a set time after the last movement (10 seconds unless you change it). Each clip is its own file named after the input with the date and time, with the input's own sound, and it records whether or not the input is on air. Any camera, capture card, NDI or phone camera input can do this too: Input Settings → *Nanny cam* → *Record when it sees motion*. The same tab has a sensitivity slider, how long to keep recording, where the clips go and what it is doing now.
- The tile shows **◉ Watching**, or **● REC** with the clip's length while it records. Right-click the tile to play the last clip or open the clips folder.
- New triggers *Nanny cam sees motion* and *Nanny cam: motion over*, for example to cut to that camera when something happens. New functions `NannyCamOn`, `NannyCamOff` and `NannyCamToggle`.

Clips use the input recordings' file name, folder and quality (MultiCorder → Files and quality). Watching is light: five times a second each nanny cam is shrunk to a tiny picture on the GPU and compared with the empty scene, and nothing runs while no input is a nanny cam. The whole picture getting lighter or darker (a cloud, the camera adjusting its exposure) is not counted as motion.

## 0.38.3

### Fixed
- **macOS: input tiles no longer lose their picture and stop taking clicks after you scroll down and back up.** When a tile scrolled out of view, Tallyfox moved its video out of the way, and on macOS that also dragged the tile's picture area off-screen with it, so after scrolling back the picture stayed blank and clicks missed until the tile was laid out again (inserting it on an overlay did that). A scrolled-out tile is now hidden in place instead of moved, and a picture area that did end up off-screen is put back.

### Added
- **Inputs that are only a layer of Preview or Program get their own tally.** The input that is itself in Preview or Program keeps its filled green or red name bar. An input that only shows there as a layer of another input now gets a dashed green or red border and a tinted name, so you can tell at a glance which input is the one you picked.

## 0.38.2

### Changed
- **Opening vMix files is now marked experimental**, in the file dialog and at the top of the import report. It is a best-effort translation, so run through an imported show before going live, and please report anything that behaves differently from vMix.

### Added
- **Videos can play, pause and resume as they go live and leave, like vMix.** Input Settings → General → Playback has *Play when it goes live*, *Pause when it leaves* and *Start from the beginning each time*. An imported vMix show brings over each clip's AutoPlay, AutoPause and AutoRestart, and an export writes them back. A clip set this way waits paused off air (▶ still plays it there) and carries on from where it stopped when it comes back.

### Fixed
- **Input tiles could lose their pictures, and stop sending inputs to Preview when clicked, after the panel was resized and scrolled (macOS).** Each tile's picture is checked once more after scrolling or resizing settles. A click on a tile's picture area now always puts that input in Preview, even if the picture itself isn't showing.
- **A vMix List's completion trigger fired after every clip** in the list instead of once at the end. It now fires when the whole list has finished, as in vMix.
- **An imported List kept playing while off air.** It now waits paused until it goes live.
- **Titles in some vMix imports shared one picture.** The crops of a picture used by several titles were stored under the same name, so the last one won. Each crop is now kept separately.
- Fixed "No file name specified" warnings in the log while importing titles.

## 0.38.1

### Fixed
- **vMix GT titles from a real vMix machine didn't open.** vMix writes a title's layout as UTF-8 text while its header says UTF-16, and Tallyfox trusted the header, so every `.gtzip` in such a preset or bundle failed and came over as an empty input. Their triggers then had nothing to work on. Titles now open, with their text, boxes and pictures.
- **Triggers switched off in vMix came over switched on.** They now come over switched off and named "(off)" in the Triggers window, so a show runs the same as it did in vMix.
- **A title's picture went blank** when the preset pointed its field at the title's own picture rather than a file. The picture inside the title is kept.
- **vMix countdowns in titles came over as plain text**, so `StartCountdown` triggers did nothing. A text field with a vMix countdown now becomes a Title Studio countdown with the same length and format, counting up when vMix counted up (a race clock).
- A plain white border on GT text came over as a 2 px outline. Text only gets an outline when the title gives it a stroke width.
- **Export to vMix: triggers.** Triggers are written with every field vMix itself writes, use vMix's event names (Overlay In / Out included), and a trigger with no input is written on every input. A trigger with conditions is written switched off, with a note, since vMix's triggers can't check them. A Tallyfox trigger that was switched off stays off in vMix.

### Added
- **Countdowns can count up.** Title Studio's countdown has a **Count up** box: it counts from 0:00 up to its length, like a race clock, instead of down to zero. "HH:mm:ss" formats from vMix now work as well as "hh:mm:ss".
- **GT title crops and shadows.** A picture's crop, with its soft edges, and the drop shadow behind pictures and text come over from vMix titles. The shadow behind a plain box isn't drawn (Title Studio boxes have none); the report says so.
- **Export to vMix: title countdowns, shadows and calls.** Title countdowns are written as vMix countdowns, text outlines and shadows are written, and calls are written as vMix Call inputs (vMix gives them a new link to send the guest). Phone cameras are still written as empty colour inputs.

## 0.38.0

### Added
- **Open vMix presets and bundles.** File → **Open Project** (or dragging the file onto the window) now takes a vMix preset (`.vmix`) or bundle (`.vmixZip`) and builds the show as a new Tallyfox project. The inputs come over in the same order: videos, pictures, audio files, lists, photo folders, colours, cameras and capture cards, audio devices, NDI, web pages, and Mix and Output inputs. So do GT titles (rebuilt in Title Studio with their text, boxes, pictures and in/out animations); layers; each input's zoom, position, crop and colour key; volume, mute, buses and audio follow video; loop; Program and Preview; overlay channels; keyboard shortcuts; and input triggers. vMix scripts that only call functions become triggers. A bundle's media is unpacked into a folder next to it. A report afterwards lists what came over and what didn't (vMix's Playlist, VB.NET scripts, Activators, MIDI / X-keys shortcuts, older Xaml titles…). Anything with no Tallyfox equivalent becomes an empty colour input, so the input numbers, and the shortcuts and Companion buttons that use them, stay the same. The vMix file is only read: you keep working in, and saving, the Tallyfox project.
- **Export to vMix.** File → **Export to vMix (preset or bundle)…** writes the show as a vMix preset (`.vmix`, with its titles as `.gtzip` files in a folder beside it) or as a `.vmixZip` bundle with every media file and title inside, to take a show to a vMix machine. What's written: inputs, titles, layers, positions, crops, colour keys, audio and buses, overlay channels 1–8, keyboard shortcuts, input triggers, and simple manual triggers (as vMix scripts). A report lists what stays in Tallyfox: outputs, recording, audio tools, ducking, the jingle pad, timer and conditional triggers, and inputs vMix has no type for (written as empty colour inputs so the numbers line up). Exporting doesn't change your project: keep saving the `.tallyfox` as the main copy. The files follow vMix's own layout but haven't been opened in vMix itself yet, so please report anything vMix doesn't read.
- **`ScriptStart`** (Value = a trigger's name) runs a trigger, so a control surface's "start script" button works with scripts brought over from vMix. **`OpenPreset`** (Value = a file) opens a Tallyfox or vMix project. It only works from this computer unless remote callers are allowed in the API settings.

### Changed
- **Layers show the input the way it looks on its own, as in vMix.** If an input has its own zoom or position (right-click → Position), a layer showing it now keeps that framing inside the layer's box, cut off at the box's edges. A zoomed-in camera stays zoomed in as a picture-in-picture instead of showing the whole uncropped picture. Inputs at their normal size and position are shown directly as before, at no extra cost. Only an input that has its own zoom or position, and is used as a layer, is drawn one extra time.

### Fixed
- Turning **Loop** on or off for a video that was already set that way restarted it. Nothing happens now unless the setting really changes.

## 0.37.0

### Added
- **Cameras and capture cards come back by themselves after being unplugged.** When a USB camera or capture card is unplugged and plugged in again, its input picks it up again: on the same port, and also on another port (where it gets a new ID; Tallyfox finds it again by its name). With two identical cameras, an input takes the one no other input has. A camera moved to another port while OBS was closed is found when the project opens. Before, on Windows a camera stayed black until you reopened its settings or restarted OBS; on macOS and Linux it came back only on the same port. Tallyfox reacts to the system's own "device added / removed" notices, so it costs nothing while nothing is plugged in or out. The OBS log notes each device that goes and comes back.

### Fixed
- **An empty Program now sends black, never a see-through picture.** With nothing on Program (or a picture that does not fill the frame), outputs that carry transparency, such as NDI in an RGBA/BGRA video format, sent a fully transparent frame, which a receiving vMix, TriCaster or monitor could show as its own background or as a keyed hole. Every output now sends opaque black at the project's size and frame rate, and so do Preview, clean Program and Multiview feeds, snapshots of Program and the screen (HDMI / DisplayPort) output. **Overlays only**, single overlay channels and single-input feeds keep their transparency, for keying.

## 0.36.1

### Fixed
- **The computer could sleep in the middle of a show.** OBS keeps the computer and its displays awake only while its own stream, recording or projector runs. A show running only Tallyfox outputs (an HDMI screen, NDI, SDI, Tallyfox streams and recordings, an instant replay buffer) could reach display sleep or the screen saver, blanking the HDMI output and pausing its sound, or let the computer sleep. Tallyfox now keeps the computer and its displays awake while any of its outputs, streams, recordings or replay buffers runs, and on macOS keeps itself out of App Nap, which would slow its timers. Both are released when the last one stops.
- **HDMI / display output sound no longer drifts, clicks or drops out over a long show.** The sound device's clock and the computer's never run at exactly the same speed (typically 10–200 parts per million: several seconds apart over 12 hours). Before, the gap was corrected by dropping or padding audio, an audible click every so often. Now the sound plays up to 0.2 % faster or slower to stay in step: far below anything audible, and tested over 12 simulated hours with no gaps at all. On a very busy computer, OBS hands its audio over unevenly (in bursts up to 130 ms apart). The sound used to run dry or skip every few seconds then; it now waits a little longer before playing, just enough to bridge those gaps. When that wait is over 100 ms (enough to see on lips), the output's status says so.
- **Recording times past 24 hours** showed 23:59:59. They now keep counting (25:03:10).

### Changed
- The debug report shows how each HDMI output's sound keeps up (its buffer, the clocks' measured speed difference, any dropouts), and in debug mode it is logged once a minute.

## 0.36.0

### Added
- **HDMI / display outputs carry sound.** Under **Sound** in the output's settings, pick where its audio plays: usually the HDMI screen itself (or a wireless HDMI sender), which the computer lists as a sound device. **Audio** picks what plays there (a bus, or one input on its own), always as proper stereo. Your headphones stay on the headphone device, so you no longer need to point the headphone monitor at the HDMI port, which could leave only the left channel playing.
- **Screen format** for HDMI / display outputs (macOS and Windows): keep the system's setting, **Match the project** (for example 1920×1080 at 29.97 or 59.94 Hz), or pick any format the screen offers. The screen is switched while the output runs, and the system's setting comes back when it stops or OBS quits. Use it when a wireless HDMI link or broadcast gear flickers or keeps re-syncing: the computer then sends one steady, standard format instead of whatever the desktop picked.

### Fixed
- **A display output whose screen is unplugged** (or whose wireless link drops) now steps aside instead of being moved onto another screen, where it could cover the Tallyfox window. It shows "Waiting for its screen to come back", then returns by itself with its sound and screen format. It also refits the screen when the screen's resolution changes.

## 0.35.2

### Added
- **Rename a recording while it records.** While the Record button records, a box above it shows the file's name. Type a new name and the file gets it the moment the recording stops (same folder and format, " (2)" if the name is taken). The caption turns amber while a new name is waiting. Esc goes back to the original name, and ✕ hides the box for this recording. Works for OBS's own recording too.
- **`SetRecordingName`** function (Value = the new name, or empty to keep the original) does the same from Companion, the web controller or a trigger.

### Fixed
- **OBS hotkeys no longer fire while you type in a text field.** An OBS hotkey bound to a typing key (for example Enter = Cut) fired even while a text box had focus, and right after Enter closed it.

## 0.35.1

### Added
- **Record and MultiCorder warn on their button** when a recording was cut off or stopped by itself (a full disk, an unplugged drive, a recorder that quit): the button shows ⚠ with an amber border, and its tooltip says what happened. Starting it again clears the warning.

### Fixed
- **Recordings to FLV came out empty** when they had more than one audio track (FLV holds only one). They now keep the first track, and the Format list says so.
- **Tallyfox could freeze** a few seconds after recordings were stopped, if one of them was still finishing its file: letting go of it waited on the main window. It now waits in the background.
- **Linux with OBS older than 31**: OBS's recorder process can hang as it closes a file (an OBS bug, fixed in OBS 31), which froze every output of that picture and could stop OBS from quitting. Tallyfox now spots such a process and ends it, so the picture and the other recordings carry on, and the log says to update OBS. Only the last moments of that one file can be missing.
- **Pressing Record twice in quick succession** no longer leaves unplayable files of a few hundred bytes behind: a file that didn't get a single picture is removed.
- **A full disk** stops the recording at once with "the disk is full (folder)" instead of trying five more times.
- The **file icon** that drops into the Record button when a recording ends was invisible (since the settings gears came). It shows again: click it to open the folder, or right-click it to play the file or copy its path.
- The processes OBS starts (such as recorders) no longer inherit Tallyfox's web API, tally and PTZ connections, so a leftover process can't keep the API port busy.

## 0.35.0

### Added
- **Video settings in Tallyfox**: Settings → **Video** sets the canvas size (4K, 1440p, 1080p, 720p, vertical, square or any size), the output size, the downscale filter and the frame rate. These are OBS's own video settings, kept in the OBS profile, so they apply to every project. They change while nothing is streaming or recording; instant replay buffers restart by themselves. Inputs, layers, overlays and the multiview are fitted to the new size. A project remembers the format it was made in and, when opened in a different one, offers to switch.

### Changed
- **MultiCorder is one window with one list.** Its ⚙ (or right-click) opens **What to record**: a tick box for each picture (Program, Clean, Preview, Multiview), each output (exactly what it sends) and each input on its own (ISO). Ticking really does start and stop what is recorded, straight away while it runs. **Files and quality** holds one folder, one way of naming, one format and one encoder for everything MultiCorder records, and each file is named after what it records. A **Start MultiCorder** button sits in the window. The scattered pieces are gone: "Include in MultiCorder" on an output's Recording tab, the MultiCorder button in the Outputs window, Add an extra recording and per-recording settings. Older projects keep what they had ticked, and MultiCorder's folder becomes the one the ticked output recorded to.
- **File names and folders, the same everywhere** (Record, MultiCorder, an output's own recording): a **Folder** with a Choose… button, a **File name**, what to **add to the name** (the date and time, a **take number** that counts up, "Interview - Take 1", "Take 2"…, or nothing) and the **Format**, with the next file shown. No more `{name} {date} {time}` codes to type; older names are read back as the same choice.
- The Record button can record exactly what an output sends: pick the output as its picture.

### Fixed
- OBS could hang while quitting if a recording had been stopped in the last few seconds.
- An output restarted right after it was let go of (for example an instant replay buffer after a video change) could be reported as failed and stopped.
- An HDMI / display output's settings showed a stray "Own render" checkbox in the corner.

## 0.34.1

### Changed
- Mixer mute buttons: the button turns **green** with a white speaker while the input (or bus) is heard and playing sound. When muted, the speaker turns **red** and crossed out on the plain grey button. The speaker icons are also a little bigger.
- **Choose buttons…** (between Preview and Output) stays open while you tick and untick buttons, so you can change several at once; click **OK** (or outside the menu) to close it. Show all also keeps it open.

## 0.34.0

### Added
- **The Stream button handles internet streams.** RTMP, SRT, RIST, WHIP and custom FFmpeg URL streams now live under the Stream button (right-click it → Streams…), apart from the External button, which keeps SDI, HDMI, display and NDI outputs. In the Streams window, the "Stream button" column picks which streams it starts, and a checkbox decides whether OBS's own stream starts with them. StartStreaming / StopStreaming, the StreamingStarted / StreamingStopped triggers and the production clock's show timer follow the button. New function `SetStreamIncludesObs`. Record, MultiCorder and ISO recording are unchanged and can record any of them.
- **Title Studio** replaces the title designer. It has a zoomable canvas with snapping guides, multi-select, resize handles (Shift keeps the shape), double-click to type in place, a layers panel (drag to reorder, show/hide, lock), align and distribute, undo/redo, copy and duplicate, and a template gallery with previews (replace the title, or add to it). Play In / Out previews the animations. Open / Save `.tftitle` files. An ON AIR strip shows while the title is live, and a note shows when a data source fills a field. Open it from an input's right-click menu (Edit in Title Studio…).
- **Mixer redesign**: speaker icons replace the "M" mute buttons (green while you hear the input, crossed out while muted). AFV turns yellow when on. Every input fader is the same height, Master and the buses stay put while the inputs scroll, and the mixer can pop out into its own window (⧉ Pop out / ⧈ Dock, remembered between sessions). Hide an input from the mixer in its settings or with a right-click on its strip; the "N hidden" chip brings hidden strips back for a look.
- `AddInput Value=Colour|<#RRGGBB or name>|<title>` (vMix style) adds a colour input.

### Fixed
- An SRT stream set to "caller" whose address contains `mode=listener` waited forever for a receiver. Stopping it then froze the app. The address's mode now counts, and listeners wait in short rounds as intended.
- SRT listeners on OBS 30 and 31 now wait in 5-second rounds (1 second on OBS 32+). OBS before 32 leaves a little memory behind each time an SRT stream starts, so a listener that waited all day slowly filled it.
- A take that waits a moment to cue a clip from its first frame no longer overrides a cut made in that moment: the last command wins.
- Quitting OBS with a Monitor wall open could hang on Linux.
- `ProductionClockInput` with a value other than Full or Corner is refused (it used to add an input on every call).
- `AddInput` with an unknown source type is refused with a clear message instead of adding an empty input.
- Title Studio closes when its input is removed.

## 0.33.0

### Added
- **Production clock**: Automation → Production Clock (Ctrl+Shift+C, or click the status bar clock). Time of day, a show timer (by hand, or started by streaming / the Record button), a countdown to a target time (Off air 20:00, then the overrun) and a segment timer (with ±1 minute, overrun and stopwatch). Amber near zero, red when over. Kept with the project; running timers carry on after a restart. The running timers also show in the status bar.
- **Production clock as an input**: Add Input → Production clock (full screen or corner), or Add as Input in the clock window. Route it to any output, overlay, multiview or NDI, and restyle it in the title designer with the new Production clock element.
- Functions for the production clock (ShowTimer…, SegmentTimer…, SetTargetTime, ProductionClockInput…), `<productionClock>` in the XML and `productionClock` in the JSON state.

## 0.32.0

### Added
- **Input gain**: a small Gain slider on every audio input's mixer strip adds up to +20 dB (double-click "Gain" to reset). Function `SetGain`.
- **Channel controls**: L / R checkboxes for In (left only, right only or both) and Out (send to the left side, the right side or both) on every audio input. Functions `SetAudioChannelsIn` and `SetAudioChannelsOut`. XML and JSON state include the gain and channels.
- **Settings gears**: every button with a right-click settings menu now shows a ⚙ on its left that opens the same menu, and every input preview has a ⚙ in its header that opens the input's settings.

## 0.31.0

- **Music ducking.** Each mixer strip has a **Duck** button: choose **Music** for a music bed,
  playlist or game, and **Voice** for a mic or a guest call. While a Voice input is heard and
  talking, every Music input glides down (15 dB by default) and comes back up after the
  talking stops. The button shows it live: amber **Music −15** while the music is down, green
  **Voice** while a voice talks. A muted, closed or faded-down mic never ducks. How far, the
  threshold and the timing are in **Settings → Audio → Ducking** (that tab now scrolls).
  Functions `SetDucking` (Music / Voice / Off), `DuckingOn`, `DuckingOff`, `DuckingToggle`
  and `SetDuckingAmount`; the XML and JSON state show each input's role and how far it is
  turned down. Copy / Paste Properties, Duplicate and Replace keep an input's role.
- **MIDI controllers.** **Automation → MIDI Controllers…**: tick your controller, press **Add**
  and move a fader or press a pad to learn it. Faders and knobs drive an **input's fader**,
  **Master or a bus fader**, or the **T-bar** (the next take runs the other way, like a real
  T-bar). Buttons and pads run **any function**. **Motorised faders follow** Tallyfox (mouse,
  API, fades), and faders without motors **pick up**: they take over only once they reach
  Tallyfox's level, so the sound never jumps. CC, notes and 14-bit pitch-bend faders
  (Mackie Control) work, and a controller unplugged during a show is reconnected when it
  comes back. No extra software is needed on Linux, macOS or Windows.
- Settings → Audio: the mouse wheel scrolls the page instead of changing the number under the
  pointer.

## 0.30.0

A bug-fix release. Every one of the 374 API functions was run with empty, bogus, huge and
out-of-range values under memory and undefined-behaviour checkers, the HTTP/TCP API was fed
malformed and stalled traffic, and inputs were removed while they were in use everywhere.

- **Crash fix: Start External with input audio.** The per-input audio feed handed OBS a name
  that was freed straight away, so OBS could read freed memory. It now lives as long as the feed.
- **Adding, removing and moving inputs is far faster.** The tiles and mixer strips were all
  rebuilt on every change; now only the ones that changed are. Adding an input with 80 in the
  project went from about 2 seconds to about 40 ms (slow adds could even make the API answer
  "Busy").
- **Menus and dialogs are safe when inputs change.** A tile's right-click menu, header menu,
  headphone menu or mixer level menu now closes if inputs change while it is open, and
  Rename…, Remove, Rename the teams… and Replace with → New source… check the input still
  exists before acting. Before, removing an input (e.g. from Companion) while one was open
  could crash OBS.
- **Removing the input the Record button records** stops that recording and switches the
  Record button back to Program, and removing an input clears its MultiCorder ISO.
- **Start Streaming pressed repeatedly** (button or API) no longer starts several attempts
  and several error boxes; presses within 5 seconds of a start are ignored.
- **API: no more wrong empty answers when busy.** `/tally`, `/tallyupdate` and `/functions`
  answer 503 Busy, and TCP `XML` / `TALLY` answer `ER Busy`, instead of an empty reply that
  looked like "no inputs".
- **API: bad Content-Length** (not a number, or over 1 MB) gets 400 and the connection is
  closed, instead of waiting forever.
- **API, TSL tally and PTZ use poll() instead of select()**, so they keep working with many
  open connections or when OBS has over 1024 files open, and on Windows past 64 sockets.

## 0.29.0

- **Auto First and Auto Next on the List tile.** A List input's tile now has a row of its own
  under the transport: **Loop · Auto First · Auto Next**. Auto First and Auto Next turn green
  when on, like the Audio button. They are the same settings as in the list editor (☰), so
  each stays in step with the other. Other media inputs keep Loop in the transport row as
  before.
- README: a step-by-step Windows install with screenshots of the installer, and a link to
  the OBS Studio download.

## 0.28.0

- **Windows installer.** Windows now gets `tallyfox-studio-<version>-windows-x64-setup.exe`:
  double-click, **Install**, done. No more unzipping into the hidden
  `C:\ProgramData\obs-studio\plugins` folder by hand. It installs exactly the same files in
  the same place as the zip (so the built-in updater keeps working), asks you to close OBS if
  it is open, warns if OBS Studio is missing or older than 31, cleans up copies left by earlier
  hand installs (the zip unzipped into its own folder or one level too deep, or a DLL dropped
  into OBS's program folder) and can start OBS when it finishes. It shows up in
  **Settings → Apps** so it can be uninstalled. The installer is not signed, so Windows may
  show "Windows protected your PC": click **More info → Run anyway**. The zip is still there
  for installing by hand.

## 0.27.0

- **A Tallyfox Studio module for Bitfocus Companion.** It's built on the vMix module, so
  all your vMix-style buttons, tally and variables work as before, and it adds what
  Tallyfox does beyond vMix:
  - **Actions:** run, enable or disable a trigger, picked from your project's triggers;
    **run any Tallyfox function** from a grouped, searchable list; MultiCorder recording
    per input; what the Record button records; jingle pads; scoreboards; PTZ cameras;
    overlay channel position (fullscreen, PIP boxes) and effect; instant replay;
    headphones; layers; list clips.
  - **Feedbacks:** an input on air **as the Program input, on an overlay channel, or as
    a layer**, each told apart; trigger enabled; MultiCorder input; record target;
    jingle playing; overlay channel in use; replay ready; headphones on an input;
    external output running or recording; call connected.
  - **Variables** (`tf_…`): how each input is on air, trigger names and states,
    scores, team names and periods, jingle pad names, overlay positions, replay and
    call status.
  - **Presets built from your project:** an on-air tally button for each input (red
    Program, orange overlay, amber layer, green preview), a button for each trigger,
    ISO recording per input, and ready-made pads for each scoreboard, jingle pad, PTZ
    camera and replay.
- **Install:** download `tallyfox-studio-0.27.0.tgz` from this release. In Companion 4,
  go to **Modules > Import module package**, then add a **Tallyfox Studio**
  connection. Each Tallyfox release now includes the module.
- The Web API has a lighter live stream for control apps, `/events?lite=1`. It sends the
  state only when something changes, and Tallyfox skips the meters and clocks while
  only such apps are listening. The JSON state now says how each input is on air
  (`air`), whether it has a PTZ camera (`ptz`), and what the Record button records as
  an id (`recordFeed`).

## 0.26.0

- **Triggers tell apart the three ways an input can be on air:** as the Program input,
  on an overlay channel, or as a layer. New events **Appears as a layer on air** and
  **Stops being a layer on air** sit next to the Program events (OnTransitionIn/Out)
  and the overlay events, and each can run any steps you like.
- New events **Goes on air** and **Is no longer on air** fire when an input goes on or
  off air in any way. Put `Program`, `Overlay` or `Layer` (or a mix, like
  `Overlay, Layer`) in the parameter to count only those ways. They fire only on a real
  change: a graphic already on air as a layer doesn't fire again when it also comes in
  on an overlay.
- New conditions: the input **is (or isn't) a layer on air**, and **is (or isn't) on air
  at all**. Conditions now show plain names ("Input is on an overlay channel")
  instead of codes.
- **Step aside when I take over by hand** now also counts layers: an input still on
  air as a layer when it finishes is on air, so its trigger runs.
- **Finding a function is much easier.** The function picker in triggers and shortcuts
  opens a list in sections and groups: Switching, Overlays (one group per channel),
  Layers, Inputs, Audio (Master, Buses, Headphones & solo, …), Media (Playback, Lists,
  Instant replay, Jingles), Titles & graphics, Cameras (PTZ), Video calls, Recording &
  streaming, External outputs and Automation. A search box at the top finds a
  function by any part of its name or description, and arrow keys and Enter pick one.
  Typing straight into the box also finds names by any part. The trigger event list
  is grouped under headings too.
- The Function Reference window and the `/functions` web page use the same groups.

## 0.25.0

- **Triggers now step aside when you take over by hand.** If you take an input off air
  yourself, its **list ended** and **media ended** triggers no longer fire when it later
  finishes. Example: a "when Commercials ends, fade to ATEM Program" trigger used to
  undo your cut to another input when the list ran out; now it leaves your choice alone.
  Steps still waiting on a delay are also dropped if Program changes in the meantime. An
  input that finishes while on air, or that never went to air, fires as before.
- This is a new option in the trigger editor, **Step aside when I take over by hand**.
  It's on for every trigger, including existing ones. Untick it for a trigger that must
  always run. The OBS log notes each time a trigger stepped aside.

## 0.24.1

- **Fixed: an overlay's audio could be heard even when the input is set not to send its
  audio through overlay channels.** Changing an overlay channel's effect (in the app, the
  web controller or the API), or opening a project, rebuilt that channel at full volume.
  The input on it was then heard in Program, the recording and the stream until it was
  taken out and put back in. The channel now always follows the input's overlay audio setting.

## 0.24.0

- **Record is its own setting now, not an output.** Right-click Record to choose the picture
  it records (Program, Clean, Preview, Multiview, any input, an OBS scene…), its overlays
  and audio tracks, and its file name, numbering, format and encoder, all in one window.
  You can also switch it to OBS's own recording. Recorder outputs no longer appear in
  External Outputs; the External button and its count are only your real outputs now.
- **MultiCorder has its own window with three tabs** (right-click MultiCorder):
  - **Outputs:** tick the outputs to record. Each records exactly what it sends, with its
    own recording settings (Recording settings…). **Extra recordings** record a picture
    you have no output for, such as Clean or Multiview.
  - **Inputs:** tick the inputs to record each on its own (ISO). You get its clean picture
    and **its own isolated audio**, taken before its fader, so it's there even when the
    input is muted or off air. An input without sound gets a silent track.
  - **Recording settings:** the file name, numbering, format and encoder used for the input
    recordings. `{name}` is the input's name, so files come out as
    "Camera 1 - date - time.mkv".
  Anything you tick while MultiCorder is recording starts straight away, and anything you
  untick stops. Removing an input removes its ISO recording.
- **Your existing setup carries over.** The recorder the Record button was set to becomes
  the Record button's recording. Other recorder outputs become MultiCorder extra
  recordings (not ticked, so nothing extra starts recording).
- New functions: `SetMultiCorderInput` (Input, Value = on / off / toggle) and
  `SetMultiCorderOutput` (Value = `output,on|off|toggle`). `SetRecordOutput` now takes the
  picture to record (`Program`, `Clean`, `Preview`, `Multiview`, `Overlays`, an input, or
  `OBS`). The web state lists the inputs MultiCorder records (`multiCorderInputs`).

## 0.23.0

- **Find your recording straight from the Record button.** When a recording ends, a small
  file icon drops into the right side of the Record button. Click it to open the folder
  the recording went to. Right-click it to play the file, copy its path, or hide the
  icon. Hovering shows the file's name. The icon goes away when the next recording
  starts and comes back, with that file, when it ends. It works for every output the
  Record button can record, including OBS's own recording. It doesn't appear when the
  output records to a network address instead of a file.

## 0.22.0

- **The transition buttons are always reachable.** Quick Play, CUT, the four transitions,
  FTB and the overlay channels between Preview and Output now scroll when the window is
  short, instead of being cut off. The T-bar stays beside them, and the mouse wheel
  scrolls the list (a transition's duration box only takes the wheel once you click
  into it).
- **The overlay channel buttons have moved into that column**, under the transitions,
  with All Off. That gives the input tiles the row they used to take. They work as
  before: click to bring the channel's last input back in (or the preview input the
  first time) or take it out; right-click for Put preview on it, effect, duration and
  position.
- **Choose which buttons show there.** Click **Choose buttons…** at the bottom of the
  list, or right-click an empty spot in it, and untick what you don't use (any
  transition, Quick Play, CUT, FTB, the T-bar, each overlay channel). Show all brings
  everything back. The choice is remembered.
- **Overlay channels in the web controller work like the app's.** The Switcher tab has
  the overlay channel buttons and All off. Each button shows what is on the channel, or
  what a tap brings back. Tap to bring the last input back in (the preview input the
  first time) or take it out. Long-press or right-click for Put preview on it, effect,
  duration and position (Fullscreen or a PIP box). The Overlays tab has the same
  buttons and a Settings… button, next to the inputs you can put on each channel.

## 0.21.0

- **The Record button now works like MultiCorder, for one output you choose.**
  Right-click Record to open the recording settings: pick the output it records
  (Program, any output or recorder, or OBS's own recording) and set that output's file
  name, numbering, format and encoder in the same window. With nothing picked it records
  Program, using a Program recorder you already have or making one called
  "Program recording" the first time. The choice is saved with the project, and hovering
  over the button shows what it records. **Change:** before, Record always started OBS's
  own recording; pick "OBS's own recording" in the settings to keep that.
- `StartRecording`, `StopRecording` and `StartStopRecording` (and the Recording trigger
  condition, Companion feedback and the XML / web state) follow the Record button's
  output. New functions: `SetRecordOutput` (Value = output number or name, or `OBS`),
  `StartOBSRecording` and `StopOBSRecording`.
- The web controller's Outputs tab shows which output Record records.

## 0.20.0

- **Wayland on Linux (Ubuntu and Arch / CachyOS).** Every picture in Tallyfox (Preview,
  Output, input tiles, multiview, monitor walls, HDMI / display outputs) now shows under
  Wayland. Before, they stayed black or empty because the Wayland drawing path was not
  built in. Full-screen outputs and monitor walls go to the screen you pick, and input
  tiles that are partly scrolled out of view are cut off properly instead of drawing over
  the rest of the window.
- **Removing a call or phone input ends the call and cleans up.** The guest's or phone's
  connection is closed straight away, and the call's return feed output (and its private
  mix-minus) is removed with it, instead of being left in the outputs list still streaming
  to the old link. Return feeds left behind by calls removed in earlier versions are
  removed when the project opens. Replacing an input's source with a call keeps the call
  and its return feed.
- Removing an Instant replay input removes its replay buffer too.
- New: `AddInput` with `Call|<guest name>` makes a call (with a Program return feed and
  mix-minus), for Companion and scripts.
- Web controller: the small level bars on the Switcher cards fade out instead of jumping.

## 0.19.0

- **Recording file names.** With no name given, a file is called "output name - date - time"
  (24-hour clock, e.g. "Program - 2026-12-12 - 15.45.59.mkv"). An old default name is
  updated by itself.
- **Number the files.** A new checkbox on every recording: each recording counts up, Heat 1,
  Heat 2, Heat 3… (a number at the end of the name keeps counting, "Take 007" → "Take 008";
  no number starts at 1). "Next file" shows the name the next recording will get. Numbers
  whose file already exists are skipped.
- **Recordings that keep going.** If a recording stops unexpectedly it starts again by itself
  into a new file, keeping what was recorded. If the process writing a file dies (which OBS
  doesn't notice), Tallyfox sees that the file stopped growing and restarts it within about
  10 seconds. A warning shows when the disk has less than 5 GB free. Two outputs given the same
  file name no longer overwrite each other ("name (2)"). Tested with many recordings, streams
  and outputs running at once.
- **Phone camera (QR code).** Add Input → Phone camera: scan the QR code with a phone and it
  becomes a wireless camera, its microphone too. Back or front camera, 1080p or 720p. The code
  is in the input's right-click menu and the web controller.
- **Instant replay.** Add Input → Instant replay keeps the last seconds of Program (or any
  input) in memory. Press Replay and the last few seconds play again, in slow motion if you
  like, go on air and cut back when they end. Each replay is saved in Videos / Tallyfox
  Replays. Hotkeys, Companion and the web controller.
- **Scoreboard.** Add Input → Scoreboard: team names, scores, period and game clock, with big
  +1 / +2 / +3 buttons in the web controller, right-click menu, hotkeys and Companion.
- **Jingle pad.** Add Input → Jingle pad: 16 pads for stings and sound effects, played through
  their own fader. Hotkeys "Tallyfox: Jingle 1" to 12, Companion and the web controller.
- The web controller has a new **Replay & more** tab, and Calls is now **Calls & phones**.
- **Fix:** turning off audio-follows-video on a video file that isn't playing no longer starts
  it playing (a commercial set started by itself). A clip that is playing keeps its place.
- **Fix:** a level meter no longer freezes at its last level when a clip ends or is stopped.
- Fix: the headphone menu's title was missing on some systems; blue text on web Settings
  buttons.

## 0.18.0

- **New web controller.** Open `http://<computer>:8088/` on a phone, tablet or computer. It
  updates live (pushed the moment something changes) and has tabs for:
  - **Switcher**: live pictures of Preview and Output, CUT, the four transitions, FTB and a
    T-bar, and input cards with tally, time left, a level bar and overlay buttons. Tap for
    preview (or Quick Play), double-tap to cut; keys 1–9, Space and Enter work too.
  - **Audio**: every fader with a live meter: Master, each bus in use and each audio input.
    Strips come and go as inputs are added or removed. Mute, AFV, headphones, Auto gain and the
    M / A–E routing are all there (long-press a bus button for its send level), plus the
    headphone level and device.
  - **Overlays**, **Titles** (edit text and image fields, run countdowns, animate in),
    **Lists**, **Calls** (copy the guest link, choose the return feed, connect or hang up),
    **Outputs** (Record, Stream, Virtual Camera, MultiCorder, replay, snapshot and every
    external output) and **Triggers**.
  - **Settings** for each device: picture size, text size, tile size, fader height, keep the
    screen on.
- **Tally lights on any phone.** `http://<computer>:8088/tally.html?input=2` shows a
  full-screen red (live) or green (preview) light with the input's number and name.
- **Choose the headphone device by right-clicking any 🎧 button** (input strips, buses, the
  monitor wall). The menu also has the headphone level and "Stop listening to everything".
  One device is used for every input and bus. New function `SetHeadphonesDevice`.
- For developers: `/api/state` (JSON), `/events` (a live Server-Sent Events stream) and
  `/thumb?feed=program|preview|<input>` (pictures).
- Live pictures are only made while a browser is looking at them, and nothing extra runs
  while no browser is connected.

## 0.17.0

- **Text grows when there's room, everywhere.** The main window's text and buttons grow once
  the window is bigger than about 1440 × 860, up to 1.6×. Smaller windows look as before.
- **Bigger input tiles.** Input tiles, thumbnail and text, grow to fill the input area while
  every input still fits (up to 2×), so each input is easy to read from a distance. Minimizing
  tiles makes room for the others to grow.
- **Bigger faders.** Mixer faders have a proper fader cap that grows with the strip, and strip
  text grows as strips widen.
- Tallyfox's dialogs and windows (Settings, input settings, the monitor windows and others) grow
  their text when you make them bigger than they opened.

## 0.16.2

- Mixer strips now grow up to 170 px wide (was 110), so a few inputs fill a wide mixer.
- Buses no longer all show just because OBS's Mic/Aux or Desktop Audio is on every track (OBS's
  default). Those count toward a bus only once you've chosen their tracks in OBS's mixer, and
  not while they're muted.

## 0.16.1

- **The mixer fits your window.** Input strips widen or narrow with the mixer's part of the window,
  so more inputs fit before it scrolls. Narrow strips shorten "Auto gain" to "Auto" and show
  only the peak readout (the fader's dB is in its tooltip).
- **Only buses in use are shown.** A bus column appears when an input or OBS audio source
  (Desktop Audio, Mic/Aux) is routed to it, an output carries it, you're listening to it, or its
  fader or mute has been changed. With none in use the BUSES section hides. The M A B C D E
  buttons on every strip stay, so you can always route to a hidden bus.

## 0.16.0

- **Bus faders and mutes.** Master and buses A–E now each have a fader and a mute button next to
  their meter in the mixer. They are saved with the project and work from Companion, shortcuts,
  triggers and the API: `SetMasterVolume`, `SetBusAVolume`…`SetBusEVolume` (and `…Fade`),
  `MasterAudio`, `BusAAudio`…`BusEAudio`, `BusXAudio` (Value = M or A–E), `SetBusXVolume`.
  The XML now reports each bus's real volume and mute.
- **Each input's own level per bus.** Right-click a bus button (M A B C D E) on an input's mixer
  strip to set how loud that input is on that bus, from −∞ to 0 dB on the input fader's scale.
  The button is underlined when the level isn't 0 dB. API: `SetBusSend` (Input, Value = `bus,level`).
- Bus audio still follows the input exactly: live with it, faded by transitions, always-on when
  AFV is off, heard as a layer, muted with it. Buses stay sample-aligned with Master. The headphone
  listen of a bus includes the new levels.
- Scenes, Program and Mix inputs can't have per-bus levels; they keep the routing they had.

## 0.15.8

- **Smoother resizing, especially on Windows.** Dragging the window edge or the dividers
  resized every Preview, Output and thumbnail picture surface on each mouse move, which is slow
  on Windows and made resizing lag and flicker. Each picture now resizes at most every 50 ms
  while you drag, and once more at the exact size when you stop.

## 0.15.7

- **The grey around Preview and Output now really shows on Macs.** 0.15.6 drew it, but Apple
  Silicon's colour conversion turned it nearly black. It is now drawn with exact colour values,
  so it matches the window's grey on every platform.

## 0.15.6

- **Preview and Output keep the project's shape on macOS too.** The black picture area stays at the
  project's aspect ratio and the space around it is the same grey as the rest of the window. On
  Macs the whole panel used to go black, so the black area looked taller than the picture.
- The grey around the picture was slightly brown on Windows and Linux (red and blue were swapped);
  it now matches the window.

## 0.15.5

- **Lists with Auto Next off:** the list's time left ("list -0:04" on the tile, in the transport
  and in the list editor) now counts down to the end of the clip playing, since that is where the
  list stops, and the **ListEnded** trigger fires when that clip finishes. Turning Auto Next on or
  off updates the time straight away.

## 0.15.4

- **Clips set to restart when live now start cleanly on frame one.** Taking a video to Program
  (Cut, any transition, Quick Play, T-bar, overlay channel) used to show a frame or two of
  whatever the clip last had on screen, or black, before it restarted. Tallyfox now puts the
  clip back on its first frame just before the take. You can still roll or scrub a clip in
  Preview: when you take it, it restarts from the top with nothing of the Preview playback on air
  (that take waits about 60 ms while the clip re-cues; a T-bar move can't wait, so it starts at once).
- A restart-when-live clip that has gone off air now shows its first frame in Preview and the
  multiview instead of an old frame or black.
- The **Play** function (API, Companion, shortcuts, triggers) now starts a stopped or finished
  clip, like the play button does; before, it did nothing until the clip had been played once.
- Reworded the plugin description and help text.

## 0.15.3

- An empty Preview or Program now shows a black box in the project's shape, framed in grey. Input thumbnails do the same.
- The time left on playing videos is much larger: big yellow numbers under Program, and larger, bolder ones on the input tiles.
- Drag the new divider under Preview/Program to resize the picture row against the inputs and mixer. Tallyfox remembers where you leave it. Preview and Program can also get much smaller now, and the transition buttons scroll when there isn't room for all of them.
- Slimmer overlay buttons.

## 0.15.2

- **Low-latency audio** (Settings → Audio). By default, when one source delivers its audio late (often a media file or an NDI feed), OBS delays *all* audio by up to a second (the meters, headphones and stream) and keeps that delay until OBS restarts. Tick Low-latency audio to switch on OBS's low-latency buffering mode instead: OBS keeps a fixed 20 ms of buffering and restarts the late source's audio. It takes effect the next time OBS starts.
- The debug report now shows which audio buffering mode OBS is using.

## 0.15.1

- Fixed a memory leak when OBS quit while a call's return feed (or another output) was still connecting.
- A trigger or shortcut step whose input has been removed from the project now shows "⚠ Input removed" in the trigger editor. Running it explains that the input was removed, instead of showing an ID.

## 0.15.0

- **Multiple program mixes.** Add Input → Mix (extra program output) creates another show with its own Preview, Program and transitions:
  - Right-click the Mix input and choose Mix Controls…. Click an input to put it on the mix's Preview, double-click to take it straight to Program, then Cut or Transition (Fade, Merge, Slide, Wipe or Dip to colour, any duration).
  - Send a Mix to any output (NDI, SRT, a recording, an HDMI screen…), show it in a multiview box, or use it inside the main mix like any other input.
  - Add as many mixes as you need. Each keeps its Preview and Program when the project is saved.
  - Shortcuts, triggers, Companion and the API: add Mix=1 (the first extra mix), Mix=2 and so on to Cut, CutDirect, Fade, Merge, Wipe, Slide, PreviewInput and ActiveInput.
  - Mixes are video only. Audio stays on the main mixer.

## 0.14.0

- **Audio tools on every mixer strip.** Click FX on a strip to open that input's audio tools:
  - Noise suppression (RNNoise or Speex), a noise gate, a 3-band EQ, a compressor with make-up gain, and a limiter. They always run in that order.
  - Voice Preset turns on noise suppression, the gate, the compressor and the limiter, with settings tuned for a speaking voice.
  - FX lights green while any tool is on.
  - The tools are OBS's own audio filters. They are saved with the input and use no CPU while off.
  - New functions AudioToolOn, AudioToolOff and AudioToolOnOff (Value = NoiseSuppression, Gate, EQ, Compressor or Limiter).

## 0.13.0

- **PTZ camera control.** Right-click an input and choose PTZ Camera…:
  - Connect over VISCA over IP (Sony cameras, UDP 52381), or plain VISCA over TCP (PTZOptics and most other PTZ cameras, port 5678) or UDP (port 1259).
  - Hold the arrow buttons to pan and tilt (diagonals too). There is a speed slider, zoom in/out, focus near/far, auto focus and Home.
  - Presets 1–16: click a number to recall it, or click Store… and then a number to save the camera's current position.
  - Optionally recall a preset automatically whenever that input goes to Preview, so the camera is framed before you take it.
  - New functions for shortcuts, triggers, Companion and the API: PTZMoveUp, PTZMoveDown, PTZMoveLeft, PTZMoveRight, PTZMoveUpLeft, PTZMoveUpRight, PTZMoveDownLeft, PTZMoveDownRight, PTZMoveStop, PTZZoomIn, PTZZoomOut, PTZZoomStop, PTZFocusAuto, PTZFocusManual, PTZFocusNear, PTZFocusFar, PTZFocusStop, PTZHome, PTZRecallPreset and PTZStorePreset. Value is the speed (0 to 1) or the preset number.

## 0.12.0

- **Tally lights and under-monitor displays (TSL UMD).** Open Outputs → Tally Lights (TSL UMD)…. Tallyfox sends each input's tally and name to tally lights, multiviewers and UMD displays:
  - Red means Program, which includes inputs on an overlay channel over Program. Green means Preview.
  - Protocols: TSL 5.0 over UDP or TCP, and TSL 3.1 over UDP.
  - Add as many destinations as you need. Each one sets the address of input 1 (input 2 uses the next address, and so on) and, for TSL 5.0, the screen number.
  - Tally is sent the moment it changes and again every second, so a display that starts later catches up. TCP reconnects on its own, and the status column shows whether each destination is connected.

## 0.11.0

- **Data Sources** (Automation → Data Sources…, Ctrl+Shift+S). Fill titles from:
  - Excel files (.xlsx; pick the sheet)
  - CSV and tab-separated files
  - Google Sheets (paste the sheet's link; share it as "anyone with the link can view")
  - JSON (optionally a path such as `data.items`)
  - XML or RSS feeds
  - text files, one row per line

  Files can be on disk or on the web. Local files reload the moment they are saved; web sources reload on a timer.
- Bind any column to a title field, or to a text, image or browser input. Click a row to put it on air, step with Previous and Next, or turn on Auto next every few seconds. A column that is missing leaves its field alone.
- Data source functions: `DataSourceSelectRow`, `DataSourceNextRow`, `DataSourcePreviousRow`, `DataSourceAutoNextOn`, `DataSourceAutoNextOff`, `DataSourceAutoNextOnOff`, `DataSourcePlay`, `DataSourcePause` and `DataSourcePlayPause`, all with `Value=Name,Table,Row`. There is also `DataSourceReload`.

## 0.10.0

- **Title designer (GT-style titles).** Add Input → **Title (designer)** starts from a template: lower third, one-line lower third, full-screen title, scoreboard, ticker, clock or countdown. The **Title Designer** then opens, and you can open it again later from the input's right-click menu with **Edit Title…**.
  - Elements: text, boxes, images, clocks and countdowns. Text can scroll as a ticker.
  - Styling: font, size, bold and italic, colour, outline, shadow, background colour, rounded corners, padding, opacity and alignment. Text can shrink to fit its box.
  - Each element has its own in and out animation (fade, slide from any side, wipe or zoom), with a length and a start delay.
  - Drag and resize elements on the canvas. Save and open designs as `.tftitle` files.
- Titles play their in animation when they go live. When an overlay channel takes a title off, it plays its out animation first.
- Title functions:
  - Set fields with `SetText`, `SetImage` and `SetTextColour`, using `SelectedName` (`Headline.Text`) or `SelectedIndex`.
  - Show and hide fields with `SetTextVisibleOn/Off/Toggle` and `SetImageVisibleOn/Off/Toggle`.
  - Play animations with `TitleBeginAnimation` (`TransitionIn` / `TransitionOut`).
  - Countdowns: `StartCountdown`, `PauseCountdown`, `StopCountdown`, `SetCountdown`, `ChangeCountdown` and `AdjustCountdown`. A countdown title's right-click menu also has Start, Pause and Reset.
  - `AddInput` with `Title|<template>|<name>` adds a designed title.
- The API's XML lists every title field (`<text name="Headline.Text">`, `<image name="Logo.Source">`) with its current value, including running clocks and countdowns, so Companion can show them.

## 0.9.9

- Nothing is heard on the computer at startup. When OBS starts or a project opens, Tallyfox turns off OBS's own audio monitoring on every source. OBS restores that setting from the project, and Tallyfox's headphones didn't show it. Pick something in the headphones to listen to it.
- The OBS log notes any browser source whose "Control audio via OBS" is off. Those play their sound straight to the computer, whatever the monitoring is set to.

## 0.9.8

- New option: run OBS in the background. Turn it on in Settings (General): "Run OBS in the background". The OBS window is hidden instead of minimised, so it has no taskbar button and its preview stops drawing. Closing Tallyfox quits OBS. If you are streaming or recording, OBS still asks first.
- The Inputs menu has a new "OBS Settings…" item, so OBS's settings can be opened without showing its window. "Show OBS Window" brings OBS back.

## 0.9.7

- The headphones now start off when OBS starts or a project opens, so nothing is heard until you pick something to listen to. Before, whatever you'd been listening to last time (often Master) came straight back on. The headphone device and volume are still remembered.
- The debug log shows each input's own OBS monitoring setting ("Monitor Only" or "Monitor and Output" in OBS's Advanced Audio Properties). That setting plays an input out of the monitoring device on its own, whatever Tallyfox's headphones do.

## 0.9.6

- **Overlay audio is now a per-input choice, off by default.** An input put on an overlay channel shows but isn't heard, unless its Input Settings → **Audio follows on overlays** box is ticked. On Program, and as a layer of what's on Program, an input is heard as before.
  - "Audio always on" inputs are still heard through the audio bus while they're on an overlay.
  - The new `OverlayAudio` function (Value = on, off or toggle) sets this from Companion or the API, and the XML reports `overlayAudio` for each input.
  - **Existing projects:** inputs that were heard on overlays before are now silent there until the box is ticked.

## 0.9.5

- Fixed the stuck-click problem on macOS for real: buttons greyed when clicked but did nothing (Cut, overlays, everything) until the window was reopened or you right-clicked somewhere. Debug Mode found the cause. macOS sometimes loses the release of a right click, often from a right-click menu, so Qt kept believing the right button was held. While it believed that, every left click's release went astray. Now, when a click arrives while Qt thinks another button is held, Tallyfox asks the system. If that button is actually up, Tallyfox releases it, gives macOS the missing button-up, and passes the click on as normal. The log says "Qt still thought the right mouse button was held" when this happens. This only runs when a click arrives and costs nothing otherwise.

## 0.9.4

- **Debug Mode** (Help → Debug Mode, off by default). While it's on, the debug log (🐞 Copy Debug Log, Help menu, Ctrl+Shift+D) includes a detailed record of the last 10 minutes:
  - every click, with its press and release and which button or window received each;
  - keys pressed (never what you type into text boxes);
  - which window has focus, and dialogs, menus and popups opening and closing;
  - windows blocked by a dialog, and anything holding the mouse;
  - every function run, from the window, triggers, shortcuts or the API, and its result;
  - Program, Preview and overlay changes, and Qt warnings.

  Turn it on to track down a problem and leave it off for shows. While it's off, nothing is watched or recorded.
- The debug log's OBS section is the startup header plus the last 10 minutes, with lines that repeat back to back counted instead of copied. The previous session's log is shorter. This costs nothing until you copy the log.

## 0.9.3

- Fixed the Tallyfox window getting stuck on macOS, where every click only greyed the button and nothing happened until the window was closed and reopened. The cause: the Mac sometimes never delivers the mouse release, so a click never finishes. Tallyfox now checks with the system and, if the button is already up, finishes the click itself. When this happens, the OBS log says "the system lost a mouse release".
- On macOS, display outputs, fullscreen projectors and monitor walls no longer use macOS full screen, which moves the window to its own Space with an animation. They now cover the screen with a borderless window above the menu bar. A display output closed or restarted during that animation could leave an invisible window over Tallyfox.
- Display outputs no longer take keyboard focus from the Tallyfox window when they start.
- The debug report lists every open window and dialog, which one is active, and what is holding the mouse, to help track down a window that stops responding.

## 0.9.2

- **Delay for any input.** Right-click an input → **Delay…** to hold back its picture (up to 10 seconds) and its sound (up to 20 seconds). Use it, for example, to line graphics or local cameras up with a remote feed that arrives late.
  - The delay applies everywhere the input appears: Preview, Program, layers, overlays, outputs and the multiview.
  - **Sound follows the picture delay** keeps them in step, or set the sound separately.
  - The dialog shows the delay in frames and how much video memory it uses.
  - A replaced input keeps its delay.
- New functions:
  - `SetVideoDelay` (ms)
  - `SetFrameDelay` (frames)
  - `SetInputDelay` (picture and sound together, ms)
  - `SetAudioDelay` (ms), now limited to OBS's range.
- The API XML reports each input's `frameDelay`, so Companion's `input_…_framedelay` variable works. It also reports `videoDelay` and `audioDelay` in ms.

## 0.9.1

- OBS hotkeys for Tallyfox (Cut, Transition 1–4 and the rest under Settings → Hotkeys) now work while the Tallyfox window or the monitor wall has focus, on every system. Before, macOS without Input Monitoring and Linux on Wayland never passed those keys to OBS when Tallyfox was the active window.
- A key bound both as a Tallyfox shortcut (Settings → Shortcuts) and as an OBS hotkey now runs its action once. Before, it ran twice, so a Cut cut and then cut straight back.
- Hotkeys are ignored while you type in a text field.
- Bitfocus Companion's variables now pick up more of Tallyfox's state:
  - each input's balance (it always read 0);
  - each input's zoom and pan;
  - each layer's position, size and crop;
  - the file being recorded (`recording_filename1`);
  - new `SetDynamicInput1`–`4` functions that fill `dynamic_input_1`–`4`.
- Quitting OBS while a call return feed is still connecting no longer reports a stopped output to OBS during shutdown.

## 0.9.0

- **Unlimited announcers on calls, each with their own mix-minus.** Every call's return
  feed now gets a private mix that Tallyfox builds itself instead of using one of OBS's
  six audio tracks. Any number of guests hear each other (and your mics, game and
  music) without hearing themselves, and buses A–E stay free for your own use.
  - It's on by default, and **Master minus the guest** is the default for new calls. In
    the call window you can switch a guest to any bus minus themselves, or turn mix-minus
    off.
  - It follows the bus exactly as you hear it: what's live, layered or always-on, the
    faders and mutes.
  - It runs with very little buffering (about 40 ms) for live commentary.
  - A source that records your headphone device (which would echo a guest's own voice
    back to them) is left out automatically and noted in the log.
- **Replace an input:** right-click an input → **Replace with** → a new source of any
  type, or the source of another input (that input is then removed). The input keeps its
  number, name, layers, triggers, shortcuts, Companion buttons, audio routing, fader and
  filters. Also available as the `ReplaceInput` function.
- **Program as an input:** Add Input → **Program (layer the show)** gives you the
  Program picture as an input you can layer, put on an overlay channel or send to an
  output with more on top. If you place it inside Program itself, it shows the previous
  frame (a mirror-in-mirror effect) instead of locking up.
- The return feed's log no longer says it "could not reach the guest" when the guest
  simply closed their page.

## 0.8.8

- **Call return feeds now use Tallyfox's own WebRTC sender**, so guests on a different
  network (another house, mobile data, a strict router) receive your return feed. OBS's
  built-in WHIP output only told the guest about connection routes after the guest had
  already answered, which works only when both sides are on the same network. The new
  sender collects every route first, including VDO.Ninja's relay (TURN) servers, and sends
  them all with its offer. It uses the WebRTC library OBS already ships, so there is
  nothing extra to install. If that library can't be found, OBS's own output is used as
  before.
- Lower latency for live commentary: the return feed's encoder now runs with low-latency
  tuning (x264 `zerolatency`, NVENC low-latency, QuickSync ultra-low latency), alongside
  the existing no B-frames and no look-ahead settings. Lost video packets are resent
  when the guest asks for them, so a lossy connection doesn't freeze the picture until the
  next keyframe.
- The log now shows how the return feed connected (local network, public address or TURN
  relay) and how many routes each side offered, which makes connection problems easier to
  diagnose.
- 0.8.7's advice for a failed return feed (`&relay`, Windows Firewall) didn't help, because
  the real cause was the one fixed above. It has been replaced.

## 0.8.7

- A call's return feed no longer shows "● Live" while WebRTC is still trying to reach the
  guest: it shows "… Connecting" until video is actually flowing.
- When the return feed can't reach the guest's network, the message now says what to do:
  the guest adds `&relay` to the end of their link and reloads, or you allow OBS through
  Windows Firewall.

## 0.8.6

- Right-click an input tile's header to **minimize** it (hide its thumbnail) or expand it
  again, or to minimize / expand all tiles at once. Each input remembers its state in the
  project.
- Windows and dialogs now scale properly: text boxes and drop-downs stretch with the window
  instead of staying small (most visible on macOS), forms line up on the left, long help
  text wraps, every dialog has a resize grip, and no window opens bigger than the screen.
- The Preview and Output panes can shrink further, for smaller screens.

## 0.8.5

- Fixed OBS crashing when the debug log was copied or saved a second time (🐞 Copy Debug Log,
  Help menu, Ctrl+Shift+D). The first copy also damaged OBS's stream settings in memory.
- Fixed the Tallyfox window sometimes ignoring all clicks until it was closed and reopened.
  This could happen after dragging an input tile; a stuck mouse grab is now released
  automatically.

## 0.8.4

- The offer to install NDI is now easy to see: it waits until other dialogs (such as the
  "update installed" report) have closed, then appears in front of the Tallyfox window.
- While a project uses NDI and OBS has none, a red **⚠ NDI not installed: Install…** button
  stays in the top-right corner of the Tallyfox window.
- New **Help → Install NDI (DistroAV + NDI Runtime)…**, available at any time.

## 0.8.3

### New
- **NDI setup help.** When a project uses NDI but NDI isn't working in OBS (the DistroAV
  plugin isn't installed, or its NDI Runtime is missing), Tallyfox says so right after the
  project loads and offers **Install DistroAV and NDI Runtime**. On macOS and Windows it
  downloads the NDI Runtime from NDI and the latest DistroAV from its GitHub releases, then
  opens their installers (they ask for your password); restart OBS afterwards. On Linux it
  opens DistroAV's install page. **Don't Ask Again** turns the question off.

## 0.8.2

### Fixed
- **Opening a bundle (.zip) no longer asks for a folder.** After you picked the zip, a second
  window asked where to unpack it; on macOS that window shows no title, so it looked like a
  stray folder picker, and closing it opened nothing. The bundle now unpacks next to the
  zip, into a folder named after it (or into Documents/Tallyfox Projects if that place
  can't be written to), and opens.

## 0.8.1

### Fixed
- **A bundle's project file opened on its own now finds its media.** When a bundle's .zip
  was unpacked by hand (for example by double-clicking it in Finder) and its
  `project.tallyfox` was opened directly, images and videos stayed blank because their paths
  still pointed into the bundle. Tallyfox now looks for them in the `media` folder next to
  the project file, and says which ones are missing, if any.

## 0.8.0

### New
- **Updates install with a progress bar when OBS starts.** When an update has downloaded,
  Tallyfox asks to **Restart OBS Now** or **Later**. As OBS starts again, a window shows the
  install's progress before Tallyfox loads, then OBS carries on starting with the new
  version. Nothing is touched during a show (the question waits while you stream or
  record).
- **You're told when an update is installed:** "✓ Tallyfox Studio X was installed
  successfully", with what's new. If it couldn't be installed, you see why, with **Try
  Again**, **Install When OBS Closes** or **Don't Install**.
- **List Ended trigger:** runs when a List finishes its last ticked clip (it never fires
  while Loop is on). Set it up in Triggers like any other input event.
- **Time left in the whole list** now shows live in the playback controls, next to the
  clip's own time left ("-00:12  list -03:40"). On the mixer strip it's in the time's tooltip.

### Notes
- Updating from 0.7.0 to 0.8.0 still installs when OBS closes (0.7.0 doesn't have the new
  installer yet). From then on, updates install as OBS starts. Tallyfox adds a small helper
  plugin, `tallyfox-boot`, next to itself in the plugins folder; it does nothing unless an
  update is waiting.

## 0.7.0

### New
- **List inputs: a better playlist.** Add Input → **Video list (playlist)**, drop a folder of
  videos or music on the window, or right-click a video → **Make a List from this File**.
  - **Tick and untick clips at any time**, also while the list is on air. Unticked clips are
    skipped, and the clip that is playing carries on.
  - **See how long is left:** the tile shows which clip is playing (e.g. "2/7  Intro") and
    that clip's own time left. The list window shows every clip's length, a countdown on the
    one playing, and the time left in the whole list.
  - **Auto Next** (on by default): when a clip ends, the next ticked clip plays.
  - **Auto First:** whenever the list goes to output, it starts from the first ticked clip.
    While the list is off air, that clip is already loaded and ready.
  - **Loop:** after the last ticked clip, it starts again from the first.
  - Auto Next, Auto First and Loop follow whatever is ticked, in the order shown, so changing
    the list changes what plays next straight away. The list window shows what comes next.
  - **A List made from a folder follows the folder:** files added to it join the list in
    name order, and deleted ones leave it.
  - Open the list with ☰ on the tile, by double-clicking the tile, or right-click →
    **Edit List…**. In it you can drag to reorder, drop files to add them, and double-click
    a clip to play it.
  - A List is an ordinary OBS Media Source, so meters, headphones, auto gain and filters work
    as for any video. It doesn't need VLC, and it works the same on macOS, Windows and
    Linux. Clips change over in a few frames, holding the last frame until the next clip
    starts.
  - Functions `ListAdd`, `ListRemove`, `ListRemoveAll`, `SelectIndex`, `ListItemOn`,
    `ListItemOff`, `ListItemToggle`, `AutoPlayNext(On/Off)`, `AutoPlayFirst(On/Off)`;
    `NextItem` and `PreviousItem` skip unticked clips. `AddInput` takes `List|<folder>`.
  - The XML gives a List `type="VideoList"`, `selectedIndex`, `autoNext`, `autoFirst` and a
    `<list>` with each clip (`selected`, `enabled`, `duration`).
- Dropping a folder of videos or music now makes a List instead of a VLC playlist. VLC
  playlists you already have keep working, and Add Input still offers **VLC playlist**.

## 0.6.1

### Fixed
- **Master and bus headphones are in sync with the picture.** Listening to Master or a bus
  could drift up to about a second behind the video, while listening to a single input stayed
  in sync. OBS delays its mix by its audio buffering, which grows when a source delivers audio
  late (the OBS log shows "Max audio buffering reached"), and the headphones played that mix.
  The headphones now build a bus from each of its sources as their audio arrives, following
  each input's fader, mute and audio-follows-video, so a bus sounds in step with the picture
  no matter how much OBS buffers. Your stream and recordings were never affected. A bus that
  holds a nested OBS scene with audio is still heard from OBS's mix, and the OBS log says so.
- **Thumbnails in the wrong place on macOS.** The input thumbnails could be drawn over the
  bottom of the Preview while the tiles stayed empty, with titles drawn twice. On macOS a live
  video view didn't follow its tile when the input bar moved or scrolled. Thumbnails, the
  Preview and Program, and monitor wall tiles now follow their place in the window, and are
  cut off at the edge of the input bar when it is scrolled.

### Tip
- If audio drifts in OBS itself, turn on **Low latency audio buffering mode** in OBS Settings →
  Advanced → Audio, and restart OBS after a "Max audio buffering reached" line in the log.

## 0.6.0

### New
- **Auto gain on every input.** Tick **Auto gain** on any mixer strip and Tallyfox keeps that
  input near a target loudness: quiet microphones are turned up and loud ones down, gently
  (it rises slowly, falls faster and holds during pauses), and it pulls straight down if a peak
  gets close to 0 dBFS. It works before the fader, so the fader still sets your mix. The box
  shows how much it is adding or taking away, e.g. "Auto +4.1".
  - Set the target (default −20 dBFS) and how far it may turn an input up or down (18 dB each)
    in **Settings → Audio → Auto gain**.
  - It is an OBS Gain filter named "Tallyfox Auto Gain" at the top of the input's filters, so
    your own compressor or limiter still comes after it. It is saved with the project and
    copied when you duplicate an input.
  - Functions `AutoGainOn`, `AutoGainOff`, `AutoGainToggle`; the XML has `autoGain` and `gainDb`
    for each input.
- **Peak and dB readouts in the mixer.**
  - Every meter has a dB scale.
  - Under each strip are the highest peak of the last 2 seconds (red **CLIP** when it reached
    0 dBFS) and the fader level in dB.
  - Dragging a fader shows its dB.
  - Master and every bus show their peak above the meter.
- **Copy and paste input properties.** Right-click an input → **Copy Properties**, then
  right-click another → **Paste Properties…** and tick what to paste:
  - layers (all 10, with positions and crops)
  - filters (in the same order, enabled or not)
  - the input's triggers
  - audio settings (volume, mute, follows video, buses, auto gain)
  - zoom and pan
  - loop
  - source settings (for inputs of the same type)

  Tick several inputs in the list to paste onto all of them at once. Functions
  `CopyInputProperties` and `PasteInputProperties` do the same from Companion or the API.

### Fixed
- Duplicating an input now keeps its layers' crops.
- The update window's patch notes read cleanly (no Markdown marks), and the note about
  installs the updater can't update appears once.

## 0.5.0

### New
- **Drag inputs to reorder them.** Grab an input's picture or name in the input bar and drop it
  where it should go; a blue line shows where it will land, and the bar scrolls when you drag
  near its edge. Input numbers follow the new order, so the API, Companion and shortcuts
  use it straight away.
- **Drop files on the window to add inputs.** Tallyfox recognises each file and makes the right
  kind of input:
  - pictures (PNG, JPEG, GIF, WebP, BMP, TGA, PSD) → Image
  - videos (MP4, MOV, MKV, WebM, AVI, MXF, MPEG-TS…) → Video
  - music (MP3, WAV, AAC, M4A, FLAC, OGG, AIFF…) → Audio
  - a folder of pictures → Image slideshow; a folder of videos or music → VLC playlist
    (or one input per file without the VLC plugin)
  - web pages (HTML) → Browser; text files → a text input that shows the file
  - a `.tallyfox` project → opens it

  Files with an unusual extension are recognised by their content. Drop them on the input bar
  to put them at that spot, or anywhere else to add them at the end. Anything that can't be
  added is listed with the reason.
- `AddInput` takes files too: `Video|<file>`, `Image|<file>`, `Audio|<file>`,
  `Photos|<folder>` or `File|<file or folder>`.
- The update window shows the new version's patch notes (Show Details…).

### Better
- **Hardware video decoding** for video files (Apple VideoToolbox on a Mac, NVIDIA / Intel / AMD
  on Windows and Linux), for new video inputs from Add Input and drag and drop. Playing several
  clips at once takes much less CPU, especially on Apple Silicon. When a file can't be decoded
  in hardware, it falls back to software by itself. Existing inputs: Source Properties →
  "Use hardware decoding when available".
- The input bar keeps its scroll position when inputs are added, removed or moved.

## 0.4.1

- Installs into OBS 33's new plugin folders as well as the old ones, so it works on OBS 31, 32,
  33 and later without being marked "Legacy". Installs from older versions move over by
  themselves on OBS 33, and the updater keeps both copies current.

## 0.4.0

- **Automatic updates:** checks GitHub at startup and every 6 hours, downloads in the
  background, checks the SHA-256, and installs when OBS closes (or Restart OBS Now).
- **Many outputs at once:** outputs showing the same picture share one render and one encoder
  (two recorders and a third recording: 298% → 234% OBS CPU). New per-output **Own render**
  option to switch an output's feed live without a restart.
- **Media controls under the Output display** for every clip on air (program, its layers,
  overlay channels).
- Recordings never overwrite an earlier file: a name that's taken gets " (2)".

## 0.3.0

- **Projects:** File menu with Open, Save, Save As, **Save Bundle** (project plus every media
  file in one `.zip`, ZIP64 for big files), Open Recent and **Import Inputs from Project**.

## 0.2.2

- Overlay channels remember their input.
- Per-output audio can be a single input's audio.
- SRT listener outputs restart cleanly.

Older releases: see the Releases page on GitHub.
