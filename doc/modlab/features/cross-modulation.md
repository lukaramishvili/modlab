# Cross-modulation: wiring one channel into another's parameters

Status: **plan, not implemented.** Decisions so far are from the design
discussion of December 2026; open points are in §10.

## 1. Goal

Any parameter of any channel can be driven by a **source**: another channel's
output, one of its internal signals, or one of its parameters. No separate
configuration page: everything is reached from the normal screen with SHIFT
and held buttons.

## 2. Model: one slot per parameter

Each channel's 5 parameters each get **one modulation slot**: a source and an
amount. 8 × 5 = 40 slots, stored next to `params[]`:

```cpp
struct ModSlot {
    uint8_t source;   // SourceId, 0 = none
    int8_t amount;    // -100..+100 %
};
// in Channel:
ModSlot mod[NumParams];
```

One source per parameter keeps the UI simple: a parameter either has a source
tag or not, and both pickers (§5, §6) edit the same slot. Slots are plain
data, so they save with the rest of the channel later.

## 3. Sources (version 1)

Every source has a value **v** and a flag saying whether it is **bipolar**
(v in −1…+1) or **unipolar** (v in 0…1).

| Source | Tag | v | Polarity |
|---|---|---|---|
| none | — | — | — |
| CH*n* CV (after GLIDE) | *n*C | volts ÷ 5, clamped | bipolar |
| CH*n* GATE | *n*G | 0 or 1 | unipolar |
| CH*n* LFO **PHASE** | *n*P | the cycle position, 0→1 ramp, whatever the shape | unipolar |
| CH*n* LFO **QUAD** | *n*Q | the same shape 90° later | bipolar |
| CH*n* TURING **RAW** | *n*R | the value before quantizing, ÷ 5 | unipolar |
| CH*n* TURING **BIT** | *n*B | one register bit as a gate (bit 3; see §10) | unipolar |
| CH*n* parameter *k* (link) | *n*.*k* (e.g. 1.R for RATE) | its **effective** value, scaled to 0…1 over its range | unipolar |

Later: CV IN 1–4 (needs the ADC), clock phase, random per clock, more taps.

**Engine taps** are declared by the engine, like its parameters, so the
picker shows them without UI changes:

```cpp
struct TapInfo { const char *name; char tag; bool bipolar; };
// EngineDesc gains:
const TapInfo *taps; uint8_t tapCount;      // at most MaxTaps (4)
// TickOut gains:
float taps[MaxTaps];                         // filled by the engine's tick
```

LFO declares PHASE and QUAD; TURING declares RAW and BIT. Adding a tap = a
line in the engine's header and a line in its tick.

**SourceId** encoding (one byte): `0` = none; otherwise
`1 + channel × 16 + kind`, kind 0 = CV, 1 = GATE, 2–5 = taps, 6–10 = parameters 0–4.

## 4. The amount dial: two zones

Centre = no effect. Counter-clockwise **subtracts** from the base, clockwise
**adds** to it. The further from centre, the more the source takes over; at
either end only the source is used (inverted at the counter-clockwise end).

With `a` = amount (−1…+1), `m = |a|`, `σ = sign(a)`, `b` = base,
`[lo, hi]` = the parameter's range, `H = (hi − lo) / 2`, and
`v01 = bipolar ? (v + 1) / 2 : v`:

```
offset = b + σ × v × H                         // the full add/subtract
alone  = σ > 0 ? lo + v01 × (hi − lo)          // the source on its own
               : hi − v01 × (hi − lo)          // inverted at the CCW end

m ≤ 0.5:  effective = b + σ × (2m) × v × H                      // inner half: growing add/subtract
m > 0.5:  effective = offset + (2m − 1) × (alone − offset)       // outer half: blend toward the source alone

effective = clamp(round(effective), lo, hi)
```

Continuous at `m = 0.5`. Computed per tick in `EngineTask::effectiveParams()`,
never written back into `params[]`, so the column keeps showing the base value.

Examples (FLIP 0–100, base 20, CH1 sine LFO as source):
- **+25 %**: 20 + 0.5 × v × 50 → 0…45 (clamped below).
- **+50 %**: 20 + v × 50 → 0…70, the full add zone.
- **+100 %**: the LFO alone: 0…100 across its cycle.
- **−100 %**: the LFO alone, inverted: 100…0.

A **link** at +100 % copies the other parameter exactly (same range) or
proportionally (different ranges); list parameters (SHAPE, SCALE, RATE) round
to a real entry.

## 5. Destination side: SHIFT + F*x* (the source picker)

On channel *d*, SHIFT + F*x* opens the picker for parameter *x*, replacing the
scope area (y 11–44):

- **Level 1:** a horizontal row of **large square tiles with rounded corners**
  (30 × 30 px, 4 px gaps, 7 visible, scrolls): **NONE**, then **CH1…CH8**.
  Each channel tile shows a **live mini-scope** of that channel's CV (from the
  scope history the UI keeps for all channels) with its number on top.
- **Level 2** (click a channel tile, or press **T*n*** to jump straight there):
  that channel's sources: CV, GATE, its taps, then its 5 parameters by name.
- Encoder turn moves the hover (a bright frame); encoder **click** assigns and
  closes. SHIFT or any F button cancels. In level 2, T*n* switches channel.
- Assigning a new source sets the amount to **+50 %** (the full add zone).

## 6. Source side: SHIFT + T*n* (the destination picker)

On channel *s*, SHIFT + T*n* opens channel *n*'s 5 parameters as tiles in the
same area, scrolled horizontally:

- The hovered tile gets a **10–20 % background** (grey level 2–3 of 15) with
  small rounded corners.
- A corner mark shows each parameter's current source tag (e.g. "1C").
- Click on a free parameter: assigns **CH*s* CV** at +50 %. On a parameter
  already fed by CH*s*: removes it. On a parameter fed by another source:
  replaces it (the old tag flashes briefly).
- Version 1 assigns the CV output; choosing a tap or gate from this side can follow.

## 7. On the normal screen

- **Hold F*x* + turn** = that parameter's amount (−100…+100 %, 5 % per detent,
  SHIFT for 1 %). While held, the column shows e.g. **"1C +40%"**. Plain turning
  still edits the base value.
- **Tag only on the selected column**: the source tag in the corner of the
  highlighted bar (top right, tiny font).
- Proposed: a 1 px line at the bottom of a modulated column showing where the
  effective value is right now.

## 8. Engine side

- `EngineTask` keeps a **snapshot of the previous tick's sources** for every
  channel (CV, GATE, taps, effective params). All channels read the snapshot,
  so tick order doesn't matter and feedback loops (CH1 → CH1 RATE) are safe,
  with a 1 ms delay.
- `effectiveParams()` applies §4 to each slot, then the channel ticks.
- `Channel` stores its last effective params (`effective[NumParams]`) for the
  UI (the column line, §7) and the **forecast**, which runs with them held
  fixed: a modulated parameter makes the forecast approximate.
- **Slot changes** (source + amount together) go through the command queue as
  `SetModSource {channel, param, source}` (resets the amount to +50 %). Amount
  edits are a single byte store, done directly like param edits.
- Cost: 40 slots × a few float operations per ms: negligible.

## 9. Commits

1. `Modulation.h` (pure): SourceId, source values, the §4 formula; tests for both
   zones, continuity at 50 %, clamping, list params, links.
2. Engine taps: `TapInfo`, `TickOut::taps`, LFO PHASE/QUAD, TURING RAW/BIT; tests.
3. Engine task: slots, the source snapshot, effective params, `SetModSource`;
   golden checksum unchanged (no slots set); a test that a slot modulates.
4. UI: hold F*x* + turn for the amount, the tag on the selected column, the
   effective-value line.
5. UI: source picker (SHIFT + F*x*): tiles, mini-scopes, two levels, T*n* jump.
6. UI: destination picker (SHIFT + T*n*).
7. Forecast with effective params; docs (ARCHITECTURE §4 and roadmap, README
   controls, mode pages); headless screenshots of both pickers.

Size: about 600–800 lines including tests. Time: about 1.5–2 hours.

## 10. Open points

- **TURING BIT:** which register bit. Fixed bit 3 to start; it could follow
  LENGTH or become a choice later.
- **Source side:** assign only CV in version 1, or let SHIFT + T*n* first ask
  which of this channel's outputs to send.
- **GLIDE as a target:** GLIDE is a channel setting, not one of the 5
  parameters, so it has no slot yet. A later "channel" slot could add it.
- **Saving:** slots save with the channel once state saving exists.
