# SLEW mode

Status: **implemented** (`slewTick` in `src/apps/modlab/engines/Slew.h`).
Look-ahead for SLEW (gliding *before* the step so it lands on time) is not
built yet; see Plans. RANDOM already lands on time ([random.md](random.md)).

Glides toward a source voltage: one of the CV inputs, or another channel's
output. The glide time is **clock-synced**: GLIDE × the clock period. So a
glide set to 1:1 always takes one clock, at any tempo.

![CH3 SLEW follows CH2's Turing melody: portamento](../screens/slew-portamento.png)

*CH3 follows CH2's Turing melody with TRACK, EXP, 1:1: portamento. The
forecast is flat because it assumes the source stays where it is.*

## Parameters

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | SOURCE | IN1–IN4, CH1–CH8 | IN1 | what to follow: CV1–CV4 IN, or a channel's output |
| F2 | GLIDE | OFF, /16, /8, /4, /3, /2, 1:1, x2, x3, x4, x8 | 1:1 | glide time = clock period × this (/2 = half a clock, x4 = four clocks) |
| F3 | CURVE | LIN, EXP | LIN | linear, or analog-style exponential |
| F4 | MODE | STEP, TRACK | STEP | sample on the clock, or follow continuously |
| F5 | DIV | /1–/16 | /1 | STEP: a new target every DIV clocks |

Without a clock on CLK IN, the clock is the internal one at TEMPO (16ths;
120 BPM = 0.125 s, [../features/tempo.md](../features/tempo.md)).

## How it works

**STEP** (clocked): every DIV clocks the source is sampled, and the output
glides from where it is to that value.

- LIN takes **exactly** the glide time, however big the jump.
- EXP moves fast first and slows down, like an RC circuit; it is within 1 %
  of the target after the glide time.
- GLIDE OFF: the output jumps. That is a **clocked sample & hold** of any CV.
- Changes of the source between steps are ignored.

**TRACK** (continuous): the output follows the source all the time, a classic
slew limiter. DIV is not used.

- LIN moves at most **1 V per glide time**. One octave (1 V) takes the glide
  time, two octaves twice as long: constant-rate portamento.
- EXP is a lag: within 1 % of a jump after the glide time.
- GLIDE OFF: the output equals the source.

**Gate:** high while the output is still moving towards its target, low once
it's there. In STEP mode with LIN, that is exactly the glide time after each
step.

**Sources:** CV1–CV4 IN are read every millisecond, as volts (−5 to +5 V). A
channel source (CH1–CH8) is that channel's CV output, including its GLIDE, as
of the previous millisecond. A channel that follows itself just holds.

## MIDI out

- **CC** (the default): a CC following the output (like the LFO), on the channel's MIDI page.
- **NOTE** (F1 on the MIDI page; THRESH on F5, 0.0 V by default): a note
  while the output is above THRESH. In STEP mode each step above starts a new
  note; in TRACK mode, one note per crossing.

## Clock and reset

STEP counts clocks for DIV (CLK IN, or the internal clock at TEMPO). RST IN
restarts the count, so the next clock is a step. TRACK ignores clock and reset.

## Patch ideas

- **Portamento for a Turing melody:** CH2 TURING, CH3 SLEW with SOURCE CH2,
  TRACK, LIN, GLIDE /4. Patch CV3 to the VCO instead of CV2.
- **Clocked S&H:** SOURCE IN1, GLIDE OFF, STEP. Samples any CV on the clock.
- **Sampled and smoothed LFO:** SOURCE CH1 (an LFO), STEP, LIN, 1:1, /2. A
  stepped copy of the wave whose corners are ramps.
- **Acid-style slides from an external sequencer:** pitch into CV1 IN,
  SOURCE IN1, TRACK, EXP, GLIDE /4.

![CH3 SLEW samples CH1's LFO every 2 clocks and glides there in one clock](../screens/slew-sampled-lfo.png)

*STEP, LIN, 1:1, /2 on CH1's LFO: every second clock a new sample, reached in one clock.*

## In the code

- `src/apps/modlab/engines/Slew.h`: params, state (`SlewState`, its
  `slewStateFields`), `slewTick`, formatting. The GLIDE ratios: `slewGlides`.
- Sources come in `TickIn::sources` (`EngineCommon.h`): CV1–CV4 IN, then the
  channels' outputs of the previous tick ([../features/cv-inputs.md](../features/cv-inputs.md)).
- The engine table row: `Engines.h` (`EngineType::Slew`; step length = DIV
  in STEP mode, 1 clock in TRACK, for GLIDE).
- Tests (`test_engines.cpp`): STEP lands in exactly GLIDE × period, OFF is a
  sample & hold, DIV, CH sources; TRACK's LIN rate and EXP settling.
- Doc states: `doc/modlab/screens/slew-*.json`, `cv-in-slew.json`.

## Plans

- **Look-ahead** for channel sources: LFO and TURING are predictable, so the
  glide could start early and land on the step, as RANDOM does. Design:
  [../lookahead-slew.md](../lookahead-slew.md).
- CV inputs: predict from one loop ago (assume the input loops).
- Glides longer than a step: aim at the far value, or pass through every value
  ([../lookahead-slew.md](../lookahead-slew.md) §6).
- DIR (rise or fall only), per-step glide times on S1–S16.
