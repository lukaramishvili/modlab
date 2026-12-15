# The MIDI page

Each channel sends MIDI from the MIDI OUT jack (in the simulators, a virtual
port or Web MIDI: [desktop-midi-out.md](desktop-midi-out.md)). The MIDI page
sets what it sends: notes, a CC, or nothing, on which MIDI channel, with
which velocity.

![MIDI page, TURING notes](../screens/midi-notes-screen.png)
![MIDI page, LFO on CC 74](../screens/midi-cc-screen.png)

## Using it

| Control | Action |
|---|---|
| SHIFT + T4 (printed MIDI OUTPUT) | open the MIDI page of the selected channel |
| T1–T8 | switch channel; the page stays open |
| F1–F4 | select a setting |
| turn encoder | change it (SHIFT: ×10) |
| SHIFT + F4 | choose a source for the velocity (the cross-mod source picker) |
| hold F4 + turn | the velocity source's amount |
| SHIFT + S1 (printed STEPS) | back to the main view |

SHIFT + T4 only opens the page; pressing it again keeps it open.

| F | Setting | Values | Default |
|---|---|---|---|
| F1 | MODE | OFF, NOTE (modes that play notes: TURING, LFO), CC (any mode) | the mode's natural one |
| F2 | CHAN | MIDI channel 1–16 | CH*n* → MIDI channel *n* |
| F3 | CC | controller 0–119, shown with its standard name, e.g. "74 CUTOFF (BRIGHTNESS)" | 1 (MOD WHEEL) |
| F4 | VEL | note velocity 1–127, or from a source | 100 |
| F5 | OUT | live, read-only: the note playing (lit while the gate is high), or the CC value being sent | |

Each tile has an icon above its name and value (a DIN socket for CHAN, a
knob for CC, a velocity bar for VEL), like the cross-mod pickers. The header
says what the selected setting means.

## Behaviour

- **NOTE, TURING:** a step that fires its gate sends a note-on; the note lasts until
  the next step starts. Pitch is the channel's CV at 1 V/oct, 0 V = C4
  (note 60). Several steps within 1 ms play as one note.
- **NOTE, LFO:** a note per gate: on when the gate rises (each cycle's
  start), off when it falls, so WIDTH is the note length. Pitch as above, from
  the CV at the rise ([../modes/lfo.md](../modes/lfo.md#midi-out)).
- **CC:** the CV, −5…+5 V → 0…127, sent when it changes, at most every
  20 ms per channel (channels staggered by 2 ms).
- **Mode changes:** changing a channel's engine picks its natural MIDI mode
  (NOTE for TURING, CC for the others, the LFO included), unless MIDI is OFF
  for that channel, which stays OFF.
- **Held notes end** when the channel's mode, MIDI channel or settings
  change, on RST IN, on SHIFT + PLAY, and when PLAY pauses. At start-up
  ModLab sends All Notes Off on all 16 MIDI channels.
- **Rate:** a token bucket keeps the output under the 31250 baud wire rate,
  so the driver never blocks the engine.
- **Velocity from a source:** each note takes the source's value as it plays.
  A new source starts at +100 %: the source alone over 1–127. Details:
  [midi-velocity-source.md](midi-velocity-source.md).
- **Saved** on the SD card with the patch, 5 s after the last change.

## In the code

- `src/apps/modlab/MidiPage.h`: the settings as fields, editing, formatting,
  the standard CC names, note velocity from a source.
- `src/apps/modlab/ChannelMidi.h`: a channel → what MIDI out needs.
- `src/apps/modlab/MidiOut.h`: notes, CCs, the rate limit (pure, tested by
  `test_midi.cpp`).
- `src/apps/modlab/Screen.h` `drawMidiPage`: the tiles.
- Doc states: `doc/modlab/screens/midi-*.json`.
