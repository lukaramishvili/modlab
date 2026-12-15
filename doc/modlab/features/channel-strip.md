# Channel strip

Every channel, in any mode, has three settings of its own that sit after the
mode: **GLIDE**, **POLAR** and **LEVEL**. They stay when the mode changes.

![Hold T4 + F3: CH4's strip, LEVEL 60 %](../screens/channel-strip-screen.png)

## Using it

| Control | Simulator | Action |
|---|---|---|
| hold T1–T8 | hold Q–I | the parameter row shows that channel's strip (and selects the channel) |
| hold T + F1 / F2 / F3 | hold Q–I + F1 / F2 / F3 | choose GLIDE, POLAR or LEVEL |
| hold T + turn | hold Q–I + wheel | edit the chosen setting: GLIDE and LEVEL 5 % a detent |
| hold T + SHIFT + turn | hold Q–I + Left Shift + wheel | fine: 1 % a detent |

Let go of the T button and the mode's own parameters come back. The strip
remembers the setting you chose last (GLIDE at power-on).

| F | Setting | Range | Default | What it does |
|---|---|---|---|---|
| F1 | GLIDE | RISE 100 % … OFF … FALL 100 % | OFF | slew on rises (CCW) or falls (CW), timed to the step ([glide.md](glide.md)) |
| F2 | POLAR | BI, UNI | BI | BI: the mode's swing as it is. UNI: the swing moved above its centre |
| F3 | LEVEL | −100 … +100 % | 100 % | output scaling around 0 V; negative inverts |

## Behaviour

- **The order:** mode → POLAR → LEVEL → GLIDE → the jack. The scope, the
  voltage in the header, MIDI (CC and notes, THRESH) and the CH*n* C
  cross-mod source all see the result.
- **POLAR UNI** keeps the top of the swing and moves the bottom to the
  centre: an LFO with OFFSET +1 V and DEPTH 4 V (−3…+5 V) becomes +1…+5 V;
  RANDOM at RANGE 5 V (−5…+5 V) becomes 0…+5 V. It needs a swing the mode
  knows, so it works on **LFO** and **RANDOM**. TURING, SLEW, 303, 303 VEL
  and OFF show "-" and are unchanged: notes, SLEW's source and VEL's 0–5 V
  have no swing to move.
- **On pitch modes (TURING, 303)** LEVEL other than 100 % changes the
  intervals (50 % = half-size), so keep it at 100 % for 1 V/oct.
- **LEVEL** multiplies: 50 % halves the voltage, −100 % flips it. The jack
  is limited to ±5 V.
- RANDOM's own gate THRESH compares the voltage at the jack, after POLAR and
  LEVEL ([../modes/random.md](../modes/random.md)).
- Saved with the patch on the SD card, and in state JSON as
  `"glide"`, `"polar"` (`"BI"`/`"UNI"`), `"level"`.

## In the code

- `Channel::glide`, `polar`, `level`, `editStrip()`, `outputLine()` /
  `outputStage()` (`Engines.h`); `formatStrip()`, `StripField`, `stripNames`.
- Each engine's swing: `EngineDesc::swing` (nullptr = POLAR does nothing).
- The engine sees the output stage as `TickIn::outScale` / `outOffset`, so a
  threshold can compare jack volts.
- UI: `UiTask::buttonEvent` (hold T + F1–F3 sets `_stripField`),
  `encoderEvent` (`editStrip`). Screen: `Screen::drawStrip`.
- Tests: `STRIP` and the snapshot round trip in `test_engines.cpp`.
- Doc states: `doc/modlab/screens/channel-strip.json`, `glide-rise.json`.
