# Doc screenshots

Each `<name>.json` here is a module state ([format](../features/state-snapshot.md)).
`<name>.png` next to it is what the module's screen shows in that state,
rendered by the module's own drawing code (`src/apps/modlab/Screen.h`). The
PNGs are generated: don't edit them.

```
./doc-screens.sh            # render: writes the PNGs that changed, deletes PNGs without a .json
./doc-screens.sh --check    # what CI runs: fails if a PNG is out of date or missing
```

It needs only a C++17 compiler and takes about a second. Run it after
changing the screen, an engine's parameters or formatting, or a state file,
and **commit the PNGs together with that change**. CI fails while a committed
image doesn't match the code.

## Adding a screenshot

1. Write `<mode>-<what>.json`, or capture one in the desktop simulator: set
   it up, press Left Alt (PAGE), and move the `modlab-state-<n>.json` it
   writes here.
2. Run `./doc-screens.sh`.
3. Link the PNG from the doc page: `![caption](../screens/<name>.png)`.

A hand-written state needs only the patch. Give it `"run": <seconds>` to run
the module forward before drawing, so the scope has a trace. That uses the
internal 8 Hz clock and a fixed seed, so it renders the same every time.
Keys the reader doesn't know are skipped, so `"caption"` is free text for
your own notes.

```json
{
  "version": 1,
  "caption": "LFO S&H at 2.2 Hz",
  "run": 6,
  "ui": { "channel": 0, "param": 0 },
  "channels": [ { "type": "LFO", "params": [5, 90, 40, 0, 50] } ]
}
```

Every engine must appear on at least one screen (as the selected channel's
mode), or the render fails. That way a new mode can't ship without one.

| State | Shows | Used in |
|---|---|---|
| `lfo-default` | the power-on LFO | [lfo.md](../modes/lfo.md) |
| `lfo-sample-hold` | S&H shape | [lfo.md](../modes/lfo.md) |
| `turing-default` | the power-on Turing machine | [turing.md](../modes/turing.md) |
| `turing-step-levels` | the step view while S5 is held | [turing.md](../modes/turing.md) |
| `glide-rise` | GLIDE RISE 60 % with T2 held | [modes/README.md](../modes/README.md) |
