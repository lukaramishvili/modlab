# ModLab modes

Each of ModLab's 8 channels runs one **mode** (engine). A channel drives
**CV out n** and **Gate out n**.

| Mode | Status | What it does | Page |
|---|---|---|---|
| OFF | implemented | output 0 V, gate low | (below) |
| LFO | implemented | free-running low-frequency oscillator, 6 shapes | [lfo.md](lfo.md) |
| CHAIN | implemented (untested on the module) | clocked waveforms of different lengths in a row, tapped in like on the Acid Rain Maestro; one-shot | [chain.md](chain.md) |
| TURING | implemented | clocked looping/random shift-register melody, quantized | [turing.md](turing.md) |
| SLEW | implemented | clock-synced glide towards a CV input or another channel's output | [slew.md](slew.md) |
| RANDOM | implemented | clocked random voltages whose glides land exactly on the step | [random.md](random.md) |
| 303 | implemented | a TB-303 style sequencer: stored patterns, accent, slide, the 303's gate and slide | [303.md](303.md) |
| 303 VEL | implemented | the velocity and accent line of the 303 channel before it, with the 303's accent build-up | [303-vel.md](303-vel.md) |

Random voltages come from RANDOM (clocked, with on-time glides), the LFO's
**S&H** shape (free-running) and the Turing machine with FLIP at 50 %
(clocked, quantized).

## Common to all modes

### Controls

| Module | Browser simulator | Action |
|---|---|---|
| T1–T8 | Q W E R T Y U I | select a channel |
| F1–F5 | F1–F5 | select one of the 5 parameters shown at the bottom of the screen |
| tap PAGE | Left Alt | parameter pages (on release), for modes with more than 5 (303): once = page 1, twice quickly = page 2; each channel keeps its page ([303.md](303.md#parameters)) |
| turn encoder | mouse wheel | change the selected parameter |
| SHIFT + turn | Left Shift + wheel | change it in steps of 10 |
| hold encoder + turn | hold Space + wheel | change the channel's mode: OFF → LFO → CHAIN → TURING → SLEW → RANDOM → 303 → 303 VEL (303 VEL only right after a 303 channel) |
| tap S1–S16 | A–K / Z–M, comma | TURING: that step's gate on / off, only that step changes (green LED = on; [steps-on-off.md](../features/steps-on-off.md)); 303: note ↔ rest |
| tap S1–S16 on 303 VEL | A–K / Z–M, comma | that step's accent on / off, in the 303's playing pattern ([303-vel.md](303-vel.md#placing-accents)) |
| SHIFT + tap S1–S16 | Left Shift + the key | TURING: write the gate into the machine (the next 7 notes move too) |
| hold S1–S16 + F4 + turn | hold the key + F4 + wheel | TURING: the step's own note (first detent: the previous step's note) |
| hold S1–S16 + F2 + turn | hold the key + F2 + wheel | TURING: the step's level |
| hold S1–S16 + F5 | hold the key + F5 | TURING: clear the step's edits |
| hold S1–S16 + turn | hold the key + wheel | 303: the note's pitch |
| hold S1–S16 + F1–F4 | hold A–K … + F1–F4 | 303: NOTE/TIE/REST, accent, slide, octave ([303.md](303.md#editing-steps)); TURING: see above |
| S1–S16, tap PATT, PERF on a CHAIN channel | A–K / Z–M, comma, 3, 4 | waveforms, lengths and modifiers; S16 builds a chain ([chain.md](chain.md#controls)) |
| hold PATT | hold 3 | the pattern page: S1–S16 switch patterns, F1–F5 LATCH, NOW, COPY, PASTE, CANCEL, encoder press = random fill ([303.md](303.md#the-pattern-page-hold-patt)) |
| hold T1–T8 | hold Q–I | the parameter row shows that channel's strip: GLIDE, POLAR, LEVEL ([channel-strip.md](../features/channel-strip.md)) |
| hold T1–T8 + F1–F3 | hold Q–I + F1–F3 | choose GLIDE, POLAR or LEVEL |
| hold T1–T8 + turn | hold Q–I + wheel | edit it: GLIDE CCW slows rises, CW slows falls ([glide.md](../features/glide.md)); POLAR BI/UNI; LEVEL 5 % a detent (SHIFT: 1 %) |
| hold TEMPO + turn | hold 2 + wheel | the internal clock's tempo, 1 BPM a detent; also push the encoder (hold Space): 0.1 BPM; SHIFT: ×10 ([tempo.md](../features/tempo.md)) |
| PLAY | 1 | pause / continue the whole module ([play-pause.md](../features/play-pause.md)) |
| SHIFT + PLAY | Left Shift + 1 | playback back to step 1, every channel |
| SHIFT + F1–F5 | Left Shift + F1–F5 | choose that parameter's cross-mod source ([cross-modulation](#cross-modulation)) |
| hold F1–F5 + turn | hold F1–F5 + wheel | a modulated parameter's amount |
| PAGE + T3 (ROUTING) | Left Alt + E | send the selected channel's CV to another channel's parameter |
| PAGE + T4 (MIDI OUTPUT) | Left Alt + R | open the MIDI page ([midi-page.md](../features/midi-page.md)) |
| MIDI page: SHIFT + F4 | Left Shift + F4 | the note velocity's source; hold F4 + turn: its amount ([midi-velocity-source.md](../features/midi-velocity-source.md)) |
| PAGE + S1 (STEPS) | Left Alt + A | back to the main view from the MIDI page or a picker |
| PAGE + T1 (PROJECT) | Left Alt + Q | save to the SD card now ([sd-card-storage.md](../features/sd-card-storage.md)) |
| CLK IN | F10 (toggles a running clock) | clock for clocked modes |
| RST IN | F11 | reset all channels |
| CV1–CV4 IN | the CV IN knobs below the panel (drag) | −5…+5 V for SLEW's SOURCE, cross-mod and velocity sources ([cv-inputs.md](../features/cv-inputs.md)) |

**Behaviour**

- **Changing mode resets that channel's parameters to the mode's defaults.**
  Per-step levels, 303 patterns and chains are kept.
- **Saved automatically** to the SD card (5 s after the last edit) and loaded
  at power-on. Without a card, or the first time, the default patch: CH1
  LFO, CH2 TURING, the rest OFF.
- **Output range:** −5 V to +5 V, hard-clipped. Volts are converted with the
  module's stored CV calibration (1 V/oct accurate on hardware; default
  calibration in the simulator).
- **Clock:** rising edges on CLK IN. If no clock arrives for 2 s, ModLab
  switches to its **internal clock: 16th notes at TEMPO** (120 BPM = 8 Hz by
  default; hold TEMPO + turn, [tempo.md](../features/tempo.md)). Only
  clocked modes use it; the LFO is free-running.
- **Reset:** a rising edge on RST IN resets every channel's phase, step
  counter and clock divider (see each mode for details).
- **Engine rate:** everything is computed every 1 ms. The screen and LEDs
  update at 50 fps.
- **Screen:** the header shows the channel, mode and current output voltage,
  and for a moment GLIDE, PAUSED or a save notice. The middle shows a scope of
  the selected channel: the past solid on the left, a dotted forecast on the
  right; or step levels while a step button is held. 303 and 303 VEL show
  the pattern's steps in fixed places instead, with a moving playhead
  ([303.md](303.md#the-screen)). The bottom row shows
  the 5 parameters, the selected one inverted with its cross-mod source tag;
  a line under a modulated parameter shows its value now.
- **LEDs:** a track LED (T1–T8) is green when its channel is selected and red
  while that channel's gate is high. The S LEDs of a TURING channel: green =
  step on, red = the step playing; of a 303 channel: green = a note or tie,
  red = the step playing; with PATT held: the pattern slots. PLAY: green running, red paused. F1–F5
  have no LEDs.
- **MIDI out:** from the MIDI OUT jack (the desktop simulator: a virtual MIDI
  port named "ModLab"; the browser simulator: Web MIDI, with **Enable MIDI**
  and a port list above the screen, in Chrome, Edge and Firefox). Each channel has a
  **MIDI page**, see below. By default channel *n* sends on MIDI channel *n*:
  TURING plays notes, the LFO sends CC 1 (it can play notes too: NOTE on its MIDI page). At start-up ModLab sends All Notes
  Off on all 16 MIDI channels; changing a channel's mode, MIDI channel or
  MIDI settings, or RST IN, ends its held note.

A printable summary of all controls: [cheatsheet/modlab-cheatsheet.pdf](../cheatsheet/modlab-cheatsheet.pdf).

Every feature's page: [features/README.md](../features/README.md).

### Play / pause

**PLAY** pauses the whole module: no channel advances, every CV holds where
it is, every gate goes low and held MIDI notes end. Clock pulses that arrive
while paused are ignored, so nothing jumps ahead on resume. The header shows
**PAUSED**, the scopes stand still, and the PLAY LED turns red (green while
running). PLAY again continues from where each channel stopped.
**SHIFT + PLAY** puts every channel back to its start (step 1), without
changing play / pause. After power-on the module is always stopped, on step 1:
press PLAY.
More: [features/play-pause.md](../features/play-pause.md).

![Paused](../screens/paused-screen.png)

### Cross-modulation

Any parameter can follow a **source**: another channel's CV or gate, one of
its taps (LFO PHASE and QUAD, TURING RAW and BIT, 303 ACC and SLD, 303 VEL's VEL), one of its parameters, or
CV IN 1–4. One source per parameter.

- **SHIFT + F*x*:** choose parameter *x*'s source. Tiles: NONE, CH1–CH8 (live
  mini-scopes), CV IN 1–4. Turn to move, click to open a channel's sources,
  click again to choose. T1–T8 jump straight to a channel's sources.
- **PAGE + T3** (printed ROUTING): send the selected channel's CV to a
  parameter of another channel. T1–T8 choose the channel (it opens on the
  next one); click a parameter to send there, click it again to remove.
- **Hold F*x* + turn:** the amount, −100…+100 % (5 % a detent, SHIFT 1 %). The
  column shows the source and amount while held.
- A SHIFT tap, or PAGE + S1, closes a picker.

The amount dial has two zones. Clockwise **adds** the source, counter-
clockwise **subtracts** it: up to ±50 % the effect grows to the source's full
swing (half the parameter's range either way); from there to ±100 % it blends
into **the source alone**, so at +100 % the parameter follows the source over
its whole range (inverted at −100 %). The base value stays what you set.

The selected column shows its source's tag (e.g. "1C"), and a line along the
bottom of every modulated column shows its value now. Sources are read as of
the previous millisecond, so loops (a channel modulating itself) are safe.
Plan and details: [features/cross-modulation.md](../features/cross-modulation.md).

![Source picker](../screens/xmod-source-channels-screen.png)
![A channel's sources](../screens/xmod-sources-screen.png)
![Destination picker](../screens/xmod-destination-screen.png)
![Hold F + turn: the amount](../screens/xmod-amount-screen.png)

### Saving (SD card)

ModLab saves the whole patch, including TURING loops, to the SD card by
itself and loads it at power-on. PAGE + T1 saves at once. Details and how it
spares the card: [features/sd-card-storage.md](../features/sd-card-storage.md).

### The MIDI page (PAGE + T4)

PAGE + T4 (printed MIDI OUTPUT on the panel) opens the MIDI page of the
selected channel; **PAGE + S1** (printed STEPS) goes back to the main view.
T1–T8 switch channel while it is open. One tile per setting, each with an icon above its name and value; F1–F5
select a setting and the encoder changes it (SHIFT = ×10). The line under
the tiles says what the selected setting means; the header's right corner
shows what's being sent now ("NOTE C4", "CC74 97"), as does the main view's
header. Details: [features/midi-page.md](../features/midi-page.md).

| F | Setting | Values |
|---|---|---|
| F1 | MODE | OFF, NOTE, CC (any mode) |
| F2 | CHAN | MIDI channel 1–16 |
| F3 | CC | controller 0–119, shown with its standard MIDI name ("CC 74 CUTOFF (BRIGHTNESS)"); 120–127 are channel mode messages and can't be chosen |
| F4 | VEL | note velocity 1–127, or from a source (below) |
| F5 | THRESH | NOTE mode: GATE (TURING, LFO: their own gates) or −5.0…+5.0 V: a note while the CV is above it, a new one on each clocked step |

Changing a channel's mode picks its natural MIDI mode (NOTE for TURING, else
CC) and THRESH default (GATE for TURING and the LFO, else 0.0 V) unless MIDI
is OFF for that channel, which stays OFF.

**Velocity from a source.** **SHIFT + F4** opens the cross-modulation source
picker for the velocity (any channel's CV, gate, taps or parameters, or CV
IN 1–4); **hold F4 + turn** sets the amount. A new source starts at +100 %:
the velocity follows the source alone over 1–127. Each note reads it as it
plays. Details: [features/midi-velocity-source.md](../features/midi-velocity-source.md).

![MIDI page, velocity from CH4 RANDOM](../screens/midi-velocity-source-screen.png)

![MIDI page, TURING notes](../screens/midi-notes-screen.png)
![MIDI page, LFO on CC 74](../screens/midi-cc-screen.png)

More: [features/midi-page.md](../features/midi-page.md).

## GLIDE (every mode)

More: [features/glide.md](../features/glide.md).

Each channel has a GLIDE setting, −100 % to +100 %, applied after its mode:
hold its T button and turn. CCW (RISE) slows rising changes, CW (FALL) slows
falling ones; the other direction stays instant. The glide time is |GLIDE| %
of one step: RATE × the clock period for TURING, one clock period for the
other modes. So it settles before the next step at any tempo. The header shows GLIDE while it is set, and while
the T button is held.

![Holding T2 shows GLIDE; RISE 60 % slews rising steps](../screens/glide-rise.png)

*Hold T2 and turn the encoder counter-clockwise: GLIDE RISE 60 % on CH2.*

## OFF

The channel outputs 0 V with its gate low and sends no MIDI. It has no parameters. Use it to
free an output or to silence a channel without losing its per-step levels.

## Adding a mode

See `ARCHITECTURE.md` (§8 conventions, §9 roadmap item 3: refactor engines
into classes before adding the 4th). Every mode needs a page here with the
same sections as [lfo.md](lfo.md), and at least one screenshot: a state in
[../screens/](../screens/README.md) and `./doc-screens.sh`.
