# Capturing a VR project built on the HVP pawn

The HVP Recorder records whatever the game draws and plays. For a VR experience, it also needs the
game to play itself, with no headset and no person, and to look like someone is playing: hands
reaching out, poking buttons, pinching things. This guide covers how LenovoXIQ does that with the
usual HVP VR pawn, and what to carry over to another project with the same pawn, or a similar one.

LenovoXIQ is the reference implementation:

| File (in LenovoXIQ) | What it is |
|---|---|
| `Source/LenovoXIQ/Capture/XIQCaptureDriver.h`, `.cpp` | The auto-player: a world subsystem that drives the pawn's hands and plays the flow |
| `Tools/Capture/xiq_capture.py` | The Python startup script: sets the view up, turns the auto-player on, and ends the take |
| `Config/DefaultHVPRecorder.ini` | The project's recorder settings: output folder, size, startup script |
| `Tools/Capture/capture.ps1` | Launches the same capture from a terminal (`-Background`) |

## The pawn

The usual HVP pawn is a Blueprint subclass of `APawn`, with no C++ pawn class. LenovoXIQ's
`LenovoXIQPawn_BP` was copied from BiogenFasma's pawn, and LenovoAILibrary's has the same layout.
These are the parts that matter here:

| Component | Class | Role |
|---|---|---|
| `VROrigin` > `Camera` | Scene, Camera | The head. Without a headset, the camera sits about 100 cm up. |
| `MotionController_L`, `_R` | Motion Controller | Where tracking puts each hand. |
| `RealHand_L`, `_R` | `UOculusXRHandComponent` (a `UPoseableMeshComponent`) | The tracked hand meshes, attached to the controllers. On device, hand tracking poses their bones. |
| `HandVisual_L`, `_R` | Skeletal Mesh (`Hand_L_SKM`, `Hand_R_SKM`, with the CD38 Anim Blueprints) | The hands you see. The pawn poses them from the `RealHand` bones. |
| `HandGrabArea_*`, `HandSimpleCollision_*`, `HandPoseRecognizer_R`, `HandSizeCalibration`, `GrabComponent_AC`, `HandPoseSequenceController_AC` | | Grabbing, gestures and calibration. The auto-player leaves these alone. |

## Without a headset

Captures run with `-nohmd` (Project Settings > Plugins > HVP Recorder > No HMD is on by default).
The pawn then behaves like this:

- **The camera sits at desktop height, about 100 cm.** The startup script raises it 60 cm to a
  standing player's 160 cm, and widens the field of view to 100 degrees so long text fits.
- **The mouse turns the view** (the pawn's `DebugMouseLook_IA`). The script calls
  `set_ignore_look_input(True)` on the player controller, and the auto-player turns the view with
  `SetControlRotation` instead.
- **Hand tracking is off.** `UOculusXRHandComponent` stops updating its bones and hides itself, so
  any pose written into `RealHand_L` and `_R` stays put. The pawn still carries that pose to the
  visible `HandVisual` meshes.

## Driving the hands where tracking would

The central idea: don't move the visible meshes and don't fake the game's events. Drive the hands at
the level hand tracking drives them:

1. Place each **motion controller** where the hand should be.
2. Pose the **tracked mesh's bones** (`RealHand_L`, `_R`) finger by finger.

The pawn then moves the visible hands exactly as it would on device. The game's own interaction code
reads the same bones, so a poke presses a button and a pinch grabs a letter through the real code
paths. The game doesn't need to know it's being driven.

**When to pose.** The auto-player binds `FWorldDelegates::OnWorldPostActorTick` and poses there,
after every actor has ticked, so its pose overrides anything the pawn or animation set that frame.
The interaction code reads the pose on the next frame. Hold each pose for a few frames rather than
expecting a one-frame touch to register.

**Finding the parts.** The auto-player holds no references to the pawn Blueprint. It finds the parts
by name and class on the first player controller's pawn:

| Part | How it's found |
|---|---|
| Tracked mesh | A skinned mesh component whose name ends in `_L` or `_R` and whose class name contains `OculusXRHand` |
| Motion controller | That mesh's attach parent |
| Visible mesh | A skeletal mesh component whose name ends in `_L` or `_R` and contains `HandVisual` |
| View | The player camera manager |

So the same code works on any pawn that keeps these names.

**Posing.** `PoseFingers` reads the tracked mesh's skeleton once. It finds the digits by bone name
(`thumb`, `index`, `middle`, `ring`, `pinky`, plus `wrist`), and finds the tips from bones named
`tip` or `null`, skipping `marker` bones. Each frame it bends the joints from three curl tables
(relaxed, pointing, pinching), writes the bone-space transforms, and refreshes the mesh.
`PlaceHand` then moves the controller so that the index tip, or the pinch point between the thumb
and index tips, lands on the gesture's target.

## What the game's interactions need

Design the gestures around the thresholds the HVP plugins use:

- **Buttons (HVPStereoButton).** `FStereoButtonHandTracker` reads the index-tip bones of meshes
  whose class matches `FingertipMeshClassFilter` (`OculusXRHand` by default), with a
  `FingertipRadius` of 1.2 cm. A press is the tip passing through the button's face, which faces
  +X, by up to `PressDepth` (4 cm by default). LenovoXIQ's poke:
  1. Reaches to 6 cm in front of the face (0.4 s).
  2. Pushes through to `PressDepth` behind it (0.15 s).
  3. Holds there (0.15 s).
- **Grabs (HVPHandGrab).** `UHandGrabSubsystem` treats every skinned mesh on the pawn that has
  thumb and index tips as a hand, so it finds four on this pawn: `RealHand` and `HandVisual` on each
  side. Grab settings belong to each item. Spell The Word's letters and HVPNameEntry's keys use
  `MaxPinchDistance` 1.5 cm with `bPinchReachOnly`, so the pinch has to close tight, right on the
  item. LenovoXIQ's carry reaches with the pinch ready (0.5 s), closes it over 0.2 s, and holds it
  closed (up to 0.4 s longer) until the game takes the item. It then carries the item to its target and opens the pinch.

**Fallbacks.** If a poke isn't seen as a press by the end of its hold, LenovoXIQ calls the button's
`TriggerButton()`, the call a real press ends in. If a grab isn't taken, it uses the grab source's
`IHandGrabItemSource` calls. Both are logged. A fallback in the log means the pose geometry needs
fixing, because the take then shows a hand that missed. None fired in LenovoXIQ's captures. With no
tracked mesh at all, the auto-player places the visible mesh directly (`PlaceVisualOnly`), which
looks right, but nothing is pressed or grabbed by the hands.

## The auto-player

LenovoXIQ's is a `UTickableWorldSubsystem` in the game module. Its parts:

- **Gating.**
  - It's compiled only into desktop builds that aren't Shipping
    (`#define XIQ_WITH_CAPTURE (!UE_BUILD_SHIPPING && PLATFORM_DESKTOP)`), and
    `ShouldCreateSubsystem` returns false elsewhere, so it costs Quest and release builds nothing.
  - It does nothing unless its console variables are on, and nothing while a headset is running
    (`GEngine->XRSystem->IsHeadTrackingAllowed()`).
- **Console variables.**
  - `xiq.Capture.AutoPlay` decides what to do.
  - `xiq.Capture.Hands` moves the hands.
  - `xiq.Capture.Look` turns the view towards what matters.
  - `xiq.Capture.StepBack` pulls the view back to take in the scene.
  - `xiq.Capture.Module` picks the module.
- **The gestures.** A small state machine per hand: rest, poke, carry, return. The rest pose and
  the shoulder the reach starts from are offsets from the camera (rest 40 cm forward, 16 cm to the
  side, 15 cm down).
- **What to do, and when.** This is the project-specific part:
  - On the main menu, LenovoXIQ toggles the `AToggleStereoButton` whose label contains the module's
    name, then presses Begin.
  - In Spell The Word, it carries each letter to its cell through the game's grab bridge.
  - `GetInterest` picks where to look.

**What carries over unchanged:** finding the hands, reading the rig, `PoseFingers`, `PlaceHand`,
the poke against any `AStereoButtonBase`, grabs through a `UTextGrabBridge`, the look and step-back,
and the gating. **What gets rewritten:** `TickMenu`, `TickSpelling`, `GetInterest` and the console
variable names, for the project's own flow.

It needs these modules: `HeadMountedDisplay`, `HVPStereoButton`, `HVPHandGrab`, and `HVPText` for
text grabs. It doesn't need MetaXR: the class-name check avoids linking it.

## The startup script

`xiq_capture.py` runs as a Python startup script in the game. It needs the Python Editor Script
Plugin. Each frame it:

1. Runs a few console commands once: turning the auto-player on and hiding on-screen messages.
2. Raises the camera, widens the field of view, and locks mouse look, once per pawn.
3. Reads new lines of the game's log (`-AbsLog`) for HVPGameflow's
   `STATE CHANGE EXECUTED: A -> B`.
4. Once the flow leaves the module's last state, waits the tail time, then calls
   `unreal.HVPRecorderSubsystem.get().stop_recording()`. With `-HVPRecordQuit`, the game quits
   once the take is written.

It times every wait with the recorder's `get_clock_seconds()`, never `time.time()`. The game runs
on a fixed clock, faster or slower than real time (see "Time scripted waits on the game clock" in
[Recorder.md](Recorder.md)).

When Window > HVP Recorder launches it, the recorder has already started the take. The script finds
the take's folder from `-HVPRecord=` and the log from `-AbsLog=`. Its settings come from
`-XIQCapture<Name>=<value>` arguments, which you put in the recorder's Extra Arguments, for example
`-XIQCaptureModule=Identification -XIQCaptureTail=2`.

LenovoXIQ's recorder settings, in `Config/DefaultHVPRecorder.ini`:

```ini
[/Script/HVPRecorder.HVPRecorderSettings]
OutputFolder=(Path="Captures")
Resolution=(X=1600,Y=900)
TimeoutSeconds=900.000000
+PythonStartupScripts=(FilePath="Tools/Capture/xiq_capture.py")
```

## Setting up another project

1. **Enable the HVP Recorder** and rebuild (see "Hooking it into a project" in
   [Recorder.md](Recorder.md)).
2. **Copy the auto-player** into the game module and rename it with the project's prefix.
   - Keep the generic parts listed above.
   - Rewrite the flow-specific parts.
   - Add the module dependencies.
   - Check the component names on the project's pawn against "Finding the parts".
3. **Copy the startup script.** Change the console variable names, and set the default module and
   last state to the project's.
4. **Write `Config/DefaultHVPRecorder.ini`**, or set the same things in Project Settings > Plugins >
   HVP Recorder. Point the Output Folder at a folder git ignores.
5. **Launch a short capture** from Window > HVP Recorder, with Stop after set to 30 s or so. Check:
   - The game's log in the capture's folder, for `[Capture]` lines and any fallbacks.
   - The video, for how the hands look.
6. **Check sync once** (see "Checking sync" in [Recorder.md](Recorder.md)).

## Making it comfortable to watch

Movement that feels like nothing in a headset can be queasy on a flat screen. LenovoAILibrary's
auto-player (`Source/LenovoAILibrary/Capture/AILCaptureDriver`) moves like this:

- **The head goes part of the way.** The eyes do the rest: 45% of the angle sideways, 22% up or down.
  More (60%) for a movie or title, which draws the eye: the head comes up to look at it.
- **Slowly.** At most 15 degrees a second, smoothed twice so it starts and stops gently.
- **Ahead of the hands.** The head sets off for a button or a book, and the hand follows 0.8 s later
  while the head is still turning. As the fingers close on a book, the head is already turning to
  where it goes.
- **Hands on minimum-jerk paths,** taking longer the further they go (1 to 2.4 s). A hand finishes
  setting a book down even though the slot has already taken it.
- **Hands at rest go with the body,** which turns less than the head, and drift a little.
- **A wider view from further back:** 110 degrees, 30 cm behind where the player stands.

`-AILCaptureViewLog=1` writes where the view and hands were each frame, to measure all this.

## Gotchas

- **Tips that aren't bones.** LenovoXIQ's `RealHand_R` has 20 bones and no tip bones, so the
  fingertips are estimated past the last joint, as HandGrab measures them. A rig whose digits have
  fewer than two joints won't pose.
- **Hand side comes from the component name** (`_L`, `_R`), not from component order. Keep the
  suffixes.
- **Direction assumptions.** The look clamps to 40 degrees of yaw and 60 of pitch, and assumes the
  pawn starts facing +X. Pokes assume buttons face +X, as `AStereoButtonBase` does.
- **The palm direction.** As it reads each rig, the auto-player logs a "rest curl". A positive
  value means the palm direction it worked out is the right way round. On LenovoXIQ's pawn the
  values come out slightly negative, because the reference pose is nearly flat, and the hands still
  look right. On a new pawn, look at the hands in a test capture. If the fingers curl backwards, the
  palm direction needs flipping.
- **Wall-clock code.** Movie sound, and anything that reads real time, doesn't run on the
  recorder's fixed clock (see "What still runs on the wall clock" in [Recorder.md](Recorder.md)).
- **Tablet builds.** LenovoXIQ gates on the platform, which already keeps the auto-player off the
  Android tablet build. A project with a Windows tablet build may want HVPTablet's
  `IsTabletBuild()` check as well.

## Compared with ScriptedHandsCapture

LenovoXIQ's `Docs/ScriptedHandsCapture.md` describes the earlier approach, first built for
SecurityWall. That approach:

- moved the **visible** hand meshes;
- recorded the desktop with ffmpeg's `gdigrab`;
- recorded the sound with the engine's output recording.

That works, but it has drawbacks. Presses had to be triggered from code, because the game's hand
tracking never saw a hand. The game window had to stay uncovered for the whole take. And the picture
and sound ran on separate clocks.

The approach here differs on each point. It drives the **tracked** hands, so the game's own presses
and grabs fire. The HVP Recorder records the game's own frames and sound, in sync and off screen.
ScriptedHandsCapture's notes on rest and shoulder offsets and on finding bones still apply.
