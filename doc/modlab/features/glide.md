# GLIDE

Every channel, in any mode, has a GLIDE setting: a slew on its output that
slows either rising or falling changes, timed to the step so it always
settles before the next one.

![Holding T2 shows GLIDE; RISE 60 % slews rising steps](../screens/glide-rise.png)

## Using it

| Control | Simulator | Action |
|---|---|---|
| hold T1–T8 (+ F1) + turn | hold Q–I (+ F1) + wheel | that channel's GLIDE, 5 % a detent (SHIFT: 1 %) |

GLIDE is F1 of the [channel strip](channel-strip.md): holding a T button
shows the strip in the parameter row, GLIDE chosen unless you picked POLAR
(F2) or LEVEL (F3) last.

- **CCW: RISE**, −1…−100 %: rising changes slew, falling ones stay instant.
- **CW: FALL**, +1…+100 %: falling changes slew, rising ones stay instant.
- 0: off.

The header shows "GLIDE RISE 60%" while GLIDE is set.

## Behaviour

- The glide time is |GLIDE| % of **one step**, the step length in clocks ×
  the clock period: RATE for TURING, DIV for SLEW in step
  mode, one clock for the LFO, RANDOM and SLEW's other modes. At 100 % a step's
  change takes the whole step; at any tempo it settles (to about 1 %)
  before the next.
- The slew is exponential, applied after the engine and before the DAC, so
  the scope, MIDI CCs and cross-mod CV sources see the glided voltage. MIDI
  notes take the target pitch.
- Without a clock on CLK IN, GLIDE times against the internal clock at TEMPO.
- GLIDE is saved with the patch and kept when the mode changes. It comes
  after POLAR and LEVEL ([channel-strip.md](channel-strip.md)).

Ideas: RISE on a TURING for a 303-style slide up only; FALL on an LFO square
for a sharp attack with a soft release.

## In the code

- `Channel::glide`, `applyGlide()`, `editGlide()` (`Engines.h`);
  `EngineDesc::stepClocks` gives each engine's step length in clocks.
- The header: `Screen::draw`. Doc state: `doc/modlab/screens/glide-rise.json`.
- Tests: GLIDE in `test_engines.cpp`.
