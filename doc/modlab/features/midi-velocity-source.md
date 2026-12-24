# MIDI note velocity from a source

A channel that plays MIDI notes can take each note's velocity from a source
instead of the fixed VEL value. The source can be another channel's CV, gate,
taps or parameters, or a CV input. Uses: accents from another channel's
gate, humanized velocity from a RANDOM channel, swells from an LFO.

![MIDI page: CH2 TURING's velocity follows CH4 RANDOM](../screens/midi-velocity-source-screen.png)

## Using it

On the MIDI page (PAGE + T4; simulator Left Alt + R), with MODE on NOTE:

| Control | Simulator | Action |
|---|---|---|
| SHIFT + F4 | Left Shift + F4 | open the source picker for the velocity (the cross-modulation picker) |
| turn, click | wheel, click | choose a channel, then one of its sources; or a CV IN tile; NONE = back to VEL |
| T1–T8 in the picker | Q–I | jump to that channel's sources |
| hold F4 + turn | hold F4 + wheel | the amount, −100…+100 % (5 % a detent, SHIFT 1 %) |
| turn (F4 selected) | wheel | VEL, the base velocity (1–127) |

![SHIFT + F4: the velocity's source picker](../screens/midi-velocity-picker-screen.png)

With a source, the VEL tile shows the source's tag next to its name
("VEL 4C"), and its bars show the velocity a note would get now. The header
says "VELOCITY FROM 4C, NOW 86"; while F4 is held, the tag and the amount.

## Behaviour

- **Read when the note plays**, from the source's value in that very
  millisecond. Cross-modulated parameters use the previous millisecond's
  values, but a velocity source stepping on the same clock (a RANDOM, another
  TURING) must give the value of *this* step.
- **A new source starts at +100 %**: the velocity follows the source alone,
  over 1–127, and VEL doesn't matter:
    - a CV (a channel's output, a CV input): −5 V → 1, 0 V → 64, +5 V → 127
      (clamped beyond);
    - a gate: low → 1, high → 127;
    - a tap or parameter (0…1): 0 → 1, 1 → 127.
- **Below 100 %**, the source is added to VEL (counter-clockwise:
  subtracted), with the two zones of a parameter's amount: up to ±50 % the
  source's full swing moves the velocity by up to half its range (±63); from
  there to ±100 % it blends into the source alone (inverted at −100 %).
  The result is always clamped to 1–127.
- **Amount 0**, or a source that no longer exists (a tap of an engine the
  channel no longer runs): VEL.
- Only for NOTE mode. In CC mode the velocity and its source are kept but
  not used; SHIFT + F4 there only selects F4.
- **Saved** with the patch (SD card) and in snapshots as
  `"midi": { …, "velocityMod": ["4C", 100] }`.

## In the code

- `Channel::midiVelocityMod` (`Engines.h`): the slot, a `ModSlot` like a
  parameter's.
- `noteVelocity()`, `MidiVelocitySlot`, `DefaultVelocityModAmount`
  (`MidiPage.h`); `midiSourceOf(ch, sources)` (`ChannelMidi.h`).
- `EngineTask::sendMidi` (`ModLabCore.h`): collects this tick's sources once,
  only when a note with a velocity source plays. The picker and the amount:
  `UiTask::buttonEvent`, `pickTarget()`, `heldParam()`. Drawing:
  `Screen::drawMidiPage`.
- Tests: the mapping, a gate for accents, amounts, the note-on's velocity
  (`test_midi.cpp`); the snapshot round trip (`test_engines.cpp`).
- Doc states: `doc/modlab/screens/midi-velocity-source.json`,
  `midi-velocity-picker.json`.
