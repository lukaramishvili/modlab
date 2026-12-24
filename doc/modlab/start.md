# Start here

## Without the module

Open the [browser simulator](https://lukaramishvili.github.io/modlab/simulator/).
Click the panel once so that it gets the keyboard. The keys are in the
[controls](controls.md) table; the mouse wheel is the encoder, and holding Space
pushes it.

## Install it on the module

1. Get `UPDATE.DAT`: open the newest green run on the
   [builds page](https://github.com/lukaramishvili/modlab/actions/workflows/modlab.yml),
   download **modlab-UPDATE.DAT** (you need to be signed in to GitHub) and unzip it.
2. Copy `UPDATE.DAT` to the root of a FAT32 SD card and put the card in the module.
3. Hold the encoder while you power on, and confirm the update.

Your CV calibration stays. To go back, install the sequencer's `UPDATE.DAT` the
same way.

## First steps

The module comes up stopped, with an LFO on channel 1 and a Turing machine on
channel 2.

1. Patch **CV2** to an oscillator's pitch and **GATE2** to an envelope.
2. Press **PLAY**. Channel 2 plays a slowly changing melody.
3. Press **T2** to see it, then **F1** and turn the encoder left until FLIP says
   LOCK: the melody now repeats exactly.
4. Press **T1**, hold the encoder and turn it to **CHAIN**.
5. Tap **S16**, **S10**, **S5**, **S14**, **S11**, **S5**, **S16**: a ramp of 4 steps, then
   one of 3. Seven steps, running against the melody.

Everything is saved to the SD card 5 seconds after you stop editing.

## Next

- Print the [cheatsheet](cheatsheet/README.md).
- [CHAIN](modes/chain.md) and [303](modes/303.md) have the most to tap in.
- Without a cable in CLK IN the module runs on its own [tempo](features/tempo.md).
