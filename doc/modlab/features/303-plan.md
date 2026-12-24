# 303: an acid sequencer engine pair (research and design)

Status: **implemented** as designed here (branch `plan-303`), not yet tried
on the module. User pages: [303](../modes/303.md) and
[303 VEL](../modes/303-vel.md). Where the build differs from the
plan below, §0 says so.

## 0. As built: differences from the plan

- **LENGTH and TIME are channel parameters**, not stored per pattern as on
  the 303. They can be modulated like any parameter, and switching patterns
  keeps them.
- **Undo a random fill:** SHIFT + encoder press on the pattern page (again =
  redo), instead of pressing the encoder a second time. Each press without
  SHIFT rolls a new pattern.
- **Parameter pages are generic:** `MaxParams` = 10 (2 pages),
  `EngineDesc::paramCount`, PAGE switches pages. Every parameter, page 2
  included, can be modulated and used as a source (tags 1.1 … 1.10).
- **MIDI from 303 VEL:** it sends its CV as a CC, like any channel (useful
  with MODE ENV); set its MIDI page to OFF to silence it. The 303's notes end
  when its gate falls (`MidiGateNotes`), and a slide's note number is where
  the slide goes (`Channel::notePitch`), not the CV mid-glide.
- **Unlinked 303 MIDI velocity:** the MIDI page's VEL for plain notes, 127 for
  accents (unless a velocity source is set).
- **Step LEDs:** green = a note or tie, red = the step playing. Accent and
  slide show on the screen's piano roll (hold a step), not on the LEDs.
- **SLIDE:** OFF, then 10–500 ms in 10 ms steps (default 60 ms).
- **Accent sweep scaling:** the sweep is scaled by 1 / (1 − SWEEP / 2), so a
  long run of accents reaches about full ACCENT at any SWEEP (without it,
  more SWEEP made every accent quieter).
- **The simulator's state save** moved from PAGE to SHIFT + PAGE.
- **MIDI notes after the merge with THRESH:** the 303 has `NoteGates`, so
  its MIDI page's THRESH defaults to GATE and `Channel::updateNotes` makes
  its notes; `MidiGateNotes` adds the note-off at the gate's fall, and the
  note's pitch is `Channel::notePitch` (a slide's target).
- **RAM:** 16 slots per channel live in `Channel` (740 bytes a channel). The
  firmware now uses 96.8 KB of the 128 KB SRAM (it was 67 KB); the UI task's
  stack grew to 6 KB (a VEL forecast copies two channels), the SD save buffer
  to 20 KB.

Goal: a sequencer that behaves as much like the TB-303's own sequencer as
this hardware allows: the same pattern model, gate timing, slide and tie
behaviour, accent line, and the accent "build-up" where successive accents
hit harder. It comes as two engine types:

- **303** on any channel: pitch CV + gate, like the 303's CV/GATE outputs.
- **303 VEL** on the channel right after a 303 channel: that pattern's
  velocity / accent CV on its CV out, and the 303's accent line on its gate.

## 1. What the research found

Sources are listed in §10. "Measured" means taken from an original 303 with
a logic analyser or from the schematic. Everything else is a forum or
manual claim and is marked as such.

### 1.1 Pattern model (how a 303 pattern is stored)

- A pattern has two separate lists: a **pitch list** and a **time list**
  (pitch mode and time mode). Up to 16 entries each [tinyloops, TB-03 manual].
- Pitch-list entries carry the note (C..C'), **DOWN/UP** octave, **ACCENT**
  and **SLIDE**. Accent and slide belong to the pitch, not to the step
  [tinyloops: "The pitches only reside at the note on positions"].
- Time-list entries are **note** (play the next pitch), **tie** (hold the
  current pitch) or **rest** (silence). Ties and rests use up no pitch, so
  they cannot carry accent or slide.
- When the number of notes in the time list differs from the pitch list,
  the phrase shifts against the bar. Roland's TB-03 manual says this method
  "can result in some remarkable phrases being created by accident". That
  accident is part of the 303's character.
- A slide on the last note slides to the first one (the pattern wraps).
- Length 1–16 steps. One step = a 16th note. Triplet mode: each step is an
  8th-note triplet, and patterns of 3, 6, 9, 12 or 15 steps stay in sync.
- Transpose per pattern; DOWN/UP shift one octave. TB-03 adds ±2 octaves.

### 1.2 Timing (measured, Julian Schmidt, µPD650C-133 analysis)

- Clock: 24 ppqn (DIN sync). **4/4: 6 clocks per step, gate 3 on / 3 off
  (50 %).** **Triplet: 8 clocks per step, gate 5 on / 3 off (62.5 %).**
- Real duty cycles measured 49.96–55.8 %: a fixed ~2.3 ms gate-off latency
  matters more at fast tempos (55–56 % when a step is 50 ms). A modwiggler
  claim of "3.5 pulses out of every 6 (58%)" (Stepper Acid's author, 2012) is
  close to the fast-tempo end. We use 50 % of the step plus a fixed ~2 ms
  (the 303's off-latency) rather than a fixed 58 %: that reproduces the
  measured spread at every tempo.
- Gate rises 0.8–3.3 ms after the clock (mean 2.06 ms). The jitter comes from
  a 1.8 ms interrupt beating against the tempo clock.
- **Slide:** "The gate is not turned off if the next note in a sequence has
  the slide attribute activated." The slide switch turns on at the start of
  the slid-into note and stays on for the whole step.
- **Accent line:** latched for the whole step (as long as a full gate on/off
  cycle). Over ties, rests and consecutive accents it "simply stays active
  over the whole duration and is turned off at the beginning of the next
  unaccented note".
- Pitch and accent are latched by the slide line, so pitch changes exactly at
  note start.

### 1.3 Slide (schematic values, Devil Fish manual)

- The DAC's 100 kΩ output resistance drives a 0.22 µF capacitor:
  **τ = 22 ms, "normally the slide time is 60 ms"** (audible time to reach the
  final pitch). It is an RC curve: fixed **time**, whatever the interval.
- The Devil Fish adds a Slide Time pot: 60–360 ms from the internal sequencer.
- Open303 uses a slew time constant of 0.2 × slideTime with slideTime = 60 ms
  (its own source marks the 0.2 as a TODO). KVR forum figures range from
  50 ms to 90 % to several hundred ms. **Use the schematic: τ = 22 ms.**
- Slide window (Whittle, *Investigating the Slide function*, agrees with
  Schmidt): the slide flag is set on note N but "the slide circuit is actually
  activated on the *next* note", from its start "until the end of the note
  which follows the slid note". No anticipation of the next note.
- **Glide start point: settled, "follow".** The KVR thread disagreed, but the
  x0x-heart designer explains the 303-style circuit on modwiggler ("New mini
  xoxbox", 2014): "normally the capacitor is always connected to the output,
  except when a slide is wanted", so "the capacitor holds the current CV
  value" and a slide goes "between the last value and the new value". The
  44 µs strobe Schmidt measured is the latch pulse, not a stale capacitor.
  Whittle's diagrams agree ("from pitch B towards pitch C, during note C").
  The "retain" option is dropped.
- **Myth: "the 303 slides before the next note."** "The slide does not
  happen 'before the second note is activated'. That's an internet legend.
  The same CPU line that loads the note value into the latch for the R2R DAC
  is also used to control the slide circuit." (quoted on modwiggler,
  "Implementing 303-slides correctly via MIDI", 2017). This agrees with
  Schmidt and Whittle. MIDI overlap (the new note-on while the old note is
  held) is therefore a faithful transport for slides.
- The glide time is fixed, but *when* it starts is tied to the sequencer:
  "The 'pitch latch strobe' signal from the sequencer goes into the hex
  flip-flop that acts as DA converter for the VCO voltage, also controls the
  mux that switches in the integrator for the slide" (modwiggler, "TB303
  sequencers for external synths"). That is why posters argue over whether
  the slide "depends on the tempo".
- A recipe for the feel, from TB-3PO's author (Logarhythm, modwiggler 2021):
  "Generate gates that normally last for 50% of your 16th note clock. A big
  part of the 303 sequencer sound is the tempo-dependent gate length." For
  slides: "hold the gate into the next 16th note, and at that point, engage a
  fast, exponential glide to the target pitch. Let the gate turn off 50% of
  the way into that 16th note, or continue holding for longer ties." This is
  what §3.1 does.
- **Slide between two equal pitches = one long note** (modwiggler, "TB-303/RE-303
  sequencer: why so freakin' weird?", from a 303 owner). The gate is held and
  the envelope is not retriggered, so it sounds like a tie. Our model does
  this naturally; a test pins it.
- Clones do the accent line in different ways. The Cyclone TT-303's internal ACC
  signal (modwiggler teardown) is "Always high until an accent, then drops to
  zero volts until next note", which is the 303's latched line, inverted.
- MIDI convention: a slide is sent as overlapping (legato) notes. Sound On
  Sound's Acid8 review: "Ordinarily, you'd expect slide to be transmitted as
  overlapping (legato) notes". The TD-3 slides when a note overlaps the next.
  The TB-03 reportedly needs a CC instead (CC 103, from memory in a forum
  post, unverified).

### 1.4 Accent and the build-up (Whittle, Devil Fish manual)

- On an accented note the filter envelope (MEG) decay drops to its minimum,
  200 ms. The MEG pulse goes through the **Accent pot**, then the **accent
  sweep circuit**: diode + 47 kΩ into a 100 kΩ pot (the second half of the
  Resonance pot) with **1 µF to ground** (C13). The wiper feeds the filter
  and adds to the VCA.
- With resonance high, the 1 µF capacitor does not discharge before the next
  accent, so **"the second and subsequent accent pulses cause a higher output
  than the first"** (Devil Fish manual). Whittle: "you poke it and it squeals
  a little . . . you poke it again and it squeals even more."
- The effect depends on time, not BPM: accents close together build up more.
  Devil Fish sweep-speed modes: Fast (the first accent strongest, later ones
  smaller), Normal (= stock 303), Slow ("can rise twice as high", cools down
  over about half a second).
- **Confirmed on hardware (modwiggler, "303 circuit modelling", 2024).** A
  member who opened a 303 and measured its filter and envelopes writes that
  accents give "a low-passed version of the envelope going to both the vca and
  vcf, each with different time constants. the vcf lowpass also has a diode in
  it, so the cv build over time as successive notes are played". Envelope
  attack is about 3 ms; the VCA envelope is gated, so short notes are mostly
  on/off.
- Accent size (a description quoted on modwiggler, "Sour frequency
  suppressor" thread): the decay drops to "around 220ms", and "the accent
  control sets how much louder the note plays, up to about twice as loud as
  normal". So **an accent at full ACCENT ≈ 2× the normal level** is our
  velocity target, before any build-up.
- **Accent on a slid-into note does not retrigger** (Tony, Synthbuilder,
  designer of the TM3030 303 clone, modwiggler "TM3030 Accent latching?"):
  "accent does not re-trigger a note. The main EG is only triggered on new
  notes played in staccato. Slide notes, ie. notes played in legato, do not
  re-trigger the EG. The accent signal sent to the filter is based on a lagged
  or slurred version of the normal VCF EG. In a legato note with accent then
  that EG signal is already decaying and will have less of an effect than
  that of an accented note played in isolation." The same author, elsewhere
  ("5U filters for acid"): "This accent envelope gets larger in size if its
  retriggered while its still in action. This can be simulated to a certain
  extent by a lag generator with a shortish, but not zero, attack time." And:
  "The more the resonance pot is turned up the greater the filter opens."
- Sound On Sound (TD-3-MO review, 2021) also calls the sweep "cumulative":
  fast accented notes "get mangled into a satisfyingly sadistic scream".
- How resonance sets it: the charge path is 47 kΩ plus the part of the 100 kΩ
  pot in circuit, into 1 µF. So the charge time constant runs from about
  **47 ms (resonance low) to 147 ms (resonance high)**, a 3× range. db303
  (a 303 emulator) models exactly that: `tau = accentAttack * (1 + 2*resonance)`.
- Conflict: some emulators (jc303, from Open303) use a 15 ms "stock" accent
  capacitor that drains within a step, so their stock accents "stay flat".
  Neither gives a source for the 15 ms. Whittle built and serviced these
  circuits and says the stock 303 builds up, so we follow Whittle.
- The only build-up figure found is from an emulator (jc303 #74): eight
  consecutive accents at 120 BPM, "brightness climbs about 2.7x" with a
  500 ms capacitor. No hardware measurement of the 2nd/3rd accent vs the 1st
  exists in any source found. We derive it from the RC values above (discharge
  through the pot and the 100 kΩ mixing resistor, about 0.1–0.2 s), aim for
  roughly 1.5–2.7× over a run of accents, and tune by ear.

### 1.5 CV levels

- 303 CV out is 1 V/oct. The lowest C ("transpose down" octave) is about 1 V
  and the normal octave starts at 2 V (Devil Fish manual). TB-03: −1..+7 V.
  Gate out is +12 V on the 303 (ours is the module's gate level).

### 1.6 Prior art for a generative 303

**On this same hardware:** Vinx77's PER|FORMER sequencer fork
(https://github.com/vinxscorza/performer, v0.3.2-vinx.1.4.3, March 2026)
added an **Acid** generator. *Phrase* writes "a coordinated Gate + Note +
Slide phrase" from a seed, with Dens 50 %, Slide 10 %, Range 35 % and Var
(a per-step keep/replace against the original). It writes into the
sequencer's step layers, so it has no 303 timing model, no accent build-up
and no accent generation. Its slide time defaults to 10 % of a step, tuned
by ear ("I don't know if it's really 303-ish"). Two ideas worth taking:
**deterministic target counts** for density and slides (exactly N notes, not
"about N"), and **Var** as a later MUTATE.

**TB-3PO** (Logarhythm, Ornament & Crime / Phazerville) is the reference
random acid generator. From its source:

- The pattern is deterministic from a 16-bit seed plus density and scale.
- Gate probability per step = 10 + 14·|density| %.
- Slide 18 %, or 10 % right after a slide. Accent 16 %, or 7 % right after an
  accent.
- New pitch: 20 % octave up, 20 % octave down. Repeat the previous note with
  50 − 6·d %.
- The pitch range widens with density: sparse = root and few degrees.
- Gate = 50 % of the measured clock period. A slid step holds its gate. The
  glide is an exponential approach.
- Weakness: changing density re-rolls the random stream, so nearby densities
  give unrelated patterns. We fix this (§3.3).

`audionerd/acid` (crow + x0x-heart) uses a simpler per-step model. It outputs
gate, accent and slide on separate CVs.

## 2. Engine pair and linking

### 2.1 Types

| Type | Name on screen | CV out | Gate out |
|---|---|---|---|
| `Acid` | `303` | pitch, 1 V/oct, with slide | 303 gate: 50 % (triplet 62.5 %), held through slides and ties |
| `AcidVel` | `303 VEL` | velocity / accent CV from the accent model (§4): **varied levels** | accent line: **on/off only**, high for the whole accented step, latched as on the 303 |

The gate outputs cannot carry varied levels: each is one bit in a shift
register (`GateOutput::setGate(index, bool)`), so it is on or off at one
fixed voltage. Varied levels (velocity, the accent sweep) therefore go on the
VEL channel's CV out, and its gate is the plain on/off accent line.

**Why no slide output.** On the 303 the slide is a separate internal line
that switches the glide capacitor in. Our `303` channel already applies the
glide to its pitch CV, so the slide is embedded in the pitch, as on the 303's
own CV out. A separate slide gate would only help with an external 303 voice
module that has its own slide circuit and slide input (x0x-heart, TB-EFA and
the like). There you would set SLIDE to 0 and send the slide line instead.
That stays out of scope; the 303 publishes an SLD tap (§2.3), so a later
option can route it to a gate.

### 2.2 Who may be `303 VEL`

- Only channel X (X ≥ 2) whose channel X−1 runs `303`. `applyCommands()`
  skips types whose link requirement is not met when stepping through types
  with the encoder. CH1 never offers it.
- New `EngineDesc` field: `EngineType linkPrev` (the type the previous
  channel must have; `Last` = no requirement). The generic code checks the
  field and never names the 303 types.
- If CH X−1 later stops being `303` (the user is scrolling types there), the
  VEL channel **keeps its type and its params** and goes quiet: 0 V, gate
  low. Selecting that channel shows **"restore prev channel to 303"** in place
  of the scope. When CH X−1 becomes `303` again it relinks on its own.

### 2.3 Data path (zero-delay)

The engine task already ticks channels 0..7 in order, so channel X−1 has
already ticked when channel X ticks. Plan:

- `TickOut` gains `uint8_t events` bits: `EvNote` (a new note started), `EvTie`,
  `EvAccent` (this step is accented), `EvSlide` (this note was slid into),
  `EvRest`, plus `float stepSeconds` (the length of the current step).
  Existing engines leave these zero. The golden checksum is unaffected.
- `Channel` stores the last `TickOut` extras.
- `TickIn` gains `const LinkIn *link`: the previous channel's type and its
  last outputs (cv, gate, events, stepSeconds), or `nullptr`. `Channel::tick`
  takes an optional `const Channel *prev`; `EngineTask` passes
  `&channels[i-1]` for engines with `linkPrev`.
- This is not the cross-modulation matrix
  ([cross-modulation](cross-modulation.md)), which reads a snapshot of the
  previous tick's sources (1 ms delay). The pair must stay sample-aligned, so
  the gate and velocity change in the same millisecond. Document the
  difference.
- **Taps for cross-modulation:** the 303 also declares engine taps as that
  plan describes (`TapInfo`, `TickOut::taps`): **ACC** (the accent line, 0/1)
  and **SLD** (the slide line, 0/1). The 303 VEL declares **VEL** (its CV,
  0…1). Then accent and slide can modulate any parameter, for example accent
  → an LFO's depth. If cross-modulation lands first, the VEL link can read
  the taps and need only the event bits above.
- **Channel GLIDE** (hold T + turn) runs after the engine on every channel and
  still works on both 303 types. MIDI notes use `Channel::rawCv`, so they are
  not bent by it.
- **Forecast:** `forecast()` copies one channel. For a VEL channel, the scope
  forecast runs copies of both channels (X−1 first). Add
  `forecastLinked(prev, ch, …)`.

## 3. `303` engine (base)

### 3.1 Pattern data (authentic two-list model)

```
struct AcidPitch { uint8_t note; int8_t oct; bool accent, slide; };  // note 0..12 (C..C'), oct -1/0/+1
enum AcidTime : uint8_t { TimeNote, TimeTie, TimeRest };
pitch[16], time[16]
```

Playback (one step per RATE):

- `TimeNote`: take `pitch[pitchIndex++]` (wrapping at the number of pitches
  in use). Set the pitch CV at step start. If the **previous** note had SLIDE,
  keep the gate high and glide (RC, τ = SLIDE/2.7). Otherwise drop the gate
  if it is still high, and raise it **one tick after** the CV changes (the 303
  itself is 1–3 ms late; this makes sure the VCO sees the pitch before the
  gate).
- `TimeTie`: no new pitch. The gate stays high through the step, so the
  previous note continues.
- `TimeRest`: gate low; the pitch CV holds.
- Gate off: at 50 % of the step + 2 ms (62.5 % + 2 ms in triplet time; the 303's measured off-latency), unless the next step
  is a tie, or the current note has SLIDE and the next step is a note.
- Slide into a rest: the gate falls as normal. A rest has no pitch to slide
  to: "on the TB-303 you cannot have slide on a rest / rests cannot have any
  attributes at all, only notes have" (antto, modwiggler). No source measures
  the gate of a slid note followed by a rest. Community TD-3 tools (td3-seq,
  303box transfer lab) play it as a normal gate, so we do the same. *Check on
  a TD-3/TB-03 if one is available.*
- A held note cannot change pitch through a tie. To move within one held note,
  chain slides; "a slide between 2 same notes sounds the same as a tie"
  (modwiggler, Avalon thread).
- Step length = RATE × measured `clockPeriod`, like TURING's fractions. If the
  period is unknown (the first clock), fall back to the previous step length,
  or 125 ms.
- RST IN: step 0, pitch index 0. The accent model is **not** reset (on the 303
  it is a capacitor).

### 3.2 Pitch output

`volts = (note + TRANSP + 12·(oct + OCT)) / 12`, chromatic, never quantized
(the 303 has no scale; SCALE only steers random fill, now GEN). 0 V = C, like the rest
of ModLab. With TRANSP = 0 and OCT = 0 the pattern spans −1..+2 V (DOWN C to
UP C''). Users set the VCO's base pitch.

### 3.3 Patterns: the stock PER|FORMER pattern workflow

The 303 stores patterns and picks them with its pattern buttons. The
PER|FORMER's own firmware does the same on its PATT button
(`src/apps/sequencer/ui/pages/PatternPage.cpp`), and ModLab copies that
workflow so it feels the same as the stock firmware:

- **Storage, like stock tracks:** each channel has **16 pattern slots** of
  303 data (pitch list, time list, LENGTH, TIME as in §3.1; about 48 bytes
  each, ~6 KB for 8 channels). Pattern *n* of CH1 and pattern *n* of CH3 are
  separate content, as on stock tracks. It is patch data (`Channel`), not
  engine state, so it survives type changes and saves to SD with the module
  (`Storage.h`, snapshot JSON). Check the RAM headroom in the map file; if
  6 KB is too much, keep the slots only on SD and load on switch.
- **Hold PATT:** the pattern page. The step LEDs show the playing pattern and
  any requested (queued) pattern, as in stock (`LedPainter::drawSelectedPatterns`).
- **PATT + S*n*:** every 303 channel switches to its pattern *n*.
  **PATT + held T*x* + S*n*:** only channel *x* switches.
- **When it switches**, as in stock: F2 **SYNC** (the default, as on the 303:
  at the end of the current pattern) or immediate. F1 **LATCH**: hold it,
  pick patterns for several channels, and they all switch together on
  release. F5 **CANCEL** drops queued switches. (Stock's SNAP/COMMIT snapshot
  is out of scope.)
- **SHIFT + PATT + S*n*:** choose which pattern to *edit* without playing it
  (stock: "select edit pattern"). Step editing (§6) edits this pattern;
  normally it is the playing one.
- **Copy between channels** (the CH1 → CH3 case), using stock's clipboard
  actions on F3/F4 while PATT is held: F3 **COPY** copies the selected
  channel's edit pattern; select CH3, choose its edit pattern, F4 **PASTE**.
  The copy is independent: editing one never changes the other. (Stock puts
  INIT/COPY/PASTE/DUP in a context menu on SHIFT + PAGE. ModLab has no context
  menu yet, so COPY and PASTE take the free F3/F4, and **INIT** is SHIFT +
  F3.)
- **Random fill** (the generator, as an action, not parameters): hold PATT
  and press the encoder to write a new random 303-style pattern into the
  selected channel's edit pattern. This is the random-pattern function of 303 CPU
  replacements such as the Quicksilver. Undoing the last fill per channel is
  cheap (48 bytes): press the encoder again while still holding PATT. Its rules are fixed in code (from TB-3PO, then tuned by
  ear):
    - time list: about 60 % notes; otherwise a tie (35 % after a sounding step)
      or a rest;
    - pitch list: repeat the previous pitch 30 % of the time, otherwise a note
      from SCALE (page 2), rooted on C;
    - octave: 20 % UP, 20 % DOWN;
    - accent: 16 %, 7 % right after an accent;
    - slide: 18 %, 10 % right after a slide.
  Pitch and time lists are drawn **independently**, as on the 303, so the
  phrase walks through the pitch list ("remarkable phrases being created by
  accident").
- Forecasts stay exact, because playback is plain data.
- Later: MUTATE (per loop, re-roll one step; like Vinx's Var), and pattern
  chaining (the 303's track mode).

### 3.4 Parameters

ModLab has 5 parameters per page and no paging yet. Page 1 holds only
controls the 303's own sequencer has: TRANSPOSE, step count, normal/triplet,
plus OCT and SLIDE. (The 303's other sequencer controls are tempo, which is
our clock, and pattern select, which is the PATT button.)

**Page 1**

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | TRANSP | 0–12 (C..C') | 0 (C) | the 303's transpose key: semitones up |
| F2 | LENGTH | 1–16 | 16 | the 303's step count (stored with the pattern, as on the 303) |
| F3 | TIME | 4/4, 3/4 | 4/4 | the 303's normal/triplet switch: a triplet step is 8/6 of a normal step, gate 62.5 %. LENGTH stays free; 3, 6, 9, 12, 15 keep the bar in sync (sources disagree on whether the 303 allows 12 or 15 steps in 3/4) |
| F4 | OCT | −2..+2 | 0 | octave transpose |
| F5 | SLIDE | 0, 20–500 ms | 60 ms ("303") | slide time to ~95 % (τ = SLIDE/2.7; 60 ms → 22 ms as on the 303). 0 = legato, no glide. Not the channel GLIDE (hold T + turn): that one slews every change by a share of the step; SLIDE acts only on slid notes, at a fixed time like the 303. Both can be used; channel GLIDE defaults to 0 |

**Page 2 (setup)**

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | RATE | TURING's list | 1/1 | step length in clocks: 1/1 = one step per clock pulse (a 16th-note clock), 6/1 = DIN sync 24 ppqn |
| F2 | SCALE | CHROM, MINOR, PHRYG, … | MINOR | note set for random fill only; playback is never quantized (the 303 is chromatic) |
| F3–F5 | — | | | free (candidates: MUTATE, swing) |

There is no density or probability parameter. Those came from TB-3PO (the
random acid generator for Ornament & Crime), which has no stored patterns.
Here patterns are written (or random-filled) and stored, as on the 303.

## 4. `303 VEL` engine (linked)

### 4.1 Accent model (shared by both outputs)

A small model of the accent sweep circuit, running in ms (time, not BPM),
from the base channel's events:

```
meg:  on a NEW note (gate rises; not a slid-into note, not a tie)
        -> 1, then decays with tau_meg (~200 ms on accents)
      the accent path only passes meg while the accent line is high
cap:  if meg > cap: cap += (meg - cap) * dt / tau_charge   (diode, ~150 ms)
      else          cap -= cap * dt / tau_discharge         (DECAY param)
sweep = (1 - SWEEP) * meg + SWEEP * cap
```

So an accented note that is slid into gets no new pulse: the accent line is
high, but it only lets through the already-decaying envelope. Its velocity
is lower than an isolated accent, as on the 303. (STEP mode computes the
velocity from the same model, so this falls out without a special case.)

SWEEP plays the Resonance pot's role. It sets both the mix and
`tau_charge` (47 ms at 0 % → 147 ms at 100 %, as in §1.4).

Consecutive accents within ~τ_discharge start from a charged `cap`, so each
peak is higher than the one before: the 303 "build-up". The constants start
from the RC values in §1.4 and get tuned so that, with defaults at 120 BPM
16ths, accents 1→4 rise by about 1.5–2× and a gap of half a second falls back
to the first-accent level. Tests pin these properties, not exact numbers.

### 4.2 Outputs

- **CV, MODE = STEP (default):** the velocity of the current note, held for
  the step. `NORM` for unaccented notes. For accented notes
  `NORM × (1 + ACCENT × peak)` (clamped to 5 V; with peak ≈ 1 a full accent is 2× NORM, as on the 303), where `peak` is the model's maximum over this note,
  computed at note start by running a copy of the model ahead (the same idea
  as `forecast()`). The velocity is right at the gate's rising edge, so it
  works with a VCA or a velocity input.
- **CV, MODE = ENV:** the continuous `NORM × (1 + ACCENT × sweep)` curve: the voltage
  the 303 feeds its filter. Patch it to a filter cutoff.
- **Gate:** the 303 accent line. High for the whole accented step and held
  over the following ties and rests and over consecutive accents. It falls at
  the start of the next unaccented note. Patch it to an accent input (for
  example a Devil Fish-style or x0x-heart accent in).
- **Edge order matters for 303 voices.** Some (the Geosync TB-EFA, per
  modwiggler 2025) read accent only if it is "high *exactly* at the same time
  as the corresponding gate signal high". A sequencer whose accent arrives
  microseconds late gets its accents "executed one step later" or ignored.
  So the VEL channel raises its accent gate and sets velocity in the same tick
  as the 303 channel's pitch change. That is **one tick before** the 303 gate
  rises (§3.1), as on the 303, where pitch and accent are latched together
  before the gate. A test checks the order. The same goes for slide: "as long
  as the slide comes on while the CV gate is currently high, it shouldnt
  retrigger the note" (x0x-heart designer).
- Base not linked: 0 V, gate low.

### 4.3 Parameters

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | ACCENT | 0–100 % | 60 % | accent amount (the 303's Accent knob): how much louder accents are: 100 % = up to 2× NORM at the top of a build-up (the 303: "up to about twice as loud"); the first accent of a run is lower |
| F2 | NORM | 0–100 % | 50 % | level of unaccented notes (of 5 V) |
| F3 | SWEEP | 0–100 % | 70 % | how much the build-up carries over (the 303 ties this to Resonance). 0 = every accent equal |
| F4 | DECAY | FAST, NORM, SLOW (or 50–1000 ms) | NORM | how fast stored accent charge cools down (Devil Fish sweep speed) |
| F5 | MODE | STEP, ENV | STEP | held velocity per note, or the continuous accent-sweep curve |

## 5. MIDI out

- A `303` channel sends notes. Velocity comes from the linked VEL channel
  (0–5 V → 1–127) or, unlinked, 100 / 127 for accents (Open303 treats velocity
  ≥ 100 as accent).
- **Slide → legato:** send the new note-on **before** the old note-off, so a
  mono synth in legato/portamento mode glides. **Tie:** no new note; the held
  note continues.
- `303 VEL` sends nothing itself (it shapes the 303 channel's velocity).
- Needs `MidiSource` to gain `velocity` and `legato`, and `MidiOut` to support
  overlap. Tests go in `test_midi.cpp`.

## 6. UI

- Step LEDs on a 303 channel: green = note, dim green = tie, red = accent,
  yellow (both) = slide. The playhead shows as usual.
- Step view: a mini piano roll of the loop. Note heights, a bar for ties, a
  diagonal for slides, a dot above accents.
- VEL channel: the scope shows the CV (velocity steps or the sweep curve).
  The header shows `303 VEL ←CH n`.
- Paging: PAGE (key 31) switches the 5-parameter row between pages.
  It is generic, so any engine can have `NumPages`. `ParamInfo` tables grow to
  5 × pages.
- PATT button: see §3.3 (the stock pattern page; encoder press
  random-fills).
- Pattern editing: hold S1–S16 and turn the encoder = pitch of that
  step's note. While a step is held, F1 cycles NOTE/TIE/REST, F2 toggles
  accent, F3 toggles slide, F4 cycles octave DOWN/0/UP. Edits change the
  pattern slot in place. They follow the 303 rule: changing a step from rest
  to note inserts into the pitch list and shifts the later pitches. Edits are
  multi-field, so they go through `SharedState::commands`.

## 7. Build plan (one piece of work)

Everything in §2–§6 is built as one design: no interim versions, nothing
built only to be replaced. The shared pieces are designed in full first,
because everything else depends on them. Each step below ends with the tests
for that part passing, so the work can be committed along the way. The order
is for dependencies only; none of it is a throwaway stage.

1. **Shared structures** (`EngineCommon.h`, `Engines.h`):
    - `TickOut::events` and `stepSeconds`, `TickIn::link`;
    - `EngineDesc::linkPrev`; type stepping that skips VEL where it can't link;
    - taps (`TapInfo`, `TickOut::taps`) as in cross-modulation.md, if they
      are not already there;
    - **parameter pages**: `EngineDesc` gets a page count, `ParamInfo` tables
      grow to 5 × pages, and PAGE (key 31) switches pages in the UI. This is
      generic and used by any engine. PAGE is unused on hardware today. In
      the simulator a PAGE press saves a state JSON (the doc-screen tool,
      `ModLabSim.cpp`); that moves to SHIFT + PAGE.
    - the **pattern data**: 16 slots per `Channel`, the playing and edit
      pattern index, queued and latched switch requests, and a clipboard; in
      the snapshot and JSON, and saved to SD with the module;
    - `Command` kinds for pattern switch (synced, immediate, latched, cancel),
      copy, paste, init, random fill, undo and step edits.
2. **`engines/Acid.h`**: §3 playback (two lists, gate timing with the 2 ms
   off-latency, ties, slides with RC glide, triplet time, pattern switching
   at the end of the pattern) and random fill. Its `StateField` list,
   `stepClocks`.
3. **`engines/AcidVel.h`**: §4 accent model, STEP and ENV, accent line, edge
   order, quiet when unlinked. Its `StateField` list. `forecastLinked`.
4. **MIDI** (`MidiSource`, `MidiOut`, `ChannelMidi.h`, Web MIDI path):
   velocity from VEL, legato overlap for slides, no note for ties.
5. **UI** (`ModLabCore.h`, `Screen.h`): the pattern page while PATT is held
   (§3.3: S switch, T + S per channel, F1 LATCH, F2 SYNC, F3 COPY, F4 PASTE,
   F5 CANCEL, SHIFT + S edit pattern, SHIFT + F3 INIT, encoder press random
   fill), step editing with held S + F1–F4 + encoder, step LED
   colours, step view, page 2, the VEL header and the "restore prev channel
   to 303" message.
6. **Docs:** `doc/modlab/modes/303.md` and `303-vel.md`, the modes README,
   ARCHITECTURE §4 and §9. Doc-screen states (`303-default`, `303-edit`,
   `303-vel-default`, `303-vel-unlinked`) rendered with `./doc-screens.sh`,
   PNGs committed.
7. **Verify:** all tests pass and the existing golden checksum is unchanged.
   Builds for stm32 and sim. In the desktop simulator: scope and MIDI into a
   synth; check the accent build-up and slides by ear.

Out of scope (separate later work, not affected by this design): MUTATE
(like Vinx's Var), the 303's ~1.8 ms timing jitter, CV-input transpose,
pattern chaining (the 303's track mode), a slide gate output.

## 8. Tests (`test_engines.cpp`)

- Golden checksum of the existing engines **unchanged**. Add a separate
  `acidGolden` checksum (60 s of a 303 + VEL pair) once behaviour is settled.
- Random fill: the same seed gives the same pattern. Accent and slide rates
  over many fills are near 16 % and 18 %. No rest carries accent or slide.
- Patterns: PATT + S*n* switches every 303 channel to pattern *n* at the end
  of its current pattern (SYNC) or at once (immediate). T + S switches one
  channel. LATCH switches several together on release, and CANCEL drops
  queued switches. COPY on CH1 then PASTE on CH3 makes CH3 play the same
  notes, and later edits stay independent. All slots round-trip through the
  snapshot JSON.
- TRANSP and OCT shift every note by the right number of semitones.
- Gate timing: with a 120 ms step, the gate is high 62 ms (±1 tick); triplet
  62.5 %.
- Slide: the gate never falls between a slide note and the next note. CV
  reaches 95 % of the interval at about SLIDE ms. A non-slid note's CV jumps
  in one tick.
- Tie: no gate fall across a tie. Pitch unchanged.
- Slide between two equal pitches: one unbroken gate, no new note (MIDI: no
  new note-on).
- Velocity: a single accent at ACCENT 100 % with SWEEP 0 is 2× NORM (clamped
  to 5 V).
- Pitch-list consumption: with time list N,T,R,N the 2nd note plays pitch[1].
- Accent build-up: four consecutive 16th accents at 120 BPM give strictly
  rising peaks. SWEEP 0 gives equal peaks. After a 1 s gap the peak is back
  to the first-accent level. Slower tempo builds less than faster.
- Accent line: high across accented note + tie + rest, falls at the next
  unaccented note.
- Accent on a slid-into note: the accent line rises, but there is no new
  envelope pulse. Its velocity is lower than the same accent on a fresh
  note.
- Edge order: the VEL accent gate and velocity change in the tick before the
  303 gate rises.
- Linking: VEL is not selectable on CH1 or after a non-303 channel. Unlinked
  VEL outputs 0 V and gate low.
- Forecast of a 303 channel equals its real run (no randomness in playback).

## 9. Decisions

1. Page 1: TRANSP / LENGTH / TIME / OCT / SLIDE. Page 2: RATE / SCALE.
   Patterns are on the PATT button. Random fill is an action, not
   parameters.
2. One build (§7), no phases.
3. The 303's two-list pattern model (pitch list + time list).
4. VEL gate = the accent line, on/off (the gates have no varied levels). No
   slide output: the slide is already in the pitch CV.
5. Unlinked VEL keeps its type and params and goes quiet; its screen says
   "restore prev channel to 303".

6. Patterns follow the stock PER|FORMER workflow: 16 slots per channel;
   PATT + S switches all 303 channels, PATT + T + S one channel; LATCH, SYNC,
   CANCEL; SHIFT + S picks the edit pattern; COPY/PASTE move patterns between
   channels.

## 10. Sources

- Julian Schmidt, *Analysis of the µPD650C-133 CPU timing* (logic-analyser
  measurements of an original 303 CPU):
  http://sonic-potions.com/Documentation/Analysis_of_the_D650C-133_CPU_timing.pdf
- Robin Whittle, *Devil Fish manual* (slide RC, accent sweep modes, C13,
  MEG/VEG times, CV levels): https://www.firstpr.com.au/rwi/dfish/Devil-Fish-Manual.pdf
- Robin Whittle, *TB-303's unique characteristics* (accent sweep circuit):
  https://www.firstpr.com.au/rwi/dfish/303-unique.html
- Roland TB-03 owner's manual (pattern model, triplets, CV −1..+7 V, gate
  +12 V): https://static.roland.com/assets/media/pdf/TB-03_eng03_W.pdf
- tinyloops TB-303 pages (pitch/time list rules, triplet lengths, accent):
  https://www.tinyloops.com/tb303/quick_results.html ,
  https://www.tinyloops.com/tb303/pattern_write.html ,
  https://www.tinyloops.com/tb303/sound_accent.html
- TB-3PO (generator rules, glide, gate): wiki
  https://github.com/Logarhythm1/O_C-HemisphereSuite/wiki/TB-3PO , source
  https://github.com/djphazer/O_C-Phazerville/blob/main/software/src/applets/TB3PO.h
- Open303 (slide time 60 ms, accent decay 200 ms, velocity ≥ 100 = accent):
  https://github.com/RobinSchmidt/Open303
- KVR Open303 thread (glide "follow" vs "retain", slide strobe):
  https://www.kvraudio.com/forum/viewtopic.php?p=7445746 ,
  https://www.kvraudio.com/forum/viewtopic.php?p=8703542
- audionerd/acid (crow + x0x-heart, separate gate/accent/slide outputs):
  https://github.com/audionerd/acid
- Robin Whittle, *Investigating the Slide function of the TB-303* (slide
  window): https://www.firstpr.com.au/rwi/dfish/303-slide.html
- Sound On Sound: Behringer TD-3-MO review (cumulative accent sweep, pitch and
  time as separate processes) https://www.soundonsound.com/reviews/behringer-td-3-mo ;
  Twisted Electrons Acid8 MkII review (slide as overlapping MIDI notes)
  https://www.soundonsound.com/node/4914581 ; Freebass FB383 review (accent at
  velocity ≥ 120) https://www.soundonsound.com/reviews/freeform-analogue-technologies-freebass-fb383 ;
  Roland MC-202 review https://www.soundonsound.com/reviews/roland-mc202 .
  Sound On Sound has no article measuring the 303's own sequencer.
- Emulator accent-capacitor models: jc303 #74 https://github.com/midilab/jc303/pull/74 ,
  db303 #2 https://github.com/dfl/db303/pull/2
- Slide into a rest (community TD-3 tools): https://github.com/duhanov/td3-seq ,
  https://303box.com/td3-usb-transfer-lab.html
- Modwiggler (read in a browser, plus the forum's own search). Threads:
  "303 circuit modelling" t=289244 (a measured 303: accent low-pass "with a
  diode in it, so the cv build over time"), "TB-303/RE-303 sequencer: why so
  freakin' weird?" t=220138 (slide between equal pitches = one long note),
  "303 slide" t=120397, "Recreating TB-303 slides on a modular" t=131016,
  "tb-303 accent in modular" t=10885 (accents should "retrigger in mid decay
  so that multiple accents in sequence have a higher floor"), "TB Style Slide
  per Step?" t=20464, "RE-303 Opinions" t=228646, "TB-303 CPU upgrade" t=56692.
  Posts: p=1558943 (slide capacitor follows the CV: "follow"), p=1569077
  (pitch latch strobe drives the slide mux), p=1574608 (no slide on a rest),
  p=3507177 (Logarhythm's 50 % gate + slide recipe), p=3622992 (accent ≈ 2×
  louder, decay ≈ 220 ms), p=2316194 (TT-303 accent line), p=4252047 (slide
  between equal notes = tie), p=4457618 (Vinx PER|FORMER acid generator, slide
  time).
  Third round: "TM3030 Accent latching?" p=321975 (Synthbuilder: accent on a
  slid note doesn't retrigger), p=3141382 (Synthbuilder: accent envelope
  grows when retriggered; resonance opens the filter more), "Implementing
  303-slides correctly via MIDI" p=2719136 (the "slide before the note" myth),
  p=4353210 (TB-EFA needs accent high with the gate), p=3398493 (slide on
  while the gate is high doesn't retrigger), p=915570 (3.5 of 6 pulses claim),
  p=817067 (slide is in hardware, independent of tempo).
  Searched with no answer: "slid note rest gate", "accent on slide 303",
  "303 triplet 15 steps", "x0xb0x slide rest", "slide before rest".
- Vinx77's PER|FORMER fork, acid generator: https://github.com/vinxscorza/performer ,
  https://github.com/VinxScorza/performer/blob/master/CHANGELOG.md
- Not readable: the synth-diy "TB303 Slide" thread (2012, bot-blocked).
