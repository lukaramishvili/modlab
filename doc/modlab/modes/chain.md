# CHAIN mode

On paper: [the CHAIN cheatsheet](../cheatsheet/README.md#chain).

*Not yet tried on the module, only in the simulator.*

Clocked waveforms, one looping or up to 32 in a row, each with its own
length. It follows the Acid Rain Maestro, so its tutorials mostly apply. One step =
one clock = a 16th note.

![A chain of 4+3+1 steps: RAMP+, smooth TRI, SQUARE](../screens/chain-playing.png)

## Controls

| Button | Function |
|---|---|
| S1–S8 | HIGH, LOW, SQUARE, RANDOM, RAMP+, RAMP−, TRI, INVTRI |
| S9–S13 | length 1/2, 1/4, 1/8, 1/16, 1/32 = 8, 4, 2, 1, ½ steps |
| S14 | DOT: length × 1½ |
| S15 | SMOOTH: ramps, triangles and RANDOM become curves; SHIFT + S15: BIPOLAR, −5…+5 V instead of 0…5 V |
| S16 | start a chain; again: finish and play it |
| tap PATT | SLOW: the lengths become 8, 16, 32, 64, 128 steps |
| PERF | TRIPLET: length × 2/3 |
| hold PATT | the pattern page ([303](303.md#the-pattern-page-hold-patt)): 16 chains per channel. PATT + S*n* switches every 303 and CHAIN channel, PATT + T*x* + S*n* only that one. It opens after a quarter second, or at once with another button |

**Without a chain** each button changes the channel at once, in time. A
waveform tap replaces the slot's chain with that one waveform (PATT + SHIFT +
encoder press brings it back).

**Building a chain:** S16, then lengths and waveforms, then S16. A length and the
modifiers stay on for every waveform after them; each waveform tap adds one.
The old chain plays on until the last S16.

| Count | Taps |
|---|---|
| 4+1 = 5 | S16, 1/4, RAMP+, 1/16, RAMP+, S16 |
| 4+3 = 7 | S16, 1/4, RAMP+, DOT, 1/8, RAMP+, S16 |
| 16 × 1 | S16, 1/16, RAMP+, turn the encoder 15 clicks, S16 |
| two halves and three thirds of a beat | S16, 1/8, RAMP+ ×2, TRIPLET, RAMP+ ×3, S16 |

- Turn the encoder: right = the last waveform once more, left = take it away.
- PAGE leaves without a change; so does S16 with nothing added, or selecting
  another channel.
- Every draft starts with the modifiers off. Waveforms added before any length
  follow the channel's LENGTH, also when it changes later.
- At most 32 waveforms, in at most 16 groups of equal neighbours (a group holds up to 8): CHAIN FULL.

![Building 4+3](../screens/chain-build-screen.png)

## Parameters

| Key | Name | Range | Default | Meaning |
|---|---|---|---|---|
| F1 | WAVE | the 8 waveforms | RAMP− | the waveform without a chain |
| F2 | LENGTH | 1/32T … S1/32. | 1/4 | the length without a chain (T triplet, . dotted, S slow) |
| F3 | SMOOTH | OFF, ON | OFF | ON: every waveform |
| F4 | BIPOL | OFF, ON | OFF | ON: every waveform |
| F5 | TRIG | LOOP, CV1–4 IN, CH1–8 G | LOOP | one-shot, below |

## Behaviour

- **In time, always.** The position is counted from the last reset, so a new
  length, waveform or chain is where it would have been had it played all
  along. A chain of 5 steps runs against 16 until RST IN or SHIFT + PLAY.
- **Gate:** high for the first half of each waveform. LOW is a rest: no gate.
- **TRIG:** each rising edge (a CV input above 1 V, or that channel's gate)
  plays the next waveform once, then its last value holds.
- **MIDI:** CC by default; NOTE plays a note per gate.
- **CHAIN has its own 16 slots.** Changing the mode to 303 and back leaves both
  modes' patterns as they were.
- LEVEL and GLIDE of the channel strip work; POLAR does nothing (use BIPOL).

## Differences from the Maestro

- Its manual gives "triplet" as × 1½ in the table and × 2/3 in the text: here
  they are DOT and TRIPLET.
- Not there: applying one chain to several channels at once (copy and paste on
  the pattern page instead), mute, tap tempo, the PPQN setting (a clock is always a 16th).

## In the code

- `engines/Chain.h`; buttons `UiTask::chainButton` (`ModLabCore.h`); drawing
  `Screen::drawChain`; LEDs `panelLeds`.
- Tests: `testChain` in `test_engines.cpp`. Doc states: `doc/modlab/screens/chain-*.json`.
