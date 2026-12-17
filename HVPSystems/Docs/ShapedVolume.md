# Shaped Volumes

A **Shaped Volume** (`UShapedVolumeComponent`, module `HVPShapedVolume`) is an editable
zone that an actor lays things out in: a box, a curved box or a sphere, optionally split into segments.
It's pure layout. It answers where points are and keeps nothing about what the actor puts there:
spawned things, their motion and their state stay the actor's.

It depends only on the engine (Core, CoreUObject, Engine, RenderCore). `HVPSystemsEditor` puts its
categories under Transform, debug first.

## The shape

| Shape | Settings |
|---|---|
| **Box** | **Size Cm**: deep (X, toward the front), wide (Y) and high (Z), centred on the component. |
| **Curved Box** | Size Cm, plus **Width Curve Degrees** (its width bent around a vertical axis: positive brings the sides toward the front, like a curved screen) and **Height Curve Degrees** (its height bent around a horizontal axis: positive brings the top and bottom forward). Both together make a dome section. Width and height are measured along the curves. |
| **Sphere** | **Radius Cm**, and **Inner Radius Cm** for a shell (0: solid). |

Moving, turning or scaling the component moves the volume. Its front is the component's +X.

**Segments** (Box and Curved Box): **Segments** is how many regions along its depth, width and height;
**Segment Gap Cm** is the gap between neighbours along each way (along the curves). Segments are
numbered in reading order as seen from the front: the top row first, each left to right, then the next
row down; the front layer first. A sphere has no segments.

## Alpha

Points are given as **Alpha**, 0 to 1 along each of the volume's three ways:

- Box, Curved Box: X back to front, Y right to left (as seen from the front), Z bottom to top.
- Sphere: X the radius (inner to outer, evenly by volume), Y around, Z bottom to top (evenly by area).

## Functions

All the component's Blueprint functions work in world space:

| Function | Gives |
|---|---|
| **Get Point** (Alpha) | The point there. |
| **Get Frame** (Alpha) | The point turned to the volume: X out of its front (a sphere: outward), Z up along it. |
| **Get Centre** | Its middle. |
| **Get Random Point** (Stream, Segment) | A random point in it, or in a segment (Segment -1: anywhere). |
| **Scatter Points** (Count, Seed, Jitter, Segment) | Count points spread evenly: a jittered grid with some cells to spare, drawn at random, so they're irregular and none close together. Seed 0: different each time. Jitter 0 is a grid. |
| **Scatter Frames** | As Scatter Points, each turned as Get Frame. |
| **Get Alpha Of** (World) | Where a point is as Alpha; true if inside. |
| **Is Point Inside** (World) | |
| **Get Segment Count**, **Get Point In Segment**, **Get Segment Centre**, **Get Segment At** | Segments as above; Get Segment At is -1 outside or in a gap. |
| **Set Volume**, **Get Volume**, **Set Debug** | Change it while playing. |

From C++, `Volume` (`FShapedVolume`) has the same in the component's own space: `LocalPoint`,
`LocalFrame`, `LocalToAlpha`, `SegmentBounds`, `SegmentAlpha`, `SegmentAt`, `SegmentCell`,
`SegmentIndex`, `RandomAlpha` and `ScatterAlphas` (Alphas, so an actor can keep them and place things
again when the volume moves).

## Debug

**Shaped Volume Debug** (at the top of the component): show the outline, show the segments, their
colours, line thickness, and whether to draw it while playing (it's always drawn in the editor). An
actor can set these for its volumes from its own settings: it then sets **Debug Set By Owner** and the
component's own are greyed out, so one switch at the top of the actor shows or hides all of them.

## Cost

The outline is a dynamic line primitive, drawn only where shown (hidden in game by default). Queries
are a few trig calls a point; Scatter is one shuffle of its grid cells. Nothing ticks.

## In use

A typical actor owns a few volumes as components and keeps the Alphas it scattered, e.g. a far cloud
of particles in one curved box, the groups they gather into as the segments of a second (a wide box
curved lightly around Z, segmented 4 x 2), and a resting bank in a third. Moving or reshaping a volume
in the level moves what the actor places there, since it places by Alpha each frame.

## Tests

`HVP.ShapedVolume.Shapes` covers each shape: the box's corners; a curved box's sides coming forward (or
back), its arcs keeping their lengths, its depth, a dome section; frames facing out of the front and up
along it; a sphere shell's points and outward frames; every point round-tripping through Alpha.
`HVP.ShapedVolume.Segments` covers segment sizes and gaps, reading order, finding segments and gaps, and
scattering (all inside, in a segment, flat volumes, none close together).
`HVP.ShapedVolume.Component` covers world space on a moved, turned component, segments found where they
are, and scattering repeatable by seed.
