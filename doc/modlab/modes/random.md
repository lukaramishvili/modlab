# RANDOM mode

Status: **implemented** (`randomTick` in `src/apps/modlab/engines/Random.h`).

A clocked random voltage that **arrives exactly on the step**. Its values are
rolled in advance, so when a glide starts, the engine already knows where
it's going and when the next step is due. So the glide starts early and lands
on the step, instead of starting at the step and arriving late. That is the
"time travel" glide from [../lookahead-slew.md](../lookahead-slew.md).

![CH4 RANDOM: smooth random that reaches each new value exactly on the step](../screens/random-smooth.png)

*GLIDE 100 %, SMOOTH, /2: always moving, reaching each new value on the
step. The dotted forecast is exact for the queued values, then holds.*

## Parameters

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | DIV | /1–/16 | /1 | a new value every DIV clocks |
| F2 | GLIDE | 0–100 % | 50 % | share of the step spent gliding into the next value |
| F3 | CURVE | LIN, SMOOTH | SMOOTH | the glide's shape: straight, or easing in and out |
| F4 | RANGE | 0.1–5.0 V | 5.0 V | span of the values |
| F5 | POLAR | UNI, BI | BI | UNI: 0 V to RANGE; BI: −RANGE to +RANGE |

## How it works

Each step (every DIV clocks):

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

The step length is DIV × the clock period: measured on CLK IN, or the
internal clock's at TEMPO (0.125 s at 120 BPM).

- **Clock early** (the tempo went up): the step still takes its value at
  once. The real step wins over the prediction, so a glide may be cut short
  by a small jump.
- **Clock late:** the glide arrives on time and waits at the value.

**Look-ahead:** the engine keeps a queue of the next 4 values, generated
in advance. The live engine takes values from its front and rolls a new
one onto its end. The scope forecast reads the same queue, so its dotted path
is exact for the queued steps (the next 3 full steps at least) and then holds.

**Gate:** a 10 ms trigger on each step.

![CH4 RANDOM: holds, then a short LIN glide lands on each step](../screens/random-stepped.png)

*GLIDE 30 %, LIN, /2, 0–5 V UNI: each value is held, then a short glide lands on the next step.*

## MIDI out

- **CC** (the default): a CC following the output (like the LFO), on the channel's MIDI page.
- **NOTE** (F1 on the MIDI page; THRESH on F5, 0.0 V by default): a note on
  each step whose value is above THRESH, at that value's pitch; it ends when
  a step lands below. With GLIDE, the note starts when the glide crosses
  THRESH (and again on the next step if still above).
  ![F5 THRESH: notes on steps above +1.0 V](../screens/midi-threshold-screen.png)

## Clock and reset

Steps come on CLK IN, or the internal clock at TEMPO ([../features/tempo.md](../features/tempo.md)). RST IN restarts the DIV
count, so the next clock is a step.

## Patch ideas

- **Synced wander:** GLIDE 100 %, SMOOTH, /4 into a filter cutoff. Always
  moving, reaching each value on the beat.
- **Bar-length drift:** /16, GLIDE 100 %, RANGE 1.0 V, BI into panning or a
  reverb mix.
- **Random gate pattern partner:** GATE out triggers on every step; patch it to
  an envelope and the CV to its decay.

## In the code

- `src/apps/modlab/engines/Random.h`: params, state (`RandomState` with the
  queue `next[4]`, its `randomStateFields`), `randomTick`, `randomStep`,
  formatting.
- The queue is filled from the channel's seed at `randomInit`; each step
  rolls one new value from the engine task's RNG. A forecast (no RNG) holds
  the last queued value, so the scope's dotted path is exact for the queued steps.
- Tests (`test_engines.cpp`): every step lands on its queued value, no jumps
  at GLIDE 100 %, the forecast exact for 3+ steps, GLIDE 0 stepped, BI range.
- Doc states: `doc/modlab/screens/random-*.json`.

## Plans

- A quantizer (SCALE, like TURING) for random melodies with on-time glides.
- Fractional DIV (steps between clocks, like TURING's RATE).
- Probability: skip a step, keeping the current value.
