# Tallyfox Studio

A live production switcher built on top of OBS Studio (macOS first,
also builds for Windows and Linux).

Tallyfox runs inside OBS as a plugin and opens its own full-screen switcher window,
so you work in a classic switcher layout: Preview on the left, Output on the right,
transitions, the overlay channels and the T-bar in the middle, input thumbnails along the bottom and an
audio mixer on the right. OBS handles the parts it already does well: capture,
the GPU compositor, encoding, streaming and recording, NDI (through DistroAV) and
Blackmagic SDI.

What changed in each version: [CHANGELOG.md](CHANGELOG.md) (also shown on each release
and in Tallyfox's update window).

```
┌──────────── PREVIEW ────────────┐ Quick Play  T ┌──────────── OUTPUT ─────────────┐
│                                 │    CUT      | │                                 │
│                                 │ Fade  ▾ ms  | │                                 │
│                                 │ Merge ▾ ms  | │                                 │
│                                 │ Slide ▾ ms  | │                                 │
│                                 │ Wipe  ▾ ms  | │                                 │
│                                 │    FTB      | │                                 │
│                                 │ OVERLAY [Off] │                                 │
│                                 │ 1: Lower 3rd  │                                 │
└─────────────────────────────────┘ 2 (Logo)    ↕ └─────────────────────────────────┘
 ┌1 Camera 1┐┌2 Camera 2┐┌3 NDI Guest┐┌4 Lower 3rd┐ …            │ MASTER │ mixer │
 │▒▒▒▒▒▒▒▒▒▒││▒▒▒▒▒▒▒▒▒▒││▒▒▒▒▒▒▒▒▒▒▒││▒▒▒▒▒▒▒▒▒▒▒│              │  ▮▮    │ ▮ ▮ ▮ │
 │✕ QuickPlay Cut Loop Audio  Overlay 1 2 3 4 │                   │        │       │
 [Add Input] [Record] [External] [Stream] [Virtual Cam] [Multiview] [Monitor] [Triggers] … 12:00:00
```

## Features

| Feature | Tallyfox |
|---|---|
| Inputs with live thumbnails and tally (green = preview, red = live, orange = overlay; a filled name bar marks the input that is itself in Preview or Program, and a tinted name (green in Preview, red in Program) with no coloured border marks an input that only shows there as a layer of another input) | ✅ Click = preview, double-click = settings, right-click = full menu. **Drag a thumbnail or an input's name to reorder the inputs**: a blue line shows where it lands, and the bar scrolls when you drag near its edge (or right-click → Move Left / Right, or `MoveInput`) |
| **NDI inputs** | ✅ Via the DistroAV plugin. The Add Input dialog lists NDI sources on the network |
| SDI/HDMI capture | ✅ Blackmagic DeckLink, UVC/USB cameras, capture cards. **Unplugged cameras come back by themselves:** when a camera or capture card is unplugged and plugged in again, its input picks it up again, also on another USB port (it is found again by its name; with two identical cameras the one no other input has). On Windows OBS on its own never reopens a device that was unplugged; on macOS and Linux only on the same port. Tallyfox reacts to the system's own "device added / removed" notices, so it costs nothing while nothing is plugged in or out |
| Video, image, slideshow, playlist, browser, colour, title/text, SRT/RTMP/RTSP stream inputs, desktop/window/audio capture | ✅ Plus any other OBS source type through "Other…" |
| **Title Studio (title designer)** | ✅ Add Input → **Title (Title Studio)**: start from a template and design it in **Title Studio** (right-click the input → **Edit in Title Studio…**). A **template gallery** with live previews (lower thirds, name straps, breaking news, location tag, social handle, up next, quote, full-screen title, scoreboard, ticker, clocks, countdown, production clock), or add a template to the current design. The **canvas** shows the title as it will look: click to select, **drag to move with snapping guides** (edges, centres, other elements, safe areas; Alt turns it off), pull the **8 handles** to resize (Shift keeps the proportions), **double-click text to type on it**, Shift-click or drag a box to pick several, arrow keys nudge, Ctrl+wheel zooms. A **layers** list (front at the top, drag to reorder, eye to hide, lock so it can't be picked, double-click to rename), a grouped **inspector** (content, text, fill & border & effects, position & size, animation) whose style changes apply to every selected element, a **toolbar** to insert text, shapes, images, clocks, countdowns and production-clock parts, **undo / redo**, **align and distribute**, bring to front / send to back, duplicate, copy / paste, and Play in / Play out. Drop image files on the canvas to add them. Checks, dark, light or green behind the title. A red **ON AIR** strip shows while the title is live: every change is seen straight away. The inspector says when a data source fills a field. Designs save as `.tftitle` files. Elements: text, boxes, images, clocks, countdowns, production clock and scrolling tickers, each with fonts, colours, outline, shadow, background, rounded corners and its own **in and out animation** (fade, slide, wipe, zoom; length and start delay). Titles animate in when they go live and out when an overlay channel takes them off. Fields work like vMix GT titles: `SetText` / `SetImage` / `SetTextColour` with `SelectedName=Headline.Text` or `SelectedIndex`, `SetTextVisibleOn/Off`, `SetImageVisibleOn/Off`, `TitleBeginAnimation`, `StartCountdown` / `PauseCountdown` / `StopCountdown` / `SetCountdown` / `AdjustCountdown` (a countdown can also **count up** from 0:00 to its length, like a race clock); the XML lists every field, so Companion shows them |
| **Data Sources** | ✅ Automation → **Data Sources…**: rows from an **Excel** file (.xlsx, any sheet), **CSV** / tab-separated, a **Google Sheet** link (shared as "anyone with the link"), **JSON**, **XML / RSS** or a text file (one row per line), from disk or the web. Local files update the moment they are saved; web sources reload every few seconds. Bind columns to title fields (or to a text, image or browser input), then pick a row, step with Previous / Next, or **Auto next** every few seconds. Functions: `DataSourceSelectRow`, `DataSourceNextRow`, `DataSourcePreviousRow`, `DataSourceAutoNextOn/Off/OnOff`, `DataSourcePlay/Pause/PlayPause`, `DataSourceReload` (`Value=Name,Table,Row`) |
| **Text that grows when there's room** | ✅ The main window's text grows once the window is bigger than about 1440 × 860 (up to 1.6×). Input tiles grow, thumbnail and text, while every input still fits the input area (up to 2×), so inputs read from across the room. Mixer strips widen to fit the mixer, with bigger text and fader caps. Tallyfox's dialogs and windows grow their text when you make them bigger than they opened |
| **Drag and drop files to add inputs** | ✅ Drop files or folders from Finder / Explorer / your file manager anywhere on the window, and each becomes the right kind of input: pictures (PNG, JPEG, GIF, WebP, BMP, TGA, PSD) → **Image**, videos (MP4, MOV, MKV, WebM, AVI, MXF, MPEG-TS…) → **Video**, music (MP3, WAV, AAC, M4A, FLAC, OGG, AIFF…) → **Audio**, a folder of pictures → **Image slideshow**, a folder of videos or music → **List** (a playlist that follows the folder), web pages → **Browser**, text files → a **text** input that shows the file, a `.tallyfox` project, a vMix preset (`.vmix`) or bundle (`.vmixZip`) → opens it. Odd extensions are recognised by their content. Drop on the input bar to insert them at that spot. Also `AddInput` with `Video\|<file>`, `Image\|<file>`, `Audio\|<file>`, `Photos\|<folder>`, `List\|<folder>` or `File\|<path>` |
| **Multi-view layers per input** | ✅ 10 layers per input, edited **visually**: drag each layer's box on a canvas to move it, drag edges or corners to resize (Shift keeps the shape, snapping to edges, centre, thirds and other layers; Alt turns snapping off; arrow keys nudge), with a live result preview, 16 quick positions (PiP corners, side by side, quarters, lower third, logo…), exact % fields, crop and raise / lower. Right-click a tile → **Layers…**. Changes apply live. As in vMix, a layer shows the input the way it looks on its own: if that input has its own zoom or position (right-click → Position), the layer shows that framing inside the layer's box, cut off at the box's edges, so a zoomed-in camera stays zoomed in as a picture-in-picture. (Inputs at their normal size and position are shown directly, at no extra cost; only an input with its own zoom or position is drawn once more for the layers that show it.) |
| **Media playback controls** | ✅ Video and audio file inputs get a transport bar on their tile: elapsed / remaining time, seek bar, ⏮ ▶/⏸ ⏹ ⟲ ⏭ and Loop. Their mixer strip shows the time left with play/pause. **Whatever is on air gets the same controls under the Output display**: one row for each media input in the output (the program input, media in its layers, media on the overlay channels), with its name, so a clip can be paused, seeked or restarted without finding its tile. **What a video does when it goes live** (Input Settings → General → Playback, like vMix's AutoPlay / AutoPause / AutoRestart): *Play when it goes live*, *Pause when it leaves* (once the transition has finished) and *Start from the beginning each time*. All three are on for a new input. Turn the last one off and the clip carries on from where it was paused, as most vMix shows do. While a clip waits off air it stays paused; press ▶ to play it there anyway. A List's completion trigger fires when the whole list has finished, not after each item |
| **List inputs (playlists)** | ✅ Add Input → **Video list (playlist)**, drop a folder of videos or music on the window, or right-click a video → **Make a List from this File**. A List plays its clips one after another. It is an ordinary OBS Media Source underneath, so meters, headphones, auto gain and filters work as for any video, and it needs no VLC. ☰ on its tile (or double-click it, or right-click → **Edit List…**) opens the list, where you can: **tick or untick any clip at any time**, also while the list is on air (unticked clips are skipped, and the clip playing carries on); see each clip's **length** and the **time left in the clip playing and in the whole list**; drag to reorder; drop files on it to add them; double-click a clip to play it. **Auto Next** (on by default) plays the next ticked clip when one ends; with it off the list stops after the clip playing, so its time left and the **ListEnded** trigger follow that clip's end. **Auto First** starts the list from the first ticked clip whenever it goes to output, and has that clip ready while it's off air. **Loop** starts again after the last ticked clip. All three follow whatever is ticked, in the order shown. **Loop**, **Auto First** and **Auto Next** are also buttons on the List's tile, under the transport, so you can switch them without opening the list; Auto First and Auto Next turn green when on. A List made from a folder **follows the folder**: files added to it join the list in name order, deleted ones leave it. The tile shows which clip is playing (e.g. "2/7  Intro") and that clip's time left. The XML gives `type="VideoList"`, `selectedIndex` and a `<list>` with each clip (`selected`, `enabled`, `duration`). Functions `ListAdd`, `ListRemove`, `ListRemoveAll`, `SelectIndex`, `ListItemOn/Off/Toggle`, `AutoPlayNext(On/Off)`, `AutoPlayFirst(On/Off)`, `NextItem`, `PreviousItem` |
| Preview / Program, Quick Play, Cut, 4 transition buttons, T-bar | ✅ Effects: Fade, Swipe (Merge), Slide, Luma Wipe, Stinger, Fade-to-colour, Cut, plus any installed OBS transition, each with its own duration <br>The buttons between Preview and Output (Quick Play, CUT, the transitions, FTB, the overlay channels and All Off) **scroll** when the window is short, so none of them is ever cut off; the T-bar stays beside them. Click **Choose buttons…** at the bottom of the list (or right-click an empty spot in it) to pick which buttons show there; the choice is remembered |
| **Overlay channels** with their own fade or cut transitions | ✅ **8 channels**, each with its own effect and duration, and its own **position: Fullscreen or picture-in-picture** (10 PIP presets or a custom box you drag on a canvas). **Each channel remembers its input**: the overlay buttons, F1–F8, hotkeys and `OverlayInputN` without an input bring back the input last used on that channel (preview only the first time); an input tile's OV button puts a new input on it. Right-click an overlay button → Position, or put the preview input on it. Functions `SetOverlayPosition1…8` (Value = `Fullscreen`, `TopRight`… or `x,y,w,h` %), `OverlayInputNFullscreen`, `OverlayInputNPIP`. Keys F1–F8 |
| **Remote guests (calls)** | ✅ Add Input → **Call (remote guest)** makes an invite link: the guest opens it in any browser (phone or computer, nothing to install) and appears as an input, with their audio on its mixer strip. Video and audio come peer-to-peer over WebRTC through VDO.Ninja, optionally password-protected. A **return feed** (Program, clean Program, Preview or Multiview, plus a **mix-minus**: by default each guest hears Master without their own voice, or any bus you pick without it. Tallyfox builds a private mix for every guest, so **any number of guests** (announcers) hear each other without hearing themselves, and no bus is used up) goes back over WHIP as an ordinary Tallyfox output, and plays **in the same browser tab** (one link: their camera goes out, the show comes back full size with their own camera small in the corner). The return feed connects by itself once the guest's page is open and reconnects if they reload. Right-click the 📞 tile for the links, reconnect, new link or hang up. Functions `VideoCallAudioSource`, `VideoCallVideoSource`, `VideoCallConnect`, `VideoCallDisconnect` |
| Fade to Black | ✅ |
| **Black, never see-through, when Program is empty** | ✅ With nothing on Program (or a picture that does not fill the frame) every output sends **black at the project's size and frame rate**, also outputs that carry transparency (NDI in RGBA/BGRA) and the screen output. Preview, clean Program and Multiview feeds are black too. **Overlays only**, single overlay channels and **single-input** feeds keep their transparency, for keying |
| Audio mixer, mute, audio-follows-video / always-on, meters | ✅ The **Audio** button on each tile is **green when that input is heard** on the output (green outline = always-on but not live), grey when it is not, red when muted. In the mixer each strip's mute button is a **speaker**: the button turns **green** while the input is heard and playing sound, stays grey when it is not heard (off air with AFV, or silent), and the speaker turns **red and crossed out** when muted (Master and the buses too). **AFV** lights yellow when audio follows video. **The meters and faders get all the height there is**: each strip is the name (and a line showing any gain, auto gain, ducking or channel setting that is on), the meter and fader, then the level numbers, mute and AFV, the bus buttons and **FX · 🎧 · ⋯** (gain, auto gain, ducking and channels are in **⋯**). Every fader, Master's and the buses' included, starts and ends at the same height, and the fader cap stays in proportion to its track. **Master and the buses stay fixed** on the left while the input strips **scroll** sideways. **Hide an input from the mixer** (Input Settings, or right-click its strip): the header then shows **"N hidden"** ("· 1 live" while a hidden input is heard), click it to show them for a moment (dashed). **⧉ Pop out** opens the mixer in its own window for more room; close that window (or **Dock**) to put it back. It reopens where you left it |
| **Auto gain on every input** | ✅ Turn on **Auto gain** in a mixer strip's **⋯** menu and Tallyfox keeps that input near a target loudness (default −20 dBFS): it turns quiet microphones up and loud ones down gently (up to +18 / −18 dB, rising slowly and falling faster, holding during pauses), and pulls straight down if a peak gets close to 0 dBFS. It works before the fader, so the fader still sets the mix. The line under the strip's name shows how much it is adding or taking away (e.g. "Auto +4.1"). Target and limits in **Settings → Audio → Auto gain**. It is an OBS Gain filter named "Tallyfox Auto Gain" at the top of the input's filters, so your own compressor or limiter still comes after it. Functions `AutoGainOn`, `AutoGainOff`, `AutoGainToggle`; the XML has `autoGain` and `gainDb` per input |
| **Music ducking** | ✅ Open a mixer strip's **⋯** menu, **Ducking**, and choose **Music** (a music bed, a playlist, a game) or **Voice** (a mic, a guest call). While a Voice input is heard and talking, every Music input glides down (15 dB by default) and comes back up after the talking stops. The line under the strip's name shows it: "Music", lit amber with "Music −15" while the music is down, and "Voice" while a voice talks. Amount, threshold and timing in **Settings → Audio → Ducking**. A Voice input only counts when it is heard (not muted, live or audio always on) and above the threshold after its fader, so a closed mic never ducks. The fade happens sample by sample in a hidden filter at the end of the music input's filters, so it is smooth. Functions `SetDucking` (Music / Voice / Off), `DuckingOn`, `DuckingOff`, `DuckingToggle`, `SetDuckingAmount`; the XML has `duck` and `duckDb` per input and `<ducking talking="…">` |
| **Input gain & channels** | ✅ Every audio input's mixer strip has, in its **⋯** menu, a **Gain** slider that adds up to **+20 dB** (the **0** button resets it), and **L / R checkboxes** for **In** (which channels to take: left only, right only, or both) and **Out** (which stereo sides to send to). Left only in, both out turns a one-sided mic into a centred mono source; both in, one side out sends a mono mix (L+R averaged) to that side. The line under the strip's name shows any of these that are on (e.g. "Gain +6 · L→LR"), and **⋯** is lit. Applied sample by sample in a hidden filter at the top of the input's filters (after Auto Gain), saved with the project and copied by Duplicate and Copy/Paste Audio. Functions `SetGain` (0–20 dB), `SetAudioChannelsIn`, `SetAudioChannelsOut` (`L`, `R`, `LR`, `None`); the XML has `trimDb`, `channelsIn` and `channelsOut` per input |
| **Settings gears** | ✅ Every button with a right-click settings menu (Record, External, Stream, MultiCorder, Monitor, overlay buttons, headphone buttons, jingle pads) shows a small ⚙ on its left: click it for the same menu. Each input preview has a ⚙ in its header that opens that input's settings |
| **Production clock** | ✅ **Automation → Production Clock** (Ctrl+Shift+C, or click the clock at the bottom right) opens a big clock window: **time of day**, a **show timer** (started by hand, or by itself when streaming or the Record button starts), a **countdown to a target time** ("Off air 20:00", then the overrun as +mm:ss) and a **segment timer** (5:00 for the interview, ±1 minute, then the overrun; length 0 = stopwatch). Timers turn amber near zero and red when over. Hide the controls to use the window as a clean clock on another screen. The running timers also show in the status bar. Kept with the project, and a running timer carries on after a restart. **As an input:** Add Input → **Production clock** (full screen or corner), or **Add as Input** in the window: a title you can route to any output, overlay, multiview or NDI, and restyle in Title Studio, whose **Production clock** element shows any part of it. Functions `ShowTimerStart`, `ShowTimerStop`, `ShowTimerStartStop`, `ShowTimerReset`, `ShowTimerAuto`, `SetTargetTime`, `SetTargetName`, `ClearTarget`, `SegmentTimerStart`, `SegmentTimerPause`, `SegmentTimerStartPause`, `SegmentTimerReset`, `SetSegmentTimer`, `AdjustSegmentTimer`, `SetSegmentName`, `ProductionClockInput`; the XML has `<productionClock>` and the JSON state `productionClock` |
| **Peak and dB readouts** | ✅ Every meter has a dB scale (0, −6, −12, −20 … −50). Under each strip: the **highest peak of the last 2 seconds** (red **CLIP** when it reached 0 dBFS) and the **fader level in dB**; dragging a fader shows its dB too. Master and every bus show their peak above the meter |
| **Input delay** | ✅ Right-click an input → **Delay…**: hold its picture back up to 10 s and its sound up to 20 s, to line graphics or local cameras up with a late remote feed. Applies everywhere the input appears. Functions `SetVideoDelay` (ms), `SetFrameDelay` (frames, vMix name), `SetAudioDelay` (ms) and `SetInputDelay` (both); the XML reports `frameDelay` |
| **Replace an input** | ✅ Right-click an input → **Replace with** → a new source of any type, or the source of another input (that input is removed). The input keeps its number, name, layers, triggers, shortcuts, Companion buttons, audio routing, fader and filters. Function `ReplaceInput` (Value = another input, or `type:<obs source type>`) |
| **Program as an input** | ✅ Add Input → **Program (layer the show)**: the Program picture as an input, for layers, overlays or outputs that show the programme with more on top. Placed inside Program itself it shows the previous frame (a mirror-in-mirror effect) and can't lock up |
| **Copy / paste input properties** | ✅ Right-click an input → **Copy Properties**, then right-click another → **Paste Properties…** and tick what to paste: **layers** (all 10 with positions and crops), **filters** (colour, chroma key, LUT, audio filters… in the same order, enabled or not), **the input's triggers**, **audio** (volume, mute, follows video, buses, auto gain), **position** (zoom / pan), **playback** (loop) and, for inputs of the same type, **source settings**. Paste onto several inputs at once by ticking them in the list. Filters and triggers replace the target's own (or are added after them, if you untick that). Functions `CopyInputProperties` and `PasteInputProperties` (Value = `Layers,Filters,Triggers,Audio,Position,Playback,Source`; empty = all but Source) |
| **Audio buses** Master + A–E | ✅ Route each input to any mix of buses with the **M A B C D E** buttons on its mixer strip (M is Master; or Input Settings). Each bus has its own meter, **fader and mute** (Master too). **Right-click a bus button on a strip to set that input's own level to the bus** (the button is underlined when it isn't 0 dB). Audio-follows-video applies to every bus. The mixer only shows the buses in use (routed from an input or OBS audio source, carried by an output, being listened to, or with its fader or mute changed), and input strips widen to fill the mixer, with bigger text and fader caps when wide (and scroll when there are more than fit) |
| **Per-output audio** | ✅ Every SDI / NDI / stream output sends the bus you pick (e.g. Master to the stream, Bus A to the truck, Bus B to a translator), **or one input's audio on its own** (Audio → "Only input N"): before its fader and always on, or following its fader, mute and audio-follows-video. Recorder outputs record several buses as separate tracks. Functions `SetOutputAudioBus`, `SetOutputAudioInput` (Value = `output,input[,follow]`) |
| **External outputs, unlimited** | ✅ Any number of outputs of any kind. **Each output has its own feed** (Program, clean Program, Overlays only for an external keyer, Preview, Multiview, any input as an ISO, or any OBS scene or source) **and its own overlay channels** (e.g. Program with only overlay 1 on the stage screen, and all overlays on the stream) |
| **Stream button: every internet stream** | ✅ The **Stream** button starts and stops all your internet streams together: any number of **RTMP / RTMPS / SRT / RIST** destinations (YouTube, Twitch, Facebook, a CDN, an SRT receiver), each with its own feed, overlays, audio and encoder, plus OBS's own stream when ticked. Right-click it (or its ⚙, or **Outputs → Streams**) to add and configure them; untick **Stream button** on one to run it on its own. The button shows how many are live ("Stream 2/3"). **External** now holds only SDI / HDMI, screens and NDI. **Record** can record any output or stream (its picture and sound, as sent) and **MultiCorder** any or all of them. `StartStreaming` / `StopStreaming` / `StartStopStreaming` work the Stream button (Value = one stream, or OBS); `SetStreamIncludesObs` On / Off |
| SDI / HDMI out (Blackmagic) | ✅ DeckLink SDI ports and the HDMI out of UltraStudio, Intensity and Mini Monitor devices, limited only by the physical ports. Fill + key supported |
| **Tally lights / TSL UMD** | ✅ Outputs → **Tally Lights (TSL UMD)…**: send red (Program, overlays on Program included) and green (Preview) tally plus each input's name to tally lights, multiviewers and under-monitor displays over **TSL 5.0** (UDP or TCP) or **TSL 3.1** (UDP). Any number of destinations; choose the address of input 1 and the TSL 5.0 screen. Sent on every change and once a second |
| **PTZ cameras** | ✅ Right-click an input → **PTZ Camera…**: control a PTZ camera over **VISCA over IP** (Sony, UDP 52381) or plain VISCA over TCP (PTZOptics and most others, port 5678) or UDP (1259). Hold-to-move pad with diagonals, speed, zoom, focus (near/far/auto), home and presets 1–16 (recall, or **Store…** then a number). Optionally recall a preset automatically when the input goes to **Preview**. Functions `PTZMoveUp`…`PTZMoveDownRight`, `PTZMoveStop`, `PTZZoomIn`/`Out`/`Stop`, `PTZFocusAuto`/`Manual`/`Near`/`Far`/`Stop`, `PTZHome`, `PTZRecallPreset`, `PTZStorePreset` (Value = speed 0–1 or the preset number) |
| **Audio tools (EQ, compressor, gate…)** | ✅ The **FX** button on every mixer strip opens that input's audio tools: **noise suppression** (RNNoise or Speex), **noise gate**, 3-band **EQ**, **compressor** (with make-up gain) and **limiter**, always in that order. **Voice Preset** sets up a speaking voice in one click. FX lights green when any tool is on. They are OBS's own audio filters, saved with the input and only running when on. Functions `AudioToolOn`, `AudioToolOff`, `AudioToolOnOff` (Value = NoiseSuppression, Gate, EQ, Compressor or Limiter) |
| **Multiple program mixes (Mix inputs)** | ✅ Add Input → **Mix (extra program output)**: a second (third…) show with its own **Preview and Program**, Cut and transitions (Fade, Merge, Slide, Wipe, Dip to colour). Right-click it → **Mix Controls…** (click an input for Preview, double-click to take it straight to Program). Send a Mix to any output (NDI, SRT, recording, HDMI…) or use it inside the main mix like any input. The API takes `Mix=` on `Cut`, `CutDirect`, `Fade`, `Merge`, `Wipe`, `Slide`, `PreviewInput` and `ActiveInput` (Mix=1 is the first extra mix). Video only: audio stays on the main mixer. A mix can't be put on itself or on a mix it already shows |
| **Phone camera (QR code)** | ✅ Add Input → **Phone camera (QR code)**: scan the QR code with a phone (iPhone Safari or Android Chrome), allow the camera, and the phone is a wireless camera input, microphone included. Back or front camera, 1080p or 720p, optional password; nothing to install. The QR code is in the input's right-click menu and the web controller's **Calls & phones** tab. Keep the phone's screen on and the page open |
| **Nanny cam (records on motion)** | ✅ Add Input → **Nanny cam (records on motion)**: a camera that records a clip whenever something moves in its picture, like a doorbell camera. The clip starts when it sees motion (within about a second) and ends a set time after the last movement (10 s by default), one file per clip with the input's name, date and time, the input's own sound included. It records whether or not the input is on air. Any camera, capture card, NDI or phone camera input can do it too: **Input Settings → Nanny cam → Record when it sees motion**, with a **sensitivity** slider (big movements only … small movements too) and how long to keep recording. A whole-picture change in brightness (a cloud, the camera adjusting its exposure) is not counted as motion. The tile shows **◉ Watching** or **● REC 0:12**; right-click for the last clip and the clips folder. Clips use the input recordings' file, folder and quality settings (MultiCorder → Files and quality). Watching costs almost nothing: five times a second each nanny cam is shrunk to a tiny picture on the GPU and compared, and nothing runs while no input is a nanny cam. Triggers **Nanny cam sees motion** and **Nanny cam: motion over** (for example to cut to that camera); functions `NannyCamOn`, `NannyCamOff`, `NannyCamToggle`; the XML has `nannyCam`, `motionRecording` and `motionClips` |
| **Instant replay** | ✅ Add Input → **Instant replay**: Tallyfox keeps the last 5–600 s of Program, clean Program or any input in memory. Press **Replay** (right-click menu, web controller, hotkey "Tallyfox: Instant replay", Companion `Replay`) and the last few seconds (3–30 s, your choice) play again, in slow motion if you like (100 / 75 / 50 / 33 / 25%), go on air by themselves and cut back to the shot that was on air when they end. **Again** plays it once more. Each replay is also saved in **Videos (Movies on a Mac) / Tallyfox Replays**. Functions `Replay` (Value = seconds), `ReplayAgain`, `ReplaySpeed`, `ReplayLength` |
| **Scoreboard** | ✅ Add Input → **Scoreboard**: team names, scores, period (1st, Q1, Half 1…) and a game clock, as a designed title you can restyle. Score from the input's right-click menu, the web controller (big +1 / +2 / +3 / −1 buttons, period ◀ ▶, clock start / pause), hotkeys ("Scoreboard home +1") or Companion: `ScoreAdd` (Value = `team,points`), `SetScore`, `SetTeamName`, `NextPeriod`, `SetPeriod`, `ResetScoreboard`, and the countdown functions for the clock |
| **Jingle pad** | ✅ Add Input → **Jingle pad**: 16 pads for stings, sound effects and short videos (fill them from a folder, drop files on a pad, or right-click a pad). Press a pad in its window, the web controller, a hotkey ("Tallyfox: Jingle 1" to 12) or Companion (`PlayJingle`, Value = number or name) and it plays through the pad's own fader, whether or not its picture is on air; a new pad cuts the one playing, pressing it again stops it. `StopJingles`, `SetJingle` |
| HDMI / DisplayPort out | ✅ Full-screen, frameless output on any display the computer drives (the Mac's HDMI port, USB-C / Thunderbolt adapters, projectors, LED processors, wireless HDMI senders). **Sound:** play the output's audio (a bus, or one input on its own) on a sound device of its own, usually the HDMI screen itself, always as stereo. Your headphones stay on the headphone device. **Screen format:** keep the system's setting, or switch the screen to the project's format (or a chosen resolution and refresh rate) while the output runs. Wireless links and broadcast gear want one steady standard format; the system's setting comes back when the output stops or OBS quits (macOS and Windows). If the screen is unplugged or its link drops, the output steps aside, so it never covers the Tallyfox window, and comes back with its sound when the screen returns |
| NDI outputs | ✅ Unlimited (DistroAV) |
| **SRT / RTMP / RTMPS / RIST per output** | ✅ Each stream output has its own encoder: hardware (Apple VideoToolbox, NVENC, QSV, AMF) or x264, **CBR** / VBR / ABR / CRF / CQP, bitrate, max bitrate, VBV buffer, keyframe interval (GOP), profile, preset, tune, B-frames, output resolution, audio codec and bitrate, plus any raw encoder option. SRT caller / listener / rendezvous, latency, AES-128/192/256 passphrase and stream ID. Auto-reconnect. Live bitrate and dropped-frame stats |
| **MultiCorder** (record many things at once) | ✅ One window (the ⚙ or right-click on **MultiCorder**), two tabs. **What to record**: one list with a tick box per thing: **pictures** (Program, Clean, Preview, Multiview), every **output** (exactly what it sends: its feed, overlays and sound) and every **input on its own** (ISO: its clean picture and **its own isolated audio**, taken before its fader so it's always there; All / None for the inputs). Ticking something while MultiCorder runs starts it straight away. **Files and quality**: one folder, one way of naming, one format and one encoder for everything MultiCorder records; each file is named after what it records ("Camera 1 - 2026-12-16 - 14.05.30.mkv", or with take numbers "Camera 1 - Take 3.mkv", the same take number on every file). **● Start MultiCorder** right in the window. Recordings restart by themselves into a new file if they stop unexpectedly (see below). (Projects from before 0.35: an output ticked on its own Recording tab is ticked in the list, and MultiCorder's folder becomes that output's.) |
| **Record button** | ✅ Records one picture with its sound, its own setting (not an output). **Right-click Record** (or its ⚙): **What to record**: the picture (Program, Clean, Preview, Multiview, any input, any output as it is sent, an OBS scene…), its overlays and audio tracks; **File**: the **folder**, the **file name**, what is **added to the name** (the date and time, a **take number** that counts up: "Interview - Take 1", "Interview - Take 2"…, or nothing) and the **format**, with the next file shown; **Encoding**: the quality. Or switch it to OBS's own recording. A file that is already there is never recorded over. It records Program until you choose otherwise. The choice is saved with the project. Hover over the button to see what it records. When a recording ends, a small file icon drops into the button: click it to open the folder the recording went to (right-click it to play the file, copy its path or hide the icon). It goes away when the next recording starts and comes back when that one ends. **Rename while recording:** while it records, a box above the button shows the file's name. Type a new one and the file gets that name the moment the recording stops (same folder and format, " (2)" if the name is taken). The caption turns amber to show the new name is waiting. Esc goes back to the original name. ✕ hides the box for this recording. Works for OBS's own recording too |
| Multiview | ✅ Fullscreen on any screen, or as an output feed |
| **Monitor wall: every source and mix at once** | ✅ **Monitor** button (or Outputs → Monitor Wall, Ctrl+M). "Everything" shows Program, Preview, clean Program, Overlays only, **each overlay channel on its own**, **every output exactly as it goes out** (its feed and overlay channels), and every input, optionally also OBS scenes and sources. Tiles show tally (red live, green preview, orange overlay), LIVE / REC / ERROR for outputs, and an audio meter. Right-click a tile to put any source or mix in it; layouts 1×1 to 6×6, 8×4, 1 large + 5, 2 large + 8, 1 large + 12. Double-click enlarges a tile. Open as many walls as you like, windowed or fullscreen on any screen; they reopen at the next start |
| **Headphones: listen to any bus, solo any input** | ✅ Right in the mixer: a 🎧 button on every input strip and under Master, and the bus letters A–E, each toggles that source into your headphones (like routing to a bus: several at once mix together). Also the 🎧 button on a tile, the bus buttons under the wall (M, A–E, each with a meter), or Outputs → Headphones. A bus is heard exactly as it is sent, in step with the picture (each of its sources is taken as it arrives, so OBS's audio buffering doesn't delay it); an input is heard **pre-fader (PFL)**, so you can check a source before it goes on air or while it's muted. Pick the headphone device and level under the wall, or **right-click any 🎧 button** (on a strip, a bus, a wall tile): the level, the headphone device (one device for every input and bus) and Stop listening to everything. Functions `HeadphonesListen`, `HeadphonesToggle`, `HeadphonesOff`, `SetHeadphonesVolume`, `SetHeadphonesDevice` (device name or id), `OpenMonitor`, `CloseMonitors` |
| **Triggers** (OnTransitionIn/Out, OnOverlay, OnCompletion…) | ✅ **WHEN** event **IF** conditions **DO** a sequence of actions with delays, see below. **Each input has its own triggers** (right-click a tile → Triggers for this input…, or the Triggers tab of Input Settings; ⚡N on the tile shows how many; duplicated inputs take theirs along) |
| **Companion / Stream Deck button for every trigger** | ✅ Triggers → **Companion / Stream Deck buttons…** lists each trigger with the API function to use (`FireTrigger`, Value = its name or number) and a ready HTTP URL; copy one, copy all or save a CSV. `TriggerOn/Off/Toggle` enable and disable them, the XML lists them under `<triggers>`, and the Web Controller has a button for each |
| Shortcuts | ✅ Shortcut table in the window, plus global OBS hotkeys (and anything OBS can bind) |
| **MIDI controllers** | ✅ **Automation → MIDI Controllers…**: tick your controller (Behringer X-Touch / X-Touch Mini, Korg nanoKONTROL, Akai APC / MIDImix, any USB MIDI device), press **Add** and move a fader or press a pad: it is learnt. Faders and knobs drive an **input's fader**, **Master or a bus fader**, or the **T-bar** (it takes the next transition the other way, like a real T-bar). Buttons and pads run **any function** (Cut, a transition, mute, an overlay, a trigger…). **Motorised faders** follow Tallyfox (a mouse move, an API call, a fade) and LED rings show the level; faders without motors **pick up**: they take over once they reach Tallyfox's level, so the sound never jumps. CC, notes and 14-bit pitch-bend faders (Mackie Control) work. A controller unplugged during a show is opened again when it comes back. No extra software: Tallyfox uses the system's own MIDI (ALSA on Linux, CoreMIDI on macOS, Windows MIDI) |
| **Web controller** | ✅ Open `http://<computer>:8088/` on any phone, tablet or computer on the network (nothing to install). Updates live, pushed the moment anything changes. **Switcher**: live pictures of Preview and Output, CUT, the four transitions, FTB, the overlay channels (with All off) and a T-bar, input cards with tally, time left, a level bar, play/restart and overlay 1–8 buttons (tap = preview or Quick Play, double-tap = cut; keys 1–9, Space, Enter). **Audio**: every fader with a live meter (Master, each bus in use, each audio input; strips appear and disappear as inputs are added), Mute, AFV, 🎧, Auto gain and the M/A–E routing (long-press a bus button for its send level), plus the headphone level and device. **Overlay channels** on the Switcher and the Overlays tab work like the app's: tap a channel to bring its last input back in (the preview input the first time) or take it out, long-press or right-click it to put the preview on it, or set its effect, duration and position (Fullscreen or a PIP box); the Overlays tab also puts any input on any channel, **Titles** (edit every text and image field, run countdowns, animate in), **Lists**, **Replay & more** (instant replay, scoreboards, jingle pads), **Calls & phones** (copy the guest link or show a phone camera's QR code, return feed, connect / hang up), **Outputs** (Record, Stream, Virtual Camera, MultiCorder, replay, snapshot, every external output and its recording) and **Triggers**. Settings per device: picture size, pictures on every input, text size, tile size, fader height, keep the screen on. **Tally page**: `http://<computer>:8088/tally.html?input=2` turns a phone into a full-screen tally light (red live, green preview) with the input's number and name. Pictures are only made while someone is looking, and nothing extra runs while no browser is connected |
| HTTP API (`/api/?Function=…`) and TCP API (port 8099: `FUNCTION`, `XML`, `TALLY`, `SUBSCRIBE TALLY/ACTS`) | ✅ Compatible with the vMix API's function names and XML layout, so existing control tools (Bitfocus Companion's vMix module, Stream Deck plugins, tally lights) work with Tallyfox |
| Scripting | ✅ OBS Lua/Python scripts can call any function through `proc_handler` `openmix_function`. `ScriptStart` (Value = a trigger's name) runs a trigger, so a control surface's "start script" button works with the scripts brought over from a vMix preset |
| Streaming / Recording / Virtual camera | ✅ Uses OBS's own outputs, which carry the Tallyfox program |
| Autosave | ✅ Every change is saved into the OBS scene collection |
| **Automatic updates** | ✅ Tallyfox checks GitHub for a new release when OBS starts and every 6 hours, downloads it in the background, checks its SHA-256, and **installs it the next time OBS closes**. A button by the menu bar shows "Update X available / ready"; **Restart OBS Now** installs it and reopens OBS straight away (refused while streaming or recording). Help → **Check for Updates…**; Settings → **Updates** turns checking or automatic installing off. See [Updates](#updates) |
| **Projects: Open / Save / Save As / Save Bundle / Import** | ✅ A **File** menu. A project is the OBS scene collection Tallyfox lives in (inputs, layers, overlays, outputs, triggers, shortcuts), and the window title shows its name. **Save Project** (Ctrl+S) / **Save As** (Ctrl+Shift+S) write it to a `.tallyfox` file; media stays where it is on disk. **Save Bundle** writes a `.zip` with the project plus a copy of every file it uses (videos, images, audio, slideshow folders, LUTs…), so the show can move to another computer, ZIP64 included for files over 4 GB. **Open Project** (Ctrl+O, or Open Recent) takes a `.tallyfox`, a bundle (its media is unpacked into a folder next to the zip, named after it; a `project.tallyfox` from a bundle unzipped by hand also finds its `media` folder) or a plain OBS scene collection `.json`. It adds the project to OBS as a **new scene collection** and switches to it; the one you were on stays in OBS's Scene Collection menu, untouched. Opening a file that is already open offers to just switch to it. If the project was made at another canvas size or frame rate, Tallyfox says so. **Import Inputs from Project** copies the inputs you tick (with the layers between them) from a project, bundle or scene collection into the current one. Note that projects and bundles include your outputs' settings, stream keys included. **Open Project** also takes **vMix presets and bundles** (see below) |
| **vMix presets and bundles: open and export** | 🧪 **Experimental.** Opening a vMix file is a best-effort translation: some inputs, triggers and settings may not behave exactly as they did in vMix, so run through the show before going live, and please report differences. **Open Project** (or drag the file onto the window) takes a vMix preset (`.vmix`) or bundle (`.vmixZip`) and builds the show as a **new Tallyfox project**: the inputs in the same order (videos, pictures, audio files, lists, photo folders, colours, cameras and capture cards, audio devices, NDI, web pages, Mix and Output inputs), GT titles (`.gtzip`, rebuilt in Title Studio with their text, boxes, pictures, crops with their soft edges, drop shadows and in/out animations; a text field with a vMix countdown becomes a Title Studio countdown, counting up or down as it did), layers, each input's zoom / position / crop / colour key, volume, mute, buses and audio follow video, loop, each clip's AutoPlay / AutoPause / AutoRestart, Program and Preview, overlay channels, keyboard shortcuts, input triggers (one switched off in vMix stays off, marked "(off)" in the Triggers window) and scripts that only call functions (they become triggers; `ScriptStart` runs them). A bundle's media is unpacked into a folder next to it. A report then lists what came over and what didn't (vMix's Playlist, VB.NET scripts, Activators, MIDI / X-keys shortcuts, Xaml titles…); anything that has no Tallyfox equivalent becomes an empty colour input so the input numbers stay the same. It's a translation: the vMix file is only read, and you keep working in, and saving, the Tallyfox project. **File → Export to vMix (preset or bundle)…** goes the other way: a `.vmix` preset (titles are written as `.gtzip` files in a folder beside it) or a `.vmixZip` bundle with every media file and title inside, for taking a show to a vMix machine. Inputs, titles, layers, positions, crops, colour keys, audio, overlay channels 1–8, shortcuts, input triggers (a trigger with conditions is written switched off, since vMix's triggers can't check them), title countdowns, calls (as vMix Calls with a new link) and simple manual triggers (as vMix scripts) are written; a report lists what stays in Tallyfox (outputs, recording, audio tools, ducking, the jingle pad, timer and conditional triggers, inputs vMix has no type for). The export doesn't change your project, so keep saving the `.tallyfox` as the main copy. Exported files follow vMix's own file layout but haven't been checked in vMix itself yet: please report anything vMix doesn't read Each input's **Auto Mixing** setting carries over as audio-follows-video (on) or always on (off). Overlay channels come over **fullscreen or as a PIP box** at vMix's position and size; settings with no Tallyfox equivalent (stinger overlays, opacity, borders, 3D rotation, auto-hide) are listed in the import report. |
| **Undo / Redo** | ✅ ↶ / ↷ beside Add Input, Ctrl+Z / Ctrl+Shift+Z (⌘ on a Mac), and the `Undo` / `Redo` functions. Undoes edits: adding, removing, duplicating, renaming and moving inputs; layers; input settings; the mixer (faders, mute, buses, gain, ducking); triggers; transitions and overlay settings. A fader drag is one step. Cuts, transitions and overlays going on and off air are never undone. Opening a project clears the history. |

### Triggers: "just about anything"

A trigger is **WHEN** an event happens (optionally for one input), **IF** all of its
conditions are true, **DO** a list of steps. Each step can wait a number of
milliseconds first, then runs any of the 120+ functions.

* **Events:** an input can be on air in three different ways, and each has its own
  events: it **becomes the Program input** or stops being it (OnTransitionIn/Out), it
  **comes in on an overlay channel** or goes out (any channel or a specific one), or it
  **appears as a layer on air** or stops being one (an enabled layer of the Program
  input or of an input on an overlay). **Goes on air / is no longer on air** covers
  them all, or just the ways you name in its parameter (`Program`, `Overlay`, `Layer`,
  in any combination), and fires only when the input actually goes on or off air. A
  graphic that is already a layer doesn't fire again when it also comes in on an
  overlay. Other events: input to preview, media ended, media started, list ended,
  audio above a threshold, audio below a threshold (silence detection, with a hold
  time), every N seconds, a time of day, startup, an OBS hotkey (so MIDI controllers
  and Stream Decks work too), streaming or recording started/stopped, Fade to Black
  on/off, a variable changed, or manual (fired from the API or another trigger). The
  event list is grouped under headings.
* **Conditions:** the input is or isn't the Program input, on an overlay, a layer on
  air or on air at all; preview is or isn't an input; streaming/recording or not;
  faded to black or not; variable equals or doesn't; time between.
* **Steps:** any function, picked from a list in sections and groups (Switching,
  Overlays by channel, Layers, Inputs, Audio, Media, Titles & graphics, Cameras,
  Video calls, Recording & streaming, External outputs, Automation). Type in the box
  to find a function by any part of its name or what it does. The same picker is
  used for shortcuts, and the Function Reference and `/functions` page use the same
  groups. Functions: switch, transition, overlays, layers, audio fades, media
  control, set text, image or URL, set any OBS source setting, enable or disable
  filters, start/stop/route outputs, streaming, recording, replay buffer,
  snapshots, variables, fire another trigger, HTTP webhooks (GET/POST), run a
  program (local only by default), press any OBS hotkey, switch OBS scenes, write
  to the log.
* **Placeholders in values:** `{input}` `{inputnumber}` `{program}` `{preview}` `{time}` `{date}`
  `{var:name}` `$trigger`
* **Step aside when I take over by hand** (on by default for every trigger): you stay in
  charge. If you take an input off air yourself, its "media ended" and "list ended"
  triggers don't fire when it later finishes, so a "list ended → go back to the
  cameras" trigger won't undo your cut to another input. Steps still waiting on a delay
  are dropped if Program changes in the meantime (by hand, the API, a shortcut or
  another trigger). An input that finishes while on air, or that never went to air,
  still fires as before. Untick it for a trigger that must always run. The log says
  each time a trigger stepped aside.

Example: *"When Camera 2 goes live and we're not streaming → bring the logo in on
overlay 2 → wait 600 ms → set the lower third to 'Now live: input {program}'."*

## Installing

Download the file for your system from the repository's **Releases** page (right-hand
side of the GitHub page). Every build needs **OBS Studio 31 or newer** (free download: https://obsproject.com/download). For NDI, also
install **DistroAV** (https://github.com/DistroAV/DistroAV) and the NDI Runtime it asks
for; for SDI/HDMI cards, **Blackmagic Desktop Video**. Start OBS afterwards: the
Tallyfox window opens automatically and is also under **Tools → Tallyfox Studio**.

| System | File | How |
|---|---|---|
| **Windows 10/11** | `…-windows-x64-setup.exe` | Double-click it and click **Install**. (If the browser warns the download "isn't commonly downloaded", choose **Keep**.) Windows may say "Windows protected your PC" because the file is not signed: click **More info → Run anyway**, then **Yes** to let it make changes. If OBS is open it asks you to close it; it finds OBS, tidies up copies from earlier hand installs, and can start OBS for you at the end. Remove it again under **Settings → Apps → Tallyfox Studio**. |
| Windows, by hand | `…-windows-x64.zip` | Close OBS. Unzip it into `C:\ProgramData\obs-studio\plugins\` (paste that path into Explorer's address bar; create the `plugins` folder if it is missing), so you end up with `C:\ProgramData\obs-studio\plugins\tallyfox-studio\tallyfox-studio.dll` (plus a `bin\64bit` copy for OBS 31 and 32). |
| **macOS 12+** (Apple Silicon and Intel) | `…-macos-universal.pkg` | The package is not signed by Apple, so double-clicking says it "cannot be opened". Right-click (Control-click) it → **Open → Open**, or open **System Settings → Privacy & Security** and click **Open Anyway**. It installs into `~/Library/Application Support/obs-studio/plugins/`. |
| **Ubuntu 24.04** (and Debian-based) | `…-x86_64-linux-gnu.deb` | `sudo apt install ./tallyfox-studio-*.deb`. Needs the `obs-studio` package from the OBS PPA (`sudo add-apt-repository ppa:obsproject/obs-studio`), not the Flatpak or Snap. |
| **Arch / CachyOS** | `…-1-x86_64.pkg.tar.zst` | `sudo pacman -U tallyfox-studio-*.pkg.tar.zst`. Needs the `obs-studio` package (`sudo pacman -S obs-studio`), not the Flatpak. |
| **Arch / CachyOS, no root** | `…-arch-x86_64.tar.xz` | Extract it and run `./install.sh`: it copies the plugin into `~/.local/share/obs-studio/plugins/` (OBS 33 and newer) and `~/.config/obs-studio/plugins/` (OBS 31 and 32). |

### Windows install, step by step

1. Download `tallyfox-studio-<version>-windows-x64-setup.exe` from the Releases page. If the
   browser says the file "isn't commonly downloaded", choose **Keep**.
2. Double-click it. Because the installer is not signed, Windows may show a blue
   **"Windows protected your PC"** box: click **More info**, then **Run anyway**. Then click
   **Yes** when Windows asks whether to let the app make changes.
3. Click **Next**, then **Install**:

   <img src="docs/windows-install/01-welcome.png" width="420" alt="Welcome page"> <img src="docs/windows-install/02-ready.png" width="420" alt="Ready to install page">

4. If OBS is still open, the installer asks you to close it. Close OBS (**File → Exit**),
   then click **Retry**:

   <img src="docs/windows-install/03-close-obs.png" width="420" alt="OBS Studio is open, close it then click Retry">

5. Click **Finish**. Leave **Start OBS Studio now** ticked and the Tallyfox Studio window
   opens with OBS:

   <img src="docs/windows-install/04-finished.png" width="420" alt="Tallyfox Studio is installed">

If OBS Studio is not installed (or is older than 31), the installer says so first: install
it from https://obsproject.com/download and run the installer again. To remove Tallyfox
Studio, use **Settings → Apps → Installed apps → Tallyfox Studio → Uninstall**.

**OBS 33's new plugin folders:** OBS 33 moved third-party plugins to new folders and marks
plugins in the old ones as "Legacy"; a later OBS stops loading the old folders. Every
Tallyfox download installs into **both**: OBS 33 and newer load the new copy (and skip
the old one), OBS 31 and 32 load the old one, so it works whichever OBS you run, and
keeps working when OBS is upgraded. An install from 0.4.0 or older copies itself to the new
folder by itself the first time it runs on OBS 33, and the updater keeps both copies current.

The Linux builds are made against the OBS of their distribution at release time; after a
major OBS update (for example 31 → 32) install the matching newer Tallyfox release, or
build it yourself (below).

**Upgrading from OpenMix Studio** (this plugin's earlier name): close OBS, delete the old
`openmix-studio` plugin, then install Tallyfox. On Windows that is
`C:\ProgramData\obs-studio\plugins\openmix-studio` (and `openmix-studio.dll` in
`C:\Program Files\obs-studio\obs-plugins\64bit\` if you installed it there); on a Mac
`~/Library/Application Support/obs-studio/plugins/openmix-studio.plugin`; on Linux
`~/.config/obs-studio/plugins/openmix-studio` (the Arch package and `install.sh` remove it
for you). Your inputs, outputs, triggers, settings and hotkeys carry over, the
"OpenMix Program" scene becomes "Tallyfox Program", and Companion keeps working
unchanged. If both are installed, Tallyfox refuses to load and says so in the OBS log.

**Same features everywhere:** switching, overlays, multiview, outputs, recording,
streaming, calls and the return feed, the web controller and the vMix-compatible API
for Companion all work on Windows, macOS and Linux. The differences are what the
system allows: outputs pick the hardware encoder that is there (VideoToolbox on a
Mac, NVIDIA NVENC, Intel Quick Sync or AMD on Windows/Linux, otherwise x264); "pause previews on a covered screen"
is unavailable on Wayland; NDI and Blackmagic need their vendors' drivers on each system.

### Linux: Wayland and X11

The Ubuntu / Debian package and the Arch / CachyOS package both work on **Wayland**
(GNOME, KDE Plasma, Hyprland, Sway…) as well as on X11, with the same features: Tallyfox
draws its pictures straight into Wayland surfaces, as OBS does, and HDMI / display outputs
and monitor walls go full screen on the screen you pick. Under Wayland:

* run OBS as a Wayland program (the default in current OBS packages). Running it under
  XWayland (`QT_QPA_PLATFORM=xcb`) also works, as plain X11;
* "Pause previews on a covered screen" is greyed out: Wayland doesn't let programs see
  other programs' windows;
* OBS's global hotkeys only work while an OBS / Tallyfox window has the focus: Wayland
  doesn't give programs keys pressed elsewhere. For Stream Deck or Companion use the API.

### On a Mac with Apple Silicon (M1–M4, Pro / Max)

The macOS download is a **universal** plugin: it runs natively on Apple Silicon (no
Rosetta) as well as on Intel Macs, and works with the Apple Silicon build of OBS (OBS's
own download picks it automatically). On an M-series Mac Tallyfox uses the chip's media
engines:

* **Encoding:** new outputs and recorders default to **Apple VideoToolbox (hardware
  H.264)** and Core Audio AAC, so streams and recordings cost almost no CPU. Several
  outputs showing the same picture share one encoder (see
  [Many outputs and recordings at once](#many-outputs-and-recordings-at-once)). For the
  smallest load, keep every output on VideoToolbox and record outputs with "use the
  stream's encoding".
* **Decoding:** video files added with Add Input or by drag and drop use **hardware
  decoding** (VideoToolbox), so several clips can play at once. For inputs made with an
  older version: Source Properties → "Use hardware decoding when available".
* **Retina:** previews, the monitor wall and display outputs render at the screen's full
  resolution.
* **Previews:** Settings → Performance pauses previews on a screen covered by a
  fullscreen app and in hidden windows, and lowers the thumbnails' frame rate; outputs are
  never affected.
* **Install:** use the `.pkg` (right-click → Open the first time, since it isn't signed by
  Apple). It installs into your user's OBS plugin folder, and the built-in updater keeps
  it current from then on.
* **Display outputs:** an HDMI / USB-C / Thunderbolt screen works as a Tallyfox display
  output; set it to *Extend* (not Mirror) in System Settings → Displays. Pick the screen's
  own sound device under **Sound** in the output's settings to send its audio over HDMI.
  If the picture flickers or a wireless HDMI link keeps re-syncing, set **Screen format**
  to **Match the project**: the Mac then sends one fixed, standard format.
* **Long shows (12 hours and more):** while any Tallyfox output, stream, recording or
  replay buffer runs, the Mac and its displays are kept awake and Tallyfox is kept out of
  App Nap, so display sleep, the screen saver or a locked screen can't blank an HDMI output
  in the middle of a show (OBS does this only for its own outputs). Closing a MacBook's lid
  still puts it to sleep unless it runs in closed-lid mode (power adapter and an external
  display connected). For long shows, run on the power adapter, record to **MKV** (an MP4 /
  MOV cut off by a crash or power loss can't be opened) and keep the headphone monitor off
  the HDMI device (use the output's **Sound** instead): the headphone monitor starts and
  stops its sound with every cut, and some HDMI receivers re-sync each time.

Menu shortcuts written here with Ctrl use ⌘ on a Mac (for example ⌘S saves the project).

> **Video format:** set the canvas size, output size and frame rate in **Settings → Video**
> (the same settings as OBS Settings → Video, kept in the OBS profile, so they apply to every
> project; a project remembers the format it was made in and offers to switch to it when
> opened). They change while nothing is streaming or recording (instant replay buffers restart).
> Blackmagic outputs start only when the device mode's frame rate matches it (for example,
> 1080p29.97 in OBS → "1080p29.97" mode on the card). For HDMI / display outputs, set
> the display to Extended (not Mirrored) in System Settings → Displays; the output's
> **Screen format → Match the project** sets its resolution and refresh rate for you (macOS
> and Windows) while the output runs.

## Building

### Releasing (builds for every system, kept on GitHub)

1. Raise `"version"` in `buildspec.json` (for example `0.1.0` → `0.2.0`; use
   `0.2.0-beta1` for a test release), add a `## <version>` section with the changes
   to [CHANGELOG.md](CHANGELOG.md), commit and push. That section becomes the release's
   patch notes on GitHub and in the in-app update window.
2. On GitHub open **Actions → Release → Run workflow** (branch `main`) and press the
   green button. Tick *pre-release* for a beta.
3. About 15 minutes later the release appears under **Releases** with the Windows
   zip, the macOS `.pkg`, the Ubuntu `.deb`, the Arch/CachyOS
   packages, the source code and SHA-256 checksums. It stays there until you delete
   it.

The workflow refuses to run if a release with that version already exists, so bump the
version each time. (Pushing a tag such as `0.2.0` also builds everything, but makes
a *draft* release you have to publish by hand.)

Every ordinary push to `main` builds all systems too; those builds are under the run's
*Artifacts* and expire after 90 days, which is why releases are the way to keep them.

### macOS locally

Requires Xcode 16+ and CMake 3.28+.

```sh
cmake --preset macos
cmake --build --preset macos
# result: build_macos/RelWithDebInfo/tallyfox-studio.plugin
cp -R build_macos/RelWithDebInfo/tallyfox-studio.plugin ~/Library/Application\ Support/obs-studio/plugins/
```

The preset downloads the matching OBS sources and prebuilt dependencies listed in
`buildspec.json`.

### Linux

Ubuntu 24.04:

```sh
sudo apt install -t noble-backports libobs-dev obs-studio
sudo apt install qt6-base-dev qt6-base-private-dev cmake build-essential
cmake -S . -B build -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build build
mkdir -p ~/.config/obs-studio/plugins/tallyfox-studio/bin/64bit
cp build/tallyfox-studio.so ~/.config/obs-studio/plugins/tallyfox-studio/bin/64bit/
```

Arch / CachyOS:

```sh
sudo pacman -S --needed base-devel cmake ninja obs-studio qt6-base libxcb pkgconf simde jq
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr -DCMAKE_INSTALL_LIBDIR=lib \
  -DCMAKE_COMPILE_WARNING_AS_ERROR=OFF
cmake --build build
PLUGIN_VERSION=$(jq -r .version buildspec.json) packaging/arch/package.sh build release
sudo pacman -U release/tallyfox-studio-*.pkg.tar.zst
```

## Remote control

```
http://localhost:8088/                              web controller
http://localhost:8088/tally.html?input=2             full-screen tally light for input 2
http://localhost:8088/api/state                     JSON state (inputs, audio, overlays, titles, lists, calls, outputs, triggers;
                                                    each input's "air": 1 Program input, 2 overlay, 4 layer)
http://localhost:8088/events                        live stream (Server-Sent Events): state on change, meters and times 20×/s
http://localhost:8088/events?lite=1                 the same, state only (for control apps like Companion: no meters or times)
http://localhost:8088/thumb?feed=program&w=480      JPEG picture of program, preview or an input (number, name or key)
http://localhost:8088/api                           XML state (vMix schema)
http://localhost:8088/api/?Function=Cut&Input=2
http://localhost:8088/api/?Function=OverlayInput1In&Input=Lower%20Third
http://localhost:8088/api/?Function=SetLayer&Input=1&Value=1,3
http://localhost:8088/api/?Function=SetOutputSource&Value=2,Camera%203   (output 2 → ISO of Camera 3)
http://localhost:8088/api/?Function=SetOutputSource&Value=2,obs:Interview   (output 2 → OBS scene "Interview")
http://localhost:8088/api/?Function=SetOutputOverlays&Value=2,1%2B3         (output 2 carries overlays 1 and 3)
http://localhost:8088/api/?Function=SetOutputOverlay&Value=Stage,2,toggle   (toggle overlay 2 on output "Stage")
http://localhost:8088/api/?Function=AddOutput&Value=srt|Studio%20B|program|srt://10.0.0.5:9000
http://localhost:8088/api/?Function=AddOutput&Value=rtmp|YouTube|program|rtmp://a.rtmp.youtube.com/live2|KEY
http://localhost:8088/api/?Function=AddOutput&Value=hdmi|Stage%20Screen|program|2   (display 2)
http://localhost:8088/api/?Function=SetOutputBitrate&Value=YouTube,4500       (live, no restart)
http://localhost:8088/api/?Function=SetOutputSetting&Value=Studio%20B,srt_latency_ms,500
http://localhost:8088/api/?Function=StartExternal&Value=YouTube
http://localhost:8088/api/?Function=AudioBusOn&Input=Host%20Mic&Value=A     (send an input to bus A)
http://localhost:8088/api/?Function=SetAudioBuses&Input=3&Value=M,B          (input 3 → Master and bus B only)
http://localhost:8088/api/?Function=SetOutputAudioBus&Value=SDI%201,A        (SDI 1 carries bus A)
http://localhost:8088/api/?Function=SetMultiCorderInput&Input=3&Value=on    (record input 3 on its own)
http://localhost:8088/api/?Function=SetOutputRecordingAudioBus&Value=YouTube,M%2BA
http://localhost:8088/api/?Function=StartOutputRecording&Value=YouTube      (record that output)
http://localhost:8088/api/?Function=StartStopMultiCorder
http://localhost:8088/api/?Function=SetOutputSetting&Value=YouTube,rec.auto,true
http://localhost:8088/functions                     list of every function
```

TCP (port 8099): `FUNCTION Cut Input=2`, `XML`, `TALLY`, `SUBSCRIBE TALLY`,
`SUBSCRIBE ACTS`, `ACTS <name> [input]` (current value), `QUIT`.

### Bitfocus Companion: the Tallyfox Studio module

Tallyfox has its own Companion module (in [`companion-module/`](companion-module/README.md)).
It's built on the vMix module, so everything below still works, and it adds what
Tallyfox does beyond vMix:

* **Actions:** run, enable or disable a trigger (picked from a list); run any of
  Tallyfox's functions from a grouped, searchable list; MultiCorder per-input
  recording; what the Record button records; jingle pads; scoreboards; PTZ cameras;
  overlay channel position and effect; instant replay; headphones; layers; list clips.
* **Feedbacks:** an input on air **as the Program input, on an overlay or as a layer**
  (told apart); trigger enabled; MultiCorder input; record target; jingle playing;
  overlay channel in use; replay ready; headphones on an input; external output
  running or recording; call connected.
* **Variables** (`tf_…`): how each input is on air, trigger names and states, scores
  and team names, jingle pad names, overlay positions, replay and call status.
* **Presets** made from your project: an on-air tally button per input (red Program,
  orange overlay, amber layer, green preview), a button per trigger, per-input ISO
  recording, and ready pads for each scoreboard, jingle pad, PTZ camera and replay.

Install: download `tallyfox-studio-<version>.tgz` from the release, then in Companion
(4.0 or later) go to **Modules > Import module package**, and add a **Tallyfox Studio**
connection pointed at this computer. It uses the TCP API (8099) like the vMix module,
plus the Web API (8088) for Tallyfox's own state. Tallyfox sends that state only
when something changes, so the connection costs next to nothing.

The plain **vMix** module also still works with Tallyfox.

### Companion feedbacks (tally on every button)

The XML and the `SUBSCRIBE ACTS` feed use vMix's names, so the vMix module's own
feedbacks work without setup:

| Feedback in the vMix module | Lights when |
|---|---|
| Input Preview / Program (tally) | that input is on preview / program, incl. overlays |
| Overlay - Input on overlay N (1–8) | that input is on overlay channel N |
| Audio: Input mute, Input on Master / Bus A–E, Audio Follow Video, Solo, Volume level | the input's audio state |
| Headphones volume, Bus A–E solo | the monitor state |
| Transition effect / duration (Transition 1–4) | that button's effect and time (Fade, Cut, Slide, Wipe, Merge, Stinger1, FadeToColour) |
| Fade To Black, Recording, Streaming (+ channels 1–5), External, MultiCorder, Fullscreen | the state is on |
| Output Status (Fullscreen 1–2, Output 1–4) | that output's picture: Output, Preview, MultiView or Input N |
| Video Call audio / video source, call connected | the call's return feed |
| Input playing / loop / position | media inputs |

Streaming channel 1 is OBS's own stream; channels 2–5 are the first four
Tallyfox stream outputs. Fullscreen = any display output running, External = any
output running. Display outputs are numbered Fullscreen 1, 2…; every other kind
is Output 1, 2… in list order.

**Per-output, per-overlay and status tallies.** The vMix module has no feedback
for "is output 5 live", so Tallyfox adds a title input named **OMStatus** (last
in the list, never on air, not in TALLY). Tick **Input Title Variables by name**
in the vMix connection's options; each field then becomes a Companion variable
`$(vmix:input_omstatus_layer_<field>_titletext)`. Use Companion's internal
**Variable: Check value** feedback, e.g. `out3` = `LIVE` → red.

| Field | Values |
|---|---|
| `out1`, `out2`… (list order) | `LIVE`, `RECONNECTING`, `ERROR`, `OFF` |
| `out1rec` / `out1name` / `out1feed` / `out1status` | `ON`/`OFF`, name, feed, status text |
| `ov1`…`ov8` | title on the channel, or `OFF` |
| `ov1on` / `ov1pos` / `ov1last` | `ON`/`OFF`, `FULLSCREEN`/`PIP`, last input used |
| `t1effect`…`t4effect`, `t1dur`… | transition button effect and ms |
| `program`, `preview` | input titles |
| `ftb`, `transitioning`, `rec`, `stream`, `vcam`, `multicorder`, `external` | `ON`/`OFF` |
| `rectime` | seconds recorded |
| `call1`, `call1return` | call input title, return-feed status |

**Actions worth knowing**

- Overlays 1–8: `OverlayInputNIn/Out/` (toggle), `OverlayInputNLast`,
  `OverlayInputNZoom` (PIP ↔ fullscreen), `OverlayInputNOff`, `OverlayInputAllOff`.
- Transitions: `Transition1`–`4`, `Cut`, `Fade`, `Merge`, `Wipe`, `WipeReverse`,
  `VerticalWipe(Reverse)`, `Slide`, `SlideReverse`, `VerticalSlide(Reverse)`,
  `BarnDoor`, `RollerDoor`, `Stinger1`, each with `Duration`. Zoom, CrossZoom,
  Fly, FlyRotate, Cube, CubeZoom and AlphaFade have no OBS equivalent and play
  as a fade.
- Audio: `SetVolume`, `SetVolumeFade`, `AudioOn/Off/Audio`, `AudioBusOn/Off`
  (Value = M, A…E), `AudioAuto` (toggle), `AudioAutoOn/Off`, `Solo`, `SetHeadphonesVolume`,
  `AutoGainOn/Off/Toggle`.
- Inputs: `CopyInputProperties`, `PasteInputProperties` (Value = which properties),
  `DuplicateInput`, `MoveInput`, `AddInput`, `ReplaceInput`.
- Lists: `ListAdd` (Value = file or folder), `ListRemove` / `SelectIndex` /
  `ListItemOn` / `ListItemOff` / `ListItemToggle` (Value = clip number, from 1),
  `ListRemoveAll`, `AutoPlayNext`, `AutoPlayNextOn/Off`, `AutoPlayFirst`,
  `AutoPlayFirstOn/Off`, `NextItem`, `PreviousItem`.
- Outputs: `StartStopExternal` (all, or Value = one output), `StartExternal`,
  `StopExternal`, `Fullscreen`/`FullscreenOn`/`FullscreenOff`,
  `StartStopRecording`, `StartStopStreaming`, `StartStopMultiCorder`,
  `StartOutputRecording` (Value = output). `StartRecording` / `StopRecording` /
  `StartStopRecording` use the Record button; `SetRecordOutput` chooses what it records
  (Value = `Program`, `Clean`, `Preview`, `Multiview`, `Overlays`, an input, or `OBS`);
  `StartOBSRecording` / `StopOBSRecording` always use OBS's own recording.
  `SetRecordingName` (Value = a name, or empty to keep the original) renames the file the
  Record button is recording, when it stops.
  `SetMultiCorderInput` (Input, Value = on / off / toggle) records an input on its own in
  MultiCorder; `SetMultiCorderOutput` (Value = `output,on|off|toggle`) includes an output.
- Calls: `VideoCallVideoSource` (Output1 = program, Output2 = clean,
  Output3 = preview, Output4 = multiview, None = stop), `VideoCallAudioSource`.

- Bus faders and mutes: `SetMasterVolume`, `SetMasterVolumeFade`, `MasterAudio(On/Off)`,
  `SetBusAVolume`…`SetBusEVolume` (+`Fade`), `BusAAudio`…`BusEAudio` (+`On/Off`), `BusXAudio`
  (+`On/Off`, Value = M or A–E), `SetBusXVolume` (Value = `bus,level`). The XML reports each
  bus's volume and mute. `SetBusSend` (Input, Value = `bus,level`) sets an input's own level to
  one bus.

**Not possible in OBS:** sending a bus into Master (`BusXSendToMaster`), preview overlays,
Stinger 2–8, Replay, and input types OBS has no equivalent for.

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
OBS program ──► "Tallyfox Program" scene (public, so stream/record/vcam use it)
                 ├─ opaque black at the bottom (an empty Program is black, not see-through)
                 ├─ audio bus (off-canvas): inputs set to "audio always on"
Audio buses     = OBS audio tracks: Master = track 1, A–E = tracks 2–6, per input
                 ├─ T1…T4 transition sources (only the active one visible) ─► input composite
                 ├─ overlay channel 1…8 transition sources ─► input composite / empty
                 └─ FTB transition ─► black / empty
Input composite = private scene: [primary source] + [layer 1…10 = other inputs' sources]
Clean feed      = private scene sharing T1…T4 + FTB (no overlays)
Overlays only   = private scene sharing the overlay transitions (transparent elsewhere)
Output mix      = private scene per output when it needs its own overlay set:
                  base (T1…T4 + FTB, an input, or an OBS scene/source) + chosen overlay channels
External output = obs_view (own GPU mix of the feed; mixes get black on channel 0 under it)
                  ─► decklink_output / ndi_output
                  or ─► OBS video + audio encoders ─► rtmp_output (RTMP/RTMPS),
                        ffmpeg_mpegts_muxer (SRT/RIST), ffmpeg_muxer (recording)
                  + optional per-output recorder: ffmpeg_muxer on the same view, with its own
                    encoders (one audio track per chosen bus) or the stream's encoders
                  or ─► full-screen OBS display on a chosen screen (HDMI / DisplayPort)
```

| File | Purpose |
|---|---|
| `src/engine.*` | Inputs, layers, preview/program, transitions, T-bar, overlays, FTB, audio, tally, multiview, persistence |
| `src/functions.*` | Function registry (API function names), shared by UI, shortcuts, triggers and the APIs |
| `src/outputs.*` | Unlimited SDI/HDMI, display, NDI and stream outputs, each with its own feed, overlays and encoder; the recorders behind the Record button and MultiCorder (extra and per-input recordings) |
| `src/triggers.*` | Trigger engine (events, conditions, step sequences, timers, level detection, hotkeys) |
| `src/shortcuts.*` | Keyboard shortcut table + global OBS hotkeys |
| `src/device-watch.*` | Cameras and capture cards unplugged and plugged back in: reopen them, or follow them to a new ID |
| `src/api-server.*` | HTTP + TCP API server (background thread, commands run on the UI thread) |
| `src/ui/*` | Switcher window, input tiles, mixer, projector, dialogs |

## NDI

NDI sources and outputs come from the **DistroAV** plugin, which needs the free **NDI
Runtime**. If a project uses NDI and OBS has no NDI, Tallyfox says so after the project loads
and offers to install both: on macOS and Windows it downloads the NDI Runtime (from NDI) and
DistroAV's latest release (from GitHub) into Downloads/Tallyfox NDI Setup and opens their
installers. Restart OBS afterwards. On Linux it opens DistroAV's install page.
The question waits until other dialogs (such as the update report) are closed and appears
over the Tallyfox window. Until NDI works, a red **⚠ NDI not installed: Install…** button
stays in the top-right corner of the Tallyfox window, and **Help → Install NDI (DistroAV +
NDI Runtime)…** is always there.

## Updates

Once installed, Tallyfox keeps itself up to date. It checks this repository's latest
release when OBS starts (after 20 s) and every 6 hours. A new version is downloaded in
the background, its SHA-256 checked against the release's `update.json`, and unpacked
next to your settings. Nothing changes during a show: Tallyfox then asks to **Restart OBS
Now** or **Later** (it waits while you stream, record or run the virtual camera). The update
is installed **as OBS starts again**, in a window with a progress bar, before Tallyfox
loads; OBS then carries on starting with the new version, and Tallyfox tells you it was
**installed successfully** (with what's new), or what went wrong, with **Try Again**.
This is done by `tallyfox-boot`, a small helper plugin that Tallyfox puts next to itself in
the plugins folder (OBS loads it just before Tallyfox). Without it, or if the plugin's
folder needs administrator rights, the update installs when OBS closes, as before.

| How it was installed | What the updater does |
|---|---|
| Windows zip in `C:\ProgramData\obs-studio\plugins\` | Replaces the files (both the OBS 33 and the OBS 31/32 copy); asks for administrator rights only if that folder is not writable |
| macOS `.pkg` | Replaces `tallyfox-studio.plugin` in `~/Library/Application Support/obs-studio/plugins/` |
| Ubuntu / Debian `.deb` | Installs the new `.deb` with `pkexec dpkg -i` (asks for your password) |
| Arch / CachyOS package | `pkexec pacman -U` (asks for your password) |
| Arch `install.sh` (no root) | Replaces the files in `~/.local/share/obs-studio/plugins/` and `~/.config/obs-studio/plugins/` |
| Flatpak, self-built or anything else | Says a new version is out and links to it |

Updating from 0.3.0 or older: install 0.4.0 by hand once; from then on it updates itself.

## Many outputs and recordings at once

Outputs that show the **same picture share one render and one encoder**. Five recorders
and a stream all on Program (same overlay channels, same encoder settings) cost one
Program render, one colour conversion and one x264 / NVENC encode, not six; the OBS log
says "shares the render of…" and "shares the video encoder…". Audio encoders are
shared the same way (same bus, same bitrate). Nothing is lost in quality: the shared
encode is exactly the one each output would have made.

Measured with two Program recorders and a recording of a third output (x264, 25 Mb/s,
software rendering): **298% → 234% OBS CPU**, the outputs' own share falling from 174%
to 110%.

When an output sharing a render is switched to a different feed, Tallyfox restarts just
that output (about a second; a recording carries on in a new file, "name (2).mkv" when the name is fixed) on a
render of its own. To switch an output's feed live without that restart, tick
**Own render** in its settings: it then always has its own render, at the cost of
rendering that picture again. For the most outputs on one computer: use a hardware
encoder (NVENC, Quick Sync, AMF, VideoToolbox), give outputs that show the same feed
the same encoder settings so they share, and record with "use the stream's encoding"
where possible.

## Recordings you can rely on

Every recording (OBS's own, each recorder output and each output's recording) is watched:

- If one stops unexpectedly (a disk error, the encoder or the writer process failing), Tallyfox
  starts it again **into a new file** after a second, keeping what was already recorded. It
  gives up after 5 tries in 2 minutes, or at once when the disk is full, and says so on the
  output. Stop always stops.
- The **Record** and **MultiCorder** buttons show **⚠** with an amber border while one of their
  recordings is cut off or after it stopped by itself; the button's tooltip says what happened.
  Starting it again clears the warning.
- A recording stopped before its first picture (Record pressed twice in a row) leaves no
  unplayable file behind.
- Linux with OBS older than 31: OBS's recorder process can hang as it closes a file (fixed in
  OBS 31). Tallyfox notices it and ends that process so everything else carries on; the log
  asks you to update OBS.
- OBS doesn't notice when the process writing a file dies: the output looks fine while nothing
  is saved. Tallyfox checks that each file keeps growing while video is being sent, and if it
  stops for 10 seconds it restarts the recording into a new file.
- Free disk space is checked every 5 seconds: below 5 GB the output shows **⚠ disk**.
- A name typed into the box above the Record button is given to the file once it is closed;
  if a player or virus scanner holds the file, Tallyfox keeps trying for 10 seconds. A recording
  that restarts into a new file keeps the typed name ("name (2)"). Quitting while recording
  still renames it.
- Files never overwrite each other: two outputs given the same name get "name.mkv" and
  "name (2).mkv", and a numbered name skips numbers whose file already exists.
- Status shows ● REC, the time, the bit rate and the file name, in the app and the web
  controller.

Tested with four recorder outputs, an SRT stream with its own recording, an HDMI output
with its recording, MultiCorder and OBS's own recording all at once through cuts and fades;
with the writer process killed mid-recording; and with recordings started and stopped quickly
75 times in a row. No file was damaged.

## Performance (gaming on the same PC)

Every preview in Tallyfox is a live OBS render surface. Settings → **Performance**
controls them; outputs, streams, recordings, NDI, SDI and HDMI outputs are never
affected:

* **Thumbnail frame rate** (default 20 fps): the input bar and monitor-wall tiles.
  Preview, Program, projectors and large or enlarged monitor tiles stay at full rate.
* **Pause previews in minimised or hidden windows** (default on).
* **Pause previews on a screen covered by a fullscreen game or app** (default on;
  Windows, macOS and Linux on X11; Wayland does not let apps see other windows, so
  there the option is greyed out), or **every preview while a fullscreen game is in
  front** (off).

Measured in OBS with the main window and a 30-tile monitor wall open: 20 fps
thumbnails cut OBS's rendering load by about a quarter, and paused (hidden) previews
by more than half. New FFmpeg outputs use NVENC when an NVIDIA GPU is present.

Tips for a rig that games and streams at once: use NVENC (or another hardware
encoder) on every output, cap the game's frame rate a little below the refresh rate
so the GPU never sits at 100%, keep Windows' Hardware-accelerated GPU scheduling and
Game Mode on, and leave OBS's process priority at Normal.

## Status and known limitations

Tested inside OBS 30.2 on Linux: switching, transitions, T-bar, overlays, layers,
FTB, triggers (including delayed steps and timers), save and restore, the HTTP and
TCP APIs, multiview, four simultaneous per-feed outputs recorded at once,
per-output overlay selection (four recorders of the same Program with different
overlay sets), SRT (plain and AES-256) and RTMP streams received by FFmpeg with the
CBR bitrate, High profile and 2 s GOP confirmed, output scaling, live re-routing,
the full-screen display output, and connection-failure reporting. Audio buses were
checked with test tones: a recorder with buses M + A + B produced three tracks with
the right tones in each, a stream on bus A carried only bus A, and per-output
recordings (own encoders, shared stream encoders, MultiCorder, and an HDMI output's
recording with audio) all wrote correct files. A stream's recording survives the
stream dropping. The monitor wall was checked with 30 tiles (every mix, overlay
channel, output and input), source picking, layouts, enlarging, fullscreen and
restore after restart; headphone listening was checked on the headphone meter for a
bus and for an input that was off air. It builds cleanly
with GCC and Clang using the macOS warning set.

**Long-run soak test (0.36.1):** every output type at once for two hours (an HDMI display
output with its own sound and its own recording, an RTMP and an SRT stream received by FFmpeg,
three recorders including a four-track one and an input-only one, the Record button,
MultiCorder and an instant replay buffer), with a cut every 4-15 s, the API polled every
second and Companion-style event streams and a TCP subscriber connected throughout. Result:
no dropouts in the HDMI sound, no dropped frames, every file's audio and video the same length
to within 0.2 s, memory flat over the last hour, threads and open files steady, no failed
or reconnected API client. The HDMI sound's clock correction was also simulated for 12 hours
at clock differences from 0 to ±1900 ppm and with repeated hiccups.

Not yet tested here, because the build machine has no hardware or Mac:

* **MIDI controllers on real hardware**, and the macOS (CoreMIDI) and Windows MIDI parts. The
  Linux part was tested with a simulated controller (faders, 14-bit pitch bend, running
  status, pads, buttons, learning, pickup, motor-fader feedback, unplug / replug);
* **SDI / HDMI out/in on real Blackmagic hardware** and **NDI with DistroAV** (they
  use the same per-output pipeline as the recorder outputs, which were tested). The black
  for an empty Program was checked with a stand-in NDI output in RGBA: 0% see-through
  (before: 100%), while the Overlays only feed and a title input's feed stayed transparent;
* **cameras unplugged and plugged back in on real hardware**. The logic was tested with a
  simulated camera (same port, another port, its own microphone, two identical cameras, a
  camera moved while OBS was closed); the Windows (device notifications) and macOS
  (AVFoundation's notices) parts are built by CI but haven't met a real camera yet;
* the Apple VideoToolbox hardware encoder (the settings are mapped to its own
  names: CBR / ABR / CRF, B-frames on/off, max bitrate), and a physical second
  display on a Mac;
* the macOS build itself. CI builds it and its contents were checked (a universal
  arm64 + x86_64 bundle, signed ad hoc, macOS 12 or newer), but it hasn't been run on a
  Mac by the author;
* dragging files in from Finder and Explorer (tested with X11 drag and drop on Linux,
  which goes through the same Qt code).

Notes: a display (HDMI / DisplayPort) output plays its sound on the device chosen under
**Sound** (usually the screen itself), separately from the headphone device. Like OBS's own
monitoring, the sound runs slightly behind the picture (about 45 ms). On a very busy computer
OBS hands its audio over unevenly, so the sound waits longer to play without gaps; when that
is over 100 ms, the output's status says so. The sound device's clock and the computer's never
run at exactly the same speed: the sound is played up to 0.2 % faster or slower to stay in
step (far below anything audible), so it never drifts or clicks however long the show runs.
Use a Blackmagic HDMI output when sound and picture must be locked together. The display output's own recording includes audio
(pick its buses on the Recording tab).

Headphones: several sources can be heard at once (each 🎧 adds one, like routing to a bus);
the monitor-wall bus buttons still pick just one.
They use OBS's audio monitoring device, which is OBS-wide: choosing a device under the
monitor wall also changes it in OBS's Settings → Audio → Advanced. Solo is pre-fader
(after the source's own filters). Actual sound playback was not heard on the build machine (it has no
sound card), only metered.

Audio buses: OBS has six audio tracks, so Tallyfox offers Master plus buses A–E. The buses are
OBS tracks 1–6, so OBS's own Stream / Record settings can use them too. OBS tracks have no level
of their own, so each input routed to a bus gets a private "send" carrying its audio (after its
filters, balance and mono) into that one track: its level is the input fader × the input's level
to that bus × the bus fader. Sends sit next to the input wherever it is heard, so they go live,
fade with transitions and follow audio-follows-video / always-on exactly like the input, and they
stay sample-aligned with each other (tested by recording a click track on two tracks). Scenes,
Program and Mix inputs keep OBS's direct routing: they don't follow bus faders or send levels.

Not included (yet): instant replay with slow-motion (the OBS replay buffer is
wired in), more than five audio buses, and saving overlay state across restarts.

Calls: the return path was tested against the live VDO.Ninja relay with the guest's
exact invite link open in Chromium (fake camera) and a WebRTC publisher posting to
`https://whip.vdo.ninja/<token>`: 201 in under 0.3 s, and the program feed played full
size in the guest's tab next to their camera. OBS's own WHIP output was not run here
(this test OBS lacks it); on Windows and macOS OBS it is built in.

Password-protected calls were also tested (guest page, return feed and host view at once).
A password makes VDO.Ninja refuse unencrypted incoming connections, and OBS's WHIP output
cannot encrypt its signalling, so the guest page used to answer OBS with an error text
(OBS log: "WHIP server responded with invalid SDP: Remote description has no ICE user
fragment"). The invite link of a password call now ends in `&unsafe`, which lets that page
accept the return feed. The guest's camera still needs the password: a viewer with a wrong
password or none got no video in the test.

If the return feed plays for about a second and then freezes in the guest's browser, the
encoder was not repeating its SPS/PPS headers before each keyframe (OBS's NVENC default).
Browsers decoding on the GPU and Safari need them, and OBS's own WHIP service turns them on.
Tallyfox now does the same for every WHIP output (plus no B-frames, and no look-ahead on call
returns); the OBS log shows "WebRTC encoder settings" when the output starts. Return feeds now
default to 1280×720 (Output settings → scale), which is lighter for the guest.

**Master or a bus sounded a second or two behind the picture in the headphones (0.6.0 and
earlier), while a single input was in sync:** OBS holds its whole mix back by its *audio
buffering*. That buffering grows whenever a source delivers audio late, up to about 1 s, and
it stays at that size until OBS restarts; the OBS log shows "Max audio buffering reached". Your
stream and recordings stay in sync, but the headphones played that delayed mix. Since 0.6.1,
Tallyfox builds a bus for the headphones from each source as its audio arrives, the same way
it plays a single input. The exception is a bus that holds a nested OBS scene with audio: that
bus is still heard from OBS's mix, and the OBS log says so. To keep OBS's own buffering small,
turn on **Low latency audio buffering mode** in OBS Settings → Advanced → Audio. Find the
source that triggers it in the log, after "(source: …)". It is often a media file or a
network source. Since 0.41.0 Tallyfox notices this itself: a yellow **⚠ Sound … ms late**
button appears in the bottom bar, names the source, and turns on low-latency audio for the
next start with one click.

**A caller hears themselves when you listen on the headphones:** OBS's *Desktop Audio*
records the same device your headphones play on, so what you listen to is recorded again
and mixed back in. Tallyfox now keeps OBS's Desktop Audio out of buses A-E (Settings →
Audio) and warns when it finds this loop. To remove it completely, pick a different
**Monitoring Device** in OBS Settings → Audio → Advanced, or disable Desktop Audio there.

"The guest's page did not take the return feed…" on the return feed means OBS got no usable
answer for that token. Either no page was open (the relay waits 10 s and OBS gives up after 8),
or the guest has an older link: one from before the return feed existed has no `&whip=` part,
and a password call's link from before this fix has no `&unsafe`. Send the link shown in the
call window again. Every call now gets its
return token when it is created, so the link no longer changes when the return feed is
turned on later. The return feed needs OBS 30 or newer (WHIP output);
over the internet OBS 31 or newer works best. VDO.Ninja's WHIP relay only accepts
OBS while the guest's page is open, so Tallyfox keeps retrying the return feed every
4 s until it connects (the call window shows "Waiting for the guest…"). The call itself
goes through VDO.Ninja's free public service (peer-to-peer, so the video does not
pass through their servers except for signalling, and through a relay when a
firewall blocks direct connections).

## Reporting a problem

Click **🐞 Copy Debug Log** (top right of the Tallyfox window, or Help → Copy Debug Log,
Ctrl+Shift+D) and paste the result into the bug report. It holds Tallyfox's state
(inputs, outputs with their last errors, calls with their links and return-feed status,
transitions, overlays, Web API, OBS audio devices), this OBS session's log, the
**previous** session's log and, on Windows, OBS's newest crash report if it belongs to
that previous session. So **after a crash, just restart OBS and click the button**: the
report then covers what led up to the crash. Stream keys, bearer tokens, passwords, call
ids and your home folder path are masked. Help → Save Debug Log… writes the same text to
a file.

Where OBS keeps these files, if you want them yourself (OBS menu **Help → Crash Reports**
and **Help → Log Files** open them too):

| System | Logs | Crash reports |
|---|---|---|
| Windows | `%APPDATA%\obs-studio\logs` | `%APPDATA%\obs-studio\crashes` |
| macOS | `~/Library/Application Support/obs-studio/logs` | Console app → Crash Reports (`~/Library/Logs/DiagnosticReports`) |
| Linux | `~/.config/obs-studio/logs` | none; the previous session's log ends where it crashed |

## License

GPL-2.0-or-later (same as OBS Studio).

vMix is a trademark of StudioCoast Pty Ltd, OBS and OBS Studio of the OBS Project, NDI® of
Vizrt NDI AB, Blackmagic Design and DeckLink of Blackmagic Design Pty Ltd, VISCA of Sony Group
Corporation, PTZOptics of PTZOptics LLC, TSL of TSL Products Ltd, and Google Sheets of Google LLC.
Tallyfox Studio is an independent project, not affiliated with or endorsed by any of them; their
names are used only to describe compatibility. Tallyfox contains no code, artwork or title
templates from vMix: its vMix-compatible API and function names exist so that existing control
surfaces (Bitfocus Companion, Stream Deck, tally lights) work with it, and it reads and writes
vMix's preset and bundle files only so shows can move between the two programs.

Built on [OBS Studio](https://obsproject.com/); remote guest calls use
[VDO.Ninja](https://vdo.ninja/)'s public servers; NDI through
[DistroAV](https://github.com/DistroAV/DistroAV).
