# CLAUDE.md

ModLab is a custom firmware for the Westlicht PER|FORMER eurorack module: 8
CV/gate channels, each running a modulator engine (LFO, Turing machine, …)
with 5 parameters on F1–F5. **Read `ARCHITECTURE.md` before non-trivial
changes.** It holds the hardware map, design, workarounds and roadmap.

## Where things are

- Our code: `src/apps/modlab/` only. `engines/<Name>.h` one engine each,
  `Engines.h` the engine table + `Channel`, `EngineCommon.h` shared types,
  `CommandQueue.h` UI -> engine commands, `MidiOut.h` MIDI out (pure),
  `ChannelMidi.h` channel -> MIDI source, `MidiSchedule.h` + `web/webmidi.js`
  browser MIDI (Web MIDI), `ModLabCore.h` engine/UI tasks,
  `ModLab.cpp` hardware entry, `ModLabSim.cpp` simulator entry,
  `Snapshot.h`/`SnapshotJson.h` whole-module state, `Storage.h`/`ModLabStorage.h`
  SD card saving, `MidiPage.h` the MIDI page, `Modulation.h` cross-mod (sources, amount),
  `Picker.h` the cross-mod pickers' tiles, `Screen.h` the screen
  and LEDs drawn from state, `ModulePanel.h` + `doc_screens.cpp` the doc
  screenshot renderer (whole module and screen alone).
- Everything else is inherited from mebitek/westlicht. Avoid editing it. If you
  must, add the change to ARCHITECTURE.md §7.

## Commands

```
# engine tests (fast, run after every engine change)
cd src/apps/modlab && g++ -std=c++17 -I. test_engines.cpp -o /tmp/t && /tmp/t
# MIDI out tests (MidiOut.h)
cd src/apps/modlab && g++ -std=c++17 -I. test_midi.cpp -o /tmp/tm && /tmp/tm

# doc screenshots: doc/modlab/screens/*.json -> PNGs (commit them); CI runs --check
./doc-screens.sh

# firmware -> build/stm32/release/src/apps/modlab/UPDATE.DAT
mkdir -p build/stm32/release && cd build/stm32/release
cmake -DCMAKE_TOOLCHAIN_FILE=./cmake/arm.cmake -DCMAKE_BUILD_TYPE=Release -DPLATFORM=stm32 ../../..
make -j modlab

# browser build -> serve build/sim/www/src/apps/modlab/ and open modlab.html
mkdir -p build/sim/www && cd build/sim/www
emcmake cmake -DCMAKE_BUILD_TYPE=Release -DPLATFORM=sim ../../..
make -j modlab

# desktop simulator (needs SDL2; run from the build dir, it loads ./assets)
mkdir -p build/sim/release && cd build/sim/release
cmake -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DCMAKE_BUILD_TYPE=Release -DPLATFORM=sim ../../..
make -j modlab && ./src/apps/modlab/modlab
```

The desktop simulator is the fast local loop: no Emscripten needed. CMake 4
needs `CMAKE_POLICY_VERSION_MINIMUM=3.5` for the inherited CMakeLists.

Submodules: `git submodule update --init --recursive`. Pushing to `master`
runs `.github/workflows/modlab.yml`, which builds the firmware artifact and
publishes the manual (`mkdocs.yml`, from `doc/modlab/`) to
https://lukaramishvili.github.io/modlab/ and the simulator to `/simulator/` there

## Rules that prevent real bugs

- LEDs exist only for button indices 0–31. F1–F5 (32–36) have none. Never
  `setLed` ≥ 32.
- Always build the DAC with the hwconfig type (`getDacType()`). There are two
  DAC variants.
- Task stacks are small (1-6 KB, `ModLab.cpp`) and nothing checks them at
  run time. No big locals or temporaries in task code: `x = ModuleSnapshot()`
  built 11 KB on the storage task's 4 KB stack and froze the module at
  start-up. The stm32 build fails on stack frames over 1.5 KB.
- Format text with `stbsp_snprintf` (EngineCommon.h), never `snprintf`: the
  firmware's newlib-nano printf prints nothing for `%f` / `%g` (values showed
  as a bare "V", the save file lost its numbers). The simulator hides this.
- Never write flash sector 3 (0x0800C000). It holds the user's CV calibration.
- Engines: no drivers, no OS calls, no heap, no `rand()`, C++11. Volts as
  `float`. Data passed in (`TickIn`/`TickOut`), no class hierarchies. New
  engine = header in `engines/` (with a `StateField` list of all its state
  fields) + `EngineType` + union member + table row + tests.
- Keep the golden checksum in `test_engines.cpp` unless the change is meant
  to alter output (then update it and say why in the commit).
- Multi-field UI -> engine changes (like engine type) go through
  `SharedState::commands`, never direct from the UI task.
  Params as `int` with `ParamInfo`, names ≤ 6 characters, 5 per page.
- The web build needs `int main()` without arguments under `__EMSCRIPTEN__`,
  `ALLOW_MEMORY_GROWTH`, `STACK_SIZE=5MB` and `--pre-js web/webmidi.js`.
  Don't "simplify" these away.
- When a mode's parameters or behaviour change, update its page in
  `doc/modlab/modes/`. When a control changes, update `doc/modlab/controls.md` and
  the cheatsheet (`doc/modlab/cheatsheet/modlab-cheatsheet.html`, then
  `make-pdf.sh`). New doc pages go in the `mkdocs.yml` menu. After any change to what the screen shows, run
  `./doc-screens.sh` and commit the changed PNGs in the same commit (CI
  checks). A new mode needs a state in `doc/modlab/screens/`.
- Every firmware change must build for both `stm32` and `sim`. Add tests to
  `test_engines.cpp` for engine logic.

## Status

Builds, unit tests pass, runs in the browser, CI green. Runs on the module
(since December 2026); **CHAIN and the CV inputs are not yet tried there.** Next
up (see ARCHITECTURE.md §9): more modulator types.
