# ModLab: minimal custom firmware for the Westlicht PER|FORMER

This firmware turns the PER|FORMER into 8 simple CV/gate modulation channels.
Each channel runs one engine: OFF, LFO or TURING. Out of the box, CV/Gate 1 is
an LFO and CV/Gate 2 is a Turing machine.

**Status: proof of concept.** It compiles, and the engine logic is unit-tested
on a desktop, but it has **not been run on real hardware yet**.

## Controls

| Control | Action |
|---|---|
| T1..T8 | select channel (CV n / Gate n) |
| F1..F5 | select one of the 5 parameters shown at the bottom of the screen |
| Turn encoder | edit the selected parameter (hold SHIFT for x10) |
| Hold encoder + turn | change engine type: OFF / LFO / TURING |
| Hold S1..S16 + turn | per-step level, 0-100 % (Turing) |
| Clock in | advances Turing channels (internal 8 Hz clock if no clock for 2 s) |
| Reset in | resets all phases and steps |

**LFO** (F1-F5): SHAPE (sine/tri/saw+/saw-/square/S&H), RATE (0.01-20 Hz),
DEPTH (0-5 V), OFFSET (±5 V), WIDTH (skew/pulse width). Gate = square at WIDTH.

**TURING** (F1-F5): FLIP (0 = locked loop, 50 % = fully random), LENGTH (2-16),
RANGE (0.1-5 V), SCALE (off/chromatic/major/minor/pent/minor pent), DIV (/1-/16).
Gate = 10 ms trigger when the newest bit is 1.

Your CV calibration from the stock firmware is read from flash and used as-is.

## Files

- `Engines.h`: LFO, Turing machine, quantizer. Pure C++ with no hardware access, so it can be tested on a desktop.
- `ModLab.cpp`: drivers, engine task (1 ms), UI task (50 fps), display.
- `test_engines.cpp`: desktop tests (`g++ -std=c++17 -I. test_engines.cpp && ./a.out`).

## Build

1. Clone upstream: `git clone --recursive https://github.com/westlicht/performer.git`
2. Copy this folder to `src/apps/modlab` and add `add_subdirectory(modlab)` to `src/apps/CMakeLists.txt`.
3. Use the stock toolchain (`make tools_install && make setup_stm32`), then
   `cd build/stm32/release && make -j modlab`.

If you use a newer arm-none-eabi-gcc (13.x) instead, apply `toolchain-gcc13.patch`
and configure with `-DCMAKE_CXX_FLAGS="-include algorithm"`.

The build output is `build/stm32/release/src/apps/modlab/UPDATE.DAT`.

## Flash (no programmer needed)

1. Copy `UPDATE.DAT` to the root of a FAT32 SD card and insert it.
2. Power on while holding the encoder; the bootloader starts.
3. Confirm the update.

**To go back:** flash the official `UPDATE.DAT` from the Performer releases the
same way. The bootloader and the calibration sector are never overwritten.
