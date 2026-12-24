# ModLab features

What works the same in every mode. The modes have
[their own pages](../modes/README.md), and every button is in
[controls](../controls.md).

| Feature | Controls | Status | Page |
|---|---|---|---|
| Cross-modulation | SHIFT + F1–F5, PAGE + T3, hold F + turn | implemented | [cross-modulation](cross-modulation.md) ([mock-up](cross-modulation-mockup.html)) |
| MIDI page (notes from any mode, THRESH) | PAGE + T4, F1–F5, PAGE + S1 back | implemented | [MIDI page](midi-page.md) |
| Saving to the SD card | automatic, PAGE + T1 now | implemented | [SD card](sd-card-storage.md) |
| Play / pause | PLAY, SHIFT + PLAY | implemented | [play / pause](play-pause.md) |
| Tempo (internal clock) | hold TEMPO + turn (pushed: 0.1 BPM) | implemented | [tempo](tempo.md) |
| Step edits: gates on / off, notes | tap S1–S16, hold S + F4 + turn | implemented (TURING) | [step edits](steps-on-off.md) |
| Roots: transposing a pattern (303) | NEXT / PREV, SHIFT + NEXT / PREV, F1 | implemented (untested on the module) | [303](../modes/303.md#roots-transposing-a-pattern) |
| GEN: generating a pattern (303) | PERF, F1–F5, encoder | implemented (untested on the module) | [303](../modes/303.md#gen-generating-a-pattern) |
| Patterns (303, CHAIN) | hold PATT: S1–S16, F1–F5, encoder | implemented | [303](../modes/303.md#patterns) |
| Parameter pages | PAGE | implemented (303) | [303](../modes/303.md#parameters) |
| Channel strip (GLIDE, POLAR, LEVEL) | hold T1–T8, F1–F3, turn | implemented | [channel strip](channel-strip.md) |
| GLIDE | hold T1–T8 + turn (strip F1) | implemented | [GLIDE](glide.md) |
| CV inputs as sources | CV1–CV4 IN (simulator: the knobs below the panel) | implemented (untested on the module) | [CV inputs](cv-inputs.md) |
| MIDI note velocity from a source | MIDI page: SHIFT + F4, hold F4 + turn | implemented | [MIDI velocity](midi-velocity-source.md) |

## Pages and navigation

| Where | Open with | Back to the main view |
|---|---|---|
| Main view (scope + 5 parameters) | at power-on | |
| MIDI page | PAGE + T4 (printed MIDI OUTPUT) | PAGE + S1 (printed STEPS) |
| Source picker | SHIFT + F1–F5 (SHIFT + F4 on the MIDI page: velocity, [MIDI velocity](midi-velocity-source.md)) | encoder click on a choice, a SHIFT tap, PAGE + S1, or an F button |
| Destination picker | PAGE + T3 (printed ROUTING) | encoder click, a SHIFT tap, PAGE + S1, or PAGE + T3 again |
| Pattern page | hold PATT | release PATT |
| Parameter page 2 (303) | PAGE twice quickly | PAGE once |
| GEN (303) | PERF | PERF, PAGE + S1, or another channel |

PAGE + a T or S button opens the page printed on the panel, as on the stock
firmware: ROUTING (PAGE + T3) routes, MIDI OUTPUT (PAGE + T4) opens the MIDI
page, STEPS (PAGE + S1) goes back to the steps / main view. The other T and S
buttons do nothing while PAGE is held. PAGE alone switches the parameter page
when it is released, and only if nothing else was pressed or turned meanwhile.
PROJECT (PAGE + T1) saves the one patch for now; it will open the presets
screen once there are several.
