# Steps on / off, step notes

On a TURING channel the S1–S16 LEDs show which steps of the loop fire their
gate. You can **edit a single step**: turn its gate on or off, or give it a
note of your own. **Only that step changes.** The machine keeps running
underneath exactly as before, and every other step plays as it did.

![TURING: S5 held, its own note A#3 on F4; the line under bar 5 marks an edited step](../screens/turing-step-edits-screen.png)

## Using it

| Control | Simulator | Action |
|---|---|---|
| tap S1–S16 | A–K, Z–M, comma | flip that step's gate (an edit on top of the machine); tap again to undo |
| SHIFT + tap S2–S16 | Left Shift + the key | flip the gate **in the machine** (see below) |
| hold S + F4 + turn | hold the key + F4 + wheel | the step's own note: the first detent takes the **previous step's note**, then a note of the SCALE per detent |
| hold S + F2 + turn | hold the key + F2 + wheel | the step's level, 5 % a detent |
| hold S + F5 | hold the key + F5 | clear the step's edits: back to the machine's gate and note |
| hold S + turn | | nothing yet: press F2 or F4 first (kept for more options) |

SHIFT + S1 is still "back to the main view" for now, so SHIFT + tap S1 can't
write step 1 into the machine until that moves to PAGE + S1.

LEDs, for steps 1 to LENGTH:

| LED | Meaning |
|---|---|
| green | the step is on: it fires its gate (and a MIDI note); your edits included |
| red | the step playing now (off) |
| yellow (red + green) | the step playing now, on |
| dark | off, or beyond LENGTH |

While a step button is held, the screen shows the loop as bars (filled = on,
outline = off, the held step bright, a line under each edited step). The
header reads "STEP 5 ON" ("… EDIT" when the gate is yours), and the bottom
row shows F2 LEVEL, F4 NOTE ("-" = the machine's), F5 CLEAR. In the main
view the header shows "2 EDITS" while the channel has edited steps.

## Behaviour

- **Why an edit sits on top:** in a Turing machine a step's gate is one bit
  of the register, and its note is that bit and the 7 before it. Flipping
  the bit (as FLIP does) also moves the next 7 notes, up to half the RANGE.
  An edit leaves the register alone and changes only what that step plays,
  so nothing else moves.
- **A gate edit** is forced on or off. A second tap flips it back; when that
  matches the machine's own gate the edit is removed.
- **A note edit** is an absolute note (C-1 … C9, ±5 V; 0 V = C4), not an
  offset: it stays the same when the machine changes. It takes the place of
  the machine's note (RANGE, SCALE and the level don't apply to it). With
  SCALE OFF the detents are semitones.
- **Edits stay until you clear them** (F5), loop after loop, whatever FLIP
  does, and when the mode changes. Other lifetimes (expire after N loops, or
  when the machine changes that step) are planned.
- **SHIFT + tap writes into the machine:** it flips the register bit, as in
  the original firmware. The machine then owns the change, FLIP may change it
  again, and the next 7 notes move with it. It also removes that step's gate
  edit (its note edit stays).
- An edited step still runs the machine underneath: the RAW and BIT
  cross-mod taps show the machine's own values.
- Edits are **saved** to the SD card like any edit (5 s after the last one),
  and kept in state JSON as `stepGate` and `stepNote`.
- Only TURING has these edits. 303 steps are edited as notes of a pattern
  ([../modes/303.md](../modes/303.md)).

## In the code

- `Channel::stepGate[]`, `stepNote[]`, `tapStep()`, `toggleStep()` (the
  machine write), `editStepNote()`, `clearStepEdits()`, `heardStepNote()`,
  `stepEdited()` (`Engines.h`). `StepGate`, `StepNoteNone`, `scaleShift()`
  (`EngineCommon.h`).
- The engine applies them as it plays a step (`turingStep`, via
  `TickIn::stepGate` / `stepNote`), after reading the register, so the
  register is untouched. `turingStepNote()` predicts the machine's note at a
  step (the first detent's "previous note").
- The UI sends `Command::TapStep` / `ToggleStep` (`CommandQueue.h`): whether a
  tap adds or removes an edit depends on the machine's bit, which only the
  engine task reads safely. Notes and levels are one-byte stores from the UI.
- Screen: `Screen::drawStepRow`, the step view and header in `Screen::draw`.
- Tests (`test_engines.cpp`, "Step edits"): for LENGTH 16, 8 and 5 and SCALE
  MPENT and OFF, a tap or a note changes only its step, loop after loop, the
  register untouched; the first detent takes the previous note; a note
  survives a machine change; the forecast includes edits; SHIFT + tap flips
  one register bit. The snapshot round trip keeps the edits.
- Doc states: `turing-step-edits.json`, `turing-step-levels.json`.
