# Steps on / off

On a TURING channel, the S1–S16 LEDs show which steps of the loop fire their
gate, as the running machine has them. A tap on a step button turns that
step on or off. Your change holds until the machine changes that step
itself.

![TURING: the step LEDs show the loop's gates](../screens/turing-default.png)

## Using it

| Control | Simulator | Action |
|---|---|---|
| tap S1–S16 | A–K, Z–M, comma | turn that step on / off |
| hold S1–S16 + turn | hold the key + wheel | the step's level (doesn't toggle it) |

LEDs, for steps 1 to LENGTH:

| LED | Meaning |
|---|---|
| green | the step is on: it fires its gate (and a MIDI note) |
| red | the step playing now (off) |
| yellow (red + green) | the step playing now, on |
| dark | off, or beyond LENGTH |

While a step button is held, the screen shows the loop's levels as bars:
filled = on, outline = off, the held step bright; the header reads e.g.
"STEP 5 100% ON".

## Behaviour

- A Turing machine's gate is the register bit that shifts in at each step.
  A step is **on** when its bit is 1, so the LEDs are filled in by the
  machine as it runs, and a tap flips that bit.
- The change **stays** loop after loop while FLIP leaves the step alone. When
  the step comes round and FLIP flips it, the **machine's change replaces
  yours**. With FLIP at 0 (LOCK) your change stays for good.
- The same bit is part of the CV (the output is the register's low 8 bits),
  so turning a step on or off also changes the pitches of the next few steps
  a little. That is how a Turing machine works; the step levels are separate
  and don't change.
- A tap on a step beyond LENGTH does nothing.
- A tap happens on **release**, and only if the encoder didn't turn while the
  button was held (holding and turning sets the level instead).
- Taps are **saved** to the SD card like any edit: 5 s after the last one.
- Only TURING has steps today. Other engines ignore the S buttons.

## In the code

- `turingStepOn` / `turingToggleStep` (`engines/Turing.h`): step *t* is
  register bit `(step - t) mod LENGTH`.
- `EngineDesc::stepOn` / `toggleStep` (`Engines.h`): `nullptr` for engines
  without steps. `Channel::stepOn()` / `toggleStep()` use the params the
  engine runs with (modulated LENGTH included).
- The UI sends `Command::ToggleStep` (`CommandQueue.h`); the engine task
  applies it between ticks.
- `Channel::stepEdits` counts taps, so `patchKey` (`Storage.h`) sees them as
  edits, not as loop changes on the 5-minute timer.
- Tests (`test_engines.cpp`, "Steps on / off"): the LEDs predict the next
  loop, a tap holds for two loops when locked, FLIP 100 % replaces it.
