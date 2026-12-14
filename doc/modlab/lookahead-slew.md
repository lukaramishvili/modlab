# Look-ahead slew ("time travel" glide)

Status: **partly implemented.** RANDOM mode does the on-time arrival with a
pre-rolled queue (§3 "RAND", phase 2 of §9), see
[modes/random.md](modes/random.md). SLEW mode exists but is still reactive (phase 1).
The rest are design notes. Open questions are marked **OPEN**.

## 1. Terms

- **Slew = glide = portamento.** The output moves gradually from the old value to the new one.
- **Glide time = slew time:** how long that movement takes. In ModLab, glide
  time is **clock-synced**: `glide time = clock period × ratio`, where the ratio
  is one of `OFF, ×8, ×4, ×3, ×2, 1:1, ÷2, ÷3, ÷4, ÷8, ÷16`.
- **Time-based vs rate-based.** ModLab slew is *time-based*: every glide takes
  the set time, however big the jump. A classic analog slew limiter is
  *rate-based* (volts per second), so big jumps take longer. Time-based is what
  makes glides land on the clock.
- **Step:** the moment a new value takes effect. That can be a clock (after a
  divider), a pattern step, or a trigger.
- **Arrival:** the moment the glide reaches its target.

## 2. The core idea

A normal slew is **reactive**. It only learns the new value when the step
happens, then glides, so it always **arrives late** by the glide time:

```
step:        |-------- A --------|-------- B --------|
reactive:    A ..................A\\\\\\\\\\→ B (late)
```

ModLab's sources are mostly **predictable**, so the slew can be
**predictive**. It knows (or estimates) the upcoming value, starts gliding
*before* the step, and **arrives exactly on the step**:

```
step:        |-------- A --------|-------- B --------|
predictive:  A .........\\\\\\\\\\B (on time)
```

That is the "time travel". The output is in time with the clock, pattern or
trigger, not trailing it. It is the main point of this feature.

## 3. How each source is predicted

The general rule: **compute a best-effort prediction of the source's future
values. Whenever the real value becomes known, the real value wins.**

| Source | Prediction | Quality |
|---|---|---|
| **LFO** | Deterministic: value at time *t* ahead = waveform(phase + rate·t). The S&H shape uses pre-rolled random numbers (below). | exact, unless parameters change |
| **Turing machine** | Deterministic given the register **and** the random numbers it will use: simulate N steps ahead on a copy of the register, using pre-rolled random numbers. | exact, unless FLIP, LENGTH or other params change |
| **RAND** | Random values generated in advance into a queue; the live engine consumes the same queue. | exact |
| **CV input** | Unknown, but **assume it loops**: record the value at each step, and predict "the value one loop ago". With no history yet, fall back to reactive. | good for looped sequences, wrong for live or unlooped input |

**Pre-rolled randomness** is what makes randomness predictable: anything random
(Turing flips, S&H, RAND) draws from a queue of random numbers generated ahead
of time. The prediction reads ahead in the queue, and the live engine consumes
from its front, so both see the same numbers.

For a **continuous** source like an LFO, look-ahead also allows smoothing
**without delay**: a centred average over past *and* future values, which a
normal slew or filter can't do.

## 4. The prediction buffer ("grid")

Each slewed output keeps a small ring buffer of future steps:

```
k:          1        2        3   ...   H
time:      t1       t2       t3         tH     (from the measured clock period × divider)
value:     v1       v2       v3         vH     (predicted source values)
```

- The horizon **H** must cover the longest glide (for example ÷16 at divider 4 = 64 clocks).
- Times come from the **measured clock period**. If the tempo changes, the
  remaining times are rescaled.
- Alongside the predictions, the engine also tracks the **actual** source
  values as they happen.

## 5. Reconciling predictions with reality

Predictions go stale when something changes: an LFO parameter is edited or
modulated, Turing FLIP or LENGTH changes, a CV loop changes, the tempo changes.

1. **Source wins.** When a step's real value is known, use it, and drop that step's prediction.
2. **Invalidate on change.** Each source has a **state version** counter that
   goes up whenever its parameters or state change in a way that breaks
   prediction. When it differs from the version the buffer was built from,
   rebuild the buffer from the source's current state.
3. **Re-plan the glide.** If the target of the glide in progress changes,
   glide from the **current output** to the corrected target and still
   **arrive at the same moment**, which means gliding faster. If too little
   time is left (under about 2 ms), jump, or use a short catch-up glide.
   **OPEN:** which of the two.

The result never "breaks": at worst a wrong prediction becomes a faster
correction glide, landing on time.

## 6. Glides longer than a step

When the glide time exceeds the step length (for example ÷8, gliding over
multiple bars), several future values fall inside one glide. Options:

- **A. Aim far ahead:** glide toward the value that will be current when the
  glide ends, ignoring the steps in between. The result is slow and smooth.
- **B. Pass through every value:** the path goes through each upcoming value
  exactly at its step time, gliding faster between them. In effect it is a
  smooth curve through all future points.

**OPEN:** which one, or both as a setting. As discussed, when the divider is
greater than one the slew can move faster so it still lands on time. B is the
general form of that.

## 7. Variable glide time

Because the engine plans along a known timeline, **glide time can vary per
step**. Each glide is planned with whatever glide time applies to it:

- the GLIDE parameter, read when that glide is planned, so turning it live
  affects upcoming glides;
- later, modulation of GLIDE by another channel or CV input (cross-modulation);
- optionally a per-step glide table on S1–S16 (OFF = jump).

## 8. Where it lives (OPEN)

Two possible placements:

- **A slew applied inside each engine** (LFO, Turing, RAND): the engine
  predicts itself directly. This is the simplest access to the engine's state.
- **A separate SLEW engine** that follows another channel or a CV input. For
  LFO and Turing sources this needs a **predictor interface**, so the SLEW
  channel can ask the source "what will your value be *k* steps ahead?" without
  disturbing it.

Either way, the shared building block is the same:

```cpp
struct Predictor {
    uint32_t version() const;           // changes when predictions become invalid
    float valueAtStep(int k) const;     // predicted value k steps ahead (k >= 1)
};
```

Earlier discussion settled on a separate SLEW engine with the CV inputs as its
source, plus RAND. Look-ahead makes internal channels (LFO, Turing) the
*best* sources, because they are fully predictable.

## 9. Phasing

1. **Foundations:** measure the clock period; pre-rolled random queue in `Rng`;
   time-based clock-synced glide (reactive) with GLIDE, CURVE (LIN/EXP) and DIV.
2. **RAND with look-ahead:** the simplest exact predictor. This proves the
   buffer, the on-time arrival and the re-planning.
3. **LFO and Turing predictors** with state versions; invalidation on parameter edits.
4. **CV input loop prediction:** loop length set by a parameter first,
   auto-detection maybe later.
5. **Long-glide behaviour** (§6) and per-step glide times (§7).

## 10. Tests to write

- A predictive glide arrives exactly on the step (±1 ms) for each source.
- A reactive glide (CV with no history) arrives at step start + glide time.
- Editing a parameter mid-glide re-plans the glide, which still arrives on time with no jump in the output.
- A tempo change rescales the planned times.
- The pre-rolled random queue gives identical values to the prediction and to the live engine.
- The Turing prediction matches the actual future output while params are unchanged.
- CV loop prediction: after one loop of history, predictions equal the recorded values.
