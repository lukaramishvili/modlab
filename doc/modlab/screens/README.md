# Doc screenshots

Each `<name>.json` here is a module state ([format](../features/state-snapshot.md)).
Two images are rendered from it, both generated (don't edit them):

- `<name>.png`: the **whole module**, 1078 × 801. The simulator's panel
  artwork with the screen, the LEDs and held buttons as the module would show
  them, plus the state's `"panel"` marks: extra pressed buttons, an encoder
  arrow, patch cables (`src/apps/modlab/ModulePanel.h`).
- `<name>-screen.png`: the **screen alone**, 768 × 192, for close-ups.

The screen and the LEDs come from the module's own code (`Screen.h`:
`Screen::draw`, `panelLeds`), so they show exactly what the module would.

```
./doc-screens.sh            # render: writes the PNGs that changed, deletes PNGs without a .json
./doc-screens.sh --check    # what CI runs: fails if a PNG is out of date or missing
```

It needs a C++17 compiler and the nanovg submodule (for `stb_image`, to read
the panel artwork), and takes a few seconds, mostly compiling. Run it after
changing the screen, the LEDs, an engine's parameters or formatting, or a
state file, and **commit the PNGs together with that change**. CI fails while
a committed image doesn't match the code.

## Adding a screenshot

1. Write `<mode>-<what>.json`, or capture one in the desktop simulator: set
   it up, press Left Shift + Left Alt (SHIFT + PAGE), and move the `modlab-state-<n>.json` it
   writes here.
2. Run `./doc-screens.sh`.
3. Link the PNG from the doc page: `![caption](../screens/<name>.png)`, or
   `<name>-screen.png` for the screen alone.

## Hands and cables: `"panel"`

What a doc image shows on the panel beyond the module state. It's only read
from files, never captured.

```json
"panel": { "press": ["F2"], "turn": "cw", "patch": ["CLK IN", "CV1", "GATE1"] }
```

| Key | Draws |
|---|---|
| `press` | buttons drawn pressed, with a blue ring: `S1`–`S16`, `T1`–`T8`, `F1`–`F5`, `PLAY`, `TEMPO`, `PATT`, `PERF`, `PREV`, `NEXT`, `SHIFT`, `PAGE`, `ENCODER` |
| `turn` | an arrow over the encoder: `"cw"` or `"ccw"` |
| `patch` | a cable plug in each jack, coloured by its order in the list: `MIDI IN`, `MIDI OUT`, `CLK IN`, `RST IN`, `CLK OUT`, `RST OUT`, `CV1 IN`–`CV4 IN`, `GATE1`–`GATE8`, `CV1`–`CV8` |

Buttons the UI state holds are drawn pressed without being listed:
`ui.heldStep` (S button), `ui.heldTrack` (T button), `ui.shiftHeld`,
`ui.encoderHeld`. Unknown names are an error, so a typo can't silently drop a mark.

A hand-written state needs only the patch. Give it `"run": <seconds>` to run
the module forward before drawing, so the scope has a trace. That uses the
internal 8 Hz clock and a fixed seed, so it renders the same every time.
Keys the reader doesn't know are skipped, so `"caption"` is free text for
your own notes.

```json
{
  "version": 1,
  "caption": "LFO S&H at 2.2 Hz",
  "run": 6,
  "ui": { "channel": 0, "param": 0 },
  "channels": [ { "type": "LFO", "params": [5, 90, 40, 0, 50] } ]
}
```

Every engine must appear on at least one screen (as the selected channel's
mode), or the render fails. That way a new mode can't ship without one.

| State | Shows | Used in |
|---|---|---|
| `lfo-default` | the power-on LFO, cable in CV1 | [LFO](../modes/lfo.md) |
| `lfo-sample-hold` | S&H shape, cables in CV1 and GATE1 | [LFO](../modes/lfo.md) |
| `chain-default` | CHAIN looping one waveform | [CHAIN](../modes/chain.md) |
| `chain-build` | building 4+3 | [CHAIN](../modes/chain.md) |
| `chain-playing` | a chain of 4+3+1 steps | [CHAIN](../modes/chain.md) |
| `turing-default` | the power-on Turing machine, cables in CV2 and GATE2 | [TURING](../modes/turing.md) |
| `turing-step-levels` | hold S5 + F2 + turn: the step view, levels | [TURING](../modes/turing.md) |
| `turing-step-edits` | hold S5 + F4: a step's own note, a tapped gate | [step edits](../features/steps-on-off.md) |
| `glide-rise` | hold T2 + turn CCW: GLIDE RISE 60 % | [modes](../modes/README.md) |
| `channel-strip` | hold T4 + F3: LEVEL 60 % on RANDOM, POLAR UNI | [channel strip](../features/channel-strip.md) |
| `slew-portamento` | SLEW following CH2's Turing melody (TRACK, EXP) | [SLEW](../modes/slew.md) |
| `slew-sampled-lfo` | SLEW sampling CH1's LFO (STEP, LIN, /2) | [SLEW](../modes/slew.md) |
| `random-smooth` | RANDOM, GLIDE 100 %, SMOOTH | [RANDOM](../modes/random.md) |
| `random-stepped` | RANDOM, GLIDE 30 %, LIN, UNI, gate above +2.5 V | [RANDOM](../modes/random.md) |
| `midi-threshold` | MIDI page, F5 THRESH +1.0 V on a RANDOM channel | [MIDI page](../features/midi-page.md) |
| `tempo` | hold TEMPO + turn: 98.5 BPM in the header | [tempo](../features/tempo.md) |
| `cv-in-slew` | CV1 IN at +1.5 V, SLEW ramping to it | [CV inputs](../features/cv-inputs.md) |
| `midi-velocity-source` | MIDI page, VEL from CH4 RANDOM | [MIDI velocity](../features/midi-velocity-source.md) |
| `midi-velocity-picker` | MIDI page, SHIFT + F4: the velocity's source picker | [MIDI velocity](../features/midi-velocity-source.md) |
| `303-default` | CH1 303 + CH2 303 VEL, patched | [303](../modes/303.md) |
| `303-mode-select` | hold the encoder + turn on CH2: 303 VEL | [303](../modes/303.md#quick-start), [303 VEL](../modes/303-vel.md) |
| `303-patched` | two acid lines on CH1–CH4, every jack patched | [303](../modes/303.md#quick-start), [303 VEL](../modes/303-vel.md#patching) |
| `303-page2` | PAGE: RATE and SCALE | [303](../modes/303.md#parameters) |
| `303-triplet` | TIME 3/4, LENGTH 12 | [303](../modes/303.md#parameters) |
| `303-pattern-page` | hold PATT: P1 plays, P3 queued | [303](../modes/303.md#the-pattern-page-hold-patt) |
| `303-pattern-edit` | PATT + SHIFT + S4: edit P4 while P1 plays | [303](../modes/303.md#the-pattern-page-hold-patt) |
| `303-pattern-latch` | PATT + F1 LATCH held, T3 + S2 | [303](../modes/303.md#the-pattern-page-hold-patt) |
| `303-step-edit` | hold S5: the step framed, its settings | [303](../modes/303.md#editing-steps) |
| `303-step-accent` | hold S2 + F2: accent | [303](../modes/303.md#editing-steps) |
| `303-step-slide` | hold S4 + F3: slide | [303](../modes/303.md#editing-steps) |
| `303-roots` | NEXT: root 2 of 3 | [303](../modes/303.md#roots-transposing-a-pattern) |
| `303-root-add` | SHIFT + NEXT, turn: a 4th root | [303](../modes/303.md#roots-transposing-a-pattern) |
| `303-empty` | a new 303: empty, with a hint | [303](../modes/303.md#quick-start) |
| `303-gen` | PERF: GEN, page 1 | [303](../modes/303.md#gen-generating-a-pattern) |
| `303-gen-page2` | GEN, page 2: RHYTHM OFFBT | [303](../modes/303.md#gen-generating-a-pattern) |
| `303-xmod` | hold F1 + turn: ROOT from CH3's LFO | [303](../modes/303.md#cross-modulation) |
| `303-midi` | the 303's MIDI page: NOTE, THRESH GATE | [303](../modes/303.md#midi) |
| `303-vel` | 303 VEL, MODE STEP | [303 VEL](../modes/303-vel.md) |
| `303-vel-env` | 303 VEL, MODE ENV: the sweep | [303 VEL](../modes/303-vel.md) |
| `303-vel-unlinked` | 303 VEL after an LFO: RESTORE PREV CHANNEL TO 303 | [303 VEL](../modes/303-vel.md#linking) |
