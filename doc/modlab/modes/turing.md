# TURING mode

Status: **implemented** (`turingStep` in `src/apps/modlab/engines/Turing.h`).

A clocked shift-register sequencer in the spirit of the Music Thing Modular
Turing Machine. It plays a loop of random values that you can lock, let
mutate slowly, or let run fully random. The output is quantized to a scale
and has a matching gate pattern.

![CH2 TURING at its defaults on the internal 8 Hz clock](../screens/turing-default.png)

*Default parameters on the internal 8 Hz clock. The forecast (dotted) assumes
no bit flips, so it shows the loop as it would repeat.*

## Parameters

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | FLIP | LOCK (0 %) – 100 % | 10 % | chance per step that the recycled bit is flipped |
| F2 | LENGTH | 2–16 steps | 8 | loop length |
| F3 | RANGE | 0.1–5.0 V | 5.0 V | output span: 0 V to RANGE (1 V = 1 octave) |
| F4 | SCALE | OFF, CHROM, MAJOR, MINOR, PENT, MPENT | MPENT | quantizer |
| F5 | RATE | 1/4, 1/3, 1/2, 2/3, 3/4, 1/1, 6/4, 2/1, 3/1, 4/1, 6/1, 8/1, 12/1, 16/1 | 1/1 | step length in clocks: 1/1 = a step on every clock, 2/1 = every 2nd clock, 1/2 = two steps per clock, 6/4 = one and a half clocks |

**Step edits:** the S1–S16 LEDs show which steps of the loop fire their gate
(green). **Tap** S*n* to turn step *n* on or off, and **hold S*n* + F4 +
turn** to give it a note of its own (starting from the previous step's
note). **Only that step changes**: the edits sit on top of the machine and
stay until you clear them (hold S*n* + F5). SHIFT + tap writes the gate into
the machine instead, the classic way, which also moves the next 7 notes.
See [../features/steps-on-off.md](../features/steps-on-off.md).

Per-step **levels** (0–100 %, in 5 % steps, default 100 %): hold S1–S16,
press F2 and turn. The screen shows bars for the loop while a step is held:
filled = on, outline = off.

## How it works

The engine keeps a 16-bit shift register, filled with random bits when the
mode is selected. On each step (every RATE clocks):

1. Take the bit at position LENGTH−1, the one about to fall off the loop.
2. With probability FLIP %, invert it.
3. Shift the register left and put that bit in at the bottom.
4. Advance the step counter (0…LENGTH−1).
5. **Value** = the lowest 8 bits as a number from 0 to 1, × the current step's level, × RANGE.
6. **Quantize** to SCALE (1 V/oct, 0 V = C), or not at all if SCALE is OFF.
7. **Gate:** if the new bit is 1, fire a 10 ms trigger.

What FLIP does:

| FLIP | Result |
|---|---|
| LOCK (0 %) | the same LENGTH-step loop repeats forever |
| 1–20 % | the loop mutates slowly: mostly familiar, with occasional changes |
| 50 % | fully random, no loop |
| 100 % | every recycled bit flips: a loop of 2×LENGTH steps, its second half inverted |

## Scales

All scales are rooted on C (0 V). Each value goes to the nearest note in the scale.

| Name | Notes |
|---|---|
| OFF | not quantized (smooth voltages) |
| CHROM | all 12 semitones |
| MAJOR | C D E F G A B |
| MINOR | C D E♭ F G A♭ B♭ (natural minor) |
| PENT | C D E G A |
| MPENT | C E♭ F G B♭ |

Transpose with your VCO's tune or an offset; there is no root setting yet.

## Per-step levels

The level scales the value **before** quantizing. A step at 50 % plays from
the lower half of the range, so it's a "pitch ceiling" per step, not a
volume. At 0 % the step always outputs 0 V (C).

Levels belong to step *positions* 1–LENGTH of the loop, not to register
bits. A locked loop and its levels therefore line up and repeat together.

![Holding S5 shows the step levels of the loop](../screens/turing-step-levels.png)

*Hold S5, press F2 and turn the encoder to set step 5's level. The bars show the levels
of the 8 steps in the loop, the held one bright; steps that are off are
outlines. Above the buttons, green LEDs mark the steps that are on, red the
current step.*

LEDs while a TURING channel is selected: **green** = steps within LENGTH that
are on (fire their gate), **red** = the current step (yellow: current and on).

## Steps on / off

A Turing machine's gate is the register bit that shifts in at each step, so a
step is "on" when its bit is 1. The note is that bit and the 7 before it
(the low 8 bits), so flipping one bit, as FLIP does, changes one gate and
the next 7 notes, the farthest by up to half the RANGE.

That's why a **tap** is an edit on top of the machine: it forces the gate
you hear and leaves the register alone, so no other step changes. A
**note edit** (hold S + F4 + turn) works the same way. **SHIFT + tap**
writes the flipped bit into the register instead: the machine then owns it,
with the ripple, and FLIP may change it again. Edits are saved to the SD card
like any edit (5 s after the last one).

![S5 held with its own note: only step 5 changes](../screens/turing-step-edits-screen.png)

## MIDI out

- **Notes** on MIDI channel *n*, velocity 100, one at a time, by default. The
  MIDI page (SHIFT + T4, see [README](README.md)) sets the MIDI channel and
  velocity, or switches to a CC following the CV, or OFF.
- A step that fires the gate plays a note-on; the note lasts **until the next
  step** (not the 10 ms gate). A step that doesn't fire ends the previous note,
  so rests stay rests.
- Fractional RATEs step between clock pulses, and each step plays its own
  note. Until the clock period is known, the in-between steps arrive together
  on the next pulse: they play as **one** note (the last pitch), sent if any
  of them fired.
- Pitch: `60 + volts × 12`, 1 V/oct with 0 V = C4 (60). The default RANGE of
  5.0 V therefore spans five octaves above C4; lower RANGE for a narrower melody.

## Clock and reset

- Advances on CLK IN rising edges, one step every RATE clocks. With no clock
  for 2 s it uses the internal 8 Hz clock.
- RATE below 1/1, or 6/4, needs steps **between** clock pulses.
  They are placed at equal spacing using the measured clock period, and every
  clock pulse re-syncs them, so the pattern stays locked to the clock. While the
  period isn't known yet (the first pulse of a new clock), the in-between steps
  arrive together with the next pulse.
- RST IN resets the step counter and the rate counter. It does **not** rewind the
  register, so a locked loop continues from where it is, re-aligned with step 1.

## Known quirks

- After a reset, the first step played uses the level of **S2**, not S1. The
  counter advances before the value is computed. Fix when the engines are
  refactored (ARCHITECTURE.md §9.3).
- The gate is a fixed 10 ms trigger. There is no gate-length setting.
- Output is always 0 V to RANGE (unipolar). Use your VCO's tuning to shift it.

## Patch ideas

- **Evolving bassline:** FLIP 5 %, LENGTH 8, RANGE 1.0 V, MPENT into a VCO.
  The gate fires its envelope.
- **Locked hook:** find a loop you like, then turn FLIP to LOCK and it repeats exactly.
- **Accent pattern:** RANGE 5 V, SCALE OFF into a VCA or filter for rhythmic
  random levels. Set some step levels to 0 % for rests in the movement.
- **Half-time melody:** a second TURING channel at RATE 4/1 with a longer RANGE
  for a slow counter-line.
- **Random gate pattern:** use only the gate output. FLIP sets how stable the rhythm is.

## Plans

- **Look-ahead slew:** the register and pre-rolled random numbers make the
  Turing machine predictable, so glides can land on the step. See
  [../lookahead-slew.md](../lookahead-slew.md).
- **Cross-modulation:** for example an LFO modulating FLIP or RANGE.
- Possibly a ROOT/transpose setting, gate length, and bipolar output.
