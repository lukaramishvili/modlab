# Play / pause

The PLAY button stops and continues the whole module, and SHIFT + PLAY
restarts every channel from its start.

![Paused](../screens/paused.png)

## Using it

| Control | Simulator | Action |
|---|---|---|
| PLAY | 1 | pause / continue |
| SHIFT + PLAY | Left Shift + 1 | playback back to step 1, every channel |

The PLAY LED is **green while running** and **red while paused**.

## Behaviour

While paused:

- no channel advances: LFOs stop, TURING, RANDOM and SLEW take no steps;
- every **CV holds** where it was, so a pitch or filter stays put;
- every **gate goes low**, and held **MIDI notes end** (note-offs are sent),
  so nothing drones;
- **clock pulses are ignored**, so nothing jumps ahead on resume; the
  internal clock starts a fresh period on resume;
- the header shows **PAUSED** with a pause sign, the scopes stand still, and
  the forecast is flat at the held voltage;
- editing works as usual: parameters, modes, steps on / off, routing; their
  effect on the outputs shows once the module runs again;
- RST IN and SHIFT + PLAY still reset the channels.

PLAY again continues every channel from where it stopped (an LFO from the
same phase, a TURING from the same step).

**SHIFT + PLAY** puts every channel back to its start (LFO phase, step 1, clock
divider) and ends held notes; it doesn't change play / pause:

- running: step 1 plays at once, and the internal clock starts over with it
  (with an external clock: on its next pulse);
- paused: it stays paused, the playhead waits on step 1, and PLAY starts
  there at once.

A TURING loop starts over too: its register turns back to where the loop
begins, so a locked loop repeats the same melody after every restart. RST IN
does the same, but while running step 1 waits for the next clock, internal or
external.

**After power-on the module is always stopped, on step 1**, with the patch from
the SD card loaded: gates low, CVs at the voltages saved with it. PLAY starts
it. Neither the play state nor the position is restored.

## In the code

- `SharedState::running` (`ModLabCore.h`): written by the UI, read by the
  engine task. Paused, `EngineTask::update()` drops the clocks, lowers the
  gates, releases MIDI notes once, and returns before ticking the channels.
- `SharedState::restartRequests`: SHIFT + PLAY presses, handled like RST IN.
- `EngineTask::_fromStart`: on step 1 and not played yet, so the first
  running tick makes a clock pulse (internal clock).
- The CVs are written to the DAC while stopped too: after power-on nothing
  else sets them.
- `panelLeds()` (`Screen.h`): the PLAY LED. The header and the flat forecast:
  `Screen::draw`, `UiSnapshot::paused`.
- Doc state: `doc/modlab/screens/paused.json` (`"ui": { "paused": true }`).
