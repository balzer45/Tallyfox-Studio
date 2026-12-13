# Tallyfox Studio

Controls [Tallyfox Studio](https://github.com/balzer45/Tallyfox-Studio), the live production switcher for OBS.

This module is built on the Bitfocus vMix module (StudioCoast vMix, MIT licence), so everything it does works with Tallyfox: switching, transitions, overlays 1–8, audio, lists, titles, outputs, tally, and its variables and presets. On top of that, it has a **Tallyfox** set of actions, feedbacks, variables and presets for what Tallyfox does beyond vMix.

## Connecting

In Tallyfox, open **Settings > Remote control** and check both APIs are on.

- **Target host**: the computer running OBS (127.0.0.1 if Companion runs on the same computer).
- **TCP Port** (8099): the vMix-compatible API. Switching, audio and the vMix-style feedbacks use this port.
- **Web API Port** (8088): Tallyfox's own state. The **Tallyfox** feedbacks, variables and drop-downs use this port. Tallyfox sends its state only when something changes (no meters, no clocks), so leaving this on costs Tallyfox next to nothing.

Untick **Tallyfox features** to use only the vMix-style API.

## Tallyfox actions

- **Trigger**: run a trigger, or enable, disable or toggle it. The list shows the triggers in the project open in Tallyfox.
- **Run any Tallyfox function**: every Tallyfox function (370+), grouped as in Tallyfox's own picker. Type to search.
- **MultiCorder: record an input on its own**: the input's own picture and isolated audio, as its own file.
- **Record button: what it records**: Program, Clean, Preview, Multiview, Overlays, an input, or OBS's own recording.
- **Jingle pad**: play a pad (press a playing pad again to stop it), or stop.
- **Scoreboard**: add points or take them away, set a score, name a team, set or step the period, or reset.
- **PTZ camera**: move, zoom and focus until stopped (put the Stop on the button's release), go home, recall or save presets.
- **Overlay channel: position or effect**: fullscreen, picture-in-picture, a PIP box (TopRight, LowerThird…) or x,y,w,h, or the effect and its duration.
- **Instant replay**: replay the last seconds, play the last replay again, change speed or length.
- **Headphones**: listen to an input (pre-fader, even off air), a bus, or nothing.
- **Layer on / off**: one of an input's 10 layers.
- **List: tick or untick a clip**.

## Tallyfox feedbacks

- **Input on air (Program input / overlay / layer)**: tells the three ways apart. Choose any way, only as the Program input, only on an overlay channel, only as a layer, "on air but not as the Program input", or "not on air at all".
- **Trigger enabled**, **MultiCorder records this input**, **Record button records…**, **Jingle playing**, **Overlay channel in use**, **Instant replay ready**, **Headphones on this input**, **External output running / recording**, **Call: return feed connected**.
- **Following Tallyfox's state**: whether the Web API connection is up.

## Tallyfox variables

All start with `tf_`:

- `tf_project`, `tf_record_target`, `tf_multicorder_inputs`, `tf_headphones`, `tf_connected`
- `tf_input_<n>_air`: how input n is on air: `Program`, `Overlay`, `Layer`, or several joined with " + ". Empty when it's off air.
- `tf_trigger_<n>_name` and `tf_trigger_<n>_enabled`
- `tf_overlay_<ch>_name`, `tf_overlay_<ch>_last_name`, `tf_overlay_<ch>_position`
- Scoreboards: `tf_score_<n>_team1`, `_team2`, `_score1`, `_score2`, `_period`, `_clock`
- Jingle pads: `tf_jingle_<n>_pad_<k>` and `tf_jingle_<n>_playing`
- Replays: `tf_replay_<n>_status`, `_speed`, `_length`
- Calls: `tf_call_<n>_guest`, `tf_call_<n>_status`
- Lists: `tf_list_<n>_current`

## Tallyfox presets

The **Tallyfox** presets are built from the project open in Tallyfox, and they follow it when its inputs or triggers change:

- **On-air tally**: one button per input. Press it to put the input in preview. Red means it's the Program input, orange means it's on an overlay channel, amber means it's a layer, and green means preview.
- **Triggers**: run each trigger (green when enabled), or enable / disable it.
- **MultiCorder inputs**: ISO recording per input (dark red when ticked, red while recording).
- **Record button** targets, **overlay channel** fullscreen / PIP, and for each scoreboard, jingle pad, PTZ camera and replay input, a ready set of buttons.

## Custom commands

The vMix-style **Custom command** action also works: write the function and its parameters, e.g. `ScoreAdd Input=Score&Value=1,1`.
