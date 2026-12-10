# Name Entry (HVPNameEntry)

`ANameEntryActor` (module `HVPNameEntry`) is a name-entry actor drawn with [HVPText](../../HVPSystems/Docs/HVPText.md).
It has a QWERTY keyboard of letters on one panel and an entry bar on another, above it. Hands pinch
letters off the keyboard through HVPText's grab bridge and [HandGrab](../../HVPSystems/Docs/HandGrab.md). The actor
is its own plugin, so HVPSystems stays free of it; it depends only on HVPSystems' modules and the engine,
and its .uplugin declares HVPSystems.

## How it plays

- **Pull a letter off its key** and carry it toward the entry bar. Within `DropDepthCm` (15 cm) of
  the bar, a marker shows the space it would go in. Let go there and it drops in. Let go anywhere
  else and it drifts back to its key.
- **An empty key** shows a phantom of its letter. It grows a new letter after `RespawnSeconds`, or at
  once when the pulled letter is dropped in the bar.
- **A letter that drifts home** fills its key if the key is still empty. If the key has its letter
  again, the two merge.
- **The bar is a row of spaces:**
  - Dropped on an empty space, including one past the last letter, a letter just fills it.
  - Dropped on a letter, it is inserted there, and everything after moves along by one, spaces
    included.
  - A letter picked up from the bar keeps its space open while it is carried. When it is dropped
    (back in the bar, or anywhere else, to go home), that space closes, as moving a letter in text
    does. Carrying a letter one space along therefore swaps it with its neighbour.
  - Empty spaces between letters are spaces in the name.
- **The bar** starts with `InitialSlots` (5) spaces and always keeps `TrailingBlanks` (3) empty ones
  after the last letter. While a hand holds a letter it only grows to the right, so no space moves
  under the hand. Once no hand holds one, leading empty spaces go and the bar eases back to the
  middle of its frame. `MaxLength` caps the letters, not counting spaces.
- **Hysteresis:** once a carried letter is over the bar, it stays over it until `DropZoneHold`
  (1.5) times further out. Its target space changes only once it is `SlotHysteresis` (a quarter of
  a space) past the middle between two spaces.

### DONE, BACK and OK

Three buttons work like simpler stereo buttons. Each is a flat face in the panels' rounded look and
the module's blue palette, floating `ButtonPressDepthCm` (2.5 cm) above the keyboard, with an HVPText
label. A fingertip that comes at a face from the front pushes it in. Past `PressThreshold` (80%) of
its travel it presses. It must come back out past `ReleaseThreshold` (40%) before it can press again,
with `PressCooldownSeconds` between presses. Fingertips that reach a face from behind or the side
are ignored. HandGrab supplies the fingertips; `SetTouchPoints` adds more (controllers, tests).

- **DONE** sits at the keyboard's bottom right, after the last row, and works once the bar has a
  letter. It finishes the name over `FinishSeconds`:
  - the bar's grid fades;
  - the letters close up into the word, set by HVPText with the font's advances and kerning
    (spaces kept);
  - the bar shrinks to fit;
  - the keyboard's letters, outlines and phantoms fade;
  - BACK and OK grow in where the keys were.

  Nothing is grabbable while the name is finished. `OnNameFinished` fires.
- **BACK** reverses all of it (`OnEditingResumed`). The letters become grabbable again once the
  keyboard is back.
- **OK** fires `OnNameConfirmed` with the name.

`FinishName`, `ResumeEditing` and `ConfirmName` do the same from code. The Debug section has a
button for each.

`OnNameChanged` fires with the name whenever a letter goes in, comes out or moves.
`GetEnteredName`, `InsertLetter`, `RemoveLetterAt`, `MoveLetter` and `ClearName` do the same from
code or Blueprint. The **Debug** section has **Debug Type Name** and **Debug Clear Name** buttons for
use in PIE.

`Show` and `Hide` bring it in and out in stages: the letters scale, the backdrops grow from a line,
then the outlines and phantoms fade in.

## Setting it up

1. Place the actor. Its origin is the keyboard's, and its +X faces the player. Move the
   **KeyboardPanel** and **EntryBar** components to place the two panels.
2. **Font:** leave **Font** empty to use HVPText's Default Font (Project Settings > Plugins > HVP
   Text), or set one.
3. **Panel material:** the plugin ships no assets. Set **Background Material** to a material that
   reads `Size`, `CornerRadius`, `BorderWidth`, `FillColor`, `EdgeColor` and `FillOpacity` (the
   same parameters as a rounded-panel material such as a spelling panel's). Without one, each panel
   is a flat plane in **Background Color**, using the engine's basic shape material.
4. The outlines use **Grid Material**, or HVPText's Glyph Mesh Material when that is empty.

**Key Rows** sets the layout (letters only; repeats are dropped), and **Row Offsets** sets the stagger
in keys.

## Performance

Letters sitting on their keys are posed again only when the keyboard panel moves or the reveal
scales them. Most frames, only the letters that are moving (held, returning, or easing in the bar)
are written to the text subsystem. The bar's outline instances are rebuilt only while it is easing
to a new width. Each actor uses two HVPText groups: letters, and phantoms.

## Tests

`HVP.NameEntry` (HVPNameEntryEditor) covers typing through the API, spaces, the bar growing without
moving its letters, the drop reach and its hysteresis, pinching letters off keys and
regrowing them, dropping into and moving within the bar, letters merging home, `MaxLength`,
`ClearName`, and Hide/Show.
