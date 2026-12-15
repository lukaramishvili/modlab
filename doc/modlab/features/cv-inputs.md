# CV inputs (CV1–CV4 IN)

The four CV input jacks are read every millisecond, as volts. They don't
do anything by themselves: a **source** uses them. SLEW can follow one,
any parameter can be modulated by one, and a MIDI note's velocity can
come from one.

![CV1 IN at +1.5 V: CH1 SLEW ramps up to it](../screens/cv-in-slew.png)

*CV1 IN at +1.5 V, CH1 SLEW with SOURCE IN1, TRACK, LIN: the output ramps
from −3.5 V towards the input at 1 V per clock; the dotted forecast shows the
rest of the ramp.*

## Using it

| Control | Simulator | Action |
|---|---|---|
| patch CV1–CV4 IN | drag the CV1 IN–CV4 IN knobs below the panel (−5 to +5 V) | the input voltage |
| SLEW, F1 SOURCE | F1, wheel | IN1–IN4: follow a CV input ([slew.md](../modes/slew.md)) |
| SHIFT + F1–F5, then the CV IN 1–4 tiles | Left Shift + F1–F5, wheel, click | modulate a parameter by a CV input, tag "I1"–"I4" ([cross-modulation.md](cross-modulation.md)) |
| MIDI page: SHIFT + F4, then a CV IN tile | Left Shift + F4 | a note's velocity from a CV input ([midi-velocity-source.md](midi-velocity-source.md)) |

## Behaviour

- **Range:** −5 V to +5 V, read as the sequencer firmware reads them:
  `volts = 5 − adc / 6553.5` (the ADC is 12 bits, left-aligned, and
  inverted by the input stage). Nothing is calibrated per input yet.
- **Timing:** read once a millisecond, before the channels tick. SLEW and
  cross-modulation use that value for the tick. A velocity source reads it
  when the note plays.
- **The scope forecast** assumes the inputs stay where they are now. It is
  exact for a steady input, and catches up when the input moves.
- **Unpatched:** the simulator starts at 0 V. On the module, an open input
  reads whatever the input stage gives (about 0 V).
- **Snapshots** store the inputs as `"cvIn": [v1, v2, v3, v4]`. A doc state
  holds them constant through `"run"`.

## In the code

- Read: `EngineTask::tick` (`ModLabCore.h`): `Adc::channel(i)` into the
  sources array, published as `SharedState::sources` for the screen.
- Engines get them in `TickIn::sources` (`EngineCommon.h`): `NumSources` =
  the 4 inputs, then CH1–CH8's outputs of the previous tick (`SourceCh0`).
- Cross-modulation and velocity: `ModSources::cvIn`, `cvInSource()`
  (`Modulation.h`).
- Drivers: `Adc` is built in `ModLab.cpp` (hardware, `adc.init()`) and in
  `ModLabSim.cpp` (the simulator's knobs).
- Tests: SLEW following IN1 and the velocity source from CV IN 1
  (`test_engines.cpp`, `test_midi.cpp`). Doc state:
  `doc/modlab/screens/cv-in-slew.json`.

## Limits and plans

- Not yet tried on the real module: the input polarity and scale come from
  the sequencer's `CvInput.cpp` and are untested here.
- No per-input calibration or smoothing. An input attenuator / offset per
  source is a plan.
- SLEW could predict a CV input from one loop ago
  ([../lookahead-slew.md](../lookahead-slew.md)).
