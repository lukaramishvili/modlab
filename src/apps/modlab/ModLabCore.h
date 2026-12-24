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
    // Written by the engine task. The UI task draws from its own copy (UiTask::copyChannels):
    // the engine task has the higher priority and can stop the UI in the middle of
    // reading a channel, for example between reading its type and its engine state.
    Channel channels[NumChannels];
    // Bumped by the engine task at the start of every tick, before it changes
    // `channels`. A copy taken while this stayed the same is consistent.
    std::atomic<uint32_t> engineTicks{0};
    // engine updates in the last second, measured on the module (ModLab.cpp);
    // fewer than 1000 means the outputs step. The simulator leaves it at 1000.
    volatile uint32_t engineRate = 1000;
    Rng rng;                                // engine task only (and init, before the tasks run)
    CommandQueue<32> commands;              // UI -> engine, applied at the start of a tick (a PATT
                                            // switch sends one per channel)
    // patterns (engine task only, but clipboardFull which the UI reads): the
    // clipboard (COPY / PASTE, also across channels) and each channel's last
    // random fill, kept for undo
    StepPattern clipboard;
    std::atomic<bool> clipboardFull{false};
    std::atomic<EngineType> clipboardOf{EngineType::Last};  // the mode it was copied in
    // each channel's slots of the pattern mode it is not in (engine task only;
    // the storage task reads them, and checks with parkedVersion that none
    // changed under it). parkedVersion counts the swaps.
    PatternBank parked[NumChannels];
    std::atomic<uint32_t> parkedVersion{0};
    // what PatternUndo brings back: the pattern, and the GEN settings it was made with
    struct Undo {
        StepPattern pattern;
        GenSettings gen;
        int time, length;                   // TIME and LENGTH, which RHYTHM TRIPLT changes
    };
    Undo undo[NumChannels];
    // a finished chain on its way to the engine task (Command::ChainApply): the UI
    // fills it while chainPending is false, the engine copies it and clears that
    StepPattern chainDraft;
    std::atomic<bool> chainPending{false};
    int8_t undoSlot[NumChannels];           // the slot the undo belongs to; -1 = nothing to undo
    volatile uint32_t clockPulses = 0;
    volatile uint32_t resetPulses = 0;
    std::atomic<bool> running{false};       // PLAY: false = paused, as after power-up (UI writes, engine reads)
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
    uint32_t saveParked = 0;                // parkedVersion with saveCopy
    std::atomic<uint32_t> loadRequest{0}, loadDone{0};
    const Channel *loadFrom = nullptr;
    int loadTempo = DefaultTempo;           // the tempo with loadFrom
    bool loadParked = false;                // saveCopy holds the parked slots to load
    UiSnapshot loadedUi;                    // the selection to restore with a load
    std::atomic<uint32_t> uiLoads{0};
    std::atomic<uint32_t> saveRequests{0};  // PAGE + T1 presses (UI -> storage)
    std::atomic<uint32_t> storageEvents{0}; // storage -> UI: bumped after setting storageEvent
    volatile uint8_t storageEvent = StorageNone;
    volatile int uiChannel = 0;             // the UI's selection, saved with the patch
    volatile int uiParam = 0;
    volatile int8_t uiChannelParams[NumChannels] = {};   // each channel's page x 5 + column

    SharedState() {
        for (int i = 0; i < NumChannels; ++i) channels[i].midiChannel = uint8_t(i);   // CH n -> MIDI channel n
        std::memset(&clipboard, 0, sizeof(clipboard));
        for (auto &u : undo) { std::memset(&u.pattern, 0, sizeof(u.pattern)); u.time = 0; u.length = MaxSteps; }
        std::memset(&chainDraft, 0, sizeof(chainDraft));
        for (auto &u : undoSlot) u = -1;
    }

    // Something was copied, in the mode this channel's slots belong to.
    bool canPaste(const Channel &ch) const {
        return clipboardFull.load(std::memory_order_acquire)
            && clipboardOf.load(std::memory_order_relaxed) == ch.patternsOf;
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
        for (auto &ch : channels) ch.reset();       // stopped, on step 1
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
        _fromStart = false;
    }

    void update() {
        _s.engineTicks.fetch_add(1);        // before any change to the channels (see SharedState)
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
            // (SHIFT + PLAY, and any reset while stopped: step 1 plays as soon as the
            // module runs; RST IN while running waits for the clock it goes with)
            if (restarts != _seenRestarts || !_s.running.load(std::memory_order_relaxed)) _fromStart = true;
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
                // written while stopped too: at power-up nothing else sets the outputs
                _dac.setValue(i, _settings.calibration().cvOutput(i).voltsToValue(ch.cv));
            }
            _dac.write();
            _gateOutput.update();
            _s.clockPeriod = 0;                  // the forecast stands still too
            sendMidi();
            return;
        }
        _wasRunning = true;
        if (_fromStart) {
            // playing from step 1: the internal clock starts with a pulse now
            // (an external clock's next pulse starts it)
            _fromStart = false;
            if (!external) {
                clocks = 1;
                _internalMs = 0.f;
                _s.lastClockTick = now;
            }
        }

        // sources: the CV inputs (as the sequencer reads them: +5 V at 0, -5 V at
        // full scale), then every channel's output of the previous tick
        float sources[NumSources];
        for (int i = 0; i < NumCvInputs; ++i) sources[i] = 5.f - _adc.channel(i) / 6553.5f;
        for (int i = 0; i < NumChannels; ++i) sources[SourceCh0 + i] = _s.channels[i].cv;
        for (int i = 0; i < NumSources; ++i) _s.sources[i] = sources[i];

        // cross-modulation reads every source as of the previous tick
        collectSources(_s.channels, sources, _modSources);

        uint8_t gates = channelGates(_s.channels);      // the previous tick's, for CHAIN's TRIG
        for (int i = 0; i < NumChannels; ++i) {
            auto &ch = _s.channels[i];
            int effective[MaxParams];
            modulatedParams(ch, _modSources, effective);
            // a linked engine (303 VEL) reads the channel before, already ticked: same tick
            ch.tick(0.001f, clocks, &_s.rng, effective, periodSeconds, sources, i > 0 ? &_s.channels[i - 1] : nullptr, gates);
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
            sources[i] = midiSourceOf(ch, mods, i + 1 < NumChannels ? &_s.channels[i + 1] : nullptr);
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
            _s.saveParked = _s.parkedVersion.load(std::memory_order_relaxed);
            _s.captureDone.store(capture, std::memory_order_release);
        }
        uint32_t load = _s.loadRequest.load(std::memory_order_acquire);
        if (load != _s.loadDone.load(std::memory_order_relaxed)) {
            if (_s.loadFrom) {
                for (int i = 0; i < NumChannels; ++i) {
                    _s.channels[i] = _s.loadFrom[i];
                    PatternBank &bank = _s.parked[i];
                    if (_s.loadParked) {
                        const Channel &from = _s.saveCopy[i];
                        std::memcpy(bank.patterns, from.patterns, sizeof(bank.patterns));
                        bank.pattern = from.pattern;
                        bank.editPattern = from.editPattern;
                    } else {
                        std::memset(bank.patterns, 0, sizeof(bank.patterns));
                        bank.pattern = bank.editPattern = 0;
                    }
                    sortPatterns(_s.channels[i], bank);
                }
                _s.parkedVersion.fetch_add(1, std::memory_order_release);
                _s.tempo = _s.loadTempo;
                // a loaded patch starts from step 1, wherever it was when saved
                for (auto &ch : _s.channels) ch.reset();
                _fromStart = true;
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
                // types that link to the channel before (303 VEL) only where it runs their partner
                EngineType t = stepEngineType(_s.channels, cmd.channel, cmd.value);
                if (t == ch.type) break;
                if (swapPatterns(ch, _s.parked[cmd.channel], t)) {
                    _s.parkedVersion.fetch_add(1, std::memory_order_release);
                    _s.undoSlot[cmd.channel] = -1;      // the undo was the other mode's
                }
                ch.setType(t, _s.rng);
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
                if (param >= ch.paramCount()) break;    // page 2 included (303: 7)
                ch.mod[param].source = source;
                ch.mod[param].amount = int8_t(source == SourceNone ? 0 : DefaultModAmount);
                break;
            }
            case Command::ToggleStep:
                ch.toggleStep(cmd.value);
                break;
            case Command::TapStep:
                ch.tapStep(cmd.value);
                break;
            default:
                applyPatternCommand(cmd, ch);
                break;
            }
        }
    }

    // PATT page and step edits (engines with UsesPatterns).
    void applyPatternCommand(const Command &cmd, Channel &ch) {
        int slot = clampi(cmd.value & 0xff, 0, NumPatterns - 1);
        int c = cmd.channel;
        switch (cmd.kind) {
        case Command::PatternSelect:
            ch.selectPattern(slot, cmd.value & Command::PatternNow);
            break;
        case Command::PatternCancel:
            ch.queuedPattern = -1;
            break;
        case Command::PatternSetEdit:
            ch.setEditPattern(slot);
            break;
        case Command::PatternCopy:
            _s.clipboard = ch.patterns[slot];
            _s.clipboardOf.store(ch.patternsOf, std::memory_order_relaxed);
            _s.clipboardFull.store(true, std::memory_order_release);
            break;
        case Command::PatternPaste:
            if (_s.canPaste(ch)) ch.patterns[slot] = _s.clipboard;
            ch.showRoot(ch.editRoot);       // it may have fewer roots
            break;
        case Command::PatternInit:
            std::memset(&ch.patterns[slot], 0, sizeof(StepPattern));
            ch.showRoot(ch.editRoot);
            break;
        case Command::PatternFill:
            if (ch.desc().flags & EditsNotes) {
                keepForUndo(c, ch.editPattern % NumPatterns);
                ch.gen.seed = _s.rng.next() >> 1;
                ch.generate();
                break;
            }
            if (!ch.desc().fillPattern) break;
            keepForUndo(c, slot);
            ch.desc().fillPattern(ch.patterns[slot], _s.rng, ch.params);
            break;
        case Command::PatternUndo:
            if (_s.undoSlot[c] >= 0) {
                // swapped, so undo again = redo
                SharedState::Undo &u = _s.undo[c];
                std::swap(ch.patterns[_s.undoSlot[c]], u.pattern);
                if (ch.desc().flags & EditsNotes) {
                    std::swap(ch.gen, u.gen);
                    // TIME and LENGTH only if TRIPLT comes or goes: they may have been set by hand since
                    if ((ch.gen.v[GenRhythm] == GenTriplet) != (u.gen.v[GenRhythm] == GenTriplet)) {
                        std::swap(ch.params[AcTime], u.time);
                        std::swap(ch.params[AcLength], u.length);
                    }
                }
                ch.showRoot(ch.editRoot);
            }
            break;
        case Command::EditStep:
            if (ch.desc().flags & EditsNotes) {
                acidEdit(ch.patterns[ch.editPattern % NumPatterns], (cmd.value >> 8) & 0x0f, (cmd.value >> 12) & 0x0f,
                         int8_t(cmd.value & 0xff));
            }
            break;
        case Command::RootShow:
        case Command::RootAdd:
        case Command::RootRemove:
        case Command::RootMove:
            if (!(ch.desc().flags & EditsNotes)) break;
            if (cmd.kind == Command::RootShow) ch.showRoot(ch.editRoot + cmd.value);
            else if (cmd.kind == Command::RootAdd) ch.addRoot();
            else if (cmd.kind == Command::RootRemove) ch.removeRoot();
            else ch.moveRoot(cmd.value);
            break;
        case Command::GenEdit:
        case Command::GenRoll:
            if (!(ch.desc().flags & EditsNotes)) break;
            if (cmd.value & Command::GenKeep) keepForUndo(c, ch.editPattern % NumPatterns);
            if (cmd.kind == Command::GenRoll) ch.gen.seed = _s.rng.next() >> 1;
            else ch.editGen((cmd.value >> 8) & 0x0f, int8_t(cmd.value & 0xff));
            ch.generate();
            break;
        case Command::ChainApply:
            if (ch.type == EngineType::Chain) {
                keepForUndo(c, ch.editPattern % NumPatterns);
                ch.patterns[ch.editPattern % NumPatterns] = _s.chainDraft;
            }
            _s.chainPending.store(false, std::memory_order_release);
            break;
        case Command::ChainSingle: {
            if (ch.type != EngineType::Chain) break;
            int e = ch.editPattern % NumPatterns;
            if (patternIsChain(ch.patterns[e])) {
                keepForUndo(c, e);
                std::memset(&ch.patterns[e], 0, sizeof(StepPattern));
            }
            ch.params[ChWave] = clampi(cmd.value, 0, ChainWaveCount - 1);
            break;
        }
        case Command::ToggleAccent: {
            if (c == 0 || ch.type != EngineType::AcidVel || !ch.linkedTo(&_s.channels[c - 1])) break;
            Channel &acid = _s.channels[c - 1];
            StepPattern &pat = acid.patterns[acid.pattern % NumPatterns];
            if (cmd.value < acid.stepCount()) acidEdit(pat, acidNoteStep(pat, cmd.value), AcidEditAccent, 0);
            break;
        }
        default:
            break;
        }
    }

    // PATT + SHIFT + encoder press brings this slot back.
    void keepForUndo(int channel, int slot) {
        const Channel &ch = _s.channels[channel];
        SharedState::Undo &u = _s.undo[channel];
        u.pattern = ch.patterns[slot];
        u.gen = ch.gen;
        u.time = ch.params[AcTime];
        u.length = ch.params[AcLength];
        _s.undoSlot[channel] = int8_t(slot);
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
    bool _fromStart = true;         // stopped or restarted on step 1: play it at once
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

        if (_pattPending && os::ticks() - _pattSince >= os::time::ms(PattTapMs)) openPatternPage();

        // SD card: the selection to save, a loaded selection, notices
        _s.uiChannel = _selected;
        _s.uiParam = param();
        for (int i = 0; i < NumChannels; ++i) _s.uiChannelParams[i] = int8_t(_page[i] * NumParams + _col[i]);
        uint32_t loads = _s.uiLoads.load(std::memory_order_acquire);
        if (loads != _seenUiLoads) {
            _seenUiLoads = loads;
            restoreSelection(_s.loadedUi);
        }
        uint32_t events = _s.storageEvents.load(std::memory_order_acquire);
        if (events != _seenStorageEvents) {
            _seenStorageEvents = events;
            _notice = _s.storageEvent;
            _noticeFrames = NoticeFrames;
        }
        if (_noticeFrames > 0 && --_noticeFrames == 0) _notice = StorageNone;

        copyChannels();

        // history of every channel, so switching channels shows the past at
        // once; paused, the scopes stand still
        if (_s.running.load(std::memory_order_relaxed)) {
            for (int i = 0; i < NumChannels; ++i) _history[i][_historyPos] = _view[i].cv;
            _historyPos = (_historyPos + 1) % HistoryLen;
        }

        updateLeds();
        draw();
    }

    // A crash (ModLab.cpp): what happened and where, drawn into the frame
    // buffer, which it returns (256 x 64, levels 0..15). The caller sends it to
    // the LCD its own way: the LCD driver may be what got stuck.
    const uint8_t *drawCrash(const char *title, const char *line1, const char *line2) {
        _canvas.setBlendMode(BlendMode::Set);
        _canvas.setColor(Color::None);
        _canvas.fill();
        _canvas.setColor(Color::Bright);
        _canvas.setFont(Font::Small);
        _canvas.drawText(4, 10, title);
        _canvas.setFont(Font::Tiny);
        if (line1) _canvas.drawTextMultiline(4, 22, 248, line1);
        if (line2) _canvas.drawTextMultiline(4, 38, 248, line2);
        _canvas.drawText(4, 60, "PRESS ENCODER TO RESTART");
        return _frameBufferData;
    }

    // LEDs and screen for the current state, without reading input or
    // advancing the scope history: what a snapshot looks like.
    void redraw() {
        copyChannels();
        updateLeds();
        draw();
    }

    void capture(ModuleSnapshot &snap) const {
        snap.ui = uiState(_s.channels);
        for (int i = 0; i < NumChannels; ++i) {
            for (int k = 0; k < HistoryLen; ++k) snap.history[i][k] = _history[i][(_historyPos + k) % HistoryLen];
        }
    }

    void restore(const ModuleSnapshot &snap) {
        const UiSnapshot &ui = snap.ui;
        restoreSelection(ui);
        _patternPage = ui.patternPage;
        _pattPending = false;
        _genPage = ui.genPage;
        _genField = clampi(ui.genField, 0, GenFieldCount - 1);
        _genWrote = false;
        _genOriginal = true;
        _building = ui.chainBuild;
        _draft = ui.chainDraft;
        _chainLength = ui.chainLength;
        _chainSmooth = ui.chainSmooth;
        _chainBipolar = ui.chainBipolar;
        for (auto &l : _latched) l = -1;
        _heldStep = clampi(ui.heldStep, -1, MaxSteps - 1);
        _encoderHeld = ui.encoderHeld;
        _midiPage = ui.midiPage;
        _midiField = clampi(ui.midiField, 0, MidiFieldCount - 1);
        _picker = clampi(ui.picker, PickNone, PickDestination);
        _pickerChannel = clampi(ui.pickerChannel, 0, NumChannels - 1);
        _pickerHover = std::max(0, ui.pickerHover);
        for (auto &h : _held) h = false;
        if (ui.heldParam >= 0 && ui.heldParam < MaxParams) _held[KeyF0 + ui.heldParam % NumParams] = true;
        _held[KeyPatt] = ui.patternPage;
        _held[KeyF0] = _held[KeyF0] || (ui.patternPage && ui.latchHeld);
        _held[KeyShift] = ui.shiftHeld;
        _held[KeyTempo] = ui.tempoHeld;
        _stripField = clampi(ui.stripField, 0, StripFieldCount - 1);
        _stepField = clampi(ui.stepField, 0, StepFieldCount - 1);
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
            _pageAlone = false;         // SHIFT + PAGE, in either order, is not a PAGE tap
            return;
        }
        if (down) {
            _shiftAlone = false;
            // a PAGE tap is PAGE pressed and released alone (SHIFT + PAGE is the simulator's state save)
            _pageAlone = key == KeyPage && !_held[KeyShift];
        }
        if (_pattPending && down) openPatternPage();        // PATT + a button: the pattern page
        if (key == KeyPatt && chainPanel()) {
            // CHAIN: a PATT tap is SLOW; held (or with another button) it opens the pattern page
            if (down) { _pattPending = true; _pattSince = os::ticks(); return; }
            if (_pattPending) { _pattPending = false; setChainLength(chainToggleSlow(chainLength())); return; }
        }
        if (key == KeyPatt) {
            // PATT held: the pattern page (as on the stock PER|FORMER); release commits LATCH picks
            _patternPage = down;
            if (down) { _picker = PickNone; _heldStep = -1; }
            else commitLatched();
            return;
        }
        if (_patternPage) { patternPageButton(key, down); return; }
        if (down && _building && key == KeyPage) {
            // PAGE leaves the chain being built, the old one stays
            _building = false;
            _pageAlone = false;
            return;
        }
        if (down && chainPanel() && chainButton(key)) return;
        if (key == KeyPage) {
            // on release, so that PAGE held for PAGE + S / T doesn't also switch the parameter page
            if (!down && _pageAlone) pageTap();
            return;
        }
        if (!down) {
            if (key < 16 && keyToStep(key) == _heldStep) {
                // a tap (no turn, no F while held): the step's gate on / off, an
                // edit on top of the machine; SHIFT + tap: written into the machine
                const auto &ch = _s.channels[_selected];
                if (!_stepTurned && (ch.desc().flags & EditsNotes)) {
                    editStep(AcidEditTap, 0);
                } else if (!_stepTurned && ch.type == EngineType::AcidVel) {
                    toggleAccent();
                } else if (!_stepTurned && (ch.desc().flags & HasSteps) && _heldStep < ch.stepCount()) {
                    Command cmd;
                    cmd.kind = _held[KeyShift] ? Command::ToggleStep : Command::TapStep;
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
        if (_held[KeyPage] && key < KeyTrack0 + NumChannels) { pageShortcut(key); return; }
        if (key == KeyPerf) { genButton(); return; }
        if (genOpen()) {
            if (key < 16) return;                       // a step edit would be lost at the next turn
            if (key >= KeyF0 && key < KeyF0 + NumParams && heldTrack() < 0) {
                int field = _genField / NumParams * NumParams + key - KeyF0;
                if (field < GenFieldCount) _genField = field;
                return;
            }
        }
        if (_picker != PickNone && pickerButton(key)) return;
        const Channel &sel = _s.channels[_selected];
        if (key == KeyPrev || key == KeyNext) { rootButton(key == KeyNext); return; }
        if (_heldStep >= 0 && (sel.desc().flags & EditsNotes) && key >= KeyF0 && key < KeyF0 + 4 && !_midiPage) {
            // a held step of a pattern: F1 NOTE/TIE/REST, F2 accent, F3 slide, F4 octave
            static const int ops[4] = { AcidEditTime, AcidEditAccent, AcidEditSlide, AcidEditOct };
            editStep(ops[key - KeyF0], 0);
            _stepTurned = true;
            return;
        }
        if (_heldStep >= 0 && sel.type == EngineType::AcidVel && key >= KeyF0 && key < KeyF0 + NumParams && !_midiPage) {
            // 303 VEL: a held step + F2 is its accent, as on the 303; the other F buttons do nothing
            if (key == KeyF0 + 1) toggleAccent();
            _stepTurned = true;
            return;
        }
        if (_heldStep >= 0 && (sel.desc().flags & HasSteps) && key >= KeyF0 && key < KeyF0 + NumParams && !_midiPage) {
            // a held step (TURING): then the encoder edits its level (F2) or its
            // note (F4, over SCALE); F5 clears its edits (back to the machine)
            if (key == KeyF0 + 1) _stepField = StepFieldLevel;
            else if (key == KeyF0 + 3) _stepField = StepFieldNote;
            else if (key == KeyF0 + 4) _s.channels[_selected].clearStepEdits(_heldStep);
            _stepTurned = true;          // not a tap on release
            return;
        }
        int pageBase = (param() / NumParams) * NumParams;
        if (key >= KeyF0 && key < KeyF0 + NumParams && _held[KeyShift] && !_midiPage) {
            // SHIFT + Fx: choose the source of parameter x (of this page)
            int param = pageBase + key - KeyF0;
            if (param >= sel.paramCount()) return;
            setParam(param);
            uint8_t current = sel.mod[param].source;
            openPicker(PickSourceChannels, 0);
            hoverSource(current);
        } else if (key == KeyF0 + MfVelocity && _held[KeyShift] && _midiPage
                   && midiFieldActive(sel, MfVelocity)) {
            // MIDI page, SHIFT + F4: choose the velocity's source
            _midiField = MfVelocity;
            openPicker(PickSourceChannels, 0);
            hoverSource(sel.midiVelocityMod.source);
        } else if (key >= KeyTrack0 && key < KeyTrack0 + NumChannels) {
            if (key - KeyTrack0 != _selected) _building = _genPage = false;     // another channel: the draft goes, GEN closes
            _selected = key - KeyTrack0;
        } else if (key >= KeyF0 && key < KeyF0 + NumParams && heldTrack() >= 0 && !_midiPage) {
            // hold T1..T8 + F1..F3: choose a setting of the channel strip
            if (key - KeyF0 < StripFieldCount) _stripField = key - KeyF0;
        } else if (key >= KeyF0 && key < KeyF0 + NumParams) {
            if (_midiPage) {
                if (key - KeyF0 < MidiFieldCount) _midiField = key - KeyF0;
            } else if (pageBase + key - KeyF0 < sel.paramCount()) {
                setParam(pageBase + key - KeyF0);
            }
        } else if (key < 16 && !_midiPage && _picker == PickNone) {
            _heldStep = keyToStep(key);
            _stepTurned = false;
            _stepField = StepFieldNone;
        }
    }

    // ---- GEN (engines/AcidGen.h): PERF on a 303 ----
    // Opening it changes nothing; the first turn or press writes the edit
    // pattern, and SHIFT + press brings back what was there before that.

    bool genOpen() const {
        return _genPage && (_s.channels[_selected].desc().flags & EditsNotes) && !_midiPage && _picker == PickNone && !_patternPage;
    }

    // PERF: open GEN, always on its first setting; again: close it.
    void genButton() {
        if (!(_s.channels[_selected].desc().flags & EditsNotes) || _midiPage || _picker != PickNone) return;
        _genPage = !_genPage;
        _genField = 0;
        _genWrote = false;
        _genOriginal = true;
        _genSlot = _s.channels[_selected].editPattern;
        _heldStep = -1;
        _pageClicks = 0;
    }

    // Before GEN writes or undoes: another edit pattern has its own original.
    void genCheckSlot() {
        int slot = _s.channels[_selected].editPattern;
        if (slot == _genSlot) return;
        _genSlot = slot;
        _genWrote = false;
        _genOriginal = true;
    }

    void genEncoder(Encoder::Event event) {
        genCheckSlot();
        if (event == Encoder::Down && _held[KeyShift]) {
            if (!_genWrote) return;
            patternCommand(Command::PatternUndo, _selected, 0);
            _genOriginal = !_genOriginal;               // back to the original, or to what GEN made
            return;
        }
        int keep = _genOriginal ? int(Command::GenKeep) : 0;
        _genOriginal = false;
        _genWrote = true;
        if (event == Encoder::Down) patternCommand(Command::GenRoll, _selected, keep);
        else patternCommand(Command::GenEdit, _selected, keep | (_genField << 8) | (event == Encoder::Right ? 0x01 : 0xff));
    }

    // PREV / NEXT on a 303: show another root of the edited pattern (playback
    // goes on); SHIFT: one root more / less at the end. A new root selects F1, so
    // the encoder sets its note.
    void rootButton(bool next) {
        const Channel &ch = _s.channels[_selected];
        if (!(ch.desc().flags & EditsNotes) || _midiPage || _picker != PickNone) return;
        if (!_held[KeyShift]) { patternCommand(Command::RootShow, _selected, next ? 1 : -1); return; }
        if (!next) { patternCommand(Command::RootRemove, _selected, 0); return; }
        if (patternRootCount(ch.patterns[ch.editPattern % NumPatterns]) >= MaxRoots) notice(NoticeRootsFull);
        patternCommand(Command::RootAdd, _selected, 0);
        setParam(AcRoot);
    }

    // ---- CHAIN (engines/Chain.h), laid out like the Maestro's panel ----
    //   S1..S8      the waveforms: loop that one; while building: add it to the chain
    //   S9..S13     the length, 1/2 .. 1/32; S14 DOT; S15 SMOOTH (SHIFT: BIPOLAR)
    //   S16         start a chain; again: finish and play it (nothing added: leave)
    //   PATT tap    SLOW; PERF: TRIPLET
    // While building, a length and the modifiers stay for every waveform after
    // them; the draft starts with the channel's LENGTH and no modifiers.

    // Whether the S buttons, PATT and PERF are the CHAIN panel now.
    bool chainPanel() const {
        return _s.channels[_selected].type == EngineType::Chain && !_midiPage && _picker == PickNone && !_patternPage;
    }

    // The length the modifiers act on and the LEDs show (a length code).
    int chainLength() const {
        return _building && _chainLength != ChainLengthChannel ? _chainLength : _s.channels[_selected].params[ChLength];
    }
    void setChainLength(int code) {
        if (_building) _chainLength = code;
        else _s.channels[_selected].params[ChLength] = code;
    }

    // Returns false for keys that keep their usual function.
    bool chainButton(int key) {
        Channel &ch = _s.channels[_selected];
        if (key == KeyPerf) { setChainLength(chainToggleMod(chainLength(), ModTriplet)); return true; }
        if (_building && key >= KeyF0 && key < KeyF0 + NumParams) return true;  // the row shows the draft
        if (key >= 16 || _held[KeyPage]) return false;
        int s = keyToStep(key);
        if (s < ChainWaveCount) {
            if (!_building) patternCommand(Command::ChainSingle, _selected, s);
            else if (!chainAppend(_draft, chainWaveByte(s, _chainSmooth, _chainBipolar), _chainLength)) notice(NoticeChainFull);
        } else if (s < 13) {
            // the first length of a draft is plain, whatever the channel's modifiers
            bool fresh = _building && _chainLength == ChainLengthChannel;
            setChainLength(chainWithButton(fresh ? chainLengthCode(0, ModPlain) : chainLength(), s - 8));
        } else if (s == 13) {
            setChainLength(chainToggleMod(chainLength(), ModDot));
        } else if (s == 14) {
            bool bipolar = _held[KeyShift];
            if (_building) { bool &m = bipolar ? _chainBipolar : _chainSmooth; m = !m; }
            else { int &p = ch.params[bipolar ? ChBipolar : ChSmooth]; p = !p; }
        } else if (!_building) {
            _building = true;
            std::memset(&_draft, 0, sizeof(_draft));
            _chainLength = ChainLengthChannel;
            _chainSmooth = _chainBipolar = false;
        } else if (!patternIsChain(_draft)) {
            _building = false;
        } else if (!_s.chainPending.load(std::memory_order_acquire)) {
            _s.chainDraft = _draft;
            _s.chainPending.store(true, std::memory_order_release);
            patternCommand(Command::ChainApply, _selected, 0);
            _building = false;
        }
        return true;
    }

    // PATT held on a CHAIN channel for longer than a tap, or with another button.
    void openPatternPage() {
        _pattPending = false;
        _patternPage = true;
        _picker = PickNone;
        _heldStep = -1;
    }

    // PAGE tapped. It counts quick presses: one = page 1, two = page 2 (more
    // stay on the last page), so the same presses always show the same page.
    void pageTap() {
        if (_midiPage || _picker != PickNone) return;
        uint32_t now = os::ticks();
        bool quick = _pageClicks > 0 && _pageClickChannel == _selected
                     && now - _lastPageClick <= os::time::ms(PageClickMs);
        _pageClicks = quick ? _pageClicks + 1 : 1;
        _pageClickChannel = _selected;
        _lastPageClick = now;
        if (genOpen()) {
            // GEN's own two pages; the column stays
            _genField = std::min((_pageClicks > 1 ? NumParams : 0) + _genField % NumParams, GenFieldCount - 1);
            return;
        }
        _page[_selected] = std::min(_pageClicks, _s.channels[_selected].pageCount()) - 1;
    }

    // PAGE + S / T: the pages printed on the panel, as on the stock PER|FORMER.
    // The other S and T buttons do nothing while PAGE is held.
    void pageShortcut(int key) {
        _pageClicks = 0;                 // a tap after this starts a new count
        switch (key) {
        case KeySteps:
            // PAGE + S1 (printed STEPS): back to the main view from any page or picker
            _midiPage = false;
            _picker = PickNone;
            _heldStep = -1;
            _genPage = false;
            break;
        case KeyRouting:
            // PAGE + T3 (printed ROUTING): send the selected channel to another
            // channel's parameter; again closes
            if (_picker == PickDestination) { _picker = PickNone; break; }
            _midiPage = false;
            _genPage = false;
            openPicker(PickDestination, (_selected + 1) % NumChannels);
            break;
        case KeyMidiPage:
            // PAGE + T4 (printed MIDI OUTPUT): open the MIDI page (PAGE + S1 goes back)
            _midiPage = true;
            _genPage = false;
            _picker = PickNone;
            break;
        case KeySave:
            // PAGE + T1 (printed PROJECT): save to the SD card now (planned: the presets screen)
            _s.saveRequests.fetch_add(1, std::memory_order_release);
            break;
        default:
            break;
        }
    }

    // A step edit of the selected channel's edit pattern (engines/Acid.h AcidEditOp).
    void editStep(int op, int arg) {
        Command cmd;
        cmd.kind = Command::EditStep;
        cmd.channel = uint8_t(_selected);
        cmd.value = int16_t((op << 12) | ((_heldStep & 0x0f) << 8) | uint8_t(int8_t(arg)));
        _s.commands.push(cmd);
    }

    // The held step's accent, on a 303 VEL channel (in its 303's playing pattern).
    void toggleAccent() { patternCommand(Command::ToggleAccent, _selected, _heldStep); }

    void patternCommand(Command::Kind kind, int channel, int value) {
        Command cmd;
        cmd.kind = kind;
        cmd.channel = uint8_t(channel);
        cmd.value = int16_t(value);
        _s.commands.push(cmd);
    }

    // The channels a PATT + S switch applies to: the held T buttons' channels,
    // else every channel whose engine plays patterns.
    int patternTargets(bool *targets) const {
        int n = 0;
        bool anyHeld = heldTrack() >= 0;
        for (int i = 0; i < NumChannels; ++i) {
            targets[i] = anyHeld ? _held[KeyTrack0 + i] : bool(_s.channels[i].desc().flags & UsesPatterns);
            if (targets[i]) ++n;
        }
        return n;
    }

    // The pattern page (PATT held), like the stock firmware's:
    //   S1..S16          every 303 switches to that pattern at the end of its loop
    //   T + S            only that channel (several T: those channels)
    //   F2 (NOW) + S     at once
    //   F1 (LATCH) + S   picks wait, and switch together when F1 (or PATT) is released
    //   SHIFT + S        the pattern the S buttons edit (selected channel), not played
    //   F3 COPY, F4 PASTE (the selected channel's edit pattern), SHIFT + F3 INIT
    //   F5 CANCEL        drop queued and latched switches
    //   encoder          turn: the edit pattern; press: random fill (303: GEN); SHIFT + press: undo
    void patternPageButton(int key, bool down) {
        if (key == KeyF0 && !down) { commitLatched(); return; }   // LATCH released
        if (!down) return;
        if (key == KeyPlay) {
            if (_held[KeyShift]) _s.restartRequests.fetch_add(1, std::memory_order_release);
            else _s.running.store(!_s.running.load(std::memory_order_relaxed), std::memory_order_relaxed);
            return;
        }
        const Channel &sel = _s.channels[_selected];
        int edit = sel.editPattern;
        if (key < 16) {
            int slot = keyToStep(key);
            if (_held[KeyShift]) {
                patternCommand(Command::PatternSetEdit, _selected, slot);
                return;
            }
            bool targets[NumChannels];
            patternTargets(targets);
            for (int i = 0; i < NumChannels; ++i) {
                if (!targets[i]) continue;
                if (_held[KeyF0]) _latched[i] = int8_t(slot);
                else patternCommand(Command::PatternSelect, i, slot | (_held[KeyF0 + 1] ? Command::PatternNow : 0));
            }
            return;
        }
        switch (key - KeyF0) {
        case 2:
            if (_held[KeyShift]) { patternCommand(Command::PatternInit, _selected, edit); notice(NoticeInit); }
            else { patternCommand(Command::PatternCopy, _selected, edit); notice(NoticeCopied); }
            break;
        case 3:
            if (_s.canPaste(_s.channels[_selected])) {
                patternCommand(Command::PatternPaste, _selected, edit);
                notice(NoticePasted);
            } else {
                notice(NoticeNothingToPaste);
            }
            break;
        case 4:
            for (auto &l : _latched) l = -1;
            for (int i = 0; i < NumChannels; ++i) patternCommand(Command::PatternCancel, i, 0);
            break;
        default:
            break;
        }
    }

    // LATCH released (or PATT): the picked switches, all at once.
    void commitLatched() {
        for (int i = 0; i < NumChannels; ++i) {
            if (_latched[i] < 0) continue;
            patternCommand(Command::PatternSelect, i, _latched[i] | (_held[KeyF0 + 1] ? Command::PatternNow : 0));
            _latched[i] = -1;
        }
    }

    void notice(int which) {
        _notice = which;
        _noticeFrames = NoticeFrames;
    }

    // The source pickers open on the tile of the current source's channel.
    void hoverSource(uint8_t current) {
        if (isChannelSource(current)) _pickerHover = 1 + sourceChannel(current);
        else if (isCvInSource(current)) _pickerHover = 1 + NumChannels + current - 1;
    }

    // What a source picker sets: the selected parameter, or on the MIDI page the velocity.
    int pickTarget() const { return _midiPage ? MidiVelocitySlot : param(); }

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
        if (_patternPage) return -1;
        int base = (param() / NumParams) * NumParams;
        const Channel &ch = _s.channels[_selected];
        for (int i = 0; i < NumParams; ++i) {
            int p = base + i;
            if (p < ch.paramCount() && _held[KeyF0 + i] && ch.mod[p].source != SourceNone) return p;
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
        _pageAlone = false;              // PAGE held + encoder is not a PAGE tap
        if (_pattPending && event != Encoder::Up) openPatternPage();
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
        if (_patternPage) {
            // pattern page: turn = the edit pattern; press = random fill; SHIFT + press = undo it
            if (event == Encoder::Down && (ch.desc().flags & UsesPatterns)) {
                if (_held[KeyShift]) { patternCommand(Command::PatternUndo, _selected, 0); notice(NoticeUndone); }
                else {
                    patternCommand(Command::PatternFill, _selected, ch.editPattern);
                    notice((ch.desc().flags & EditsNotes) ? NoticeGenerated : NoticeFilled);
                }
                _genWrote = false;                      // GEN open underneath: this undo is no longer its own
                _genOriginal = true;
            } else if (event == Encoder::Left || event == Encoder::Right) {
                int slot = clampi(ch.editPattern + (event == Encoder::Right ? 1 : -1), 0, NumPatterns - 1);
                patternCommand(Command::PatternSetEdit, _selected, slot);
            }
            return;
        }
        if (_building && chainPanel()) {
            // building a chain: right = the last waveform once more, left = take it away
            if (event == Encoder::Right) { if (patternIsChain(_draft) && !chainRepeatLast(_draft)) notice(NoticeChainFull); }
            else if (event == Encoder::Left) chainRemoveLast(_draft);
            return;
        }
        if (genOpen() && heldTrack() < 0) { genEncoder(event); return; }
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
            _page[_selected] = 0;           // a new mode starts on its page 1 (the column stays)
        } else if (_midiPage) {
            // MIDI page: the selected setting of the selected channel
            editMidiField(ch, _midiField, delta * (_held[KeyShift] ? 10 : 1));
        } else if (heldTrack() >= 0) {
            // hold T1..T8 + turn: the channel strip's selected setting (GLIDE, POLAR, LEVEL)
            _s.channels[heldTrack()].editStrip(_stripField, delta, _held[KeyShift]);
        } else if (_heldStep >= 0 && (ch.desc().flags & EditsNotes)) {
            _stepTurned = true;          // hold + turn: the note's pitch (SHIFT: octaves)
            editStep(AcidEditPitch, delta * (_held[KeyShift] ? 12 : 1));
        } else if (_heldStep >= 0 && _stepField == StepFieldLevel) {
            _stepTurned = true;          // hold + F2 + turn: the level, no toggle on release
            ch.stepLevel[_heldStep] = uint8_t(clampi(ch.stepLevel[_heldStep] + delta * 5, 0, 100));
        } else if (_heldStep >= 0 && _stepField == StepFieldNote) {
            _stepTurned = true;          // hold + F4 + turn: the step's own note
            ch.editStepNote(_heldStep, delta);
        } else if (_heldStep >= 0) {
            _stepTurned = true;          // hold + turn alone: nothing yet (kept for more options)
        } else if ((ch.desc().flags & EditsNotes) && param() == AcRoot && ch.editRoot > 0) {
            // F1 is the root shown: the first is the parameter, the others are the pattern's
            patternCommand(Command::RootMove, _selected, delta * (_held[KeyShift] ? 12 : 1));
        } else {
            ch.editParam(param(), delta * (_held[KeyShift] ? 10 : 1));
        }
    }

    void updateLeds() {
        PanelLeds leds;
        UiSnapshot ui = uiState(_view);
        panelLeds(_view, _selected, leds, _s.running.load(std::memory_order_relaxed), _patternPage, _latched[_selected], &ui);
        // only indices 0..31 have LEDs (F1..F5 have none)
        for (int i = 0; i < NumLeds; ++i) _blm.setLed(i, leds.red[i] ? 0xff : 0, leds.green[i] ? 0xff : 0);
    }

    // What the screen depends on besides the channel itself, for these channels
    // (the selected parameter depends on the selected channel's engine).
    UiSnapshot uiState(const Channel *channels) const {
        UiSnapshot ui;
        ui.channel = _selected;
        ui.param = paramOf(channels[_selected]);
        for (int i = 0; i < NumChannels; ++i) ui.channelParams[i] = _page[i] * NumParams + _col[i];
        ui.heldStep = _heldStep;
        ui.stepField = _stepField;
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
        ui.patternPage = _patternPage;
        ui.latchHeld = _patternPage && _held[KeyF0];
        ui.tempoHeld = _held[KeyTempo];
        ui.stripField = _stripField;
        ui.genPage = genOpen();
        ui.genField = _genField;
        ui.chainBuild = _building;
        ui.chainDraft = _draft;
        ui.chainLength = _chainLength;
        ui.chainSmooth = _chainSmooth;
        ui.chainBipolar = _chainBipolar;
        ui.tempo = _s.tempo;
        ui.externalClock = _s.externalClockSeen && os::ticks() - _s.lastExternalClock <= os::time::ms(2000);
        return ui;
    }

    void draw() {
        float sources[NumSources];
        for (int i = 0; i < NumSources; ++i) sources[i] = _s.sources[i];
        _screen.draw(_canvas, _view[_selected], uiState(_view), _history[_selected], _historyPos, _s.clockForecast(), sources,
                     _view, &_history[0][0]);
        uint32_t rate = _s.engineRate;
        if (rate < 990) {
            // the engine falls behind: the outputs step (a module problem, never in the simulator)
            char text[24];
            stbsp_snprintf(text, sizeof(text), "ENGINE %lu/S", (unsigned long)rate);
            _canvas.setColor(Color::None);
            _canvas.fillRect(150, 0, 106, 9);
            _canvas.setColor(Color::Bright);
            _canvas.setFont(Font::Tiny);
            _canvas.drawText(152, 7, text);
        }
        _lcd.draw(_frameBufferData);
    }

    // A consistent copy of every channel for this frame: taken again if an
    // engine tick ran meanwhile (see SharedState::engineTicks). A copy takes a
    // few microseconds and a tick comes every millisecond, so a second try is rare.
    void copyChannels() {
        for (;;) {
            uint32_t before = _s.engineTicks.load();
            for (int i = 0; i < NumChannels; ++i) _view[i] = _s.channels[i];
            std::atomic_thread_fence(std::memory_order_seq_cst);
            if (_s.engineTicks.load() == before) return;
        }
    }

    SharedState &_s;
    ButtonLedMatrix &_blm;
    Encoder &_encoder;
    Lcd &_lcd;

    static constexpr int HistoryLen = ScopeHistoryLen;
    float _history[NumChannels][HistoryLen] = {};  // ring buffers, _historyPos = oldest
    Channel _view[NumChannels];                    // what this frame shows (copyChannels)
    int _historyPos = 0;
    Screen _screen;

    int _selected = 0;
    // each channel's selected parameter: its page (PAGE) and column (F1..F5),
    // kept while other channels are selected
    int _page[NumChannels] = {};
    int _col[NumChannels] = {};
    // PAGE taps in a row (each within PageClickMs of the last, same channel)
    static constexpr int PageClickMs = 500;     // a double click
    int _pageClicks = 0;
    int _pageClickChannel = 0;
    uint32_t _lastPageClick = 0;

    // The selected channel's parameter: its page (the last one the engine
    // has, if it has fewer) and column (the last one on that page, if fewer).
    int param() const { return paramOf(_s.channels[_selected]); }
    int paramOf(const Channel &ch) const {
        int page = std::min(_page[_selected], ch.pageCount() - 1);
        int onPage = std::max(1, std::min(NumParams, ch.paramCount() - page * NumParams));
        return page * NumParams + std::min(_col[_selected], onPage - 1);
    }
    void setParam(int p) {
        p = clampi(p, 0, MaxParams - 1);
        _page[_selected] = p / NumParams;
        _col[_selected] = p % NumParams;
    }
    void restoreSelection(const UiSnapshot &ui) {
        _selected = clampi(ui.channel, 0, NumChannels - 1);
        for (int i = 0; i < NumChannels; ++i) {
            int p = ui.channelParams[i] >= 0 ? ui.channelParams[i] : (i == _selected ? ui.param : 0);
            p = clampi(p, 0, MaxParams - 1);
            _page[i] = p / NumParams;
            _col[i] = p % NumParams;
        }
        _pageClicks = 0;
        _building = false;
        _genPage = false;
    }
    // 303: GEN (genButton). _genWrote: it changed the pattern since it was opened;
    // _genOriginal: the pattern is as it was before that (so the next change keeps it for undo)
    bool _genPage = false;
    int _genField = 0;
    bool _genWrote = false;
    bool _genOriginal = true;
    int _genSlot = 0;
    // CHAIN: the chain being built (chainButton), and PATT pressed but not yet a tap or a hold
    static constexpr int PattTapMs = 250;
    bool _building = false;
    StepPattern _draft = {};
    int _chainLength = ChainLengthChannel;
    bool _chainSmooth = false;
    bool _chainBipolar = false;
    bool _pattPending = false;
    uint32_t _pattSince = 0;
    int _heldStep = -1;
    int _stepField = StepFieldNone;  // what hold S + turn edits (F2 level, F4 note)
    bool _stepTurned = false;        // the encoder turned while the S button was held
    bool _encoderForTempo = false;   // the encoder was pushed while TEMPO was held (until it's released)
    int _stripField = StripGlide;    // the channel strip's selected setting (hold T + F1..F3)
    bool _encoderHeld = false;
    bool _midiPage = false;          // PAGE + T4
    int _midiField = 0;
    int _picker = PickNone;          // cross-mod pickers (Picker.h)
    int _pickerChannel = 0;
    int _pickerHover = 0;
    bool _shiftAlone = false;        // SHIFT pressed with no other key (yet)
    bool _pageAlone = false;         // PAGE pressed with nothing else (yet)
    bool _patternPage = false;       // PATT held
    int8_t _latched[NumChannels] = { -1, -1, -1, -1, -1, -1, -1, -1 };   // LATCH picks, per channel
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
    for (int i = 0; i < NumChannels; ++i) {
        s.channels[i] = snap.channels[i];
        s.parked[i] = PatternBank();
        sortPatterns(s.channels[i], s.parked[i]);
    }
    s.parkedVersion.fetch_add(1);
    s.rng.s = snap.rng ? snap.rng : Rng().s;    // xorshift never leaves 0
    s.tempo = snap.tempo;
    float ticksPerSecond = float(os::time::ms(1000));
    s.clockPeriod = uint32_t(std::lround(snap.clock.period * ticksPerSecond));
    s.lastClockTick = os::ticks() - uint32_t(std::lround(snap.clock.sinceLast * ticksPerSecond));
    engine.restoreClock();
    ui.restore(snap);
}

} // namespace modlab
