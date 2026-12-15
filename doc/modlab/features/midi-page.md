# The MIDI page

Each channel sends MIDI from the MIDI OUT jack (in the simulators, a virtual
port or Web MIDI: [desktop-midi-out.md](desktop-midi-out.md)). The MIDI page
sets what it sends: notes, a CC, or nothing, on which MIDI channel, with
which velocity, and in NOTE mode what makes a note (THRESH). Every mode can
play notes.

![MIDI page, TURING notes](../screens/midi-notes-screen.png)
![MIDI page, LFO on CC 74](../screens/midi-cc-screen.png)

## Using it

| Control | Action |
|---|---|
| SHIFT + T4 (printed MIDI OUTPUT) | open the MIDI page of the selected channel |
| T1–T8 | switch channel; the page stays open |
| F1–F5 | select a setting |
| turn encoder | change it (SHIFT: ×10) |
| SHIFT + F4 | choose a source for the velocity (the cross-mod source picker) |
| hold F4 + turn | the velocity source's amount |
| SHIFT + S1 (printed STEPS) | back to the main view |

SHIFT + T4 only opens the page; pressing it again keeps it open.

| F | Setting | Values | Default |
|---|---|---|---|
| F1 | MODE | OFF, NOTE, CC (any mode) | NOTE for TURING, CC for the others |
| F2 | CHAN | MIDI channel 1–16 | CH*n* → MIDI channel *n* |
| F3 | CC | controller 0–119, shown with its standard name, e.g. "74 CUTOFF (BRIGHTNESS)" | 1 (MOD WHEEL) |
| F4 | VEL | note velocity 1–127, or from a source | 100 |
| F5 | THRESH | NOTE mode: what makes a note. **GATE** (modes with their own gate: TURING, LFO, RANDOM, 303): the mode's own gate. **−5.0…+5.0 V**: a note while the CV is above it | GATE for those modes, 0.0 V for the others |

Each tile has an icon above its name and value (a DIN socket for CHAN, a
knob for CC, a velocity bar for VEL, a gate pulse or a wave crossing a line
for THRESH), like the cross-mod pickers. The line under the tiles says what
the selected setting means.

**What's being sent now** is in the header's right corner: "NOTE C4" while a
note sounds ("NOTE -" between notes), or "CC74 97". The main view shows the
same reading left of the voltage, for any channel sending MIDI.

![F5 THRESH: RANDOM notes above +1.0 V](../screens/midi-threshold-screen.png)

## Behaviour

- **Pitch:** the mode's CV when the note starts (before GLIDE, so a glide
  doesn't bend a new note), 1 V/oct, 0 V = C4 (note 60).
- **THRESH GATE, TURING:** a step that fires its gate sends a note-on; the
  note lasts until the next step starts. Several steps within 1 ms play as
  one note.
- **THRESH GATE, LFO:** a note per gate: on when the gate rises (each cycle's
  start), off when it falls, so WIDTH is the note length
  ([../modes/lfo.md](../modes/lfo.md#midi-out)).
- **THRESH GATE, RANDOM:** a note per gate: RANDOM's own THRESH (F1) and
  GATES (F5: RETRIG = a new note on each step above, TIE = one held note)
  ([../modes/random.md](../modes/random.md#midi-out)).
- **THRESH GATE, 303:** a note per 303 note, off when its gate falls. A
  slide sends the new note-on before the old note-off (legato, for a mono
  synth's portamento), with the note number the slide goes to; a tie sends
  nothing. Velocity from a linked 303 VEL on the next channel, else VEL and
  127 for accents ([../modes/303.md](../modes/303.md#midi)).
- **THRESH a voltage** (any mode): a note starts when the CV rises above
  THRESH, and again on each clocked step while it stays above (TURING,
  RANDOM, SLEW in STEP mode: a new value, a new note). The CV is the one at
  the jack, after the [channel strip](channel-strip.md)'s POLAR and LEVEL. It ends when the CV
  falls 0.05 V below THRESH (the margin keeps a noisy CV from chattering).
  Free-running modes (LFO, SLEW TRACK) play one note per crossing.
- **CC:** the CV, −5…+5 V → 0…127, sent when it changes, at most every
  20 ms per channel (channels staggered by 2 ms).
- **Mode changes:** changing a channel's engine picks its natural MIDI mode
  (NOTE for TURING, CC for the others), unless MIDI is OFF
  for that channel, which stays OFF. It also sets THRESH to the mode's
  default.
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
