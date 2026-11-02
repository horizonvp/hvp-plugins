# Gameflow paths

How one app holds several separate flows, with a lobby that chooses between them. Plugin:
`Plugins/HVPSystems/Source/HVPGameflow`, on the **Gameflow Config** actor
(`AGameflowConfigActor`), with `UGameflowPathSubsystem` keeping the choice across level loads.

## The idea

A path is a named transition queue: the same flat list of states `InitialStates` has always
been, `All`/`Any` blocks included (see [GameflowBlocks.md](GameflowBlocks.md)). The config
actor's `Paths` map holds them. Starting a path replaces the controller's queue with that
path's states and requests the first one, so two paths never share entries and never rejoin
unless their own lists say so.

```
Paths
  Lobby             Top, Top/Choose
  DeviceManagement  XIQ/Menu, XIQ/Menu/Intro, ... XIQ/Interactive/Reset
  Spelling          Spell, Spell/Intro, ...
Initial Path        Lobby
```

`Initial Path` names the outermost flow (the lobby), which starts on BeginPlay as
`InitialStates` used to. A choice in it calls `StartPath` on the actor, or
`Start Gameflow Path` from anywhere (a button in a streamed sublevel, say), which finds the
config actor that holds the name.

The config actor's `Paths` are the only copy of each list. The controller is handed a copy when
a path starts, and its `TransitionQueue` then shows what remains of it.

## Reloads resume the chosen path

The controller lives on the player controller, so a level load (a reset by reopening the map)
starts the flow afresh. The path started last is kept on the game instance
(`UGameflowPathSubsystem`), and on BeginPlay the config actor starts **that path** instead of
its initial one when `Resume Active Path` is set (the default). Reopening the map therefore
lands at the start of the chosen path, not back in the lobby.

- `Reset To Path`, on a path: a reload while it is active lands at the start of that other path
  instead, such as a hub menu. Empty: the path's own start. It is followed one hop only, and a
  name that is not one of `Paths` logs an error and restarts the path itself.
- `Set Active Gameflow Path`: choose the path the next load starts, without starting it now. Call
  it just before reopening the map to reset somewhere other than the current path. The chosen
  path's `Reset To Path` still applies.
- `Get Active Gameflow Path`: the remembered name, empty before any path started.
- `Clear Active Gameflow Path`: forget it, so the next load starts the lobby. Call it before
  reopening the map when the reset should go back to the lobby, for instance when a session
  ends for good.
- The initial path counts as started: the lobby is remembered as the active path until a
  choice replaces it.
- A remembered path the actor does not have (another map's) is ignored, with a log, and that
  map starts its own initial flow.

## Startup order

On BeginPlay, `StartInitialSequence` picks the first of these that applies:

1. The remembered path, when `Resume Active Path` is set and it is one of `Paths`, or the path its
   `Reset To Path` names.
2. `Initial Path`, when it is one of `Paths`. A name that is not logs an error and falls
   through. `Initial States` alongside it is ignored, with a warning.
3. `Initial States`, as before. A project with no paths behaves exactly as it always has.

`Skip If Flow Already Started` still applies to all three.

## Tests

`HVP.Gameflow.Paths` (automation, editor) covers the startup choice: initial states, initial
path, resuming case-insensitively, resume off, a foreign or missing path, `Reset To Path` (one
hop, empty, missing), and cleaning blank entries.
