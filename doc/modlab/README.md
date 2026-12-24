# ModLab

A modulation firmware for the Westlicht PER|FORMER eurorack module: **8
channels, each playing one CV and one gate**. Every channel runs a mode, such as
an LFO, a chain of clocked waveforms, a Turing machine or a 303.

![The module: channel 1 playing a chain](screens/chain-playing.png)

- **[Start here](start.md)**: install it and make the first sounds.
- **[Try it in the browser](https://lukaramishvili.github.io/modlab/simulator/)**: the whole module, no hardware needed.
- **[Cheatsheet](cheatsheet/README.md)**: A4 pages to print, one for the module, one for each mode and two for the 303.
- **[Controls](controls.md)**: every button.

## The modes

| Mode | For |
|---|---|
| [LFO](modes/lfo.md) | free-running waves, 6 shapes |
| [CHAIN](modes/chain.md) | clocked waveforms in a row, counted in steps: 4+3, 8, 16 |
| [TURING](modes/turing.md) | random melodies that loop, and that you can lock and edit |
| [SLEW](modes/slew.md) | gliding after a CV input or another channel |
| [RANDOM](modes/random.md) | random voltages that land on the step |
| [303](modes/303.md) | acid bass lines with accent and slide |
| [303 VEL](modes/303-vel.md) | the accents of the 303 on the channel before it |

Any parameter can be [modulated by another channel](features/cross-modulation.md),
every channel can [send MIDI](features/midi-page.md), and everything is
[saved to the SD card](features/sd-card-storage.md) by itself.

ModLab replaces the module's sequencer firmware, and you can go back at any
time. The sequencer has [its own manual](https://mebitek.github.io/performer/manual/).
