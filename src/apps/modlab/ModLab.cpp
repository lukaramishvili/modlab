// ModLab: minimal custom firmware for the PER|FORMER hardware.
//
// Controls
//   T1..T8            select output channel (CV n + Gate n)
//   F1..F5            select parameter
//   Encoder turn      edit selected parameter (hold SHIFT for x10)
//   Encoder press+turn  change engine type of selected channel (OFF / LFO / TURING)
//   Hold S1..S16 + turn encoder   per-step level (Turing channels)
//   Clock in          advances Turing channels (internal 8 Hz if no clock for 2 s)
//   Reset in          resets all channels

#include "drivers/ButtonLedMatrix.h"
#include "drivers/Dac.h"
#include "drivers/Dio.h"
#include "drivers/Encoder.h"
#include "drivers/GateOutput.h"
#include "drivers/Lcd.h"
#include "drivers/ShiftRegister.h"
#include "drivers/System.h"
#include "drivers/Console.h"
#include "drivers/HighResolutionTimer.h"

#include "os/os.h"

#include "core/gfx/FrameBuffer.h"
#include "core/gfx/Canvas.h"
#include "core/utils/StringBuilder.h"

#include "../hwconfig/HardwareConfig.h"
#include "model/Settings.h"   // reuse the sequencer's calibration stored in flash

#include "Engines.h"

using namespace modlab;

extern "C" {
__attribute__ ((section(".version")))
struct {
    uint32_t magic = 0xfadebabe;
    char name[24] = "ModLab";
    uint8_t major = 0;
    uint8_t minor = 1;
    uint16_t revision = 0;
} version_tag;
} // extern "C"

static ShiftRegister shiftRegister;
static ButtonLedMatrix blm(shiftRegister, HardwareConfig::invertLeds());
static Encoder encoder(HardwareConfig::reverseEncoder());
static Lcd lcd;
static Dac dac;
static Dio dio;
static GateOutput gateOutput(shiftRegister);
static Settings settings;

// button indices (see apps/sequencer/ui/MatrixMap.h)
static constexpr int KeyTrack0 = 16;
static constexpr int KeyF0 = 32;
static constexpr int KeyShift = 30;
static int stepToKey(int step) { return step < 8 ? 8 + step : step - 8; }
static int keyToStep(int key) { return key < 8 ? key + 8 : key - 8; }

// shared state between UI task and engine task
static Channel channels[NumChannels];
static Rng rng;
static volatile uint32_t clockPulses = 0;
static volatile uint32_t resetPulses = 0;
static volatile uint32_t lastExternalClock = 0;

// ---------------------------------------------------------------------------
// Engine: runs every 1 ms
// ---------------------------------------------------------------------------

class EngineTask {
public:
    void update() {
        uint32_t now = os::ticks();

        // external clock, or internal 8 Hz (120 BPM 16ths) fallback
        uint32_t pulses = clockPulses;
        int clocks = int(pulses - _seenPulses);
        _seenPulses = pulses;
        if (now - lastExternalClock > os::time::ms(2000)) {
            if (now - _lastInternal >= os::time::ms(125)) {
                _lastInternal = now;
                clocks += 1;
            }
        }

        uint32_t resets = resetPulses;
        if (resets != _seenResets) {
            _seenResets = resets;
            for (auto &ch : channels) ch.reset();
        }

        for (int i = 0; i < NumChannels; ++i) {
            auto &ch = channels[i];
            ch.tick(0.001f, clocks, rng);
            dac.setValue(i, settings.calibration().cvOutput(i).voltsToValue(ch.cv));
            gateOutput.setGate(i, ch.gate);
        }
        dac.write();
        gateOutput.update();
    }

private:
    uint32_t _seenPulses = 0;
    uint32_t _seenResets = 0;
    uint32_t _lastInternal = 0;
};

// ---------------------------------------------------------------------------
// UI: buttons, encoder, LEDs, display
// ---------------------------------------------------------------------------

class UiTask {
public:
    UiTask() : _frameBuffer(256, 64, _frameBufferData), _canvas(_frameBuffer, _brightness) {}

    void update() {
        ButtonLedMatrix::Event bev;
        while (blm.nextEvent(bev)) buttonEvent(bev);

        Encoder::Event eev;
        while (encoder.nextEvent(eev)) encoderEvent(eev);

        // scope history, sampled at UI rate
        _scope[_scopePos] = channels[_selected].cv;
        _scopePos = (_scopePos + 1) % ScopeLen;

        updateLeds();
        draw();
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
            for (auto &v : _scope) v = 0.f;
        } else if (key >= KeyF0 && key < KeyF0 + NumParams) {
            _param = key - KeyF0;
        } else if (key < 16) {
            _heldStep = keyToStep(key);
        }
    }

    void encoderEvent(Encoder::Event event) {
        auto &ch = channels[_selected];
        if (event == Encoder::Down) { _encoderHeld = true; return; }
        if (event == Encoder::Up)   { _encoderHeld = false; return; }

        int delta = event == Encoder::Right ? 1 : -1;
        if (_encoderHeld) {
            int t = clampi(int(ch.type) + delta, 0, int(EngineType::Last) - 1);
            if (t != int(ch.type)) ch.setType(EngineType(t), rng);
        } else if (_heldStep >= 0) {
            ch.stepLevel[_heldStep] = uint8_t(clampi(ch.stepLevel[_heldStep] + delta * 5, 0, 100));
        } else {
            ch.editParam(_param, delta * (_held[KeyShift] ? 10 : 1));
        }
    }

    void updateLeds() {
        for (int i = 0; i < NumChannels; ++i) {
            bool sel = i == _selected;
            blm.setLed(KeyTrack0 + i, channels[i].gate ? 0xff : 0, sel ? 0xff : 0);
        }
        // note: F1..F5 have no LEDs (only 32 LEDs: steps + tracks); selection is shown on screen
        const auto &ch = channels[_selected];
        bool tm = ch.type == EngineType::Turing;
        int len = tm ? ch.params[TmLength] : 0;
        for (int s = 0; s < MaxSteps; ++s) {
            bool active = tm && s == ch.step;
            bool inLoop = s < len;
            blm.setLed(stepToKey(s), active ? 0xff : 0, (inLoop && !active && ch.stepLevel[s] > 0) ? 0xff : 0);
        }
    }

    void draw() {
        auto &c = _canvas;
        const auto &ch = channels[_selected];

        c.setBlendMode(BlendMode::Set);
        c.setColor(Color::None);
        c.fill();
        c.setFont(Font::Tiny);

        // header
        c.setColor(Color::Bright);
        c.fillRect(0, 0, 256, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("CH%d  %s", _selected + 1, engineName(ch.type));
        c.drawText(2, 7, title);
        FixedStringBuilder<16> volts("%+.2fV", double(ch.cv));
        c.drawText(256 - 2 - c.textWidth(volts), 7, volts);
        c.setBlendMode(BlendMode::Set);

        // scope / step view
        if (_heldStep >= 0 && ch.type == EngineType::Turing) {
            for (int s = 0; s < ch.params[TmLength]; ++s) {
                int h = ch.stepLevel[s] * 28 / 100;
                c.setColor(s == _heldStep ? Color::Bright : Color::Medium);
                c.fillRect(4 + s * 15, 42 - h, 12, h);
            }
            FixedStringBuilder<24> info("STEP %d  %d%%", _heldStep + 1, ch.stepLevel[_heldStep]);
            c.setColor(Color::Bright);
            c.drawText(180, 20, info);
        } else {
            c.setColor(Color::Low);
            c.hline(0, 28, 256);
            c.setColor(Color::Bright);
            for (int x = 0; x < ScopeLen; ++x) {
                float v = _scope[(_scopePos + x) % ScopeLen];
                int y = 28 - int(v * 2.8f);  // +-5V -> +-14 px
                c.point(x, y);
            }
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
            const auto &info = paramInfo(ch.type, i);
            char value[16];
            formatParam(ch.type, i, ch.params[i], value, sizeof(value));
            c.drawTextCentered(x, 47, colW - 1, 8, info.name);
            c.setColor(Color::Bright);
            c.drawTextCentered(x, 55, colW - 1, 8, value);
            c.setBlendMode(BlendMode::Set);
        }

        lcd.draw(_frameBufferData);
    }

    static constexpr int ScopeLen = 256;
    float _scope[ScopeLen] = {};
    int _scopePos = 0;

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

static EngineTask engine;
static UiTask ui;

static os::PeriodicTask<1024> driverTask("driver", 3, os::time::ms(1), [] () {
    shiftRegister.process();
    blm.process();
    encoder.process();
});

static os::PeriodicTask<2048> engineTask("engine", 2, os::time::ms(1), [] () {
    engine.update();
});

static os::PeriodicTask<4096> uiTask("ui", 1, os::time::ms(20), [] () {
    ui.update();
});

int main(void) {
    System::init();
    Console::init();
    HighResolutionTimer::init();

    shiftRegister.init();
    blm.init();
    encoder.init();
    lcd.init();
    dac.init();
    dio.init();
    gateOutput.init();

    settings.readFromFlash();   // falls back to default calibration if none stored

    dio.clockInput.setHandler([] (bool high) {
        if (high) {
            clockPulses = clockPulses + 1;
            lastExternalClock = os::ticks();
        }
    });
    dio.resetInput.setHandler([] (bool high) {
        if (high) resetPulses = resetPulses + 1;
    });

    // default patch: CH1 LFO, CH2 Turing machine
    channels[0].setType(EngineType::Lfo, rng);
    channels[1].setType(EngineType::Turing, rng);

    os::startScheduler();
}
