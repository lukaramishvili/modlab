# MIDI out (desktop simulator first, then the module)

Status: **implemented** (branch `midi-out`). Desktop simulator verified with
a CoreMIDI listener; the module is untested, like everything else on hardware.

`MidiOut` does not read `Channel`. It takes one `MidiSource` per channel
(`mode` None/Notes/Cc, `engine` id, `cv`, `stepped`, `fired`), so it does not
depend on the engine code. The wiring maps each engine's output to a
`MidiSource` in `ChannelMidi.h`: engines flagged `MidiNotes` (TURING) → Notes,
OFF → None, any other engine → Cc. `EngineTask` calls `releaseAll()` on RST IN.
The step events come from `TickOut::stepped` / `fired`.

Queueing as built: note messages (and the start-up All Notes Off) leave in
order through a 64-entry FIFO, note-offs of a tick before its note-ons; CCs
are sent only when that FIFO is empty. A note-on is accepted only while the
FIFO has room for one note-off per channel, so note-offs are never lost. Under
an overload (for example an audio-rate clock on TURING) note-ons are dropped
instead.

## 1. Goal

ModLab channels send MIDI, so the desktop simulator can play a DAW or soft
synth, and the module can play MIDI gear from its MIDI OUT jack. The same
ModLab code drives both; only the transport differs.

Non-goals for this feature: MIDI input, MIDI clock in/out, a MIDI settings UI,
USB MIDI. The browser build sends through Web MIDI: see §10.

## 2. What is sent (defaults)

| ModLab channel | MIDI channel | Sends |
|---|---|---|
| CH*n* | *n* (1–8) | depends on the engine, below |

**TURING → notes**
- **Note-on** when a step fires its gate (the new bit is 1). Note number from
  the quantized CV: `note = 60 + round(volts × 12)` (0 V = C4 = 60), clamped to 0–127.
  Velocity 100.
- **Note-off** when the **next step** starts (not when the 10 ms trigger ends:
  10 ms notes are too short for most synths). A step that doesn't fire a gate
  still ends the previous note, so rests stay rests.
- Only one note per channel at a time (monophonic).

**LFO → CC 1 (mod wheel)** on its channel
- `value = round((volts + 5) / 10 × 127)`, clamped to 0–127.
- Sent **only when the value changes**, and **at most every 20 ms** per channel
  (staggered by channel so all 8 don't land on the same tick).

**OFF → nothing.**

**Safety**
- On start-up: **All Notes Off (CC 123)** on channels 1–8.
- When a channel's engine type changes, on RST IN, and on turning a channel
  OFF: send the note-off for any note it is holding. No stuck notes, ever.

## 3. Bandwidth budget (why throttling matters)

MIDI runs at 31,250 baud: about **3.1 bytes per millisecond**. A note or CC
message is 3 bytes. The module's driver (`src/platform/stm32/drivers/Midi.cpp`)
has a **64-byte TX buffer**, and when it is full `send()` **busy-waits with
interrupts locked**. That would stall the 1 ms engine task.

So ModLab keeps its own byte budget instead of trusting the driver:

- a token bucket refilled at 3 bytes/ms, capped at 48 bytes (stays under the 64-byte buffer);
- priority when the budget is short: **note-offs**, then **note-ons**, then **CCs**.
  A CC that doesn't fit is simply sent on a later tick with the newest value;
  notes never get dropped (they wait at most a few ms).

Worst case of the defaults: 8 LFOs at one CC per 20 ms = 1.2 bytes/ms, plus
TURING notes at 8 Hz on 8 channels ≈ 0.4 bytes/ms. Well within budget.

## 4. Code structure

Follows the existing layering (ARCHITECTURE.md §4): pure logic, then core, then platform.

### `src/apps/modlab/MidiOut.h` (new, pure: no drivers, no OS, no heap)

```cpp
struct MidiMsg { uint8_t data[3]; uint8_t length; uint8_t priority; };

class MidiOut {
public:
    void reset();                                   // forget held notes, re-arm start-up All Notes Off
    // called once per engine tick, after all channels ticked
    void update(const Channel *channels, const ChannelEvents *events, int numChannels, uint32_t nowMs);
    // messages ready to send this tick, within the byte budget
    int  take(MidiMsg *out, int max);
private:
    struct Voice { int8_t heldNote = -1; uint8_t lastCc = 255; uint32_t lastCcMs = 0; EngineType lastType; };
    Voice _voices[NumChannels];
    // small fixed queue + token bucket
};

inline int voltsToNote(float volts);   // tested separately
inline int voltsToCc(float volts);
```

`ChannelEvents` is what MidiOut needs to know beyond `cv`/`gate`: **stepped**
(a step happened this tick) and **gateFired**. Today `Channel` only exposes
`step` and `gate`, so either:

- **after the engine refactor** (recommended): these become fields of
  `TickOut` ([engine-refactor.md](../engine-refactor.md)), and MidiOut reads them; or
- **before it**: add `bool stepped` to `Channel`, set by `stepTuring()`, and
  remove it again in the refactor.

### `ModLabCore.h`
- `EngineTask` gets a `Midi &` and a `MidiOut` member. After ticking all
  channels: `_midiOut.update(...)`, then `while (take) _midi.send(MidiMessage(...))`.
- On reset pulses and engine type changes, `MidiOut` sees the type change itself
  (it keeps `lastType`), so no extra UI → engine plumbing is needed.

### Platform entry points
- **`ModLab.cpp` (module):** construct `Midi midi;` (the existing driver; it installs
  `usart6_isr`), call `midi.init()` before the scheduler starts, pass it to `EngineTask`.
  Nothing else: TX is interrupt-driven, no driver task work needed.
- **`ModLabSim.cpp` (simulator):** construct the simulator's `Midi` driver (same API,
  `init()` is empty). Its `send()` already forwards to the front-end.

### Simulator front-end (inherited code; record in ARCHITECTURE.md §7)
Today `sim::Midi::Port` (`src/platform/sim/sim/frontend/Midi.cpp`) only opens an
**existing** port with a hard-coded name ("Launchkey Mini LK Mini MIDI", the
original author's keyboard) and otherwise sends nowhere.

Change: if the configured output port isn't found, open an RtMidi **virtual
output port named "ModLab"** (`RtMidiOut::openVirtualPort`, supported by
CoreMIDI on macOS and ALSA on Linux). DAWs and MIDI Monitor then see "ModLab"
as an input with no IAC setup. The configured hardware port still wins if present.
About 15–25 lines in `Midi.cpp`/`Midi.h`; the stock sequencer simulator gets the
same fallback, which is harmless.

## 5. Tests (`test_engines.cpp`, or a new `test_midi.cpp` built the same way)

- `voltsToNote`: 0 V → 60, +1 V → 72, −1 V → 48, quantized semitones exact, clamping at 0/127.
- `voltsToCc`: −5 V → 0, 0 V → 64, +5 V → 127, clamping.
- TURING on a steady clock: every note-on is followed by exactly one note-off
  for the same note before the next note-on; rests produce no notes.
- Type change, OFF and reset while a note is held → note-off is emitted.
- Start-up emits CC 123 on channels 1–8, once.
- LFO: no CC when the value doesn't change; at most one CC per 20 ms per channel.
- Budget: with all 8 channels busy, bytes emitted per ms never exceed the refill
  rate after the initial burst, and no note-on/off is ever lost.

## 6. Verification

1. Engine and MIDI tests pass.
2. Desktop simulator and firmware build (`UPDATE.DAT` size and `.bss` noted).
3. Desktop simulator → "ModLab" port → a listener: MIDI Monitor or a DAW on your
   side, or a small CoreMIDI listener in a scratch directory on mine, checking
   that CH2 (TURING) plays notes on MIDI channel 2 and CH1 (LFO) sends CC 1 on channel 1.
4. Module: untested until the first hardware run (as for everything else). Add a
   line to the hardware checklist in ARCHITECTURE.md §6: "MIDI OUT plays notes
   on channel 2 into a synth".

## 7. Commits

1. `MidiOut.h` + tests (pure, nothing wired).
2. Simulator virtual "ModLab" output port (+ ARCHITECTURE.md §7 entry).
3. Wire into `EngineTask`, `ModLab.cpp`, `ModLabSim.cpp` (+ `stepped` event, see §4).
4. Docs: ARCHITECTURE.md (§1 non-goals no longer list MIDI out, §4 structure,
   §6 checklist), CLAUDE.md, the mode pages (what each engine sends).

## 8. Size and time

About **200–250 lines** in total: ~90 `MidiOut.h`, ~30 wiring, ~20 simulator
port, ~50 tests, ~30 docs. About **30–45 minutes** of work, most of it builds
and confirming the messages arrive. The firmware's MIDI driver has not been
used by ModLab yet, so allow 10–20 minutes more if it surprises.

## 9. Decisions to make

- **Order vs the engine refactor.** Recommended: after refactor step 2, so
  `stepped`/`gateFired` come from `TickOut` instead of a temporary field.
- **Pitch reference.** 0 V = C4 (60) here. Some setups treat 0 V as C3 (48);
  a per-channel octave offset could come later with a settings page.
- **Note length.** Until the next step (proposed) vs gate length vs a fixed
  fraction of the step.
- **Velocity.** Fixed 100 (proposed), or from the TURING step level (0–100 % → 1–127).
- **LFO CC number.** CC 1 on each channel (proposed), or CC 1–8 on one channel.
- **Settings UI.** None in this feature. Later: a MIDI page per channel
  (channel, CC number, octave, on/off), saved with the rest of the state.

## 10. Browser simulator (Web MIDI)

Status: **implemented** (branch `web-midi`), verified in headless Chrome.

**For the user.** A bar above the screen: **Enable MIDI** asks the browser
for MIDI access, then a list picks the output port (remembered in
`localStorage`; once permission is granted, later visits connect without a
click). Chrome, Edge and Firefox have Web MIDI; Safari does not, and the bar
says so. The page must be HTTPS or `localhost` (GitHub Pages is HTTPS).
Choosing another port, "(no output)", or leaving the page sends All Notes Off.

**How.**
- `ModLabSim.cpp` (browser build only) registers a simulator output observer.
  Every MIDI message goes to `Module.modlabMidiSend()` in `web/webmidi.js`,
  linked into `modlab.js` with `--pre-js`. No inherited code changes, apart
  from skipping the desktop's virtual-port fallback in the browser.
- **Timing.** The browser runs the simulator once per animation frame
  (~16.7 ms), catching up all the 1 ms ticks in a burst, so messages sent at
  once would leave in frame-sized bursts. `MidiSchedule.h` maps each tick back
  to real time and Web MIDI's `send(data, timestamp)` schedules it there, plus
  **20 ms** latency (more than one frame). The tick-to-time offset is the
  smallest `now − tick` seen over every tick, so it settles within one frame.
- **Late messages.** If a message is over 200 ms late (a hidden tab catching
  up), it is dropped, except note-offs and All Notes Off, which go out at once.
- **Stopping.** All Notes Off calls `output.clear()` where supported, and is
  sent now and again 30 ms later: messages already scheduled up to 20 ms ahead
  could otherwise land after it and leave a note on. It covers all 16 MIDI
  channels, since a MIDI page (SHIFT + T4) can pick any of them.

**Measured** (TURING on the internal 8 Hz clock into the IAC bus, note-on
times against the 125 ms grid, 20 s):

| Sender | Std. deviation | Worst |
|---|---|---|
| Browser, scheduled (this) | 0.02 ms | 0.07 ms |
| Browser, sent immediately (control run) | 3.98 ms | 6.44 ms |
| Desktop simulator (RtMidi, immediate) | 1.82 ms | 7.93 ms |

Not tested: Firefox (needs its site-permission prompt), real Chrome with its
permission prompt, and Windows/Linux. Hidden tabs throttle or pause the
simulator itself, so MIDI slows or stops with it; the late-message rule only
keeps the catch-up from bursting out.
