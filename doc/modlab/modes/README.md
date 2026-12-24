# ModLab modes

Each of ModLab's 8 channels runs one **mode** (engine). A channel drives
**CV out n** and **Gate out n**.

| Mode | Status | What it does | Page |
|---|---|---|---|
| OFF | implemented | output 0 V, gate low | (below) |
| LFO | implemented | free-running low-frequency oscillator, 6 shapes | [LFO](lfo.md) |
| CHAIN | implemented (untested on the module) | clocked waveforms of different lengths in a row, tapped in like on the Acid Rain Maestro; one-shot | [CHAIN](chain.md) |
| TURING | implemented | clocked looping/random shift-register melody, quantized | [TURING](turing.md) |
| SLEW | implemented | clock-synced glide towards a CV input or another channel's output | [SLEW](slew.md) |
| RANDOM | implemented | clocked random voltages whose glides land exactly on the step | [RANDOM](random.md) |
| 303 | implemented | a TB-303 style sequencer: stored patterns, accent, slide, the 303's gate and slide | [303](303.md) |
| 303 VEL | implemented | the velocity and accent line of the 303 channel before it, with the 303's accent build-up | [303 VEL](303-vel.md) |

Random voltages come from RANDOM (clocked, with on-time glides), the LFO's
**S&H** shape (free-running) and the Turing machine with FLIP at 50 %
(clocked, quantized).

The buttons, the screen and everything else the modes share:
[controls](../controls.md).

## OFF

The channel outputs 0 V with its gate low and sends no MIDI. It has no parameters. Use it to
free an output or to silence a channel without losing its per-step levels.
