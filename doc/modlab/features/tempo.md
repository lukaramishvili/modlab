# Tempo

TEMPO sets the internal clock, the clock every clocked mode (TURING, RANDOM,
SLEW in STEP mode) and GLIDE use when nothing is patched into CLK IN. It
runs 16th notes: 4 pulses a beat, so 120 BPM (the default) is 8 Hz. The
controls are the sequencer firmware's.

![Hold TEMPO + turn: 98.5 BPM](../screens/tempo.png)

## Using it

| Control | Simulator | Action |
|---|---|---|
| hold TEMPO + turn | hold 2 + wheel | ±1 BPM a detent |
| hold TEMPO, push the encoder in + turn | hold 2, hold Space + wheel | ±0.1 BPM a detent |
| … + SHIFT | … + Left Shift | ×10 (±10 BPM, or ±1 BPM pushed in) |

While TEMPO is held the header shows "TEMPO 120.0 BPM", on the main view
and on the MIDI page. "CLK IN" next to it means a clock is arriving on CLK
IN, which is followed instead.

## Behaviour

- **Range:** 1.0–1000.0 BPM, in steps of 0.1 BPM, as on the sequencer.
- **Exact on average:** the engine runs every 1 ms, so each pulse lands on a
  whole millisecond. The fraction carries over, so the average is exact:
  133.3 BPM gives 533 pulses a minute (pulses 112 or 113 ms apart).
- **Takes effect at once:** a tempo raised past the time since the last pulse
  gives a pulse now; the next one follows at the new period.
- **CLK IN wins:** while clocks arrive on CLK IN (until 2 s after the last
  one), the internal clock isn't used, and TEMPO changes nothing audible.
- **Saved** with the patch on the SD card, and in snapshots as
  `"tempo": 120.0`.
- **Encoder pushed in for fine steps, TEMPO let go first:** turning does
  nothing until the encoder is released (it doesn't change the mode, which
  the pushed encoder does otherwise).
- **The simulator's clock (F10)** is a clock on CLK IN at a fixed 120 BPM ×
  16 pulses a beat (32 Hz). It's the inherited simulator's, so TEMPO doesn't
  change it.

Not here yet, from the sequencer's tempo page: tap tempo (PLAY while TEMPO
is held) and nudge (PREV / NEXT).

## In the code

- `DefaultTempo`, `MinTempo`, `MaxTempo`, `internalClockPeriodMs()`
  (`Snapshot.h`); `ModuleSnapshot::tempo`, `runSnapshot()` uses it.
- `SharedState::tempo` (tenths of a BPM, the UI writes, the engine reads);
  the fractional internal clock: `EngineTask::update` (`ModLabCore.h`).
- Controls: `UiTask::encoderEvent` (`KeyTempo`); the header: `Screen::draw`,
  `drawTempo`, `drawMidiPage`.
- Saving: `patchKey(…, tempo)` (`Storage.h`), `saveTempo` / `loadTempo`
  (`ModLabStorage.h`); JSON `"tempo"` and `ui.tempoHeld` (`SnapshotJson.h`).
- Tests (`test_engines.cpp`): the period, 533 pulses a minute at 133.3 BPM,
  steps at 60/90/120 BPM, JSON, the save key. Doc state:
  `doc/modlab/screens/tempo.json`.
