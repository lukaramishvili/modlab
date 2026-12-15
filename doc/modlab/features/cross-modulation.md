# Cross-modulation: wiring one channel into another's parameters

Status: **implemented** (desktop simulator tested; not yet on a real module).
Built as planned, with the differences listed in §12. Code: `Modulation.h`
(sources, the amount dial), `Picker.h` (the pickers' tiles), `Screen.h`
(drawing), `ModLabCore.h` (input, the engine task). How to use it:
[modes/README.md](../modes/README.md#cross-modulation).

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
tag or not, and both pickers (§6, §7) edit the same slot. Slots are plain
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
| CH*n* TURING **BIT** | *n*B | one register bit as a gate (bit 3; see §11) | unipolar |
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

## 5. The picker panel and its icons

Both pickers (§6, §7) use the same panel.

**Interactive mock-up:** [cross-modulation-mockup.html](cross-modulation-mockup.html),
a standalone page (open it in a browser) with the panel, both pickers and
all icons, drawn at 4× with the module's 16 grey levels.

### Panel

- A panel of **246 × 54 px at (5, 5)**: the whole screen minus 5 px on every
  side, with a 1 px rounded border, drawn over everything (black inside).
- A **heading** line at the top (tiny font): what is being chosen, e.g.
  "SOURCE FOR CH2 FLIP" or "SEND CH1 TO CH3".
- Below it, a **horizontal row of tiles**, **40 × 42 px** with 4 px gaps:
  5 whole tiles fit, and a partly visible tile at the edge shows there is more.
  The row scrolls so the hovered tile stays in view; small dots under the row
  show the position.
- **Hovered tile:** a **10–20 % background** (grey level 2–3 of 15) with small
  rounded corners, and a bright title. Other titles are medium grey.

### Tile

```
+--------------------------------------+
|                                      |
|           [ 15 x 15 icon ]           |   icon centred, 5 px from the top
|                                      |
|               CH1                    |   title, 1 or 2 short lines,
|               CV                     |   tiny font, centred
+--------------------------------------+
```

### Icons

15 × 15 px pixel drawings, stored in the code as small masks (one for the
"paint" grey, one for the bright lines), so each costs about 60 bytes. Where it
is cheap, an icon shows **live state** (the knob's pointer, the gate lit while
high, the bits).

Legend for the drawings below: `#` = paint (grey level 10 of 15, about 70 %),
`o` = bright line, `.` = black.

**CV output: a jack.** A hollow circle inside a rounded rectangle of paint,
like the white printed area around the output jacks on many Eurorack modules:

```
.#############.
###############
#####ooooo#####
####o.....o####
###o.......o###
##o.........o##
##o.........o##
##o.........o##
##o.........o##
##o.........o##
###o.......o###
####o.....o####
#####ooooo#####
###############
.#############.
```

**Parameter: a knob.** A solid disc with a bright pointer line from the centre
at the parameter's **current position** (−135° at min to +135° at max):

```
.....ooooo.....
...oo#####oo...
..o#########o..
.o###########o.
.o#####o#####o.
o######o######o
o######o######o
o######o######o
o#############o
o#############o
.o###########o.
.o###########o.
..o#########o..
...oo#####oo...
.....ooooo.....
```

The others, same size and style:

| Source | Icon |
|---|---|
| NONE | the jack with a bright diagonal slash ("unplugged") |
| GATE | a single square pulse (low, high, low); drawn bright while the gate is high, grey while low |
| LFO PHASE | a sawtooth: a diagonal ramp up and a vertical drop |
| LFO QUAD | two sine curves a quarter cycle apart, one bright and one grey |
| TURING RAW | a jagged random-walk line (unquantized) |
| TURING BIT | four 3 × 3 squares in a row, filled where the register bits are 1 (live) |
| A channel (level 1 of the source picker) | a live **mini-scope** of the channel's CV instead of an icon, title "CH1"… |
| Later: CV IN | the jack with an inward arrow; clock: a square wave; random: a die |

## 6. Destination side: SHIFT + F*x* (the source picker)

On channel *d*, SHIFT + F*x* opens the picker panel (§5) for parameter *x*:

- **Level 1:** **NONE**, then **CH1…CH8**, each tile with a **live
  mini-scope** of that channel's CV (from the scope history the UI keeps for
  all channels) and its name as the title.
- **Level 2** (click a channel tile, or press **T*n*** to jump straight there):
  that channel's sources, each with its icon: CV, GATE, its taps, then its 5
  parameters (knob icons) by name.
- Encoder turn moves the hover; encoder **click** assigns and closes. SHIFT or
  any F button cancels. In level 2, T*n* switches channel.
- Assigning a new source sets the amount to **+50 %** (the full add zone).

## 7. Source side: SHIFT + T3 (the destination picker)

SHIFT + T3, printed **ROUTING** on the panel, opens the destination picker
for the selected channel *s*: the panel's SHIFT + T prints stay what they
say (SHIFT + T1 PROJECT = save, SHIFT + T4 MIDI OUTPUT = the MIDI page).
SHIFT + T3 again, or SHIFT, closes it.

- The heading says **"SEND CH*s* TO CH*n*"**. It opens on the next channel
  (*s* + 1); **T1–T8 choose the destination channel *n*** while it's open, as
  they switch channel on the MIDI page. T*s* itself is allowed (a channel
  modulating its own parameters).
- The panel (§5) shows channel *n*'s 5 parameters as tiles, each with a
  **knob icon** at its current value and its name as the title:

- Hover as in §5: a 10–20 % background with small rounded corners.
- A corner mark shows each parameter's current source tag (e.g. "1C").
- Click on a free parameter: assigns **CH*s* CV** at +50 %. On a parameter
  already fed by CH*s*: removes it. On a parameter fed by another source:
  replaces it (the old tag flashes briefly).
- Version 1 assigns the CV output; choosing a tap or gate from this side can follow.

## 8. On the normal screen

- **Hold F*x* + turn** = that parameter's amount (−100…+100 %, 5 % per detent,
  SHIFT for 1 %). While held, the column shows e.g. **"1C +40%"**. Plain turning
  still edits the base value.
- **Tag only on the selected column**: the source tag in the corner of the
  highlighted bar (top right, tiny font).
- Proposed: a 1 px line at the bottom of a modulated column showing where the
  effective value is right now.

## 9. Engine side

- `EngineTask` keeps a **snapshot of the previous tick's sources** for every
  channel (CV, GATE, taps, effective params). All channels read the snapshot,
  so tick order doesn't matter and feedback loops (CH1 → CH1 RATE) are safe,
  with a 1 ms delay.
- `effectiveParams()` applies §4 to each slot, then the channel ticks.
- `Channel` stores its last effective params (`effective[NumParams]`) for the
  UI (the column line, §8) and the **forecast**, which runs with them held
  fixed: a modulated parameter makes the forecast approximate.
- **Slot changes** (source + amount together) go through the command queue as
  `SetModSource {channel, param, source}` (resets the amount to +50 %). Amount
  edits are a single byte store, done directly like param edits.
- Cost: 40 slots × a few float operations per ms: negligible.

## 10. Commits

1. `Modulation.h` (pure): SourceId, source values, the §4 formula; tests for both
   zones, continuity at 50 %, clamping, list params, links.
2. Engine taps: `TapInfo`, `TickOut::taps`, LFO PHASE/QUAD, TURING RAW/BIT; tests.
3. Engine task: slots, the source snapshot, effective params, `SetModSource`;
   golden checksum unchanged (no slots set); a test that a slot modulates.
4. UI: hold F*x* + turn for the amount, the tag on the selected column, the
   effective-value line.
5. UI: the picker panel and icons (§5), then the source picker (SHIFT + F*x*):
   tiles, mini-scopes, two levels, T*n* jump.
6. UI: destination picker (SHIFT + T3, T1–T8 choose the channel).
7. Forecast with effective params; docs (ARCHITECTURE §4 and roadmap, README
   controls, mode pages); headless screenshots of both pickers.

Size: about 600–800 lines including tests. Time: about 1.5–2 hours.

## 12. As built: differences from this plan

- **CV IN 1–4** are sources already (the ADC is read now): tiles "CV IN 1"…"4"
  at the end of the first picker level, tags "I1"…"I4".
- **Parameter links** are tagged by F number: "1.2" = CH1's F2 parameter (a
  letter was ambiguous: TURING has RANGE and RATE). Modes with a second
  parameter page (PAGE) continue the count: the 303's page 2 is "1.6",
  "1.7" (up to "1.10" for two full pages). SHIFT + F*x* sets the source of
  the parameter on the page shown.
- **Tiles** are 44 × 42 px, 5 per row, filling the panel; there is no partly
  visible sixth tile: the position dots and the "3/13" counter show there is
  more.
- **The destination picker** opens on the next channel (CH*s* + 1); T1–T8
  change it. A SHIFT tap (pressed and released alone) closes either picker;
  an F button closes the source picker.
- **The selected column** with a source shows its name on the left and the
  tag on the right (centred names collided with tags). A 1 px line along the
  bottom of every modulated column shows its value now.
- **OFF's "-" parameters** and other fixed ones aren't offered as targets.
- Slots are saved in snapshots and on the SD card (`"mods": [["1C", 50], …]`).
- **MIDI note velocity** has a slot too (`Channel::midiVelocityMod`): SHIFT +
  F4 on the MIDI page opens the same source picker, hold F4 + turn the
  amount. It starts at +100 % (the source alone). It is read when a note
  plays, from that tick's values rather than the previous tick's
  ([modes/README.md](../modes/README.md#the-midi-page-shift--t4)).

## 11. Open points

- **TURING BIT:** which register bit. Fixed bit 3 to start; it could follow
  LENGTH or become a choice later.
- **Source side:** assign only CV in version 1, or let SHIFT + T3 first ask
  which of this channel's outputs to send.
- **GLIDE as a target:** GLIDE is a channel setting, not one of the 5
  parameters, so it has no slot yet. A later "channel" slot could add it.
- **Saving:** done: snapshots and the SD card carry the slots.
