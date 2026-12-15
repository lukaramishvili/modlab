# LFO mode

Status: **implemented** (`lfoTick` in `src/apps/modlab/engines/Lfo.h`).

A free-running low-frequency oscillator with 6 shapes, a bipolar output and a
gate. Not synced to the clock yet (see Plans).

![CH1 LFO at its defaults: 0.36 Hz sine, 5 V depth](../screens/lfo-default.png)

*The default patch. Past on the left, now at the stripe, the expected path
dotted on the right. RATE (F2) is selected.*

## Parameters

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | SHAPE | SINE, TRI, SAW+, SAW-, SQUARE, S&H | SINE | waveform |
| F2 | RATE | 0.01–20 Hz (128 exponential steps) | 0.36 Hz | speed |
| F3 | DEPTH | 0.0–5.0 V | 5.0 V | peak amplitude; the wave swings ±DEPTH around OFFSET |
| F4 | OFFSET | −5.0 to +5.0 V | 0.0 V | centre voltage |
| F5 | WIDTH | 5–95 % | 50 % | skew and pulse width (see below) |

RATE is exponential: `Hz = 0.01 × 2000^(step / 127)`. Some reference points:

| Step | 0 | 30 | 60 (default) | 90 | 127 |
|---|---|---|---|---|---|
| Rate | 0.01 Hz (100 s) | 0.06 Hz | 0.36 Hz | 2.2 Hz | 20 Hz |

Use SHIFT + turn to move 10 steps at a time.

## Shapes

Phase runs from 0 to 1 per cycle. All shapes are bipolar (−1…+1) before DEPTH and OFFSET.

| Shape | At phase 0 | Behaviour | Uses WIDTH? |
|---|---|---|---|
| SINE | 0, rising | sine | no |
| TRI | bottom | rises until phase = WIDTH, then falls. 50 % = symmetric; low = fast rise and slow fall; high = slow rise and fast fall | yes |
| SAW+ | bottom | rising ramp, then drops | no |
| SAW- | top | falling ramp, then jumps up | no |
| SQUARE | high | high while phase < WIDTH (pulse width) | yes |
| S&H | — | new random level once per cycle, held. A free-running random stepper | no |

![LFO S&H at 2.2 Hz: a new random level each cycle](../screens/lfo-sample-hold.png)

*S&H: the forecast stays flat, because it can't know the next random level.*

## Output and gate

- **CV:** `OFFSET + DEPTH × wave`, clipped to ±5 V. Clipping is real: OFFSET
  +3 V with DEPTH 5 V flattens the tops at +5 V, which can be used on purpose
  (a trapezoid from a sine or triangle).
- **Gate:** high while phase < WIDTH, for **every** shape. It's a square in
  sync with the wave, so the LFO doubles as a slow clock or rhythmic gate. For
  SINE at WIDTH 50 %, the gate is high during the positive half of the wave.

## MIDI out

- **CC** (the default): a CC following the output: −5 V → 0, 0 V → 64,
  +5 V → 127. By default CC 1 (mod wheel) on MIDI channel *n*; the CC number,
  MIDI channel or OFF are set on the MIDI page (SHIFT + T4, see
  [../features/midi-page.md](../features/midi-page.md)). Sent only when the
  value changes, at most every 20 ms (50 per second).
- **NOTE** (F1 on the MIDI page), THRESH GATE (the default): a note per gate. It starts when the gate
  rises, at the start of each cycle, with the pitch of the CV at that moment
  (1 V/oct, 0 V = C4, to the nearest semitone), and ends when the gate falls,
  so **WIDTH is the note length** (a share of the cycle).
  - With a periodic shape, the CV at the start of the cycle is the same
    every time, so it's the same note (set by OFFSET). **S&H** gives a new
    random pitch every cycle. Cross-modulating OFFSET or DEPTH from another
    channel moves the pitch.
  - THRESH a voltage instead: a note while the CV is above it, one per
    crossing (e.g. the top of a sine).
  - The velocity is VEL, or from a source (SHIFT + F4,
    [../features/midi-velocity-source.md](../features/midi-velocity-source.md)).

![CH1 LFO, S&H, playing notes; velocity from CH2](../screens/midi-lfo-notes-screen.png)

## Clock and reset

- Ignores CLK IN (free-running).
- RST IN sets the phase to 0, restarting the wave at the "phase 0" point in the table.

## Patch ideas

- **Classic wobble:** SINE, 2 Hz, DEPTH 1 V into a filter cutoff.
- **Unipolar envelope-ish sweep:** TRI, WIDTH 10 % (fast rise, slow fall), DEPTH 2.5 V, OFFSET +2.5 V for a 0–5 V shape.
- **Slow random:** S&H at 0.1 Hz into a wavefolder or reverb mix.
- **Rhythmic gate:** use the gate output at 4 Hz with WIDTH 20 % to fire an envelope.
- **Two related LFOs:** CH1 SINE, CH3 TRI at a different rate, then reset both together with RST IN.

## Limitations and notes

- Computed every 1 ms: at 20 Hz that is 50 points per cycle, so the fastest
  rates are slightly stepped (fine for modulation, not audio).
- Not tempo-synced. RATE is in Hz.
- S&H draws from the shared random generator, so its sequence is not repeatable.

## Plans

- **Tempo sync:** RATE as a clock ratio (for example 1/4, 1 bar, 4 bars).
- **Look-ahead slew:** the LFO is fully predictable, so a glide can land on the
  beat. See [../lookahead-slew.md](../lookahead-slew.md).
- **Cross-modulation:** RATE, DEPTH and the other parameters as modulation targets.
