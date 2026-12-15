# Doc screenshots

The images in these docs are generated, not taken by hand. Each one comes
from a module state written as JSON. A small program draws the screen and
the LEDs from it with the module's own code, and the front panel around
them. The PNGs are committed, and CI checks that they match the code.

![A generated whole-module image](../screens/turing-step-levels.png)

## Using it

| Command / control | Action |
|---|---|
| `./doc-screens.sh` | render every `doc/modlab/screens/*.json`; writes only the PNGs that changed and deletes PNGs without a state |
| `./doc-screens.sh --check` | what CI runs: fails if a PNG is out of date, missing or orphaned |
| desktop simulator: SHIFT + PAGE (Left Shift + Left Alt) | save the running module as `modlab-state-<n>.json` in the current directory (the browser prints it to the console) |
| `MODLAB_STATE=<file> ./src/apps/modlab/modlab` | start the desktop simulator from a state |

To add an image: write `<mode>-<what>.json` in `doc/modlab/screens/` (or
capture one with SHIFT + PAGE), run `./doc-screens.sh`, and link the PNG. The state
format, including `"run"`, `"cvIn"`, captions and the `"panel"` marks
(pressed buttons, an encoder arrow, patch cables), is in
[../screens/README.md](../screens/README.md) and
[state-snapshot.md](state-snapshot.md).

## Behaviour

- **Two images per state:** `<name>.png`, the whole module (1078 × 801),
  and `<name>-screen.png`, the screen alone at 3× (768 × 192).
- **Exactly what the module shows:** the screen is `Screen::draw` and the
  LEDs `panelLeds`, the same functions the module runs. Held buttons from
  the state's `ui` are drawn pressed.
- **`"run": s`** ticks the module forward s seconds first, as the engine task
  would (the internal clock at the state's `"tempo"` unless it has a `"clock"`, CV inputs held at
  `"cvIn"`), so the scope has a trace.
- **Deterministic:** the same state gives the same bytes on every machine.
  Compiled with `-ffp-contract=off` (no fused multiply-add on ARM Macs), no
  trig in the panel drawing, a fixed seed per channel. Clang on macOS, GCC,
  and CI's Ubuntu give identical PNGs, so the check is a byte comparison.
- **Every mode is shown:** the run fails if some mode isn't on the selected
  channel of at least one state. A new mode needs a state.
- **Cheap:** a few seconds, mostly compiling one C++ file. Only changed PNGs
  are rewritten, so git sees only real changes.

## In the code

- `doc-screens.sh` (repo root): compiles and runs the generator.
- `src/apps/modlab/doc_screens.cpp`: reads the states, runs them, writes the
  PNGs (stb_image_write), the coverage check.
- `src/apps/modlab/ModulePanel.h`: the panel from the simulator's artwork
  (`src/platform/sim/assets/frontpanel.png`) and its layout table
  (`Frontpanel.h`): jacks, LEDs, buttons, the encoder, cables.
- `Snapshot.h` (`runSnapshot`), `SnapshotJson.h` (reading), `Screen.h`.
- CI: the `doc-screens` job in `.github/workflows/modlab.yml` runs
  `./doc-screens.sh --check`.
- States: `doc/modlab/screens/*.json`.
