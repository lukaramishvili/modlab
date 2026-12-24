# For developers

How ModLab is built, and the plans behind its features. The user pages are
[controls](controls.md), [modes](modes/README.md) and [features](features/README.md).

| Page | About |
|---|---|
| [ARCHITECTURE.md](https://github.com/lukaramishvili/modlab/blob/master/ARCHITECTURE.md) | the design, the hardware map, workarounds, roadmap |
| [Code and build](https://github.com/lukaramishvili/modlab/blob/master/src/apps/modlab/README.md) | the source files, building the firmware and the simulators |
| [State snapshots](features/state-snapshot.md) | the module's state as JSON: the save file and the doc screenshots |
| [Doc screenshots](features/doc-screenshots.md), [the states](screens/README.md) | how the images in this manual are made |
| [MIDI out](features/desktop-midi-out.md) | hardware, desktop and browser MIDI |
| [303: research and design](features/303-plan.md) | how the real 303 works and what ModLab took from it |
| [Look-ahead slew](lookahead-slew.md) | the plan behind the glides that land on the step |
| [Engine refactor](engine-refactor.md) | one descriptor per mode (done) |

## This site

`mkdocs.yml` turns `doc/modlab/` into the site on every push to `master`, and the
simulator goes next to it in `/simulator/`. To see it locally:

```
pip install -r doc/requirements.txt
mkdocs serve
```

The cheatsheet's source is `cheatsheet/modlab-cheatsheet.html`; after a change run
`cheatsheet/make-pdf.sh`, which makes the PDF and the preview images and checks
that everything fits its A4 pages. When a control changes, change the
cheatsheet too. A new mode gets its own page there (a `<section>` with an id)
and its image in `cheatsheet/README.md`.

## Adding a mode

The conventions are in ARCHITECTURE.md §8. Every mode needs a page in `modes/` with the
same sections as [LFO](modes/lfo.md), at least one screenshot (a state in
[screens/](screens/README.md) and `./doc-screens.sh`), and its lines in the
[controls](controls.md), the cheatsheet and `mkdocs.yml`.

## Writing a feature page

- Start with one paragraph saying what it does, then **Using it** (controls,
  as a table where there are several), then **Behaviour** (exact rules,
  edge cases), then **In the code** (files, the tests that cover it), and
  limits or plans last.
- Name buttons as printed on the panel (T1, S1, F1, PLAY, SHIFT), and give the
  simulator keys where they help.
- Show the screen: add a state in [screens/](screens/README.md), run
  `./doc-screens.sh`, and link the `-screen.png` (screen alone) or `.png`
  (whole module).
- Add the page to the table above, and its controls to
  [controls](controls.md) and
  [src/apps/modlab/README.md](https://github.com/lukaramishvili/modlab/blob/master/src/apps/modlab/README.md).
