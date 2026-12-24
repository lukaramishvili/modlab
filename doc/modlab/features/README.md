# ModLab features

One page per feature: what it does, how to use it, the exact behaviour, and
where it lives in the code. The modes (engines) have their own pages in
[../modes/](../modes/README.md); the full control list is in
[../modes/README.md](../modes/README.md#controls).

| Feature | Controls | Status | Page |
|---|---|---|---|
| Cross-modulation | SHIFT + F1–F5, PAGE + T3, hold F + turn | implemented | [cross-modulation.md](cross-modulation.md) ([mock-up](cross-modulation-mockup.html)) |
| MIDI page (notes from any mode, THRESH) | PAGE + T4, F1–F5, PAGE + S1 back | implemented | [midi-page.md](midi-page.md) |
| MIDI out (hardware, desktop, browser) | MIDI OUT jack / virtual port / Web MIDI | implemented | [desktop-midi-out.md](desktop-midi-out.md) |
| Saving to the SD card | automatic, PAGE + T1 now | implemented | [sd-card-storage.md](sd-card-storage.md) |
| Play / pause | PLAY, SHIFT + PLAY | implemented | [play-pause.md](play-pause.md) |
| Tempo (internal clock) | hold TEMPO + turn (pushed: 0.1 BPM) | implemented | [tempo.md](tempo.md) |
| Step edits: gates on / off, notes | tap S1–S16, hold S + F4 + turn | implemented (TURING) | [steps-on-off.md](steps-on-off.md) |
| Cheatsheet to print | [PDF](../cheatsheet/modlab-cheatsheet.pdf), source [HTML](../cheatsheet/modlab-cheatsheet.html), `cheatsheet/make-pdf.sh` | implemented | |
| Patterns (303, CHAIN) | hold PATT: S1–S16, F1–F5, encoder | implemented | [../modes/303.md](../modes/303.md#patterns) |
| Parameter pages | PAGE | implemented (303) | [../modes/303.md](../modes/303.md#parameters) |
| 303 sequencer: research and design | | implemented | [303-plan.md](303-plan.md) |
| Channel strip (GLIDE, POLAR, LEVEL) | hold T1–T8, F1–F3, turn | implemented | [channel-strip.md](channel-strip.md) |
| GLIDE | hold T1–T8 + turn (strip F1) | implemented | [glide.md](glide.md) |
| CV inputs as sources | CV1–CV4 IN (simulator: the knobs below the panel) | implemented (untested on the module) | [cv-inputs.md](cv-inputs.md) |
| MIDI note velocity from a source | MIDI page: SHIFT + F4, hold F4 + turn | implemented | [midi-velocity-source.md](midi-velocity-source.md) |
| Doc screenshots | `./doc-screens.sh`, SHIFT + PAGE in the simulator saves a state | implemented | [doc-screenshots.md](doc-screenshots.md) |
| Whole-module state as JSON (doc screenshots, saves) | `./doc-screens.sh` | implemented | [state-snapshot.md](state-snapshot.md) |
| Look-ahead slew | | plan | [../lookahead-slew.md](../lookahead-slew.md) |
| Engine refactor (engine table) | | done | [../engine-refactor.md](../engine-refactor.md) |

## Pages and navigation

| Where | Open with | Back to the main view |
|---|---|---|
| Main view (scope + 5 parameters) | at power-on | |
| MIDI page | PAGE + T4 (printed MIDI OUTPUT) | PAGE + S1 (printed STEPS) |
| Source picker | SHIFT + F1–F5 (SHIFT + F4 on the MIDI page: velocity, [midi-velocity-source.md](midi-velocity-source.md)) | encoder click on a choice, a SHIFT tap, PAGE + S1, or an F button |
| Destination picker | PAGE + T3 (printed ROUTING) | encoder click, a SHIFT tap, PAGE + S1, or PAGE + T3 again |
| Pattern page | hold PATT | release PATT |
| Parameter page 2 (303) | PAGE twice quickly | PAGE once |

PAGE + a T or S button opens the page printed on the panel, as on the stock
firmware: ROUTING (PAGE + T3) routes, MIDI OUTPUT (PAGE + T4) opens the MIDI
page, STEPS (PAGE + S1) goes back to the steps / main view. The other T and S
buttons do nothing while PAGE is held. PAGE alone switches the parameter page
when it is released, and only if nothing else was pressed or turned meanwhile.
PROJECT (PAGE + T1) saves the one patch for now; it will open the presets
screen once there are several.

## Writing a feature page

- Start with one paragraph saying what it does, then **Using it** (controls,
  as a table where there are several), then **Behaviour** (exact rules,
  edge cases), then **In the code** (files, the tests that cover it), and
  limits or plans last.
- Name buttons as printed on the panel (T1, S1, F1, PLAY, SHIFT), and give the
  simulator keys where they help.
- Show the screen: add a state in [../screens/](../screens/README.md), run
  `./doc-screens.sh`, and link the `-screen.png` (screen alone) or `.png`
  (whole module).
- Add the page to the table above, and its controls to
  [../modes/README.md](../modes/README.md#controls) and
  [src/apps/modlab/README.md](../../../src/apps/modlab/README.md).
