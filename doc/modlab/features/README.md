# ModLab features

One page per feature: what it does, how to use it, the exact behaviour, and
where it lives in the code. The modes (engines) have their own pages in
[../modes/](../modes/README.md); the full control list is in
[../modes/README.md](../modes/README.md#controls).

| Feature | Controls | Status | Page |
|---|---|---|---|
| Cross-modulation | SHIFT + F1–F5, SHIFT + T3, hold F + turn | implemented | [cross-modulation.md](cross-modulation.md) ([mock-up](cross-modulation-mockup.html)) |
| MIDI page (notes from any mode, THRESH) | SHIFT + T4, F1–F5, SHIFT + S1 back | implemented | [midi-page.md](midi-page.md) |
| MIDI out (hardware, desktop, browser) | MIDI OUT jack / virtual port / Web MIDI | implemented | [desktop-midi-out.md](desktop-midi-out.md) |
| Saving to the SD card | automatic, SHIFT + T1 now | implemented | [sd-card-storage.md](sd-card-storage.md) |
| Play / pause | PLAY, SHIFT + PLAY | implemented | [play-pause.md](play-pause.md) |
| Tempo (internal clock) | hold TEMPO + turn (pushed: 0.1 BPM) | implemented | [tempo.md](tempo.md) |
| Step edits: gates on / off, notes | tap S1–S16, hold S + F4 + turn | implemented (TURING) | [steps-on-off.md](steps-on-off.md) |
| Patterns (303) | hold PATT: S1–S16, F1–F5, encoder | implemented | [../modes/303.md](../modes/303.md#patterns) |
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
| MIDI page | SHIFT + T4 (printed MIDI OUTPUT) | SHIFT + S1 (printed STEPS) |
| Source picker | SHIFT + F1–F5 (SHIFT + F4 on the MIDI page: velocity, [midi-velocity-source.md](midi-velocity-source.md)) | encoder click on a choice, a SHIFT tap, SHIFT + S1, or an F button |
| Destination picker | SHIFT + T3 (printed ROUTING) | encoder click, a SHIFT tap, SHIFT + S1, or SHIFT + T3 again |
| Pattern page | hold PATT | release PATT |
| Parameter page 2 (303) | PAGE | PAGE again |

The panel's printed second functions are used where they fit: PROJECT
(SHIFT + T1) saves, ROUTING (SHIFT + T3) routes, MIDI OUTPUT (SHIFT + T4)
opens the MIDI page, STEPS (SHIFT + S1) goes back to the steps / main view.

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
