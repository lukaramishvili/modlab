#pragma once

// ModLab core: engine + UI, shared by the hardware build (ModLab.cpp)
// and the simulator / browser build (ModLabSim.cpp).

#include "drivers/ButtonLedMatrix.h"
#include "drivers/Dac.h"
#include "drivers/Dio.h"
#include "drivers/Encoder.h"
#include "drivers/GateOutput.h"
#include "drivers/Lcd.h"
#include "drivers/Midi.h"

#include "os/os.h"

#include "core/gfx/FrameBuffer.h"
#include "core/gfx/Canvas.h"
#include "core/utils/StringBuilder.h"

#include "model/Settings.h"   // reuse the sequencer's calibration stored in flash

#include "Engines.h"
#include "CommandQueue.h"
#include "ChannelMidi.h"
#include "Snapshot.h"

#include <algorithm>
#include <cmath>

namespace modlab {

// button indices (see apps/sequencer/ui/MatrixMap.h)
static constexpr int KeyTrack0 = 16;
static constexpr int KeyF0 = 32;
static constexpr int KeyShift = 30;
inline int stepToKey(int step) { return step < 8 ? 8 + step : step - 8; }
inline int keyToStep(int key) { return key < 8 ? key + 8 : key - 8; }

static constexpr int UiIntervalMs = 20;     // the UI task runs this often
static constexpr int InternalClockMs = 125; // fallback clock: 8 Hz (120 BPM 16ths)

// shared between the engine task, the UI task and the clock/reset interrupts
struct SharedState {
    Channel channels[NumChannels];
    Rng rng;                                // engine task only (and init, before the tasks run)
    CommandQueue<16> commands;              // UI -> engine, applied at the start of a tick
    volatile uint32_t clockPulses = 0;
    volatile uint32_t resetPulses = 0;
    volatile uint32_t lastExternalClock = 0;
    volatile bool externalClockSeen = false;
    volatile uint32_t externalPeriod = 0;   // ticks between the last two external clocks

    // clock timing as the engine sees it (written by the engine task), for forecasts
    volatile uint32_t lastClockTick = 0;
    volatile uint32_t clockPeriod = 0;      // ticks; 0 = no clock expected

    void init(Dio &dio) {
        dio.clockInput.setHandler([this] (bool high) {
            if (high) {
                uint32_t t = os::ticks();
                externalPeriod = t - lastExternalClock;
                lastExternalClock = t;
                externalClockSeen = true;
                clockPulses = clockPulses + 1;
            }
        });
        dio.resetInput.setHandler([this] (bool high) {
            if (high) resetPulses = resetPulses + 1;
        });

        // default patch: CH1 LFO, CH2 Turing machine
        channels[0].setType(EngineType::Lfo, rng);
        channels[1].setType(EngineType::Turing, rng);
    }

    // When the next clocks are expected, as of now (for forecasts and snapshots).
    ClockForecast clockForecast() const {
        ClockForecast clock;
        uint32_t period = clockPeriod;
        if (period > 0) {
            float ticksPerSecond = float(os::time::ms(1000));
            clock.period = period / ticksPerSecond;
            uint32_t since = (os::ticks() - lastClockTick) % period;
            clock.sinceLast = since / ticksPerSecond;
        }
        return clock;
    }
};

// ---------------------------------------------------------------------------
// Engine: call every 1 ms
// ---------------------------------------------------------------------------

class EngineTask {
public:
    EngineTask(SharedState &s, Dac &dac, GateOutput &gateOutput, Midi &midi, const Settings &settings) :
        _s(s), _dac(dac), _gateOutput(gateOutput), _midi(midi), _settings(settings) {}

    // After a snapshot is loaded: the internal clock continues from the
    // snapshot's clock phase.
    void restoreClock() { _lastInternal = _s.lastClockTick; }

    void update() {
        uint32_t now = os::ticks();

        applyCommands();

        // external clock, or internal 8 Hz (120 BPM 16ths) fallback
        uint32_t pulses = _s.clockPulses;
        int clocks = int(pulses - _seenPulses);
        _seenPulses = pulses;
        uint32_t period;
        bool external = _s.externalClockSeen && now - _s.lastExternalClock <= os::time::ms(2000);
        if (!external) {
            period = os::time::ms(InternalClockMs);
            if (now - _lastInternal >= period) {
                _lastInternal = now;
                clocks += 1;
            }
        } else {
            uint32_t p = _s.externalPeriod;
            period = p <= os::time::ms(2000) ? p : 0;
        }
        if (clocks > 0) _s.lastClockTick = now;
        _s.clockPeriod = period;
        float periodSeconds = period / float(os::time::ms(1000));

        uint32_t resets = _s.resetPulses;
        if (resets != _seenResets) {
            _seenResets = resets;
            for (auto &ch : _s.channels) ch.reset();
            _midiOut.releaseAll();
        }

        for (int i = 0; i < NumChannels; ++i) {
            auto &ch = _s.channels[i];
            int effective[NumParams];
            effectiveParams(ch, effective);
            ch.tick(0.001f, clocks, &_s.rng, effective, periodSeconds);
            _dac.setValue(i, _settings.calibration().cvOutput(i).voltsToValue(ch.cv));
            _gateOutput.setGate(i, ch.gate);
        }
        _dac.write();
        _gateOutput.update();

        sendMidi();
    }

private:
    // The params a channel actually runs with this tick. Today they equal its
    // base params. Cross-modulation adds amount x source here, clamped to the
    // ParamInfo min/max, and never writes back into Channel::params, so the
    // UI keeps showing (and editing) the base values.
    void effectiveParams(const Channel &ch, int *out) const {
        for (int i = 0; i < NumParams; ++i) out[i] = ch.params[i];
    }

    // MIDI out: TURING notes, LFO CC 1, one MIDI channel per ModLab channel.
    // MidiOut keeps within the wire rate, so _midi.send() never blocks.
    void sendMidi() {
        MidiSource sources[NumChannels];
        for (int i = 0; i < NumChannels; ++i) sources[i] = midiSourceOf(_s.channels[i]);
        _midiOut.update(sources, NumChannels, _ms++);
        MidiMsg msgs[16];
        int n;
        while ((n = _midiOut.take(msgs, 16)) > 0) {
            for (int i = 0; i < n; ++i) _midi.send(MidiMessage(msgs[i].data[0], msgs[i].data[1], msgs[i].data[2]));
        }
    }

    void applyCommands() {
        Command cmd;
        while (_s.commands.pop(cmd)) {
            if (cmd.channel >= NumChannels) continue;
            auto &ch = _s.channels[cmd.channel];
            switch (cmd.kind) {
            case Command::StepEngineType: {
                int t = clampi(int(ch.type) + cmd.value, 0, int(EngineType::Last) - 1);
                if (t != int(ch.type)) ch.setType(EngineType(t), _s.rng);
                break;
            }
            }
        }
    }

    SharedState &_s;
    Dac &_dac;
    GateOutput &_gateOutput;
    Midi &_midi;
    const Settings &_settings;
    MidiOut _midiOut;
    uint32_t _ms = 0;               // engine ticks, 1 per ms
    uint32_t _seenPulses = 0;
    uint32_t _seenResets = 0;
    uint32_t _lastInternal = 0;
};

// ---------------------------------------------------------------------------
// UI: call every ~20 ms. buttons, encoder, LEDs, display
// ---------------------------------------------------------------------------

class UiTask {
public:
    UiTask(SharedState &s, ButtonLedMatrix &blm, Encoder &encoder, Lcd &lcd) :
        _s(s), _blm(blm), _encoder(encoder), _lcd(lcd),
        _frameBuffer(256, 64, _frameBufferData), _canvas(_frameBuffer, _brightness) {}

    void update() {
        ButtonLedMatrix::Event bev;
        while (_blm.nextEvent(bev)) buttonEvent(bev);

        Encoder::Event eev;
        while (_encoder.nextEvent(eev)) encoderEvent(eev);

        // history of every channel, so switching channels shows the past at once
        for (int i = 0; i < NumChannels; ++i) _history[i][_historyPos] = _s.channels[i].cv;
        _historyPos = (_historyPos + 1) % HistoryLen;

        updateLeds();
        draw();
    }

    // LEDs and screen for the current state, without reading input or
    // advancing the scope history: what a snapshot looks like.
    void redraw() {
        updateLeds();
        draw();
    }

    void capture(ModuleSnapshot &snap) const {
        UiSnapshot &ui = snap.ui;
        ui.channel = _selected;
        ui.param = _param;
        ui.heldStep = _heldStep;
        ui.encoderHeld = _encoderHeld;
        ui.shiftHeld = _held[KeyShift];
        for (int i = 0; i < NumChannels; ++i) {
            for (int k = 0; k < HistoryLen; ++k) snap.history[i][k] = _history[i][(_historyPos + k) % HistoryLen];
        }
    }

    void restore(const ModuleSnapshot &snap) {
        const UiSnapshot &ui = snap.ui;
        _selected = clampi(ui.channel, 0, NumChannels - 1);
        _param = clampi(ui.param, 0, NumParams - 1);
        _heldStep = clampi(ui.heldStep, -1, MaxSteps - 1);
        _encoderHeld = ui.encoderHeld;
        for (auto &h : _held) h = false;
        _held[KeyShift] = ui.shiftHeld;
        if (_heldStep >= 0) _held[stepToKey(_heldStep)] = true;
        _historyPos = 0;
        for (int i = 0; i < NumChannels; ++i) {
            for (int k = 0; k < HistoryLen; ++k) _history[i][k] = snap.history[i][k];
        }
    }

private:
    void buttonEvent(const ButtonLedMatrix::Event &event) {
        bool down = event.action() == ButtonLedMatrix::Event::KeyDown;
        int key = event.value();
        if (key < 64) _held[key] = down;
        if (!down) {
            if (key < 16 && keyToStep(key) == _heldStep) _heldStep = -1;
            return;
        }
        if (key >= KeyTrack0 && key < KeyTrack0 + NumChannels) {
            _selected = key - KeyTrack0;
        } else if (key >= KeyF0 && key < KeyF0 + NumParams) {
            _param = key - KeyF0;
        } else if (key < 16) {
            _heldStep = keyToStep(key);
        }
    }

    // The T button being held (0..7), or -1.
    int heldTrack() const {
        for (int i = 0; i < NumChannels; ++i) if (_held[KeyTrack0 + i]) return i;
        return -1;
    }

    void encoderEvent(Encoder::Event event) {
        auto &ch = _s.channels[_selected];
        if (event == Encoder::Down) { _encoderHeld = true; return; }
        if (event == Encoder::Up)   { _encoderHeld = false; return; }

        int delta = event == Encoder::Right ? 1 : -1;
        if (_encoderHeld) {
            // applied by the engine task between ticks (see CommandQueue.h)
            Command cmd;
            cmd.kind = Command::StepEngineType;
            cmd.channel = uint8_t(_selected);
            cmd.value = int16_t(delta);
            _s.commands.push(cmd);
        } else if (heldTrack() >= 0) {
            // hold T1..T8 + turn: that channel's GLIDE (CCW slows rises, CW slows falls)
            _s.channels[heldTrack()].editGlide(delta * 5);
        } else if (_heldStep >= 0) {
            ch.stepLevel[_heldStep] = uint8_t(clampi(ch.stepLevel[_heldStep] + delta * 5, 0, 100));
        } else {
            ch.editParam(_param, delta * (_held[KeyShift] ? 10 : 1));
        }
    }

    void updateLeds() {
        for (int i = 0; i < NumChannels; ++i) {
            bool sel = i == _selected;
            _blm.setLed(KeyTrack0 + i, _s.channels[i].gate ? 0xff : 0, sel ? 0xff : 0);
        }
        // note: F1..F5 have no LEDs (only 32 LEDs: steps + tracks); selection is shown on screen
        const auto &ch = _s.channels[_selected];
        bool steps = ch.desc().flags & HasSteps;
        int len = steps ? ch.stepCount() : 0;
        int current = steps ? ch.currentStep() : -1;
        for (int s = 0; s < MaxSteps; ++s) {
            bool active = s == current;
            bool inLoop = s < len;
            _blm.setLed(stepToKey(s), active ? 0xff : 0, (inLoop && !active && ch.stepLevel[s] > 0) ? 0xff : 0);
        }
    }

    void draw() {
        auto &c = _canvas;
        const auto &ch = _s.channels[_selected];

        c.setBlendMode(BlendMode::Set);
        c.setColor(Color::None);
        c.fill();
        c.setFont(Font::Tiny);

        // header
        c.setColor(Color::Bright);
        c.fillRect(0, 0, 256, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("CH%d  %s", _selected + 1, ch.desc().name);
        c.drawText(2, 7, title);
        // GLIDE: shown while set, and while a T button is held (to edit it)
        if (ch.glide != 0 || heldTrack() >= 0) {
            FixedStringBuilder<24> glide;
            if (ch.glide == 0) glide("GLIDE OFF");
            else glide("GLIDE %s %d%%", ch.glide < 0 ? "RISE" : "FALL", std::abs(ch.glide));
            c.drawText(100, 7, glide);
        }
        FixedStringBuilder<16> volts("%+.2fV", double(ch.cv));
        c.drawText(256 - 2 - c.textWidth(volts), 7, volts);
        c.setBlendMode(BlendMode::Set);

        // scope / step view
        if (_heldStep >= 0 && (ch.desc().flags & HasSteps)) {
            for (int s = 0; s < ch.stepCount(); ++s) {
                int h = ch.stepLevel[s] * 28 / 100;
                c.setColor(s == _heldStep ? Color::Bright : Color::Medium);
                c.fillRect(4 + s * 15, 42 - h, 12, h);
            }
            FixedStringBuilder<24> info("STEP %d  %d%%", _heldStep + 1, ch.stepLevel[_heldStep]);
            c.setColor(Color::Bright);
            c.drawText(180, 20, info);
        } else {
            drawScope(ch);
        }

        // parameter row aligned with F1..F5
        static constexpr int colW = 51;
        for (int i = 0; i < NumParams; ++i) {
            int x = i * colW;
            bool sel = i == _param;
            if (sel) {
                c.setColor(Color::Bright);
                c.fillRect(x, 46, colW - 1, 18);
                c.setBlendMode(BlendMode::Sub);
            } else {
                c.setColor(Color::MediumBright);
            }
            const auto &info = ch.paramInfo(i);
            char value[16];
            ch.formatParam(i, value, sizeof(value));
            c.drawTextCentered(x, 47, colW - 1, 8, info.name);
            c.setColor(Color::Bright);
            c.drawTextCentered(x, 55, colW - 1, 8, value);
            c.setBlendMode(BlendMode::Set);
        }

        _lcd.draw(_frameBufferData);
    }

    // Past on the left, now in the middle, the forecast on the right.
    void drawScope(const Channel &ch) {
        auto &c = _canvas;

        // past: oldest at x = 0, the newest sample (now) at x = NowX
        for (int x = 0; x <= NowX; ++x) {
            _scope[x] = _history[_selected][(_historyPos + x) % HistoryLen];
        }

        // future: one column per UI frame ahead
        forecast(ch, _s.clockForecast(), UiIntervalMs * 0.001f, &_scope[NowX + 1], ScopeW - NowX - 1);

        // now marker: a dim checkerboard stripe with a solid line through its middle
        c.setColor(Color::Low);
        int stripeX = NowX - NowStripeHalf;
        for (int y = 0; y < ScopeH; ++y) {
            for (int x = y % 2; x < 2 * NowStripeHalf + 1; x += 2) {
                c.point(stripeX + x, ScopeTop + y);
            }
        }
        c.hline(0, ScopeMid, ScopeW);
        c.setColor(Color::Medium);
        c.vline(NowX, ScopeTop, ScopeH);

        // trace, joined with vertical segments so steps stay visible.
        // The past is solid; the forecast is dotted: every other pixel along the path.
        auto yOf = [] (float v) { return ScopeMid - int(std::lround(v * 2.8f)); };  // +-5V -> +-14 px
        int prevY = yOf(_scope[0]);
        int dot = 0;
        for (int x = 0; x < ScopeW; ++x) {
            int y = yOf(_scope[x]);
            if (x <= NowX) {
                int y0 = std::min(y, prevY), y1 = std::max(y, prevY);
                c.setColor(Color::Bright);
                c.vline(x, y0, y1 - y0 + 1);
            } else {
                c.setColor(Color::MediumBright);
                int dir = y > prevY ? 1 : -1;
                for (int py = prevY + (y != prevY ? dir : 0); ; py += dir) {
                    if (dot++ % 2 == 0) c.point(x, py);
                    if (py == y) break;
                }
            }
            prevY = y;
        }
    }

    SharedState &_s;
    ButtonLedMatrix &_blm;
    Encoder &_encoder;
    Lcd &_lcd;

    static constexpr int ScopeW = 256;
    static constexpr int ScopeTop = 11;
    static constexpr int ScopeH = 34;
    static constexpr int ScopeMid = 28;
    static constexpr int NowX = ScopeW / 2;
    static constexpr int NowStripeHalf = 6;       // stripe = 6 px, the now line, 6 px
    static constexpr int HistoryLen = NowX + 1;   // samples from x = 0 to now
    static_assert(HistoryLen == ScopeHistoryLen, "Snapshot.h keeps the scope history");
    float _history[NumChannels][HistoryLen] = {};
    int _historyPos = 0;
    float _scope[ScopeW] = {};                     // the trace being drawn

    int _selected = 0;
    int _param = 0;
    int _heldStep = -1;
    bool _encoderHeld = false;
    bool _held[64] = {};

    float _brightness = 1.f;
    uint8_t _frameBufferData[256 * 64];
    FrameBuffer8bit _frameBuffer;
    Canvas _canvas;
};

// ---------------------------------------------------------------------------
// Snapshots of the whole module (Snapshot.h). Call between task updates, never
// while the engine task can run: they copy all channels at once.
// ---------------------------------------------------------------------------

inline void captureModule(const SharedState &s, const UiTask &ui, ModuleSnapshot &snap) {
    for (int i = 0; i < NumChannels; ++i) snap.channels[i] = s.channels[i];
    snap.rng = s.rng.s;
    snap.clock = s.clockForecast();
    ui.capture(snap);
}

// Loads a snapshot into a running module. Call ui.redraw() to show it at once.
inline void restoreModule(const ModuleSnapshot &snap, SharedState &s, EngineTask &engine, UiTask &ui) {
    Command dropped;
    while (s.commands.pop(dropped)) {}          // made for the state being replaced
    for (int i = 0; i < NumChannels; ++i) s.channels[i] = snap.channels[i];
    s.rng.s = snap.rng ? snap.rng : Rng().s;    // xorshift never leaves 0
    float ticksPerSecond = float(os::time::ms(1000));
    s.clockPeriod = uint32_t(std::lround(snap.clock.period * ticksPerSecond));
    s.lastClockTick = os::ticks() - uint32_t(std::lround(snap.clock.sinceLast * ticksPerSecond));
    engine.restoreClock();
    ui.restore(snap);
}

} // namespace modlab
