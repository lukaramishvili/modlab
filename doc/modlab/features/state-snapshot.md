# State snapshots

Status: **implemented** (`Snapshot.h`, `SnapshotJson.h`, `Screen.h`, hooks in
`ModLabCore.h` and `ModLabSim.cpp`, doc renderer `doc_screens.cpp`). Not
saved on the module itself yet.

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
| `Snapshot.h` `runSnapshot()` | runs a snapshot forward like the engine task (for `"run"`) |
| `Screen.h` | the screen, drawn from state alone (channel, `UiSnapshot`, history, clock). `UiTask` and the doc renderer both use it |
| `Screen.h` `panelLeds()` | the 32 LEDs from state alone. `UiTask` and the doc renderer both use it |
| `ModulePanel.h` | the whole front panel as an image: artwork, screen, LEDs, held buttons, `"panel"` marks (desktop only) |
| `doc_screens.cpp`, `./doc-screens.sh` | renders `doc/modlab/screens/*.json` to PNGs (whole module and screen alone); `--check` for CI. See [the states](../screens/README.md) |
| `ModLabCore.h` | `captureModule(shared, ui, snap)`, `restoreModule(snap, shared, engine, ui)`, `UiTask::redraw()` |
| `ModLabSim.cpp` | SHIFT + PAGE (Left Shift + Left Alt) saves `modlab-state-<n>.json` in the current directory and prints it (in the browser it only prints, to the console). `MODLAB_STATE=<file>` loads a snapshot at start |

**Rendering a snapshot** (what `doc_screens.cpp` does): `readSnapshotJson`,
`runSnapshot` if it has `"run"`, then `Screen::draw()` with the selected
channel, `snap.ui`, its history and `snap.clock` into a 256×64 canvas. No
drivers, no simulator, no clock reads, so the result is the same on every
machine. In a running simulator, `restoreModule` then `ui.redraw()` shows a
snapshot; `redraw()` draws the LEDs and the screen without reading input or
moving the scope history.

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
  "ui": { "channel": 1, "param": 4, "heldStep": -1, "heldTrack": -1, "encoderHeld": false, "shiftHeld": false },
  "channels": [
    {
      "type": "LFO",
      "params": [0, 60, 50, 0, 50],
      "steps": [100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100],
      "glide": 0,
      "polar": "BI",
      "level": 100,
      "cv": 2.93892622,
      "rawCv": 2.93892622,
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
| `panel` | only read, never written: hands and cables for doc images (`press`, `turn`, `patch`). See [the states](../screens/README.md#hands-and-cables-panel) |
| `run` | only read, never written: seconds (0–60) to run the module forward after loading, so a hand-written patch shows a live scope. Uses `clock`, or the internal clock at `tempo` when there is none |
| `format`, `version` | `"modlab-state"`, `1`. `version` is required. A file from a newer version is refused |
| `cvIn` | CV1–CV4 IN in volts (−5…5), what SLEW can follow. Held constant by `"run"` |
| `tempo` | TEMPO in BPM, to a tenth (1–1000; default 120): the internal clock, 16ths. Saved with the patch |
| `rng` | the engine task's xorshift32 state (1 … 2³²−1). Random events after loading follow from it |
| `clock.period` | seconds between clocks as the engine measures them; `0` = no clock expected. With no external clock the module runs at 0.125 s (8 Hz) |
| `clock.sinceLast` | seconds since the last clock, in `[0, period)`. Places the next steps in the scope forecast |
| `ui.channel` | selected channel 0–7 (T1–T8): the one on screen |
| `ui.param` | the selected channel's parameter, 0–9 (page 2 = 5–9): highlighted in the bottom row |
| `ui.channelParams` | each channel's own selection, page × 5 + column (0–9), 8 numbers: what PAGE and F1–F5 last chose on it. Written once any is known; left out, the selected channel takes `ui.param` and the others page 1, F1 |
| `ui.heldStep` | a held step button 0–15 shows the **step view** instead of the scope (engines with steps); `-1` = none |
| `ui.picker`, `ui.pickerChannel`, `ui.pickerHover` | a cross-mod picker: 0 none, 1 source channels (SHIFT + F*x*), 2 one channel's sources, 3 destination (PAGE + T3); its channel (2: the source, 3: the destination) and hovered tile |
| `ui.paused` | PLAY toggled off: drawn as PAUSED with a red PLAY LED, scopes and forecast stand still |
| `ui.chainDraft`, `ui.chainNext` | CHAIN: the chain being built, and a one-item chain whose length, `~` and `!` the next waveform gets; written only while building |
| `ui.patternPage`, `ui.latchHeld` | PATT held: the pattern page; F1 LATCH held on it |
| `ui.genPage`, `ui.genField` | GEN is open (PERF on a 303); its selected setting 0–8 (page 2 = 5–8) |
| `ui.heldParam` | an F button held over a modulated parameter: the column shows its source and amount |
| `channels[].mods` | cross-modulation, one `[source tag, amount]` per parameter: tags `"1C"` CV, `"1G"` gate, `"1P"`/`"1Q"` LFO taps, `"1R"`/`"1B"` TURING taps, `"1.2"` CH1's F2 parameter, `"I1"`–`"I4"` CV IN; `""` none; amount −100…+100 |
| `ui.midiPage`, `ui.midiField` | the MIDI page is open (PAGE + T4), and its selected setting 0–4 (F1–F5) |
| `ui.heldTrack` | a held T button 0–7 shows that channel's strip (GLIDE, POLAR, LEVEL) in the parameter row; `-1` = none |
| `ui.stripField` | the strip's chosen setting: 0 GLIDE, 1 POLAR, 2 LEVEL (hold T + F1–F3) |
| `ui.stepField` | what a held step's encoder edits: 0 nothing, 1 LEVEL (F2), 2 NOTE (F4) |
| `ui.encoderHeld`, `ui.shiftHeld` | encoder pressed (turning changes the type), SHIFT pressed (×10). Nothing on screen depends on them today; the module image draws them pressed |
| `channels` | up to 8, CH1 first |
| `channels[].type` | engine name as in `engineTable`: `"OFF"`, `"LFO"`, `"TURING"`. **Required** |
| `channels[].params` | the raw integer params, F1–F5 order (a 303 has 7: page 2 follows page 1), each in its `ParamInfo` min…max (see `doc/modlab/modes/`); `ui.param` 0–9 counts across pages |
| `channels[].patterns[].chain` | a CHAIN slot (instead of `time` and `pitch`), one item per run without spaces: repeats (2–8, left out for 1), waveform (`H L S R`, `U D` ramps, `T V` triangles), length (`a`–`e` = 1/2–1/32, `A`–`E` = the same with SLOW, `-` = the channel's), then `t` triplet or `.` dotted, `~` smooth, `!` bipolar: `UbUc.` = 4+3 |
| `channels[].pattern`, `.queuedPattern`, `.editPattern` | 303 patterns: the slot playing (0–15), the one queued to follow (−1 none), the one the S buttons edit; written when any pattern is used |
| `channels[].editRoot` | the root of the edited pattern on the screen, 0 = the first (then left out) |
| `channels[].patterns` | the non-empty slots: `{ "slot": 0, "time": "NNTR…", "pitch": "C C+> D#/ A- …" }`. `time`: N note, T tie, R rest per step. `pitch`: one token per pitch-list entry: C…B or C' (high C), + UP or - DOWN, > accent, / slide. `roots`, only with more than one [root](../modes/303.md#roots-transposing-a-pattern): the others, as signed semitones from the first: `+7-5`. Listed = exactly these; left out, all are empty |
| `channels[].gen` | [GEN](../modes/303.md#gen-generating-a-pattern)'s settings, 11 numbers: NOTES, OCT, DENS, ACCENT, SLIDE, RHYTHM, GAPS, JUMPS (each its place in the list, from 0; DENS 1–16), TIME (0/1) and LENGTH from before TRIPLT, and the seed of the variation. Left out while untouched |
| `channels[].steps` | 16 step levels, 0–100 % |
| `channels[].stepGate`, `.stepNote` | the step edits (TURING): 16 gates, `""` the machine's, `"ON"` / `"OFF"` forced; 16 notes, `""` the machine's or a name like `"C4"`, `"F#3"` (0 V = C4) |
| `channels[].glide` | GLIDE, −100 … +100 %: < 0 slows rises, > 0 slows falls |
| `channels[].polar`, `.level` | the channel strip: POLAR `"BI"`/`"UNI"`, LEVEL −100 … +100 % (defaults `"BI"`, 100) |
| `channels[].midi` | the MIDI page: `mode` `"OFF"`/`"NOTE"`/`"CC"`, `channel` 1–16, `cc` 0–119, `velocity` 1–127, `velocityMod` `["source tag", amount]` like a parameter's mod (`["", 0]` = none), `threshold` `"GATE"` (TURING, LFO, RANDOM) or volts −5…5. Left out: the engine's natural mode, MIDI channel = the channel's number, CC 1, velocity 100 |
| `channels[].cv`, `.gate` | last outputs: volts after GLIDE (the header shows it), gate |
| `channels[].rawCv` | the output before GLIDE (after POLAR and LEVEL) |
| `channels[].state` | the engine's internal state by field name (from `<engine>StateFields`). OFF has none |
| `channels[].history` | exactly 129 scope samples in volts: the left half of the scope, oldest (x = 0) first, the last one is "now" (x = 128). One sample per UI frame (20 ms) |

Numbers are written so they read back bit-exactly (`%.9g`). Write → read →
write gives the same text, and a reloaded module ticks on identically to the
original (tested in `test_engines.cpp`).

### Hand-written states

The doc screenshots can come from states written by hand. Reading is
forgiving where that helps, and strict where a mistake would be silent:

- Missing keys keep defaults. Channels not listed are OFF. A channel's
  `params` are its engine's defaults, `steps` are 100 %, `glide` 0, `cv` 0,
  `rawCv` = `cv`, `history` flat at its `cv`, and the engine state is freshly initialised with a fixed
  seed per channel, so the same file always renders the same. `state` fields
  that are given override the fresh ones. The `ui` defaults are CH1, F1,
  nothing held. `clock` defaults to no clock, and `rng` to the power-on value.
- Unknown keys are skipped, so a file can carry notes such as `"caption"`.
- Refused, with a message and a character offset: syntax errors, an unknown
  `type`, a channel without `type`, a param outside its range, a step level
  outside 0–100, a `glide` outside ±100, a `history` that is not 129 samples,
  a `run` outside 0–60, more than 8 channels,
  `clock.sinceLast` outside `[0, period)`, an `rng` of 0.

The smallest useful file (`run` gives the scope 6 s of trace):

```json
{ "version": 1, "run": 6, "ui": { "channel": 1 },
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

It also needs a doc screenshot: `./doc-screens.sh` fails until some state in
`doc/modlab/screens/` shows the new engine on the selected channel.

Changing the meaning of existing keys bumps `SnapshotVersion`.
