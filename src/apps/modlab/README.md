# ModLab: minimal custom firmware for the PER|FORMER

ModLab turns the PER|FORMER into 8 simple CV/gate modulation channels.
Each channel runs one engine: OFF, LFO, CHAIN, TURING, SLEW, RANDOM, 303 or 303 VEL. Out of the box, CV/Gate 1 is
an LFO and CV/Gate 2 is a Turing machine.

It runs on the module and in the browser simulator, from the same code.

**Status:** it runs on the module. CHAIN and the CV inputs have only been tried
in the simulator so far.

## Controls

| Module | Simulator (keyboard) | Action |
|---|---|---|
| T1..T8 | Q W E R T Y U I | select channel (CV n / Gate n) |
| F1..F5 | F1..F5 | select one of the 5 parameters at the bottom of the screen |
| Turn encoder | mouse wheel | edit the selected parameter (hold SHIFT for x10) |
| Hold encoder + turn | hold Space + wheel | change engine type: OFF / LFO / CHAIN / TURING / SLEW / RANDOM / 303 / 303 VEL |
| CHAIN: S1..S16, tap PATT, PERF | A..K / Z..M,COMMA, 3, 4 | S1-S8 waveforms, S9-S13 lengths, S14 DOT, S15 SMOOTH (SHIFT: BIPOLAR), PATT SLOW, PERF TRIPLET; S16 starts a chain, S16 again plays it |
| Tap S1..S16 | A..K / Z..M,COMMA | Turing: that step's gate on / off, as an edit on top of the machine: only that step changes (LEDs green = on, red = playing); tap again to undo |
| SHIFT + tap S1..S16 | Left Shift + the key | Turing: write the gate into the machine's register (the next 7 notes move too; FLIP may change it back) |
| Hold S + F4 + turn | hold the key + F4 + wheel | Turing: the step's own note (first detent: the previous step's note, then a scale note per detent) |
| Hold S + F2 + turn | hold the key + F2 + wheel | Turing: per-step level, 0-100 % |
| Hold S + F5 | hold the key + F5 | Turing: clear the step's edits (gate and note) |
| PAGE + T1 | Left Alt + Q | save to the SD card now (it also saves by itself 5 s after an edit; loads at power-on) |
| PLAY | 1 | pause / continue every channel (CVs hold, gates low, MIDI notes end); PLAY LED green = running, red = paused |
| SHIFT + PLAY | Left Shift + 1 | playback back to step 1, every channel; after power-on the module is stopped there |
| SHIFT + F1..F5 | Left Shift + F1..F5 | cross-mod: choose that parameter's source (NONE, CH1-8, CV IN 1-4; click a channel for its CV, GATE, taps, parameters). T1..T8 jump to a channel |
| PAGE + T3 | Left Alt + E | cross-mod: send the selected channel's CV to a parameter of another channel (T1..T8 choose it) |
| Hold F1..F5 + turn | hold F1..F5 + wheel | a modulated parameter's amount, -100..+100 % (CCW subtracts, CW adds; the ends = the source alone) |
| PAGE + S1 | Left Alt + A | back to the main view (steps) from the MIDI page or a picker |
| PAGE + T4 | Left Alt + R | open the MIDI page: F1 MODE (OFF/NOTE/CC), F2 MIDI channel, F3 CC number (with its standard name), F4 velocity (SHIFT + F4: from a source, hold F4 + turn: amount), F5 THRESH (NOTE mode: GATE or a voltage the CV must exceed) |
| Hold T1..T8 + turn | hold Q..I + wheel | that channel's GLIDE: CCW slows rises, CW slows falls (5 % per detent) |
| SHIFT | Left Shift | x10 editing |
| Hold TEMPO + turn | hold 2 + wheel | internal clock tempo: 1 BPM a detent, encoder pushed too (hold Space) 0.1 BPM, SHIFT x10; 1-1000 BPM, saved with the patch |
| Clock in / Reset in | F10 toggles a clock on CLK IN / F11 pulses RST IN | advance Turing / reset all |
| CV1-CV4 IN | the CV IN knobs below the panel (drag) | -5..+5 V for SLEW's SOURCE and cross-mod / velocity sources (doc/modlab/features/cv-inputs.md) |
| NEXT / PREV | Right / Left arrow | 303: show the next / previous root the pattern is transposed to |
| SHIFT + NEXT / PREV | Left Shift + Right / Left | 303: add a root at the end (turn to set its note) / remove the last |
| PERF | 4 | 303: GEN writes the pattern from settings (F1-F5 and turn; press = another variation, SHIFT + press = undo); PERF again closes it |
| Tap PAGE | Left Alt | the next page of parameters (303) |
| SHIFT + PAGE | Left Shift + Left Alt | simulator only: save the whole state to `modlab-state-<n>.json` ([snapshots](../../../doc/modlab/features/state-snapshot.md)) |

**LFO** (F1-F5): SHAPE (sine/tri/saw+/saw-/square/S&H), RATE (0.01-20 Hz),
DEPTH (0-5 V), OFFSET (±5 V), WIDTH (skew/pulse width). Gate = square at WIDTH.

**CHAIN** (F1-F5): WAVE, LENGTH, SMOOTH, BIPOL, TRIG (LOOP, or one waveform
per trigger from CV1-4 IN or CH1-8's gate). Clocked waveforms, alone or chained
at different lengths. Gate = high for the first half of each waveform.
See `doc/modlab/modes/chain.md`.

**TURING** (F1-F5): FLIP (0 = locked loop, 50 % = fully random), LENGTH (2-16),
RANGE (0.1-5 V), SCALE (off/chromatic/major/minor/pent/minor pent), RATE (step length in clocks: 1/4 to 16/1, 1/1 = one step per clock).
Gate = 10 ms trigger when the newest bit is 1. With no clock patched it runs
from the internal clock: 16ths at TEMPO (120 BPM = 8 Hz; hold TEMPO + turn).

**SLEW** (F1-F5): SOURCE (CV1-4 IN or CH1-8), GLIDE (OFF, /16 .. 1:1 .. x8 clock
periods), CURVE (LIN/EXP), MODE (STEP: sample every DIV clocks and glide;
TRACK: follow continuously), DIV (/1-/16). Gate = high while moving.

**RANDOM** (F1-F5): THRESH (-5..+5 V), GLIDE (0-100 % of the step), CURVE
(LIN/SMOOTH), RANGE (0.1-5 V), GATES (RETRIG/TIE). A new value on every
clock; values are rolled in advance, so each glide lands exactly on the next
step. Gate = high while the output is above THRESH; a step that stays above
retriggers it (RETRIG, a 2 ms gap) or holds it (TIE).

**Channel strip** (any engine, hold the channel's T button): the parameter
row shows GLIDE / POLAR / LEVEL on F1-F3; F1-F3 choose, turn edits (SHIFT:
fine). POLAR UNI moves an LFO's or RANDOM's swing above its centre; LEVEL
scales the output (-100..+100 %). See `doc/modlab/features/channel-strip.md`.

**GLIDE** (strip F1: hold the channel's T button + turn): smooths the CV
output. Centre = off. Counter-clockwise = slower rises (falls stay instant),
clockwise = slower falls (rises stay instant). The amount is the glide time
as a share of one step (step length x clock period), so at 100 % it settles
just by the next step at any tempo. Shown in the header ("GLIDE RISE 60%").
MIDI notes keep the unglided pitch; the LFO's CC follows the glided output.

On the module, the CV calibration stored by the sequencer firmware is used.

Full reference for each mode, with shapes, scales and patch ideas:
[doc/modlab/modes/](../../../doc/modlab/modes/README.md).

## Files

- `engines/Lfo.h`, `engines/Turing.h`, `engines/Slew.h`, `engines/Random.h`, `engines/Chain.h`, …: one engine each (params, state, tick, format).
- `Engines.h`: the engine table, `Channel` and the scope forecast. Pure C++, no hardware access.
- `EngineCommon.h`: shared types (`Rng`, `ParamInfo`, `TickIn`/`TickOut`) and the quantizer.
- `CommandQueue.h`: UI -> engine commands applied between engine ticks.
- `Snapshot.h`, `SnapshotJson.h`: the whole module state as data and as JSON, for doc screenshots.
- `Screen.h`: the screen and the LEDs, from state only (no drivers): used by the UI and by `doc_screens.cpp`, which `./doc-screens.sh` builds to render the doc images.
- `ModulePanel.h`: the whole front panel as an image for the docs (desktop only).
- `ModLabCore.h`: engine task + UI (buttons, LEDs, display), shared by both builds.
- `ModLab.cpp`: module entry point (drivers, RTOS tasks, DAC type, calibration).
- `ModLabSim.cpp`: simulator entry point (desktop and browser).
- `test_engines.cpp`: desktop tests (`g++ -std=c++17 -I. test_engines.cpp && ./a.out`).

## Build

GitHub Actions (`.github/workflows/modlab.yml`) builds both on every push to
`master`. The firmware is a downloadable artifact, and the simulator is
published to GitHub Pages.

Local firmware build (arm-none-eabi-gcc):

    mkdir -p build/stm32/release && cd build/stm32/release
    cmake -DCMAKE_TOOLCHAIN_FILE=./cmake/arm.cmake -DCMAKE_BUILD_TYPE=Release -DPLATFORM=stm32 ../../..
    make -j modlab        # -> src/apps/modlab/UPDATE.DAT

Local browser build (Emscripten), then serve the folder and open `modlab.html`:

    mkdir -p build/sim/www && cd build/sim/www
    emcmake cmake -DCMAKE_BUILD_TYPE=Release -DPLATFORM=sim ../../..
    make -j modlab
    cd src/apps/modlab && python3 -m http.server

Local desktop simulator (SDL2 and OpenGL; on macOS `brew install sdl2`).
It is the quickest way to try a change, with no Emscripten needed. Run it
from the build directory, because it loads `./assets`:

    git submodule update --init --recursive
    mkdir -p build/sim/release && cd build/sim/release
    cmake -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_BUILD_TYPE=Release -DPLATFORM=sim ../../..
    make -j modlab
    ./src/apps/modlab/modlab

`-DCMAKE_POLICY_VERSION_MINIMUM=3.5` is needed with CMake 4, which refuses
the inherited CMakeLists' old minimum versions. Older CMake ignores it.

## Flash (no programmer needed)

1. Copy `UPDATE.DAT` to the root of a FAT32 SD card and insert it.
2. Power on while holding the encoder; the bootloader starts.
3. Confirm the update.

**To go back:** flash the sequencer `UPDATE.DAT` (mebitek or original) the same
way. The bootloader and the calibration sector are never overwritten.
