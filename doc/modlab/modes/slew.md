# SLEW mode (planned)

Status: **planned, not implemented.** This page records the current proposal.
The deeper design for predictive ("time travel") glides is in
[../lookahead-slew.md](../lookahead-slew.md). Points still undecided are marked **OPEN**.

## Idea

A separate mode that glides toward a source value with a **clock-synced
glide time** (glide = slew; time-based, so every glide takes the set time
whatever the jump). Its sources are the CV inputs or a built-in random
generator. With look-ahead it can land each glide **on the step** instead of
arriving late.

## Proposed parameters (v1)

| Key | Name | Range | Meaning |
|---|---|---|---|
| F1 | SOURCE | CV1–CV4, RAND | what to follow |
| F2 | GLIDE | OFF, ×8, ×4, ×3, ×2, 1:1, ÷2, ÷3, ÷4, ÷8, ÷16 | glide time = clock period × ratio; OFF = jump (clocked sample & hold) |
| F3 | CURVE | LIN, EXP | linear = constant-time ramp; exponential = analog-style |
| F4 | RANGE | 0.1–5.0 V | RAND only: span of the random values |
| F5 | DIV | /1–/16 | a new value every *n* clocks |

## Behaviour

- **Each step** (a clock after DIV), the mode takes a new target. With a CV
  source it samples the input; with RAND it takes the next value from a
  queue generated **in advance**.
- **RAND:** the next value is already known, so the glide starts early and
  **arrives exactly on the next step**.
- **CV inputs:** the next value is unknown, so v1 glides from the step start
  (arriving late by the glide time). Look-ahead assumes the input loops and
  predicts from one loop ago.
- **GLIDE** is read whenever a glide is planned, so turning it live changes upcoming glides.
- **Gate (proposal):** high while gliding, low once the target is reached.

## Use cases

- **Synced wander:** RAND, 1:1, into a filter. Always moving, reaching each value on the beat.
- **Acid-style slides from an external sequencer:** CV1 = pitch, GLIDE ×8, for tempo-relative portamento.
- **Bar-length drift:** RAND, ÷8, small RANGE, into panning or reverb mix.
- **Clocked S&H:** CV1 with GLIDE OFF samples any CV on the clock.

## OPEN

- Glides longer than a step: aim at the far value, or pass through every value? ([../lookahead-slew.md](../lookahead-slew.md) §6)
- Whether internal channels (LFO, TURING) become sources too. They are fully
  predictable, so they are the best look-ahead sources.
- Later options considered: TRACK mode (continuous slew limiter), DIR (rise or
  fall only), per-step glide times on S1–S16.
