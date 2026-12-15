# RANDOM mode

Status: **implemented** (`randomTick` in `src/apps/modlab/engines/Random.h`).

A clocked random voltage that **arrives exactly on the step**, with a gate
that is high while the voltage is above a threshold. Its values are
rolled in advance, so when a glide starts, the engine already knows where
it's going and when the next step is due. So the glide starts early and lands
on the step, instead of starting at the step and arriving late. That is the
"time travel" glide from [../lookahead-slew.md](../lookahead-slew.md).

![CH4 RANDOM: smooth random that reaches each new value exactly on the step](../screens/random-smooth.png)

*GLIDE 100 %, SMOOTH: always moving, reaching each new value on the
step. The dotted forecast is exact for the queued values, then holds.*

## Parameters

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | THRESH | −5.0…+5.0 V | +0.0 V | the gate is high while the output is above it |
| F2 | GLIDE | 0–100 % | 50 % | share of the step spent gliding into the next value |
| F3 | CURVE | LIN, SMOOTH | SMOOTH | the glide's shape: straight, or easing in and out |
| F4 | RANGE | 0.1–5.0 V | 5.0 V | the values span −RANGE…+RANGE |
| F5 | GATES | RETRIG, TIE | RETRIG | a step that stays above THRESH: a new gate (a 2 ms gap) or the same one held |

**Unipolar** (0 V…RANGE) and **output scaling** are on the
[channel strip](../features/channel-strip.md), which every channel has: hold
the channel's T button, F2 = POLAR (UNI), F3 = LEVEL, turn to change.

*Before December 2026, F1 was DIV and F5 POLAR; old saves load with those
numbers read as THRESH and GATES. DIV is gone: a new value comes on every
clock, so the rate is TEMPO or CLK IN (plans below).*

## How it works

Each step (every clock):

1. The output **is** the step's value, at once. The value was chosen in
   advance (below), so this is where the previous glide was heading.
2. It holds it for (100 % − GLIDE) of the step.
3. It glides for the rest of the step towards the **next** value, reaching it
   exactly when the next step is due.

| GLIDE | Result |
|---|---|
| 0 % | stepped random: a sample & hold of noise on the clock |
| 30–70 % | holds, then a glide that lands on the beat |
| 100 % | always moving: smooth random, passing through each value on the step |

The step length is the clock period: measured on CLK IN, or the
internal clock's at TEMPO (0.125 s at 120 BPM).

- **Clock early** (the tempo went up): the step still takes its value at
  once. The real step wins over the prediction, so a glide may be cut short
  by a small jump.
- **Clock late:** the glide arrives on time and waits at the value.

**Look-ahead:** the engine keeps a queue of the next 4 values, generated
in advance. The live engine takes values from its front and rolls a new
one onto its end. The scope forecast reads the same queue, so its dotted path
is exact for the queued steps (the next 3 full steps at least) and then holds.

**Gate:** high while the output is above THRESH, compared at the jack
(after the channel strip's POLAR and LEVEL). It goes low 0.05 V below
THRESH, so a value sitting on the line doesn't chatter. So the gate fires
only on the higher values, not on every clock: THRESH +0.0 V with BI gates
about half the steps; higher THRESH, fewer and rarer gates.

- **RETRIG:** each new step that is still above THRESH restarts the gate
  (2 ms low, then high again), so an envelope fires on every high step.
- **TIE:** steps above THRESH in a row make one long gate, low only when a
  value falls below.

With GLIDE the gate follows the glide: it rises when the glide crosses
THRESH, not on the step.

![CH4 RANDOM: holds, then a short LIN glide lands on each step](../screens/random-stepped.png)

*GLIDE 30 %, LIN, 0–5 V (POLAR UNI on the strip), THRESH +2.5 V: each value is held, then a short glide lands on the next step; GATE4 is high on the upper values.*

## MIDI out

- **CC** (the default): a CC following the output (like the LFO), on the channel's MIDI page.
- **NOTE** (F1 on the MIDI page): MIDI THRESH (F5) is **GATE** by default,
  so the notes follow RANDOM's own gate: a note while the gate is high, at
  the value's pitch, a new note on each RETRIG, one held note with TIE.
  Set MIDI THRESH to a voltage instead for a separate threshold for the
  notes: a note on each step above it, again on every step.
  ![F5 THRESH: notes on steps above +1.0 V](../screens/midi-threshold-screen.png)

## Clock and reset

A step on every clock: CLK IN, or the internal clock at TEMPO
([../features/tempo.md](../features/tempo.md)). RST IN restarts the glide
timing.

## Patch ideas

- **Synced wander:** GLIDE 100 %, SMOOTH into a filter cutoff. Always
  moving, reaching each value on the beat.
- **Random rhythm:** GLIDE 0, THRESH +2.0 V, RETRIG: GATE out fires on
  about a third of the steps, at random; patch it to an envelope, the CV to
  its decay.
- **Long random notes:** THRESH 0, TIE, MIDI NOTE: held notes that last as
  long as the values stay high.

## In the code

- `src/apps/modlab/engines/Random.h`: params, state (`RandomState` with the
  queue `next[4]`, the gate and RETRIG gap, its `randomStateFields`),
  `randomTick`, `randomStep`, `randomSwing` (for POLAR), formatting.
- The gate compares `out.cv × in.outScale + in.outOffset`: the channel
  strip's output stage, so THRESH is in jack volts.
- The queue is filled from the channel's seed at `randomInit`; each step
  rolls one new value from the engine task's RNG. A forecast (no RNG) holds
  the last queued value, so the scope's dotted path is exact for the queued steps.
- Tests (`test_engines.cpp`): every step lands on its queued value, no jumps
  at GLIDE 100 %, the forecast exact for 3+ steps, GLIDE 0 stepped, BI range,
  the gate above THRESH with RETRIG gaps / TIE, THRESH in jack volts under
  UNI. `test_midi.cpp`: notes from the gate (THRESH GATE), RETRIG and TIE.
- Doc states: `doc/modlab/screens/random-*.json`.

## Plans

- A quantizer (SCALE, like TURING) for random melodies with on-time glides.
- A rate (DIV, or fractional like TURING's RATE) if one value per clock is
  too fast; it would need a free F slot, or a second page.
- Probability: skip a step, keeping the current value.
