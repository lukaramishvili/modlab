# Saving to the SD card

Status: **implemented** (simulator tested; not yet on a real module).

ModLab keeps the whole patch on the SD card and loads it at power-on:
every channel's mode, parameters, step levels, GLIDE, MIDI page settings,
**cross-modulation routing** (sources and amounts), and the **TURING
registers** (with the steps you turned on / off), so a loop you liked comes back after a power
cycle. The selected channel and parameter come back too. The module comes up
stopped, on step 1 ([play-pause.md](play-pause.md)).

## Using it

- **Nothing to do:** ModLab saves by itself (below) and loads at start-up
  ("LOADED FROM SD" in the header).
- **PAGE + T1** (printed PROJECT on the panel): save now ("SAVED", or
  "NO SD CARD" / "SAVE FAILED").
- No card: ModLab runs with its default patch and says "NO SD CARD" at
  start-up. It never formats a card.

There is one patch, always overwritten by the latest save. Planned: several
presets, with PAGE + T1 opening a screen to choose them.

The file is `MODLAB.JSN` in the card's root: the module state as JSON (the
[snapshot format](state-snapshot.md) without the scope history), about 3 KB
(up to about 24 KB when every pattern slot of every channel is filled). 303 and
CHAIN have their own pattern slots; those of the mode a channel is *not* in
follow as a second JSON document in the same file (eight OFF channels with only
patterns), so one rename saves both. Files from before that, with 303 patterns
and chains in one set of slots, are sorted when loaded.
You can read and edit it on a computer. A save writes `MODLAB.TMP` in full,
then replaces `MODLAB.JSN` with it, so a power cut during a save leaves one of
the two intact, and loading falls back to `MODLAB.TMP`.

## When it saves, and why not every 15 s

An SD card wears with each write. A 3 KB save is small, but each one also
rewrites the same few FAT and directory sectors, and cards program whole
pages (16 KB or more), so one save costs one page program or more. A good
card spreads this across the whole card (wear levelling). A cheap one may
not do it well for those FAT sectors. So the rule is: **write only when
something would be lost, and never on a timer alone.**

| Trigger | When |
|---|---|
| An edit (mode, parameter, step level, step on / off, GLIDE, MIDI setting, cross-mod source or amount) | 5 s after the **last** edit, so a burst of encoder turns is one write |
| A TURING loop changing (FLIP above 0 rewrites it) | at most every **5 minutes**, only while it changes |
| PAGE + T1 | at once |
| A save failed (no card) | the next automatic try 60 s later |

A **locked loop** (FLIP 0) only rotates, and ModLab compares loops up to
rotation, so a locked patch writes **nothing** after it has been saved. An
LFO's phase is never worth a write. A patch that sits still writes nothing at
all.

What that costs over a year, in saves:

| Scheme | Saves per day of running | Per year (24/7) |
|---|---|---|
| Every 15 s (asked about) | 5,760 | 2.1 million |
| Every 60 s | 1,440 | 525,000 |
| Every 5 min (ModLab, only while a loop changes) | at most 288 | at most 105,000 |
| Edits only, locked loops | a few per session | a few thousand |

Every 15 s is more than needed. A loop at FLIP above 0 is random by design,
so losing its last few minutes rarely matters. A loop worth keeping is
usually one you **lock** (FLIP 0), and that edit saves it 5 s later. If you
want the latest random state kept, press PAGE + T1. Every 60 s would
probably be fine on a good card. 5 minutes keeps even a cheap card safe for
years, so it's the default (`SavePolicy::StateIntervalMs` in `Storage.h`).

## How it works

- `Storage.h` (pure, tested in `test_engines.cpp`): `patchKey`, `stateKey`
  (from `EngineDesc::saveKey`: TURING returns its loop up to rotation, other
  engines 0) and `SavePolicy`, which decides when a save is due.
- `ModLabStorage.h`: `StorageTask`, running in its own task at the lowest
  priority every 100 ms, so a slow card write never delays the engine or UI.
  It is the only code that touches the card (FatFs is built without locking).
- The engine never pauses: when a save is due, the storage task asks the
  engine task for a copy of the channels (`SharedState::captureRequest`),
  which it makes between two ticks. Loading at start-up goes the same way in
  (`loadRequest`).
- The simulator keeps its card in `sdcard.iso` in its working directory and
  formats that image when it can't be read. `MODLAB_STATE=<file>` skips
  loading from the card.

## Adding state worth saving to a new engine

Give the engine's `EngineDesc::saveKey` a function returning a key that
changes when the state changes in a way worth keeping. Its state fields are
already saved (they're in its `StateField` list); the key only decides when
an unchanged patch is worth a timed save.
