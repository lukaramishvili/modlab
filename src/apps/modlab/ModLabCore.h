#pragma once

// ModLab core: engine + UI, shared by the hardware build (ModLab.cpp)
// and the simulator / browser build (ModLabSim.cpp).

#include "drivers/Adc.h"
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

#include "model/Settings.h"   // reuse the sequencer's calibration stored in flash

#include "Engines.h"
#include "CommandQueue.h"
#include "Modulation.h"
#include "ChannelMidi.h"
#include "Snapshot.h"
#include "Screen.h"

#include <algorithm>
#include <cmath>

namespace modlab {



// shared between the engine task, the UI task and the clock/reset interrupts
struct SharedState {
    Channel channels[NumChannels];
    Rng rng;                                // engine task only (and init, before the tasks run)
    CommandQueue<16> commands;              // UI -> engine, applied at the start of a tick
    volatile uint32_t clockPulses = 0;
    volatile uint32_t resetPulses = 0;
    std::atomic<bool> running{true};        // PLAY: false = paused (UI writes, engine reads)
    std::atomic<uint32_t> restartRequests{0};   // SHIFT + PLAY presses (UI -> engine)
    volatile uint32_t lastExternalClock = 0;
    volatile bool externalClockSeen = false;
    volatile uint32_t externalPeriod = 0;   // ticks between the last two external clocks
    volatile int tempo = DefaultTempo;      // TEMPO, tenths of a BPM: the internal clock (UI writes, engine reads)

    // what the engines could follow this tick (written by the engine task): the
    // CV inputs in volts, then the channel outputs; for forecasts and snapshots
    volatile float sources[NumSources] = {};

    // clock timing as the engine sees it (written by the engine task), for forecasts
    volatile uint32_t lastClockTick = 0;
    volatile uint32_t clockPeriod = 0;      // ticks; 0 = no clock expected

    // SD card (ModLabStorage.h). The storage task never touches `channels`
    // while the engine runs: the engine copies them out (capture) or in (load)
    // at the start of a tick when asked.
    std::atomic<uint32_t> captureRequest{0}, captureDone{0};
    Channel saveCopy[NumChannels];
    int saveTempo = DefaultTempo;           // the tempo with saveCopy
    std::atomic<uint32_t> loadRequest{0}, loadDone{0};
    const Channel *loadFrom = nullptr;
    int loadTempo = DefaultTempo;           // the tempo with loadFrom
    UiSnapshot loadedUi;                    // the selection to restore with a load
    std::atomic<uint32_t> uiLoads{0};
    std::atomic<uint32_t> saveRequests{0};  // SHIFT + T1 presses (UI -> storage)
    std::atomic<uint32_t> storageEvents{0}; // storage -> UI: bumped after setting storageEvent
    volatile uint8_t storageEvent = StorageNone;
    volatile int uiChannel = 0;             // the UI's selection, saved with the patch
    volatile int uiParam = 0;

    SharedState() {
        for (int i = 0; i < NumChannels; ++i) channels[i].midiChannel = uint8_t(i);   // CH n -> MIDI channel n
    }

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
    EngineTask(SharedState &s, Adc &adc, Dac &dac, GateOutput &gateOutput, Midi &midi, const Settings &settings) :
        _s(s), _adc(adc), _dac(dac), _gateOutput(gateOutput), _midi(midi), _settings(settings) {}

    // After a snapshot is loaded: the internal clock continues from the
    // snapshot's clock phase.
    void restoreClock() {
        uint32_t now = os::ticks();
        _prevTick = now;
        _internalMs = float(now - _s.lastClockTick) * tickMs();
    }

    void update() {
        uint32_t now = os::ticks();

        applyCommands();
        serviceStorage();

        // external clock, or the internal one: 16ths at TEMPO (120 BPM = 8 Hz).
        // The internal period is fractional (TEMPO has tenths of a BPM): pulses
        // land on whole ms, and the average is exact.
        uint32_t pulses = _s.clockPulses;
        int clocks = int(pulses - _seenPulses);
        _seenPulses = pulses;
        float elapsedMs = float(now - _prevTick) * tickMs();
        _prevTick = now;
        uint32_t period;
        float periodSeconds;
        bool external = _s.externalClockSeen && now - _s.lastExternalClock <= os::time::ms(2000);
        if (!external) {
            float periodMs = internalClockPeriodMs(_s.tempo);
            _internalMs += elapsedMs;
            if (_internalMs >= periodMs) {
                _internalMs -= periodMs;
                if (_internalMs >= periodMs) _internalMs = 0.f;   // tempo raised a lot: one pulse, start over
                clocks += 1;
            }
            period = uint32_t(std::lround(periodMs / tickMs()));
            periodSeconds = periodMs * 0.001f;
        } else {
            uint32_t p = _s.externalPeriod;
            period = p <= os::time::ms(2000) ? p : 0;
            periodSeconds = period / float(os::time::ms(1000));
        }
        if (clocks > 0) _s.lastClockTick = now;
        _s.clockPeriod = period;

        uint32_t resets = _s.resetPulses;
        uint32_t restarts = _s.restartRequests.load(std::memory_order_acquire);
        if (resets != _seenResets || restarts != _seenRestarts) {
            // RST IN, or SHIFT + PLAY: every channel back to its start
            _seenResets = resets;
            _seenRestarts = restarts;
            for (auto &ch : _s.channels) ch.reset();
            _midiOut.releaseAll();
        }

        // PLAY: paused, the channels don't tick. CVs hold, gates go low, held
        // notes end, and clocks that arrive meanwhile are dropped (no burst
        // of steps on resume).
        bool running = _s.running.load(std::memory_order_relaxed);
        if (!running) {
            if (_wasRunning) _midiOut.releaseAll();
            _wasRunning = false;
            _internalMs = 0.f;                   // resume with a whole internal period
            for (int i = 0; i < NumChannels; ++i) {
                auto &ch = _s.channels[i];
                ch.gate = false;
                ch.fired = false;
                _gateOutput.setGate(i, false);
            }
            _gateOutput.update();
            _s.clockPeriod = 0;                  // the forecast stands still too
            sendMidi();
            return;
        }
        _wasRunning = true;

        // sources: the CV inputs (as the sequencer reads them: +5 V at 0, -5 V at
        // full scale), then every channel's output of the previous tick
        float sources[NumSources];
        for (int i = 0; i < NumCvInputs; ++i) sources[i] = 5.f - _adc.channel(i) / 6553.5f;
        for (int i = 0; i < NumChannels; ++i) sources[SourceCh0 + i] = _s.channels[i].cv;
        for (int i = 0; i < NumSources; ++i) _s.sources[i] = sources[i];

        // cross-modulation reads every source as of the previous tick
        collectSources(_s.channels, sources, _modSources);

        for (int i = 0; i < NumChannels; ++i) {
            auto &ch = _s.channels[i];
            int effective[NumParams];
            modulatedParams(ch, _modSources, effective);
            ch.tick(0.001f, clocks, &_s.rng, effective, periodSeconds, sources);
            _dac.setValue(i, _settings.calibration().cvOutput(i).voltsToValue(ch.cv));
            _gateOutput.setGate(i, ch.gate);
        }
        _dac.write();
        _gateOutput.update();

        sendMidi();
    }

private:
    // MIDI out: TURING notes, LFO CC 1, one MIDI channel per ModLab channel.
    // MidiOut keeps within the wire rate, so _midi.send() never blocks.
    void sendMidi() {
        // a note with a velocity source takes the source's value of this very
        // tick, so a source stepping on the same clock (RANDOM, TURING) is in time
        ModSources now;
        bool haveNow = false;
        MidiSource sources[NumChannels];
        for (int i = 0; i < NumChannels; ++i) {
            const Channel &ch = _s.channels[i];
            const ModSources *mods = nullptr;
            if (ch.midiVelocityMod.source != SourceNone && ch.noteStart) {
                if (!haveNow) {
                    float cvIn[NumCvInputs];
                    for (int k = 0; k < NumCvInputs; ++k) cvIn[k] = _s.sources[k];
                    collectSources(_s.channels, cvIn, now);
                    haveNow = true;
                }
                mods = &now;
            }
            sources[i] = midiSourceOf(ch, mods);
        }
        _midiOut.update(sources, NumChannels, _ms++);
        MidiMsg msgs[16];
        int n;
        while ((n = _midiOut.take(msgs, 16)) > 0) {
            for (int i = 0; i < n; ++i) _midi.send(MidiMessage(msgs[i].data[0], msgs[i].data[1], msgs[i].data[2]));
        }
    }

    // Copies for the SD card, between ticks (see SharedState).
    void serviceStorage() {
        uint32_t capture = _s.captureRequest.load(std::memory_order_acquire);
        if (capture != _s.captureDone.load(std::memory_order_relaxed)) {
            for (int i = 0; i < NumChannels; ++i) _s.saveCopy[i] = _s.channels[i];
            _s.saveTempo = _s.tempo;
            _s.captureDone.store(capture, std::memory_order_release);
        }
        uint32_t load = _s.loadRequest.load(std::memory_order_acquire);
        if (load != _s.loadDone.load(std::memory_order_relaxed)) {
            if (_s.loadFrom) {
                for (int i = 0; i < NumChannels; ++i) _s.channels[i] = _s.loadFrom[i];
                _s.tempo = _s.loadTempo;
            }
            _s.loadDone.store(load, std::memory_order_release);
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
            case Command::SetModSource: {
                int param = (cmd.value >> 8) & 0xff;
                uint8_t source = uint8_t(cmd.value & 0xff);
                if (param == MidiVelocitySlot) {
                    ch.midiVelocityMod.source = source;
                    ch.midiVelocityMod.amount = int8_t(source == SourceNone ? 0 : DefaultVelocityModAmount);
                    break;
                }
                if (param >= NumParams) break;
                ch.mod[param].source = source;
                ch.mod[param].amount = int8_t(source == SourceNone ? 0 : DefaultModAmount);
                break;
            }
            case Command::ToggleStep:
                ch.toggleStep(cmd.value);
                break;
            }
        }
    }

    SharedState &_s;
    Adc &_adc;
    Dac &_dac;
    GateOutput &_gateOutput;
    Midi &_midi;
    const Settings &_settings;
    ModSources _modSources;
    MidiOut _midiOut;
    uint32_t _ms = 0;               // engine ticks, 1 per ms
    uint32_t _seenPulses = 0;
    uint32_t _seenResets = 0;
    uint32_t _seenRestarts = 0;
    bool _wasRunning = true;
    float _internalMs = 0.f;        // ms since the last internal clock pulse
    uint32_t _prevTick = 0;

    static float tickMs() { return 1000.f / float(os::time::ms(1000)); }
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

        // SD card: the selection to save, a loaded selection, notices
        _s.uiChannel = _selected;
        _s.uiParam = _param;
        uint32_t loads = _s.uiLoads.load(std::memory_order_acquire);
        if (loads != _seenUiLoads) {
            _seenUiLoads = loads;
            _selected = clampi(_s.loadedUi.channel, 0, NumChannels - 1);
            _param = clampi(_s.loadedUi.param, 0, NumParams - 1);
        }
        uint32_t events = _s.storageEvents.load(std::memory_order_acquire);
        if (events != _seenStorageEvents) {
            _seenStorageEvents = events;
            _notice = _s.storageEvent;
            _noticeFrames = NoticeFrames;
        }
        if (_noticeFrames > 0 && --_noticeFrames == 0) _notice = StorageNone;

        // history of every channel, so switching channels shows the past at
        // once; paused, the scopes stand still
        if (_s.running.load(std::memory_order_relaxed)) {
            for (int i = 0; i < NumChannels; ++i) _history[i][_historyPos] = _s.channels[i].cv;
            _historyPos = (_historyPos + 1) % HistoryLen;
        }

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
        snap.ui = uiState();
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
        _midiPage = ui.midiPage;
        _midiField = clampi(ui.midiField, 0, MidiFieldCount - 1);
        _picker = clampi(ui.picker, PickNone, PickDestination);
        _pickerChannel = clampi(ui.pickerChannel, 0, NumChannels - 1);
        _pickerHover = std::max(0, ui.pickerHover);
        for (auto &h : _held) h = false;
        if (ui.heldParam >= 0 && ui.heldParam < NumParams) _held[KeyF0 + ui.heldParam] = true;
        _held[KeyShift] = ui.shiftHeld;
        _held[KeyTempo] = ui.tempoHeld;
        _stripField = clampi(ui.stripField, 0, StripFieldCount - 1);
        _s.running.store(!ui.paused, std::memory_order_relaxed);
        if (_heldStep >= 0) _held[stepToKey(_heldStep)] = true;
        if (ui.heldTrack >= 0 && ui.heldTrack < NumChannels) _held[KeyTrack0 + ui.heldTrack] = true;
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
        if (key == KeyShift) {
            // a SHIFT tap (pressed and released alone) closes a picker
            if (down) _shiftAlone = true;
            else if (_shiftAlone && _picker != PickNone) _picker = PickNone;
            return;
        }
        if (down && key != KeyShift) _shiftAlone = false;
        if (!down) {
            if (key < 16 && keyToStep(key) == _heldStep) {
                // a tap (no turn while held): the step on / off
                const auto &ch = _s.channels[_selected];
                if (!_stepTurned && (ch.desc().flags & HasSteps) && _heldStep < ch.stepCount()) {
                    Command cmd;
                    cmd.kind = Command::ToggleStep;
                    cmd.channel = uint8_t(_selected);
                    cmd.value = int16_t(_heldStep);
                    _s.commands.push(cmd);
                }
                _heldStep = -1;
            }
            return;
        }
        if (key == KeyPlay) {
            // PLAY: pause / continue; SHIFT + PLAY: restart every channel
            if (_held[KeyShift]) _s.restartRequests.fetch_add(1, std::memory_order_release);
            else _s.running.store(!_s.running.load(std::memory_order_relaxed), std::memory_order_relaxed);
            return;
        }
        if (key == KeySteps && _held[KeyShift]) {
            // SHIFT + S1 (printed STEPS): back to the main view from any page or picker
            _midiPage = false;
            _picker = PickNone;
            _heldStep = -1;
            return;
        }
        if (_picker != PickNone && pickerButton(key)) return;
        if (key == KeyRouting && _held[KeyShift]) {
            // SHIFT + T3 (printed ROUTING): send the selected channel to another channel's parameter
            _midiPage = false;
            openPicker(PickDestination, (_selected + 1) % NumChannels);
        } else if (key >= KeyF0 && key < KeyF0 + NumParams && _held[KeyShift] && !_midiPage) {
            // SHIFT + Fx: choose the source of parameter x
            _param = key - KeyF0;
            uint8_t current = _s.channels[_selected].mod[_param].source;
            openPicker(PickSourceChannels, 0);
            hoverSource(current);
        } else if (key == KeyF0 + MfVelocity && _held[KeyShift] && _midiPage
                   && midiFieldActive(_s.channels[_selected], MfVelocity)) {
            // MIDI page, SHIFT + F4: choose the velocity's source
            _midiField = MfVelocity;
            openPicker(PickSourceChannels, 0);
            hoverSource(_s.channels[_selected].midiVelocityMod.source);
        } else if (key == KeySave && _held[KeyShift]) {
            // SHIFT + T1 (printed PROJECT on the panel): save to the SD card now
            _s.saveRequests.fetch_add(1, std::memory_order_release);
        } else if (key == KeyMidiPage && _held[KeyShift]) {
            // SHIFT + T4 (printed MIDI OUTPUT on the panel): open the MIDI page
            // (SHIFT + S1 goes back)
            _midiPage = true;
            _picker = PickNone;
        } else if (key >= KeyTrack0 && key < KeyTrack0 + NumChannels) {
            _selected = key - KeyTrack0;
        } else if (key >= KeyF0 && key < KeyF0 + NumParams && heldTrack() >= 0 && !_midiPage) {
            // hold T1..T8 + F1..F3: choose a setting of the channel strip
            if (key - KeyF0 < StripFieldCount) _stripField = key - KeyF0;
        } else if (key >= KeyF0 && key < KeyF0 + NumParams) {
            if (_midiPage) {
                if (key - KeyF0 < MidiFieldCount) _midiField = key - KeyF0;
            } else {
                _param = key - KeyF0;
            }
        } else if (key < 16 && !_midiPage && _picker == PickNone) {
            _heldStep = keyToStep(key);
            _stepTurned = false;
        }
    }

    // The source pickers open on the tile of the current source's channel.
    void hoverSource(uint8_t current) {
        if (isChannelSource(current)) _pickerHover = 1 + sourceChannel(current);
        else if (isCvInSource(current)) _pickerHover = 1 + NumChannels + current - 1;
    }

    // What a source picker sets: the selected parameter, or on the MIDI page the velocity.
    int pickTarget() const { return _midiPage ? MidiVelocitySlot : _param; }

    void openPicker(int picker, int channel) {
        _picker = picker;
        _pickerChannel = channel;
        _pickerHover = 0;
    }

    int pickerCount() const {
        PickerItem items[MaxPickerItems];
        return pickerItems(_picker, _pickerChannel, _s.channels, items);
    }

    // Buttons while a picker is open. Returns true if the picker used the key.
    bool pickerButton(int key) {
        if (key == KeyRouting && _held[KeyShift] && _picker == PickDestination) {
            _picker = PickNone;                                  // SHIFT + T3 again closes
            return true;
        }
        if (key >= KeyTrack0 && key < KeyTrack0 + NumChannels && !_held[KeyShift]) {
            // T1..T8: the source channel (source pickers) or the destination channel
            _pickerChannel = key - KeyTrack0;
            if (_picker == PickSourceChannels) _picker = PickSources;
            _pickerHover = 0;
            return true;
        }
        if (key >= KeyF0 && key < KeyF0 + NumParams && !_held[KeyShift]) {
            _picker = PickNone;                                  // an F button cancels
            return false;                                        // and selects as usual
        }
        return false;
    }

    // Encoder click in a picker.
    void pickerClick() {
        PickerItem items[MaxPickerItems];
        int n = pickerItems(_picker, _pickerChannel, _s.channels, items);
        if (n == 0) { _picker = PickNone; return; }
        const PickerItem &it = items[clampi(_pickerHover, 0, n - 1)];
        switch (it.kind) {
        case PickerItem::None:
            setModSource(_selected, pickTarget(), SourceNone);
            _picker = PickNone;
            break;
        case PickerItem::Channel:
            openPicker(PickSources, it.index);
            break;
        case PickerItem::Source:
            setModSource(_selected, pickTarget(), it.source);
            _picker = PickNone;
            break;
        case PickerItem::Param: {
            // send the selected channel's CV; again on the same parameter removes it
            uint8_t cv = channelSource(_selected, SrcCv);
            bool same = _s.channels[_pickerChannel].mod[it.index].source == cv;
            setModSource(_pickerChannel, it.index, same ? SourceNone : cv);
            _picker = PickNone;
            break;
        }
        }
    }

    // source + amount together: applied by the engine task between ticks
    void setModSource(int channel, int param, uint8_t source) {
        Command cmd;
        cmd.kind = Command::SetModSource;
        cmd.channel = uint8_t(channel);
        cmd.value = int16_t((param << 8) | source);
        _s.commands.push(cmd);
    }

    // The F button held over a modulated parameter (0..4), or -1. On the MIDI
    // page: F4 (MfVelocity) held while the velocity has a source.
    int heldParam() const {
        if (_picker != PickNone) return -1;
        if (_midiPage) {
            const Channel &ch = _s.channels[_selected];
            bool velocity = _held[KeyF0 + MfVelocity] && ch.midiVelocityMod.source != SourceNone
                            && midiFieldActive(ch, MfVelocity);
            return velocity ? MfVelocity : -1;
        }
        for (int i = 0; i < NumParams; ++i) {
            if (_held[KeyF0 + i] && _s.channels[_selected].mod[i].source != SourceNone) return i;
        }
        return -1;
    }

    // The T button being held (0..7), or -1.
    int heldTrack() const {
        for (int i = 0; i < NumChannels; ++i) if (_held[KeyTrack0 + i]) return i;
        return -1;
    }

    void encoderEvent(Encoder::Event event) {
        auto &ch = _s.channels[_selected];
        if (event == Encoder::Up) { _encoderHeld = false; _encoderForTempo = false; return; }
        if (_held[KeyTempo]) {
            // hold TEMPO + turn: 1 BPM a detent; pushed in as well: 0.1 BPM;
            // SHIFT: x10 (as the sequencer firmware's tempo page)
            if (event == Encoder::Down) { _encoderHeld = true; _encoderForTempo = true; return; }
            int delta = event == Encoder::Right ? 1 : -1;
            int step = (_encoderHeld ? 1 : 10) * (_held[KeyShift] ? 10 : 1);
            _s.tempo = clampi(_s.tempo + delta * step, MinTempo, MaxTempo);
            return;
        }
        // pushed for a fine tempo edit, TEMPO let go first: not a mode change
        if (_encoderForTempo) return;
        if (_picker != PickNone) {
            // a picker: turn = hover, press = choose
            if (event == Encoder::Down) pickerClick();
            else if (event == Encoder::Left || event == Encoder::Right) {
                _pickerHover = clampi(_pickerHover + (event == Encoder::Right ? 1 : -1), 0, std::max(0, pickerCount() - 1));
            }
            return;
        }
        if (event == Encoder::Down) { _encoderHeld = true; return; }
        if (event == Encoder::Up)   { _encoderHeld = false; return; }

        int delta = event == Encoder::Right ? 1 : -1;
        int held = heldParam();
        if (held >= 0 && !_encoderHeld) {
            // hold Fx + turn: the amount (a one-byte store, like a param edit);
            // on the MIDI page F4: the velocity's
            auto &slot = _midiPage ? ch.midiVelocityMod : ch.mod[held];
            slot.amount = int8_t(clampi(slot.amount + delta * (_held[KeyShift] ? 1 : 5), -100, 100));
            return;
        }
        if (_encoderHeld) {
            // applied by the engine task between ticks (see CommandQueue.h)
            Command cmd;
            cmd.kind = Command::StepEngineType;
            cmd.channel = uint8_t(_selected);
            cmd.value = int16_t(delta);
            _s.commands.push(cmd);
        } else if (_midiPage) {
            // MIDI page: the selected setting of the selected channel
            editMidiField(ch, _midiField, delta * (_held[KeyShift] ? 10 : 1));
        } else if (heldTrack() >= 0) {
            // hold T1..T8 + turn: the channel strip's selected setting (GLIDE, POLAR, LEVEL)
            _s.channels[heldTrack()].editStrip(_stripField, delta, _held[KeyShift]);
        } else if (_heldStep >= 0) {
            _stepTurned = true;          // hold + turn: the level, no toggle on release
            ch.stepLevel[_heldStep] = uint8_t(clampi(ch.stepLevel[_heldStep] + delta * 5, 0, 100));
        } else {
            ch.editParam(_param, delta * (_held[KeyShift] ? 10 : 1));
        }
    }

    void updateLeds() {
        PanelLeds leds;
        panelLeds(_s.channels, _selected, leds, _s.running.load(std::memory_order_relaxed));
        // only indices 0..31 have LEDs (F1..F5 have none)
        for (int i = 0; i < NumLeds; ++i) _blm.setLed(i, leds.red[i] ? 0xff : 0, leds.green[i] ? 0xff : 0);
    }

    // What the screen depends on besides the channel itself.
    UiSnapshot uiState() const {
        UiSnapshot ui;
        ui.channel = _selected;
        ui.param = _param;
        ui.heldStep = _heldStep;
        ui.heldTrack = heldTrack();
        ui.encoderHeld = _encoderHeld;
        ui.shiftHeld = _held[KeyShift];
        ui.midiPage = _midiPage;
        ui.midiField = _midiField;
        ui.notice = _notice;
        ui.picker = _picker;
        ui.pickerChannel = _pickerChannel;
        ui.pickerHover = _pickerHover;
        ui.heldParam = heldParam();
        ui.paused = !_s.running.load(std::memory_order_relaxed);
        ui.tempoHeld = _held[KeyTempo];
        ui.stripField = _stripField;
        ui.tempo = _s.tempo;
        ui.externalClock = _s.externalClockSeen && os::ticks() - _s.lastExternalClock <= os::time::ms(2000);
        return ui;
    }

    void draw() {
        float sources[NumSources];
        for (int i = 0; i < NumSources; ++i) sources[i] = _s.sources[i];
        _screen.draw(_canvas, _s.channels[_selected], uiState(), _history[_selected], _historyPos, _s.clockForecast(), sources,
                     _s.channels, &_history[0][0]);
        _lcd.draw(_frameBufferData);
    }

    SharedState &_s;
    ButtonLedMatrix &_blm;
    Encoder &_encoder;
    Lcd &_lcd;

    static constexpr int HistoryLen = ScopeHistoryLen;
    float _history[NumChannels][HistoryLen] = {};  // ring buffers, _historyPos = oldest
    int _historyPos = 0;
    Screen _screen;

    int _selected = 0;
    int _param = 0;
    int _heldStep = -1;
    bool _stepTurned = false;        // the encoder turned while the S button was held
    bool _encoderForTempo = false;
    int _stripField = StripGlide;    // the channel strip's selected setting (hold T + F1..F3)   // the encoder was pushed while TEMPO was held (until it's released)
    bool _encoderHeld = false;
    bool _midiPage = false;          // SHIFT + T4
    int _midiField = 0;
    int _picker = PickNone;          // cross-mod pickers (Picker.h)
    int _pickerChannel = 0;
    int _pickerHover = 0;
    bool _shiftAlone = false;        // SHIFT pressed with no other key (yet)
    static constexpr int NoticeFrames = 75;   // 1.5 s
    int _notice = StorageNone;
    int _noticeFrames = 0;
    uint32_t _seenUiLoads = 0;
    uint32_t _seenStorageEvents = 0;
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
    for (int i = 0; i < NumCvInputs; ++i) snap.cvIn[i] = s.sources[i];
    snap.tempo = s.tempo;
    ui.capture(snap);
}

// Loads a snapshot into a running module. Call ui.redraw() to show it at once.
inline void restoreModule(const ModuleSnapshot &snap, SharedState &s, EngineTask &engine, UiTask &ui) {
    Command dropped;
    while (s.commands.pop(dropped)) {}          // made for the state being replaced
    for (int i = 0; i < NumChannels; ++i) s.channels[i] = snap.channels[i];
    s.rng.s = snap.rng ? snap.rng : Rng().s;    // xorshift never leaves 0
    s.tempo = snap.tempo;
    float ticksPerSecond = float(os::time::ms(1000));
    s.clockPeriod = uint32_t(std::lround(snap.clock.period * ticksPerSecond));
    s.lastClockTick = os::ticks() - uint32_t(std::lround(snap.clock.sinceLast * ticksPerSecond));
    engine.restoreClock();
    ui.restore(snap);
}

} // namespace modlab
