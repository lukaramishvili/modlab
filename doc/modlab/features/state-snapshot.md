# State snapshots

Status: **implemented** (`Snapshot.h`, `SnapshotJson.h`, hooks in
`ModLabCore.h` and `ModLabSim.cpp`). Not saved on the module itself yet.

## 1. Goal

One data shape that holds the **whole module state**: everything needed to
draw exactly what the module shows, and to keep running from that moment. It
is the input of the doc screenshot generator. A doc page names a state file,
and the generator loads it and renders the screen.

Snapshots are not presets. A preset (roadmap §9.7, "saving state") would keep
only the patch: types, params and step levels. A snapshot also keeps engine
internals, the scope history, the UI selection and the clock phase.

## 2. Where it lives

| Piece | What it does |
|---|---|
| `Snapshot.h` | `ModuleSnapshot`: plain data, platform independent |
| `EngineCommon.h` `StateField`, each engine's `<engine>StateFields[]`, `EngineDesc::stateFields` | names, kinds and offsets of every engine state field, so engine state is saved by name |
| `SnapshotJson.h` | `writeSnapshotJson()` / `readSnapshotJson()`, no heap. Used by the simulator, the tests and the screenshot generator, not the firmware |
| `ModLabCore.h` | `captureModule(shared, ui, snap)`, `restoreModule(snap, shared, engine, ui)`, `UiTask::redraw()` |
| `ModLabSim.cpp` | PAGE (Left Alt) saves `modlab-state-<n>.json` in the current directory and prints it (in the browser it only prints, to the console). `MODLAB_STATE=<file>` loads a snapshot at start |

**Rendering a snapshot** (what the screenshot generator does): build the
module as `ModLabSim.cpp` does, then `readSnapshotJson` → `restoreModule` →
`ui.redraw()`, and read the screen (`Simulator::screenshot()` writes a PNG)
**before** running any more engine ticks. `redraw()` draws the LEDs and the
screen without reading input or moving the scope history.

Capture and restore copy all channels at once. Call them between task
updates, never while the engine task can run (on the module that means
suspending it first).

## 3. JSON format (version 1)

```json
{
  "format": "modlab-state",
  "version": 1,
  "rng": 2654435769,
  "clock": { "period": 0.125, "sinceLast": 0.087 },
  "ui": { "channel": 1, "param": 4, "heldStep": -1, "encoderHeld": false, "shiftHeld": false },
  "channels": [
    {
      "type": "LFO",
      "params": [0, 60, 50, 0, 50],
      "steps": [100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100],
      "cv": 2.93892622,
      "gate": true,
      "state": { "phase": 0.1, "sampleHold": 0 },
      "history": [0, 0.0314107, "... 129 samples in all ..."]
    },
    { "type": "TURING", "params": [10, 8, 50, 5, 5], "state": { "reg": 40961, "step": 3, "subCount": 0, "subInClock": 0, "sinceClock": 0.087, "clocked": true, "gateTimer": 0, "cv": 1.25 }, "...": "..." },
    { "type": "OFF", "params": [0, 0, 0, 0, 0], "state": {}, "...": "..." }
  ]
}
```

| Key | Meaning |
|---|---|
| `format`, `version` | `"modlab-state"`, `1`. `version` is required. A file from a newer version is refused |
| `rng` | the engine task's xorshift32 state (1 … 2³²−1). Random events after loading follow from it |
| `clock.period` | seconds between clocks as the engine measures them; `0` = no clock expected. With no external clock the module runs at 0.125 s (8 Hz) |
| `clock.sinceLast` | seconds since the last clock, in `[0, period)`. Places the next steps in the scope forecast |
| `ui.channel` | selected channel 0–7 (T1–T8): the one on screen |
| `ui.param` | selected parameter 0–4 (F1–F5): highlighted in the bottom row |
| `ui.heldStep` | a held step button 0–15 shows the **step view** instead of the scope (engines with steps); `-1` = none |
| `ui.encoderHeld`, `ui.shiftHeld` | encoder pressed (turning changes the type), SHIFT pressed (×10). Nothing on screen depends on them today |
| `channels` | up to 8, CH1 first |
| `channels[].type` | engine name as in `engineTable`: `"OFF"`, `"LFO"`, `"TURING"`. **Required** |
| `channels[].params` | the 5 raw integer params, F1–F5 order, each in its `ParamInfo` min…max (see `doc/modlab/modes/`) |
| `channels[].steps` | 16 step levels, 0–100 % |
| `channels[].cv`, `.gate` | last outputs: volts, gate. The header shows `cv` |
| `channels[].state` | the engine's internal state by field name (from `<engine>StateFields`). OFF has none |
| `channels[].history` | exactly 129 scope samples in volts: the left half of the scope, oldest (x = 0) first, the last one is "now" (x = 128). One sample per UI frame (20 ms) |

Numbers are written so they read back bit-exactly (`%.9g`). Write → read →
write gives the same text, and a reloaded module ticks on identically to the
original (tested in `test_engines.cpp`).

### Hand-written states

The doc screenshots can come from states written by hand. Reading is
forgiving where that helps, and strict where a mistake would be silent:

- Missing keys keep defaults. Channels not listed are OFF. A channel's
  `params` are its engine's defaults, `steps` are 100 %, `cv` 0, `history`
  flat at its `cv`, and the engine state is freshly initialised with a fixed
  seed per channel, so the same file always renders the same. `state` fields
  that are given override the fresh ones. The `ui` defaults are CH1, F1,
  nothing held. `clock` defaults to no clock, and `rng` to the power-on value.
- Unknown keys are skipped, so a file can carry notes such as `"caption"`.
- Refused, with a message and a character offset: syntax errors, an unknown
  `type`, a channel without `type`, a param outside its range, a step level
  outside 0–100, a `history` that is not 129 samples, more than 8 channels,
  `clock.sinceLast` outside `[0, period)`, an `rng` of 0.

The smallest useful file:

```json
{ "version": 1, "ui": { "channel": 1 },
  "channels": [ { "type": "LFO" }, { "type": "TURING", "params": [10, 12, 30, 5, 7] } ] }
```

## 4. Adding an engine

List every field of its state struct in a `StateField` table in its header,
and put it in its `engineTable` row (`MODLAB_FIELDS(table)`). A field missing
from the table won't be saved. The reload test in `test_engines.cpp` catches
that: it runs every engine type, reloads the module from JSON, and ticks it
next to the original. A renamed or removed field breaks
older files only softly: an unknown name is skipped and a missing one keeps
its fresh value.

Changing the meaning of existing keys bumps `SnapshotVersion`.
