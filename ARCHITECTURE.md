# ModLab architecture

This document explains how ModLab works, why it is built this way, what was
changed in the inherited code, and where the project is going. Read it before
changing anything. `CLAUDE.md` has the short version for coding sessions.

## 1. Purpose

ModLab is a custom firmware for the **Westlicht PER|FORMER** eurorack module.
It replaces the sequencer with a small, personal **modulation workstation**:

- 8 output channels. Channel *n* drives CV out *n* and Gate out *n*.
- Each channel runs one **engine** (a modulator type): OFF, LFO, TURING
  (Turing machine), SLEW (glides towards a CV input or another channel) and
  RANDOM (clocked random with on-time glides).
- Each engine has exactly **5 parameters**, shown along the bottom of the
  screen above F1–F5 and edited with the encoder.
- The UI is deliberately **ModLab's own**. It does not reuse the sequencer's
  pages, tracks or ergonomics.

Channels also send **MIDI** from MIDI OUT (by default TURING notes, LFO CC 1;
each channel's MIDI page, PAGE + T4, sets mode, MIDI channel, CC and
velocity: `MidiPage.h`; the desktop simulator sends to a virtual "ModLab" port, the browser simulator
through Web MIDI):
[doc/modlab/features/desktop-midi-out.md](doc/modlab/features/desktop-midi-out.md).

Non-goals for now: sequencing, MIDI input and clock, projects/patterns, USB. Adding ModLab
engines as track types inside the sequencer firmware is a possible later,
separate project (see §9). It is not the current direction.

## 2. Repository layout and lineage

```
westlicht/performer   original firmware (2018-2020)
  └─ mebitek/performer    fork with many sequencer improvements (+758 commits, to June 2024)
       └─ lukaramishvili/modlab   this repo: mebitek master + ModLab commits on top
```

`master` is a **fast-forward** of mebitek's `master` (no merge commits), plus
the ModLab commits. To pull newer mebitek work later:

```
git remote add mebitek https://github.com/mebitek/performer   # once
git fetch mebitek master
git merge mebitek/master          # expect conflicts only in files listed in §7
```

ModLab code lives in **`src/apps/modlab/`**. Everything else is inherited
platform code: drivers, RTOS, graphics, the sequencer, the bootloader and the
simulator. Treat it as a library. Change it only when necessary, and record
every change in §7.

| Path | What it is |
|---|---|
| `src/apps/modlab/` | **ModLab** (all our code) |
| `src/apps/sequencer/` | mebitek sequencer. ModLab reuses only `model/Settings`, `model/Calibration`, `model/UserSettings` (to read calibration) |
| `src/apps/bootloader/` | stock bootloader (flashes `UPDATE.DAT` from SD). Never modified, never reflashed by us |
| `src/apps/tester/` | stock hardware test app; ModLab's original template |
| `src/platform/stm32/` | hardware drivers, FreeRTOS, libopencm3 |
| `src/platform/sim/` | simulator: same driver API, SDL2/OpenGL front-end, WebAssembly build |
| `src/core/` | shared utilities: `gfx/Canvas`, `utils/StringBuilder`, … |
| `.github/workflows/modlab.yml` | ModLab CI and GitHub Pages publishing |
| `.github/workflows/ci.yml` | upstream sequencer CI, **manual-only** (broken on current runners) |

## 3. Hardware facts that matter

- MCU: STM32F405 (Cortex-M4F, 168 MHz, 192 KB RAM, 1 MB flash), FreeRTOS, libopencm3.
- Display: 256×64, 16 grey levels. Drawn into an 8-bit framebuffer and sent with `lcd.draw()`.
- CV out: 8 channels via DAC8568. **There are two DAC variants (A and C).**
  The factory hwconfig says which one is fitted; `ModLab.cpp:getDacType()` reads it.
  The wrong variant gives wrong voltages.
- Gates: 8 outputs via a shift register (`GateOutput`).
- Inputs: CLK IN and RST IN (interrupt handlers via `Dio`), 4 CV ins (ADC: SLEW sources, read as `5 − adc / 6553.5` volts like the sequencer), MIDI, USB host, SD card.
- **Button indices** (`ButtonLedMatrix` events; index = col × 8 + row):

| Index | Buttons |
|---|---|
| 0–7 | S9–S16 |
| 8–15 | S1–S8 |
| 16–23 | T1–T8 |
| 24–31 | globals: PLAY, TEMPO, **PATT (26)**, PERF, PREV, NEXT, **SHIFT (30)**, **PAGE (31)** (ModLab: PATT = the pattern page, PAGE tap = parameter pages, PAGE + T / S = the pages printed on the panel) |
| 32–36 | F1–F5 |

  Helpers: `stepToKey()` / `keyToStep()` in `ModLabCore.h`.
- **LEDs exist only for indices 0–31** (red + green each). **F1–F5 have no
  LEDs.** Writing an LED at index ≥ 32 corrupts memory (GCC warns about it).
- Encoder: events `Left`, `Right`, `Down` (press), `Up` (release).

### Flash layout (STM32F405 sectors)

| Address | Sector | Content | Who writes it |
|---|---|---|---|
| 0x08000000 | 0–1 | bootloader (32 KB) | factory only |
| 0x08008000 | 2 | hwconfig (DAC type, LED/encoder inversion) | factory only |
| 0x0800C000 | 3 | settings: calibration + mebitek user settings | sequencer firmware |
| 0x08010000 | 4+ | application (sequencer *or* ModLab) | bootloader, from `UPDATE.DAT` |

The bootloader erases only from 0x08010000 upward. Flashing ModLab therefore
never touches the bootloader, hwconfig or calibration. Going back to the
sequencer means flashing its `UPDATE.DAT` the same way.

`UPDATE.DAT` is the raw app binary plus an MD5 (`scripts/makeupdate`). The
bootloader checks the **version tag** placed at offset 0x400 of the app
(`.version` section, magic `0xfadebabe`, name "ModLab"). ModLab links with
`src/apps/sequencer/sequencer.ld` to get the same layout.

## 4. ModLab code structure

```
EngineCommon.h    shared by engines: sizes, Rng, ParamInfo, TickIn/TickOut, scales, quantizer
engines/Lfo.h     one header per engine: params, state struct, init/reset/tick/format
engines/Turing.h
engines/Acid.h    the 303: pattern playback, step editing (patterns are Channel data)
engines/AcidGen.h GEN: writes a 303 pattern from settings (pure: settings + seed -> steps)
engines/AcidVel.h 303 VEL: the 303's accent circuit, linked to the channel before (EngineDesc::linkPrev)
engines/Chain.h   CHAIN: clocked waveforms in a row, after the Acid Rain Maestro (chains are pattern slots)
Engines.h         engine table (EngineDesc per EngineType), EngineState union, Channel (with its 16
                  pattern slots), forecast() (a linked channel runs with a copy of the one before)
CommandQueue.h    lock-free UI -> engine command queue
Snapshot.h        ModuleSnapshot: the whole module state as plain data (for doc screenshots)
SnapshotJson.h    ModuleSnapshot <-> JSON (simulator, tests, screenshot generator; not in the firmware)
Screen.h          the screen and the LEDs (panelLeds) from state alone; used by UiTask and the doc renderer
ModulePanel.h     the whole front panel as an image, for docs (desktop only)
doc_screens.cpp   doc screenshot renderer (desktop only, built by ./doc-screens.sh)
ModLabCore.h      SharedState + EngineTask + UiTask. Uses the driver API only.
ModLab.cpp        STM32 entry: constructs drivers, RTOS tasks, reads calibration, DAC type.
ModLabSim.cpp     simulator entry (desktop + browser): constructs sim drivers, steps tasks.
MidiOut.h         pure C++: per-channel MidiSource -> MIDI messages within a byte budget
MidiPage.h        pure C++: the MIDI page's settings (MODE/CHAN/CC/VEL), standard CC names
Modulation.h      pure C++: cross-mod sources and tags, the two-zone amount dial, effective params
Picker.h          pure C++: the cross-mod pickers' tiles (SHIFT + Fx, PAGE + T3)
Storage.h         pure C++: when to save to the SD card (patch/state keys, SavePolicy)
ModLabStorage.h   StorageTask: saves MODLAB.JSN / loads it at start-up (lowest-priority task)
ChannelMidi.h     Channel -> MidiSource (the only place that knows both)
test_engines.cpp  desktop unit tests, incl. a golden checksum of 60 s of output
MidiSchedule.h    pure C++: browser MIDI send times (undoes the per-frame bursts)
web/webmidi.js    browser: Web MIDI port picker and send (linked with --pre-js)
test_midi.cpp     desktop unit tests for MidiOut.h and MidiSchedule.h
CMakeLists.txt    builds `modlab` for PLATFORM=stm32 (UPDATE.DAT) and PLATFORM=sim
```

The rule that keeps this maintainable: **the layers only depend downward.**
Engines know nothing about drivers. Core knows drivers but not which platform.
The entry files are the only platform-specific code.

### Engines (`engines/*.h`, `Engines.h`)

Engines are **data passed in, not class hierarchies**:

- Each engine is a header in `engines/` with its `ParamInfo` table, a plain
  state struct (no initialisers: it lives in a union) and free functions
  `init(state, seed)`, `reset(state)`, `tick(state, TickIn, TickOut)`, `format(param, value)`.
- `engineTable` in `Engines.h` has one `EngineDesc` per `EngineType`: name,
  params, flags (`HasSteps`, `UsesClock`, `MidiNotes`), those functions, plus
  `currentStep()`/`stepCount()` for the step LEDs and step view. The UI only
  asks the table; nothing outside an engine's header checks for its type.
- `TickIn` carries `dt`, raw `clocks`, the **effective params**, step levels,
  the **sources** and `rng`. Sources are `NumSources` volts: CV1–CV4 IN, then
  CH1–CH8 outputs **of the previous tick** (so channel order doesn't matter
  and a channel can't feed back within a tick). `EngineTask` builds them each
  tick and publishes them in `SharedState::sources` for the scope forecast,
  which holds them where they are.
  **`rng == nullptr` means a forecast:** random events don't happen.
  `TickOut` returns `cv` (volts), `gate`, and the step events `stepped` /
  `fired` (a step happened / it fired the gate), which MIDI out turns into notes.
- `Channel` holds the patch data (`type`, `params[5]`, `stepLevel[16]`), the
  `EngineState` union and the last outputs. `setType()` loads default params,
  zeroes the state and calls `init` with one `rng.next()` as the seed.
  `Channel::tick(dt, clocks, rng, effective)` builds the `TickIn`.
- Parameters are **integers with a min/max/default**. They are converted to
  physical units at use (`lfoRateHz()`, ×0.1 V, …) and to text by the engine's
  `format`. Integers make encoder editing, display and future saving trivial.
- **Adding an engine:** a header in `engines/` (including a `StateField` list
  of every state field, for snapshots), an `EngineType` value, a union
  member, a table row (a `static_assert` checks the count), and tests.
- **LFO**: shape (sine/tri/saw±/square/S&H), rate 0.01–20 Hz (exponential),
  depth 0–5 V, offset ±5 V, width (skew / pulse width). Gate = phase < width.
- **TURING**: a 16-bit shift register. Each step recycles the bit at
  `length-1`, flips it with probability FLIP %, and shifts it in. Output = low
  8 bits → 0..1 × per-step level × RANGE volts, then quantized (`quantize()`,
  1 V/oct, 12-bit scale masks). Gate = 10 ms trigger when the new bit is 1.
  RATE is the step length in clocks (1/4 … 16/1); fractions place steps
  between pulses using the measured clock period (`TickIn::clockPeriod`).
- **SLEW**: follows a source. STEP samples it every DIV clocks and glides
  there in GLIDE × clock period (LIN exact, EXP within 1 %); TRACK follows
  continuously (LIN 1 V per glide time, EXP a lag). Reactive: no look-ahead yet.
- **RANDOM**: values rolled in advance (a queue of 4), so each glide starts
  early and **lands on the next step** (the first look-ahead glide, see
  `doc/modlab/lookahead-slew.md`). A forecast (no `rng`) reads the same
  queue, so the scope's dotted path is exact for the queued steps. A new
  value every clock; the gate is high above THRESH (in jack volts, via
  `TickIn::outScale/outOffset`), RETRIG or TIE across steps.
- **CHAIN**: the position is the clocks since the reset (in 1/12 clock units)
  modulo the chain's length, so edits never lose the beat and triplets add up
  exactly. RANDOM is a hash of the waveform's number, not the RNG, so forecasts
  are exact. A chain is a `StepPattern` like a 303's, marked by bit 7 of
  `time[0]`. Each pattern mode has its own 16 slots: a channel carries those
  of its mode, and `swapPatterns` exchanges them with `SharedState::parked` on a
  mode change (6 KB; a second set in every `Channel` would cost 24 KB, as there
  are 32 copies). A third pattern mode needs a second parked set. The UI hands a
  finished chain over in `SharedState::chainDraft` (`Command::ChainApply`).
- **GEN** (303): the engine task writes the pattern (`Command::GenEdit`,
  `GenRoll` -> `Channel::generate`). Each layer (rhythm, notes, octaves,
  accents, slides, gaps) has a random stream of its own from one seed, so a
  setting moves only its layer. The first change after GEN opens carries
  `GenKeep`, which stores the pattern for undo.
- **Channel strip** (`Channel::polar`, `level`, `glide`): after the engine,
  POLAR (UNI moves the swing from `EngineDesc::swing` above its centre),
  LEVEL (scaling), then GLIDE. Hold T + F1–F3 + turn.
- `Rng` is xorshift32. Engines must never call `rand()` or allocate memory.

### Core (`ModLabCore.h`)

- `SharedState`: the 8 channels, RNG and clock/reset counters. On the module it
  lies in the CPU's own 64 KB of RAM (`CCMRAM_BSS`, `ModLab.cpp`), which DMA
  can't reach: never send anything in it by DMA. `init(dio)`
  installs the clock/reset interrupt handlers and sets the default patch
  (CH1 LFO, CH2 TURING).
- `EngineTask::update()` (every 1 ms): applies queued UI commands, counts new
  clock pulses. If there has been no external clock for 2 s, it uses the
  internal clock: 16ths at TEMPO (`SharedState::tempo`, tenths of a BPM;
  a fractional period, so pulses land on whole ms and average exactly). It handles reset, collects every **cross-modulation**
  source of the previous tick (`collectSources`), builds each channel's
  **effective params** from its slots (`modulatedParams`, Modulation.h),
  ticks all channels, converts volts with the **stored calibration**
  (`settings.calibration().cvOutput(i).voltsToValue(v)`), and writes the DAC
  and gates. Then `sendMidi()`: each channel becomes a `MidiSource`, `MidiOut`
  decides the messages (notes for `MidiNotes` engines, CC 1 for the others),
  and they go to the `Midi` driver. `MidiOut` keeps to 3 bytes/ms, so the
  driver's 64-byte TX buffer never fills and `send()` never blocks the tick.
  RST IN also releases held notes.
- `UiTask::update()` (every 20 ms): drains button and encoder events, updates
  LEDs, and draws the screen (header, scope or step view, 5-parameter row)
  with `Screen` (`Screen.h`), which depends only on state, not drivers or time.
- The scope keeps history for **all 8 channels**, so switching channels shows
  the past at once. "Now" is the stripe in the middle: the left half is the
  past, the right half (dimmer) is a **forecast** from `forecast()` in
  `Engines.h`. It runs a copy of the channel ahead, using the clock timing the
  engine publishes (`clockPeriod`, `lastClockTick`), and assumes random events
  (Turing flips, S&H) don't happen, so it shows the most likely path.

UI controls: T1–T8 select a channel. F1–F5 select a parameter. Turning the
encoder edits it (SHIFT gives ×10). Holding the encoder while turning changes
the engine type. Holding a step button while turning sets that step's level.
Holding a T button while turning sets that channel's **GLIDE** (−100…+100 %):
an engine-agnostic exponential slew applied in `Channel::tick` after the
engine, on rises (CCW) or falls (CW), timed as a share of one step
(`EngineDesc::stepClocks` × clock period) so it settles by the next step.
`Channel::rawCv` keeps the unglided output (MIDI notes use it).

### Snapshots and doc screenshots (`Snapshot.h`, `SnapshotJson.h`, `Screen.h`)

`ModuleSnapshot` holds the whole module state: each channel (patch, engine
state, outputs), the RNG, the clock phase, the UI selection and the scope
history. `captureModule()` / `restoreModule()` in `ModLabCore.h` fill it from
a module and load it back, and `UiTask::redraw()` draws a loaded state
without advancing anything. Its JSON form is the input of the doc screenshot
generator. In the simulator, SHIFT + PAGE (Left Shift + Left Alt) saves one and `MODLAB_STATE=<file>`
loads one at start. The format and its defaults:
[doc/modlab/features/state-snapshot.md](doc/modlab/features/state-snapshot.md).

The doc images are generated from states in `doc/modlab/screens/*.json` by
`./doc-screens.sh` (host compiler plus the nanovg submodule, a few seconds)
and **committed**: for each state the whole module (the simulator's panel
artwork and layout table `sim/frontend/Frontpanel.h`, with the screen, LEDs,
held buttons, and doc-only hands and cables) and the screen alone. CI
does not render images to commit: it runs `./doc-screens.sh --check`, which
fails if a committed PNG differs from what the code draws, or if an engine has
no screenshot. Images keep stable names, so doc links never change; git
stores an unchanged image only once. See
[doc/modlab/screens/README.md](doc/modlab/screens/README.md).

### Concurrency

On STM32 there are three FreeRTOS periodic tasks: `driver` (priority 3, 1 ms:
shift register, button matrix, encoder), `engine` (priority 2, 1 ms) and `ui`
(priority 1, 20 ms). The clock/reset handlers run in interrupt context and
only increment `volatile uint32_t` counters, which the engine compares with
its last-seen values.

UI→engine sharing relies on aligned 32-bit reads and writes being atomic on
Cortex-M4. A parameter or step level change is a single store, which is safe.
**Any multi-field change goes through `SharedState::commands`**
(`CommandQueue.h`, lock-free single producer/single consumer), which the
engine applies at the start of its tick. Today that is the engine type change
(`StepEngineType`, a ±1 delta), because `setType()` rewrites the params and
the state union. Presets and cross-mod slot changes will use it too. The
shared `Rng` is used by the engine task only.

### Simulator and browser (`ModLabSim.cpp`)

The simulator has its own driver classes with the **same API** but plain
constructors (no `ShiftRegister`), created after `sim::Simulator` exists.
`ModLabApp` owns them and runs the engine every 1 ms simulator tick and the
UI every 20 ticks. (Simulator `PeriodicTask`s ignore their interval, so
ModLab does its own scheduling here instead.) In the simulator,
`Settings::readFromFlash()` is not called; default calibration is used.

Keyboard map: Q–I = T1–T8, A–K = S1–S8, Z–M and comma = S9–S16, F1–F5 =
F1–F5, Left Shift = SHIFT, mouse wheel = encoder, Space = encoder press,
F10 = toggle a running clock on CLK IN, F11 = pulse RST IN.

## 5. Build, test, flash, publish

| What | How |
|---|---|
| Engine unit tests | `cd src/apps/modlab && g++ -std=c++17 -I. test_engines.cpp -o /tmp/t && /tmp/t` |
| MIDI unit tests | `cd src/apps/modlab && g++ -std=c++17 -I. test_midi.cpp -o /tmp/tm && /tmp/tm` |
| Firmware | `mkdir -p build/stm32/release && cd build/stm32/release && cmake -DCMAKE_TOOLCHAIN_FILE=./cmake/arm.cmake -DCMAKE_BUILD_TYPE=Release -DPLATFORM=stm32 ../../.. && make -j modlab` → `src/apps/modlab/UPDATE.DAT` |
| Browser build | `mkdir -p build/sim/www && cd build/sim/www && emcmake cmake -DCMAKE_BUILD_TYPE=Release -DPLATFORM=sim ../../.. && make -j modlab`, then serve `src/apps/modlab/` over HTTP and open `modlab.html` |
| Desktop simulator | `mkdir -p build/sim/release && cd build/sim/release && cmake -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_BUILD_TYPE=Release -DPLATFORM=sim ../../.. && make -j modlab && ./src/apps/modlab/modlab`. Needs SDL2 (`brew install sdl2`) and OpenGL 3.2. Run it from the build directory: it loads `./assets` |
| Doc screenshots | `./doc-screens.sh` renders `doc/modlab/screens/*.json` → PNGs; commit them with the change. `--check` only verifies |
| CI | every push to `master` runs `modlab.yml`: firmware artifact `modlab-UPDATE.DAT`, WebAssembly build, deploy to GitHub Pages, doc screenshot check |
| Manual (`mkdocs.yml`, from `doc/modlab/`) | https://lukaramishvili.github.io/modlab/ |
| Live simulator | https://lukaramishvili.github.io/modlab/simulator/ |
| Flash | `UPDATE.DAT` on a FAT32 SD card, power on holding the encoder, confirm |

Submodules: the firmware needs only `src/platform/stm32/libs/libopencm3`. The
simulator also needs `src/platform/sim/libs/{soloud,pybind11,tinyformat,args,nanovg}`.
`git submodule update --init --recursive` gets everything.

Toolchains used and verified:

- **ARM**: Ubuntu's `gcc-arm-none-eabi` 13.2 (local and CI). The upstream
  `make tools_install` (GCC 6, 2017) should also work but was not tried.
- **Emscripten**: CI pins **emsdk 3.1.74** (verified green). Ubuntu's packaged
  Emscripten 3.1.6 also works, with the workarounds in §7.
- **Desktop simulator**: macOS (Apple clang), Homebrew SDL2 2.32, CMake 4.4.
  CMake 4 refuses the inherited `cmake_minimum_required` versions (< 3.5), so
  configure with **`-DCMAKE_POLICY_VERSION_MINIMUM=3.5`** rather than editing
  inherited CMakeLists. Older CMake ignores the flag.

## 6. Verification status

| Check | Status |
|---|---|
| Engine unit tests (golden checksum, LFO range, locked Turing loop, quantizer, step levels, RATE, forecast, command queue, snapshot JSON, SLEW timing, RANDOM on-time arrival and forecast) | ✅ pass |
| Firmware compiles, `UPDATE.DAT` layout (version tag at 0x400, vectors in app region) | ✅ checked |
| Runs in a real browser (headless Chrome): screen, keys, encoder, step LEDs | ✅ checked on a local Emscripten 3.1.6 build. The CI build (3.1.74) crashed at start-up until the stack fix in `1c2860d0` |
| CI (`modlab.yml`) firmware + web + Pages | ✅ green |
| Doc screenshots: clang and gcc on macOS and Ubuntu CI give byte-identical PNGs | ✅ checked (screen images; module images from the next CI run) |
| **Runs on real hardware** | ✅ stable since the freeze fixes of 17 December 2026; CHAIN and the CV inputs not yet tried |
| Desktop simulator window (macOS) | ✅ builds and runs |
| Desktop simulator MIDI out (macOS) | ✅ a CoreMIDI listener on "ModLab" received TURING notes on ch 2 (balanced on/off) and CC 1 on ch 1 |
| Browser simulator MIDI out (Web MIDI) | ✅ headless Chrome → IAC bus: notes and CCs arrive, note-on timing within 0.07 ms of the clock grid (4 ms spread unscheduled); switching output sends All Notes Off last |

First hardware run checklist: the screen shows "CH1 LFO" with a moving
scope. CV1 swings. CV2/Gate 2 step at about 8 Hz with no clock and follow
CLK IN when patched. Track LEDs blink with the gates. MIDI OUT plays notes on
MIDI channel 2 into a synth, and CC 1 on channel 1 follows the LFO. Check the
LED colours and button mapping first if anything looks off.

## 7. Changes made to inherited code (and why)

Keep this list current. These are the places where merges from mebitek can conflict.

| File | Change | Why |
|---|---|---|
| `src/platform/stm32/drivers/ClockTimer.cpp`, `src/platform/stm32/os/os.cpp` | added `#include <algorithm>` | GCC 13 no longer pulls it in transitively (`std::min/max`) |
| `src/platform/stm32/CMakeLists.txt` | `.map` post-build step made non-fatal (`\|\| true`) | the old `ld -Map` invocation fails with binutils ≥ 2.40; the map is only informative |
| `src/apps/CMakeLists.txt` | `add_subdirectory(modlab)` | register the app |
| `src/platform/sim/sim/frontend/Midi.{h,cpp}`, `MidiConfig.h`, `Frontend.cpp` | MIDI port 0 falls back to a virtual output port "ModLab" (`virtualPortOut`) when the configured port is missing; it uses its own `RtMidiOut` | DAWs see "ModLab" without IAC setup. A separate object because CoreMIDI's `closePort()` disposes a virtual endpoint without clearing it. The stock sequencer simulator gets the same fallback. Skipped under `__EMSCRIPTEN__` (RtMidi is a dummy there; the browser uses Web MIDI) |
| `.github/workflows/ci.yml` | triggers reduced to `workflow_dispatch` | its setup steps fail on current runners and `macos-11` is retired, so every push turned red |
| `src/platform/sim/sim/frontend/widgets/Image.h` | no `NVG_IMAGE_GENERATE_MIPMAPS` under `__EMSCRIPTEN__` | WebGL 1 can't mip-map the non-power-of-two panel artwork (2038 × 1515); nanovg dropped the flag itself but printed "Mip-maps is not support for non power-of-two textures" in the browser console |

Inside ModLab, these are workarounds you might otherwise "clean up" by mistake:

- `ModLabSim.cpp` uses **`int main()` without arguments under `__EMSCRIPTEN__`**.
  Ubuntu's Emscripten 3.1.6 with clang 15 drops `main(argc, argv)` from the
  exports and the page silently does nothing. The browser passes no arguments
  anyway.
- `CMakeLists.txt` links the web build with **`-s ALLOW_MEMORY_GROWTH=1`**.
  The default 16 MB heap runs out (the SoLoud audio engine), giving an abort
  at start-up.
- `CMakeLists.txt` also links the web build with **`-s STACK_SIZE=5MB`**.
  `main()` keeps `sim::Frontend` on the stack, and it contains SoLoud's
  `Soloud` object (about 100 KB). Emscripten 3.1.27+ (CI uses 3.1.74) defaults
  to a 64 KB stack, which overflows silently: the page dies at start-up with
  `RuntimeError: memory access out of bounds` in `malloc` under
  `SoLoud::Soloud::init`. Emscripten 3.1.6 had a 5 MB default, so it worked there.
- `CMakeLists.txt` links **`--pre-js web/webmidi.js`** into the web build.
  Without it the page runs but sends no MIDI (`ModLabSim.cpp` calls
  `Module.modlabMidiSend`, which it defines).
- mebitek API differences from westlicht: `Canvas(frameBuffer, brightness)`
  and `Color::{None, Low, Medium, MediumBright, Bright}`. The settings blob
  includes `UserSettings`, so `UserSettings.cpp` must be compiled for
  calibration to load (its hash covers both).
- Local builds with old packaged Emscripten: GitHub regenerated the SDL2
  archive, so the port's checksum fails. Use
  `EMCC_LOCAL_PORTS="sdl2=/path/to/SDL-release-2.0.20"` (a git clone of that
  tag). CI's emsdk 3.1.74 is not affected.

Known upstream issue (not ours): the stock `sequencer` target does not compile
with GCC 13. It is not needed for ModLab and has not been investigated.

User-facing reference for every mode (parameters, behaviour, patch ideas):
[doc/modlab/modes/](doc/modlab/modes/README.md). Keep it in sync when
parameters change.

## 8. Conventions

- All ModLab code goes in `src/apps/modlab/`, in `namespace modlab`.
- Engines stay pure: no drivers, no OS, no heap, no exceptions, C++11. One
  header per engine in `engines/`, plain state struct, free functions, one
  `engineTable` row. Every new engine gets tests in `test_engines.cpp`.
- The **golden checksum** in `test_engines.cpp` pins the output of the
  existing engines. A refactor must keep it. A change meant to alter output
  updates it in the same commit and says why.
- Engine math in volts (`float`). Convert to DAC codes only in `EngineTask`,
  through calibration.
- Parameters are `int` with `ParamInfo{name, min, max, def}`. Names are at
  most 6 characters (they must fit a 51 px column in the tiny font).
- Exactly 5 parameters per page (one per F key). If an engine needs more, add
  pages rather than more columns.
- Never write LEDs at index ≥ 32.
- Commit messages: imperative summary line, then the why.
- **Docs:** a mode gets a page in `doc/modlab/modes/` (and a row in its
  README); a feature gets a page in `doc/modlab/features/` and a row in
  [doc/modlab/features/README.md](doc/modlab/features/README.md), which also
  says how to write one. New controls go in the controls tables of
  `doc/modlab/controls.md`, the cheatsheet and `src/apps/modlab/README.md`.

## 9. Roadmap

Done beyond the items below: the MIDI page, saving to the SD card,
play / pause, steps on / off, GLIDE, the 303 and 303 VEL modes with
patterns on PATT and a second parameter page on PAGE: see
[doc/modlab/features/](doc/modlab/features/README.md).

Planned direction. Items are ordered roughly by dependency, not by priority.

1. ~~**First hardware run**~~ Done, December 2026. CHAIN and the CV inputs still
   have to be tried on the module.
2. **More modulator types.** Done: SLEW (slew/lag, clocked S&H of CV inputs
   and channels), RANDOM (smooth random, on-time glides), 303 + 303 VEL
   ([doc/modlab/modes/303.md](doc/modlab/modes/303.md)), CHAIN
   ([doc/modlab/modes/chain.md](doc/modlab/modes/chain.md)). Candidates:
   envelope (AD/ADSR on gate or clock), clock divider/multiplier, Euclidean
   or probability gates, step sequencer-lite.
3. ~~**Engine refactor before the 4th type.**~~ Done: engine descriptors,
   state union, `TickIn`/`TickOut`, command queue, effective params
   ([doc/modlab/engine-refactor.md](doc/modlab/engine-refactor.md)). Still
   open from that plan: per-channel RNG (§6 there), and a first new engine to
   prove the structure.
4. **Cross-modulation: done.** Any channel's output becomes a modulation source for
   any parameter of another channel. **As built (supersedes the sketch
   below):** [doc/modlab/features/cross-modulation.md](doc/modlab/features/cross-modulation.md):
   one slot per parameter, SHIFT + F*x* / PAGE + T3 (ROUTING) pickers, a two-zone
   amount dial, engine taps and parameter links. The original sketch:
   - a small mod matrix of `{sourceChannel, targetChannel, targetParam, amount}` slots;
   - the engine computes all channels in a fixed order, and sources read the
     **previous tick's** outputs (one-ms delay), which removes order
     dependence and feedback loops;
   - the effective value is `base + amount × source`, clamped to `ParamInfo`
     min/max, computed per tick and never written back into `params[]`, so
     the UI keeps showing the base value;
   - CV inputs 1–4 become sources too;
   - the UI shows modulated parameters (e.g. a marker or live bar in their column).
5. **Look-ahead slew ("time travel" glide):** clock-synced glides that start
   early and land exactly on the step, by predicting the source's future
   values. Design notes: [doc/modlab/lookahead-slew.md](doc/modlab/lookahead-slew.md).
6. **Tempo-synced LFO** (rate as clock division) and clock-related features.
7. **Saving state.** Do **not** use flash sector 3 (calibration). Options: a
   file on the SD card (the sequencer's FileManager can be a model), or a
   dedicated spare flash sector with its own version and hash.
8. Later, separately: possibly port engines as track types into the mebitek
   sequencer as a plugin-like addition.
