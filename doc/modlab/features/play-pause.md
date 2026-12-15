# Play / pause

The PLAY button stops and continues the whole module, and SHIFT + PLAY
restarts every channel from its start.

![Paused](../screens/paused.png)

## Using it

| Control | Simulator | Action |
|---|---|---|
| PLAY | 1 | pause / continue |
| SHIFT + PLAY | Left Shift + 1 | restart every channel (like a pulse on RST IN) |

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

SHIFT + PLAY resets every channel (phase, step, clock divider) and ends held
notes; it doesn't change play / pause.

The module **always starts running** after power-on: the play state isn't
saved.

## In the code

- `SharedState::running` (`ModLabCore.h`): written by the UI, read by the
  engine task. Paused, `EngineTask::update()` drops the clocks, lowers the
  gates, releases MIDI notes once, and returns before ticking the channels.
- `SharedState::restartRequests`: SHIFT + PLAY presses, handled like RST IN.
- `panelLeds()` (`Screen.h`): the PLAY LED. The header and the flat forecast:
  `Screen::draw`, `UiSnapshot::paused`.
- Doc state: `doc/modlab/screens/paused.json` (`"ui": { "paused": true }`).
