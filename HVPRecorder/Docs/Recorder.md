# HVP Recorder

Records gameplay to an MP4 in the background. The game runs off screen, with no window, no screen
capture and no sound card, and records its own frames and its own sound. The machine stays free to
use while it runs, and nothing on the desktop can get into the take.

The picture and sound stay in sync by construction rather than by luck. On a sync test the sound
lands within 0.2 ms of the picture, with no drift over the take (see "Checking sync" below).

First draft: Win64, D3D12, `-game` sessions only. It is not built into Shipping or non-Windows
targets, so it adds nothing to Quest or release builds. On a Mac, a project with it enabled still
builds and opens. The plugin's modules are skipped there, so there's no window and no settings
page.

In the editor, **Window > HVP Recorder** launches captures and lists them (see "Launching from the
editor" below). For a VR project built on the usual HVP pawn, [VRPawn.md](VRPawn.md) covers how to
make the game play itself with the pawn's hands.

## How it stays in sync

Screen capture desyncs because the picture and the sound run on two different clocks: frames
arrive whenever the game draws them, and sound plays at the sound card's rate. The recorder puts
both on one clock, the game's.

- **A fixed game clock.** With `-DeterministicAudio`, the game advances exactly 1/30 s per frame
  (`hvp.Record.FPS`), however long the frame takes to draw. Nothing waits for the wall clock. The
  game runs as fast as it can draw and encode, often faster than real time, and the take still
  plays back at real speed.
- **Sound mixed a frame at a time.** `-DeterministicAudio` swaps the sound card for the engine's
  non-realtime renderer. At the end of each frame the recorder mixes exactly one frame's worth of
  sound, so frame N of the video and its slice of sound are both N/30 s into the take.
- **Mixer buffers that divide a frame.** The mixer works in whole buffers, and a sound can only
  start on a buffer boundary. The recorder sets the buffer to a size that divides a frame (800
  samples at 30 or 60 fps), so every sound starts on the first sample of the frame that started
  it. With the usual 1024-sample buffer, sounds land up to 21 ms late, in a sawtooth that wraps
  every few seconds.
- **No races with the wall clock.** Sound decoding and streamed sound reads normally run on
  worker threads in real time. Offline, the game can mix faster than they finish, which gives late
  starts and gaps. The recorder makes both happen before each mix
  (`au.ForceSyncAudioDecodes`, `au.streamcaching.ForceBlockForLoad`).
- **No dropped frames.** Each frame is read back from the back buffer as it is presented (the
  engine's `FFrameGrabber`). The render thread waits for the readback rather than skip a frame,
  and the game waits for the encoder (ffmpeg, fed raw frames through a pipe) rather than queue
  frames without limit.
- **No stand-in materials.** In an editor build, the shaders a material needs for a mesh are
  compiled the first time something draws with it. Until they're in, the part draws with the
  engine's default material (lit, so black in a scene without lights), or not at all if it's
  translucent: a few frames of black shapes or missing glass. At the end of each frame the recorder
  checks for shaders still compiling. If there are any, it waits for them and draws the frame again
  (up to 4 times), and the take gets that drawing (`hvp.Record.WaitForShaders`). Cooked builds have
  every shader already and never draw stand-ins.

Without `-DeterministicAudio` a take is video only, still on the fixed clock while it records.
The sound card's clock can't be lined up with frames.

## Hooking it into a project

1. **Enable the plugin.** It is in the HVP subtree but off by default. Add it to the `.uproject`:

   ```json
   { "Name": "HVPRecorder", "Enabled": true }
   ```

   Then rebuild the editor target.

2. **Have ffmpeg.** Put it on `PATH`, or set **FFmpeg** in Project Settings > Plugins > HVP
   Recorder.

3. **Set the project's defaults** in Project Settings > Plugins > HVP Recorder: where captures go,
   the size, the map, and the startup scripts or commands that play the game (step 4). They're saved
   in `Config/DefaultHVPRecorder.ini`, so commit that file. The table under "Reference" lists them.

   Window > HVP Recorder then launches captures with them, and you can skip to step 4. To launch a
   capture some other way, such as from a script or a build machine, start the game off screen:

   ```
   UnrealEditor.exe <Project>.uproject [Map] -game -RenderOffScreen -DeterministicAudio
       -EnablePlugins=ElectraPlayer -ResX=1920 -ResY=1080 -ForceRes -windowed -unattended -AbsLog=<take folder>\game.log
       <how to start a take, step 5>
   ```

   - Add `-nohmd` for a VR project, so it renders a desktop view.
   - `-unattended` matters. A dialog in a session with no window would wait forever.
   - The editor can stay open while a take records.
   - The Take settings apply to every session, however it's launched.

4. **Play the game without a person.** This part is per project: something has to drive the
   gameplay. Options include an autoplay mode in the game, a Python startup script
   (`-ini:Engine:[/Script/PythonScriptPlugin.PythonScriptPluginSettings]:+StartupScripts=<script>`,
   or Python Startup Scripts in the settings), or a Blueprint that drives the flow. It can be the
   project's existing test driver. For the usual HVP VR pawn, see [VRPawn.md](VRPawn.md).

   A driver that knows when the gameplay is over should stop the take (step 5). Otherwise the take
   runs until Timeout Seconds.

   If there's more than one way to play it, name them in Play Scripts (see "Play scripts" below).

5. **Start and stop takes**, whichever way suits the driver:

   | From | Start | Stop |
   |---|---|---|
   | Command line | `-HVPRecord=<file.mp4>` (when the first world begins play; `-HVPRecordDelay=<s>` waits longer) | `-HVPRecordSeconds=<s>`; `-HVPRecordQuit` then quits |
   | Console | `HVPRecord.Start [file.mp4]` | `HVPRecord.Stop` |
   | Blueprint | Get HVP Recorder, then Start Recording | Stop Recording |
   | Python | `unreal.HVPRecorderSubsystem.get().start_recording(path)` | `.stop_recording()` |

   In a game session `unreal.get_engine_subsystem` returns None, because it only works with the
   editor running. Use `unreal.HVPRecorderSubsystem.get()` instead.

   A take starts with the next frame. Stopping blocks for the second or two ffmpeg needs to
   finish, so `quit` straight after is safe. Quitting mid-take also writes the take out. A
   relative file lands in `Saved/HVPRecorder`.

6. **Time scripted waits on the game clock.** A driver that waits with `time.time()`,
   `FPlatformTime::Seconds()` or real-time timers drifts away from the take, because the game isn't
   running at real speed. Use the subsystem's **Get Clock Seconds**: game time offline, wall time
   otherwise. To find where something happened in the take, use **Get Take Seconds**, or note it
   with **Add Marker** (written to `<take>.markers.txt`). A driver that watches the log can recover
   the exact frame: each log line carries the frame number mod 1000 (`[2026.12.21-17.03.02:751][ 57]`).
   Compare it with `get_frame_count()` to see how many frames ago the line was written.

7. **Check sync once per project** (see below). Do it again after audio changes such as new
   submixes, effects, or streaming settings.

## Launching from the editor

**Window > HVP Recorder** (or the `HVPCapture.Window` console command) opens a panel with two parts.

- **Background capture.** Give the capture a name and a limit, pick a play script if the project
  has any, then press **Launch**. The panel
  shows what it will launch (size, frame rate, sound, map, scripts), with a button to the settings.
  The game starts as a process of its own, off screen and below normal priority, so the editor stays
  free. It quits when the take ends: when the driver stops it, or at the limit.
- **Captures.** The ones running, then the most recent in the Output Folder. Each row has these
  columns:
  - **Capture:** its folder's name, and its status, such as "Recording (2.3x real time)", "Writing
    the video...", "Done", or why it failed.
  - **Recorded:** the date and time it was launched.
  - **Duration:** the take's length, counting up while it records. For a capture made some other
    way, with no status file, it's read from the video.

  Each row also has these buttons:
  - **Stop** (while it runs) ends the take now. What's recorded so far is written out as usual.
  - **Play** opens the video.
  - **Open folder** opens the capture's folder.
  - **Delete** deletes the folder, after asking. If the capture is still running, its game is ended
    first.

A notification pops up when a capture launched from the panel ends, with a link to its folder.

Each capture gets its own folder, `<Output Folder>/<Name>-<yyyyMMdd>-<HHmmss>`, containing:

| File | Contents |
|---|---|
| `<Name>.mp4` | The take |
| `game.log` | The game's log |
| `capture.json` | Its status, which the game rewrites twice a second |
| `command.txt` | The command line it was launched with, to rerun it by hand |

Captures started some other way also show up in the list, if they write to a folder in the Output
Folder. The panel can stop them if they were started with `-HVPRecordStatus`, but can only delete
them once they've finished.

The same actions are available as console commands, which also work in `-ExecCmds`:

- `HVPCapture.Launch [Name] [Seconds] [Play Script]`
- `HVPCapture.List`
- `HVPCapture.Stop <Name>`
- `HVPCapture.Delete <Name>`

`<Name>` is a capture's folder name, or the name it was launched with. A launch name picks the
latest capture with that name.

### The status file

`-HVPRecordStatus=<file.json>` has the game report on its take, for whatever launched it. The game
writes the file to a temporary name and then moves it into place, so a reader never sees a
half-written file. It looks like this:

```json
{ "state": "recording", "file": ".../Name.mp4", "playScript": "", "error": "", "takeSeconds": 41.2, "frames": 1236,
  "fps": 30, "wallSeconds": 17.9, "sound": true, "updated": "2026-12-21T14:02:11.123Z" }
```

`state` moves through `starting`, `recording` and `finishing`, and then ends on one of:

- `done`
- `failed`, with `error` saying why
- `stopped`, if the game quit before its take started

A file with the same name and the extension `.stop` (`capture.stop` beside `capture.json`) asks the
game to end its take. The game checks for it four times a second and deletes it once seen.

### Play scripts

A project can be played in more than one way: another module, another route through it, another view.
List their names in Project Settings > Plugins > HVP Recorder > **Play Scripts**, and Window > HVP
Recorder gets a dropdown to pick one for each capture. With none listed there's no dropdown.

They're only names. The one picked is passed to the game (`-HVPPlayScript=<name>`), and whatever
plays the project reads it and does as it likes with it:

| From | Read it with |
|---|---|
| Blueprint | Get HVP Recorder, then Get Play Script |
| Python | `unreal.HVPRecorderSubsystem.get().get_play_script()` |
| C++ | `UHVPRecorderSubsystem::Get()->GetPlayScript()` |

It's empty if the game was launched without one, so give that a sensible meaning too. The first in
the list is used until another is picked. In LenovoAILibrary, `Tools/Capture/ail_capture.py` keeps a
table of what each one changes.

### Movies

Media Framework movies stay in step with the game. The engine moves a silent movie on by the game's
own time step, and before each frame the recorder waits until the movie has decoded what that frame
may show. The game still runs as fast as it can.

That needs a player that decodes ahead, which Electra does and WMF doesn't, so captures are launched
with `-EnablePlugins=ElectraPlayer`. It applies to that process only: the project's builds, and the
editor, keep the players they have. Add it when launching a capture some other way.

A movie on another player, or one whose audio track is playing, can't be driven this way. The game
is then held to real time while it plays, and the take records no faster than that.

The log says which it was for each movie, and how closely it kept to the clock:

```
Movie Intro.mp4 (ElectraPlayer): on the game's clock
Movie Intro.mp4 done after 16.10 s: never more than 0.050 s from the game's clock; waited 0.17 s for it to decode
```

In LenovoAILibrary, 28 plays of seven 24 fps HEVC movies in one take stayed within 0.05 s (about a
movie frame), but for one that was 0.15 s off for a moment.

### What still runs on the wall clock

The recorder can't fix these. Keep them out of takes or accept them:

- **The sound of Media Framework movies.** It's missing from takes, whichever player is used. The
  picture is fine (see "Movies" below). Play the sound as an ordinary sound asset instead.
- Anything that reads real time: `FPlatformTime`, `FDateTime::Now()`, Python's `time`, network
  timeouts.
- A game that branches on frame rate or frame time.

Sequencer, timelines, timers, animation, Niagara and physics all run on game time and are fine.

## Checking sync

```
UnrealEditor.exe <Project>.uproject -game -RenderOffScreen -DeterministicAudio -ResX=1600 -ResY=900
    -ForceRes -windowed -unattended -HVPRecord=SyncTest.mp4 -HVPRecordSeconds=20 -HVPRecordQuit
    -HVPRecordSyncTest
python Plugins\HVP\HVPRecorder\Tools\measure_sync.py Saved\HVPRecorder\SyncTest.mp4
```

`-HVPRecordSyncTest` (or `HVPRecord.SyncTest [seconds] [interval]` during any take) flashes the
view white and starts a 1 kHz beep in the same frame, once a second. `measure_sync.py` (Python 3
and ffmpeg only) finds each flash's first frame and each beep's first sample, and prints how far
apart they are. A positive offset means the sound is late.

The measurements below come from LenovoXIQ at 1600x900, 30 fps:

| Setup | Offset | Spread | Drift |
|---|---|---|---|
| Engine defaults (per-frame engine delta, 1024-sample buffers) | -75 ms | 21 ms sawtooth | none |
| Frame-dividing buffers, renderer not yet running at the take's start | -33 ms (one frame) | 0.3 ms | none |
| As shipped | +0.1 ms | 0.4 ms | none |

If a project measures a steady offset, `hvp.Record.AudioOffsetMs` moves the sound by that much
when it's muxed in. A spread of more than a millisecond or two means something in the project is
still racing the wall clock.

## Reference

**Command line**

| Switch | Meaning |
|---|---|
| `-DeterministicAudio` | Offline mode: fixed game clock, and sound mixed in step (an engine switch the recorder builds on). |
| `-RenderOffScreen` | No window (an engine switch). |
| `-EnablePlugins=ElectraPlayer` | The movie player that can keep to the game's clock, for this process only (an engine switch; see "Movies"). |
| `-HVPRecord[=<file>]` | A take from when the first world begins play. Without a file, a timestamped name. |
| `-HVPRecordDelay=<s>` | Game seconds to wait first. |
| `-HVPRecordSeconds=<s>` | Length of the take. |
| `-HVPRecordQuit` | Quit when the take ends, or if it couldn't start. |
| `-HVPRecordSyncTest` | Flash and beep through the take. |
| `-HVPRecordFPS=<n>` | Same as `hvp.Record.FPS`, set early enough to size the mixer's buffers. |
| `-HVPRecordFFmpeg=<exe>` | Same as `hvp.Record.FFmpeg`. |
| `-HVPPlayScript=<name>` | Which way to play the game (see "Play scripts"). |
| `-HVPRecordStatus=<file.json>` | Report the take's progress in this file, and end it when `<file>.stop` appears (see "The status file"). |

**Project Settings > Plugins > HVP Recorder** (`Config/DefaultHVPRecorder.ini`)

The Take settings apply to every session as it starts. The console variables and command-line
switches override them. The Launch settings are what Window > HVP Recorder launches with.

| Setting | Default | Meaning |
|---|---|---|
| Debug: Keep Parts | off | `hvp.Record.KeepParts` |
| Debug: Audio Offset | 0 ms | `hvp.Record.AudioOffsetMs` |
| Take: Frame Rate | 30 | `hvp.Record.FPS`. A rate that divides 48000 keeps sounds on their frame's first sample. |
| Take: Video Arguments | `-c:v libx264 -preset veryfast -crf 17 -pix_fmt yuv420p` | `hvp.Record.VideoArgs` |
| Take: Wait For Shaders | on | `hvp.Record.WaitForShaders` |
| Take: FFmpeg | (PATH) | `hvp.Record.FFmpeg` |
| Launch: Output Folder | `Saved/HVPRecorder` | Where captures go, one folder each. Relative to the project. |
| Launch: Map | (Game Default Map) | The map the game starts on. |
| Launch: Resolution | 1920x1080 | The game's size, and the video's. |
| Launch: Record Sound | on | `-DeterministicAudio`. Off: video only. |
| Launch: Start Delay Seconds | 0 | Game seconds from the world beginning play to the take starting. |
| Launch: Timeout Seconds | 600 | The longest a take runs, then the game quits. 0: no limit. The panel's "Stop after" starts here. |
| Launch: No HMD | on | `-nohmd`, so a VR pawn uses its desktop camera. |
| Launch: Startup Commands | (none) | Console commands run once the game starts (`-ExecCmds`). A command can't contain a comma. |
| Launch: Python Startup Scripts | (none) | Scripts run as the game starts. They need the Python Editor Script Plugin. |
| Launch: Play Scripts | (none) | The ways the project can be played, by name (see "Play scripts"). |
| Launch: Extra Arguments | (none) | Anything else for the game's command line. |
| Launch: Below Normal Priority | on | Keeps the editor responsive. The take comes out the same, but takes longer to record. |
| Launch: Notify When Done | on | A notification when a capture ends. |
| Launch: Recent Captures | 20 | How many finished captures the panel lists. |

**Console variables**

| Variable | Default | Meaning |
|---|---|---|
| `hvp.Record.FPS` | 30 | Frames per second of takes and of the offline clock. Set it at launch. |
| `hvp.Record.FFmpeg` | (PATH) | ffmpeg.exe to use. |
| `hvp.Record.VideoArgs` | `-c:v libx264 -preset veryfast -crf 17 -pix_fmt yuv420p` | ffmpeg's video output options. |
| `hvp.Record.AudioOffsetMs` | 0 | Moves the sound later (positive) or earlier when it's muxed in. |
| `hvp.Record.MediaClock` | 2 | Offline, how movies are kept in step. 2: on the game's clock where the player allows it, else as 1. 1: the game is held to real time while a movie plays. 0: neither. |
| `hvp.Record.WaitForShaders` | 1 | Offline, in an editor build: a frame drawn while shaders were compiling is drawn again once they're in, and that drawing recorded (see "How it stays in sync"). 0: frames are recorded as first drawn. |
| `hvp.Record.KeepParts` | 0 | Keep the video-only file, the WAV and ffmpeg's logs beside the take. |

**Console commands, in the game:** `HVPRecord.Start [file]`, `HVPRecord.Stop`,
`HVPRecord.Mark <label>`, `HVPRecord.SyncTest [seconds] [interval]`.

**Console commands, in the editor:** `HVPCapture.Launch [Name] [Seconds] [Play Script]`, `HVPCapture.List`,
`HVPCapture.Stop <Name>`, `HVPCapture.Delete <Name>`, `HVPCapture.Window`.

**Subsystem** (`UHVPRecorderSubsystem`, an engine subsystem, reached with Get HVP Recorder): Start Recording, Stop Recording, Is
Recording, Is Offline, Get Play Script, Get Take Seconds, Get Clock Seconds, Add Marker, Get Last File, Run Sync
Test, and the On Recording Finished event (succeeded, file).

**Output:** `<take>.mp4` (H.264 and AAC), plus `<take>.markers.txt` if any markers were added.
The log categories are `LogHVPRecorder` in the game and `LogHVPRecorderEditor` in the editor.

**Modules:** `HVPRecorder` (Runtime; Win64, not Shipping) does the recording and holds the
settings. `HVPRecorderEditor` (Editor; Win64) has the window, the launcher and the editor console
commands.

## Limits of this draft

- `-game` sessions only. The editor and PIE are left alone.
- The take's sound is held in memory until the take ends, about 23 MB per minute. Fine for
  minutes, not for hours.
- It records the main submix: everything audible, as heard.
- Frames are read back as each is presented, with a GPU sync per frame. It's simple and drops
  nothing, but it costs speed. A 1600x900 take records at about 85 fps on the development machine.
- Wait For Shaders finishes each frame's drawing before the next frame starts, so the game and its
  render thread no longer overlap. In LenovoXIQ that made a take about 40% slower to record. Turn it
  off for a project whose takes show no stand-in materials.
- `hvp.Record.FPS` sizes the mixer's buffers at launch. Changing it mid-session gives the sawtooth
  back.
- At frame rates that aren't a whole number of samples at 48 kHz (144 fps, for example), the
  buffers can't divide a frame, and sounds land up to 5 ms late. The log warns about it.

## In LenovoXIQ

**From the editor:** in Window > HVP Recorder, press Launch. `Config/DefaultHVPRecorder.ini` sets
the Output Folder to `Captures/` (which git ignores), the size to 1600x900, the limit to 15 minutes,
and `Tools/Capture/xiq_capture.py` as a startup script. The script plays the Identification module
and stops the take as the flow leaves its last state. To pick another module, add
`-XIQCaptureModule=<label> -XIQCaptureLast=<state>` to Extra Arguments. The script's docstring
lists every setting.

**From a terminal:** `Tools/Capture/capture.ps1 -Background` runs the same capture. The launcher
adds `-RenderOffScreen -DeterministicAudio` and the ffmpeg path. `xiq_capture.py` then starts and
stops the take through the subsystem, times its waits with Get Clock Seconds, and places the cut at
the frame the state change was logged in.

The full spelling-hub flow (105 s of gameplay at 1600x900) recorded in about 26 s of wall time,
startup included, before Wait For Shaders. With it, the Identification flow (107 s) records in about
56 s rather than 40, and about 20 of its frames are drawn again: the office's parts and people the
first time each draws with its exit material. Its states landed within 0.15 s of an on-screen take of the same flow, so the
game paces the same on the fixed clock.
