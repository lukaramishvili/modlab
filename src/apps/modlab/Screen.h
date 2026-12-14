#pragma once

// The ModLab screen, drawn from state alone: the selected channel, the UI
// selection, the scope history and the clock timing. No drivers, no OS, no
// clock reads, so the same pixels come out on the module, in the simulator
// and in the doc screenshot renderer (doc_screens.cpp).

#include "core/gfx/Canvas.h"
#include "core/utils/StringBuilder.h"

#include "Engines.h"
#include "MidiOut.h"
#include "MidiPage.h"
#include "Snapshot.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace modlab {

// button indices (see apps/sequencer/ui/MatrixMap.h and ARCHITECTURE.md §3)
static constexpr int KeyTrack0 = 16;
static constexpr int KeyF0 = 32;
static constexpr int KeyShift = 30;
static constexpr int KeyPage = 31;
static constexpr int KeyMidiPage = KeyTrack0 + 3;   // SHIFT + T4, "MIDI OUTPUT" on the panel
static constexpr int KeySave = KeyTrack0;           // SHIFT + T1, "PROJECT" on the panel: save to SD
static constexpr int NumLeds = 32;          // buttons 0..31 have an LED; F1..F5 (32..36) don't
inline int stepToKey(int step) { return step < 8 ? 8 + step : step - 8; }
inline int keyToStep(int key) { return key < 8 ? key + 8 : key - 8; }

// The LEDs, by button index, as a pure function of the state.
struct PanelLeds {
    bool red[NumLeds];
    bool green[NumLeds];
};

// T1..T8: red = that channel's gate, green = selected. S1..S16, for an engine
// with steps: red = current step, green = steps in the loop with a level above 0.
inline void panelLeds(const Channel *channels, int selected, PanelLeds &leds) {
    for (int i = 0; i < NumLeds; ++i) leds.red[i] = leds.green[i] = false;
    for (int i = 0; i < NumChannels; ++i) {
        leds.red[KeyTrack0 + i] = channels[i].gate;
        leds.green[KeyTrack0 + i] = i == selected;
    }
    const Channel &ch = channels[selected];
    bool steps = ch.desc().flags & HasSteps;
    int len = steps ? ch.stepCount() : 0;
    int current = steps ? ch.currentStep() : -1;
    for (int s = 0; s < MaxSteps; ++s) {
        bool active = s == current;
        bool inLoop = s < len;
        leds.red[stepToKey(s)] = active;
        leds.green[stepToKey(s)] = inLoop && !active && ch.stepLevel[s] > 0;
    }
}

static constexpr int ScreenW = 256;
static constexpr int ScreenH = 64;

class Screen {
public:
    // history: ScopeHistoryLen samples (volts) of the selected channel, a ring
    // whose oldest sample is at index historyStart (0 for a snapshot's history).
    // sources: NumSources volts the engines follow (CV inputs, channel outputs),
    // held where they are for the forecast; nullptr = 0 V.
    void draw(Canvas &c, const Channel &ch, const UiSnapshot &ui,
              const float *history, int historyStart, const ClockForecast &clock,
              const float *sources) {
        c.setBlendMode(BlendMode::Set);
        c.setColor(Color::None);
        c.fill();
        c.setFont(Font::Tiny);

        if (ui.midiPage) {
            drawMidiPage(c, ch, ui);
            return;
        }

        // header
        c.setColor(Color::Bright);
        c.fillRect(0, 0, ScreenW, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("CH%d  %s", ui.channel + 1, ch.desc().name);
        c.drawText(2, 7, title);
        // a storage notice for a moment, else GLIDE: shown while set, and while
        // a T button is held (to edit it)
        if (ui.notice) {
            c.drawText(100, 7, storageEventText(ui.notice));
        } else if (ch.glide != 0 || ui.heldTrack >= 0) {
            FixedStringBuilder<24> glide;
            if (ch.glide == 0) glide("GLIDE OFF");
            else glide("GLIDE %s %d%%", ch.glide < 0 ? "RISE" : "FALL", std::abs(ch.glide));
            c.drawText(100, 7, glide);
        }
        FixedStringBuilder<16> volts("%+.2fV", double(ch.cv));
        c.drawText(ScreenW - 2 - c.textWidth(volts), 7, volts);
        c.setBlendMode(BlendMode::Set);

        // scope / step view
        if (ui.heldStep >= 0 && (ch.desc().flags & HasSteps)) {
            for (int s = 0; s < ch.stepCount(); ++s) {
                int h = ch.stepLevel[s] * 28 / 100;
                c.setColor(s == ui.heldStep ? Color::Bright : Color::Medium);
                c.fillRect(4 + s * 15, 42 - h, 12, h);
            }
            FixedStringBuilder<24> info("STEP %d  %d%%", ui.heldStep + 1, ch.stepLevel[ui.heldStep]);
            c.setColor(Color::Bright);
            c.drawText(180, 20, info);
        } else {
            drawScope(c, ch, history, historyStart, clock, sources);
        }

        // parameter row aligned with F1..F5
        static constexpr int colW = 51;
        for (int i = 0; i < NumParams; ++i) {
            int x = i * colW;
            bool sel = i == ui.param;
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
    }

private:
    // ---- MIDI page (SHIFT + T4): one tile per setting, icon above title + value ----

    // 15 x 15 pixel icons: '#' = paint (MediumBright), 'o' = line (Bright),
    // '.' = black, ' ' = leave the background
    static void drawIcon(Canvas &c, int x, int y, const char *const *rows) {
        for (int j = 0; j < 15; ++j) {
            for (int i = 0; i < 15 && rows[j][i]; ++i) {
                char p = rows[j][i];
                if (p == ' ') continue;
                c.setColor(p == '#' ? Color::MediumBright : p == 'o' ? Color::Bright : Color::None);
                c.point(x + i, y + j);
            }
        }
    }

    // a jack: hollow circle in a painted rounded square; unplugged = a slash through it
    static void drawJack(Canvas &c, int x, int y, bool unplugged) {
        static const char *const jack[15] = {
            " ############# ", "###############", "#####ooooo#####", "####o.....o####",
            "###o.......o###", "##o.........o##", "##o.........o##", "##o.........o##",
            "##o.........o##", "##o.........o##", "###o.......o###", "####o.....o####",
            "#####ooooo#####", "###############", " ############# ",
        };
        drawIcon(c, x, y, jack);
        if (unplugged) {
            c.setColor(Color::None);
            c.line(x + 2, y + 14, x + 14, y + 2);
            c.setColor(Color::Bright);
            c.line(x + 1, y + 13, x + 13, y + 1);
        }
    }

    static void drawNoteIcon(Canvas &c, int x, int y) {
        static const char *const note[15] = {
            "       oo      ", "       ooo     ", "       o ooo   ", "       o   oo  ",
            "       o    o  ", "       o    o  ", "       o   o   ", "       o       ",
            "       o       ", "       o       ", "   ooooo       ", "  oooooo       ",
            "  ooooo        ", "   ooo         ", "               ",
        };
        drawIcon(c, x, y, note);
    }

    // a knob: dark disc, bright rim, pointer from -135 deg (0) to +135 deg (1)
    static void drawKnob(Canvas &c, int x, int y, float v) {
        for (int j = 0; j < 15; ++j) {
            for (int i = 0; i < 15; ++i) {
                float d = std::sqrt(float((i - 7) * (i - 7) + (j - 7) * (j - 7)));
                if (d > 7.3f) continue;
                c.setColor(d > 6.3f ? Color::MediumBright : Color::MediumLow);
                c.point(x + i, y + j);
            }
        }
        float a = (-135.f + 270.f * clampf(v, 0.f, 1.f)) * 3.14159265f / 180.f;
        c.setColor(Color::Bright);
        for (float r = 0.f; r <= 5.5f; r += 0.5f) {
            c.point(x + 7 + int(std::lround(std::sin(a) * r)), y + 7 - int(std::lround(std::cos(a) * r)));
        }
    }

    // MIDI's 5-pin DIN socket: a ring, five pins on the upper arc, the key notch below
    static void drawDinIcon(Canvas &c, int x, int y) {
        for (int j = 0; j < 15; ++j) {
            for (int i = 0; i < 15; ++i) {
                float d = std::sqrt(float((i - 7) * (i - 7) + (j - 7) * (j - 7)));
                if (d > 7.3f) continue;
                c.setColor(d > 5.8f ? Color::MediumBright : Color::None);
                c.point(x + i, y + j);
            }
        }
        static const int pins[5][2] = { { 3, 7 }, { 4, 4 }, { 7, 3 }, { 10, 4 }, { 11, 7 } };
        c.setColor(Color::Bright);
        for (const auto &p : pins) c.point(x + p[0], y + p[1]);
        c.fillRect(x + 6, y + 12, 3, 2);
    }

    // velocity: five rising bars, lit up to the velocity
    static void drawVelocityIcon(Canvas &c, int x, int y, int velocity) {
        for (int b = 0; b < 5; ++b) {
            int h = 3 + b * 3;
            bool lit = velocity * 5 > b * 127;
            c.setColor(lit ? Color::Bright : Color::MediumLow);
            c.fillRect(x + b * 3, y + 15 - h, 2, h);
        }
    }

    static void roundFill(Canvas &c, int x, int y, int w, int h) {
        c.fillRect(x + 2, y, w - 4, 1);
        c.fillRect(x + 1, y + 1, w - 2, 1);
        c.fillRect(x, y + 2, w, h - 4);
        c.fillRect(x + 1, y + h - 2, w - 2, 1);
        c.fillRect(x + 2, y + h - 1, w - 4, 1);
    }

    void drawMidiPage(Canvas &c, const Channel &ch, const UiSnapshot &ui) {
        bool engineOff = ch.type == EngineType::Off;
        bool notes = ch.midiMode == MidiMode::Note && midiCanNote(ch);
        bool sending = !engineOff && ch.midiMode != MidiMode::Off;
        int field = clampi(ui.midiField, 0, MidiFieldCount - 1);

        // header: page and channel on the left, what the selected setting means on the right
        c.setColor(Color::Bright);
        c.fillRect(0, 0, ScreenW, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("MIDI OUT  CH%d %s", ui.channel + 1, ch.desc().name);
        c.drawText(2, 7, title);
        char ccName[32];
        midiCcName(ch.midiCc, ccName, sizeof(ccName));
        FixedStringBuilder<48> info;
        if (ui.notice) info("%s", storageEventText(ui.notice));
        else if (engineOff) info("CHANNEL IS OFF");
        else if (field == MfMode) {
            if (ch.midiMode == MidiMode::Off) info("SENDS NOTHING");
            else if (notes) info("A NOTE PER FIRED STEP");
            else info("CV -5..+5V = 0..127");
        } else if (field == MfChannel) info("MIDI CHANNEL %d", ch.midiChannel + 1);
        else if (field == MfCc) info("CC %d %s", ch.midiCc, ccName);
        else info("NOTE VELOCITY %d", ch.midiVelocity);
        c.drawText(ScreenW - 2 - c.textWidth(info), 7, info);
        c.setBlendMode(BlendMode::Set);

        // tiles, one per F button
        static constexpr int colW = 51;
        static const char *const names[NumParams] = { "MODE", "CHAN", "CC", "VEL", "OUT" };
        for (int i = 0; i < NumParams; ++i) {
            int x = i * colW;
            bool sel = i == field;
            bool active = i < MidiFieldCount ? !engineOff && midiFieldActive(ch, i) : sending;
            if (sel) {
                c.setColor(Color::Low);
                roundFill(c, x + 1, 12, colW - 2, 52);
            }
            int ix = x + (colW - 15) / 2, iy = 16;
            char value[16] = "-";
            if (active) {
                switch (i) {
                case MfMode:
                    if (ch.midiMode == MidiMode::Off) drawJack(c, ix, iy, true);
                    else if (notes) drawNoteIcon(c, ix, iy);
                    else drawKnob(c, ix, iy, voltsToCc(ch.cv) / 127.f);
                    break;
                case MfChannel: drawDinIcon(c, ix, iy); break;
                case MfCc: drawKnob(c, ix, iy, voltsToCc(ch.cv) / 127.f); break;
                case MfVelocity: drawVelocityIcon(c, ix, iy, ch.midiVelocity); break;
                default: break;
                }
                if (i < MidiFieldCount) {
                    formatMidiField(ch, i, value, sizeof(value));
                } else if (notes) {
                    // the note it plays now; lit while the gate is high
                    midiNoteName(voltsToNote(ch.rawCv), value, sizeof(value));
                    c.setFont(Font::Small);
                    c.setColor(ch.gate ? Color::Bright : Color::Medium);
                    c.drawTextCentered(x, iy + 3, colW - 1, 10, value);
                    c.setFont(Font::Tiny);
                    std::snprintf(value, sizeof(value), "%s", ch.gate ? "ON" : "");
                } else {
                    // CC meter: the value being sent, 0..127
                    int v = voltsToCc(ch.cv);
                    c.setColor(Color::MediumLow);
                    c.drawRect(x + 9, iy + 4, colW - 19, 7);
                    c.setColor(Color::Bright);
                    c.fillRect(x + 10, iy + 5, (colW - 21) * v / 127, 5);
                    std::snprintf(value, sizeof(value), "%d", v);
                }
            } else if (i == MfMode) {
                drawJack(c, ix, iy, true);
                std::snprintf(value, sizeof(value), "%s", engineOff ? "-" : "OFF");
            }
            c.setColor(sel ? Color::Bright : (active ? Color::MediumBright : Color::Medium));
            c.drawTextCentered(x, 37, colW - 1, 8, names[i]);
            c.setColor(active || i == MfMode ? Color::Bright : Color::Medium);
            c.drawTextCentered(x, 47, colW - 1, 8, value);
        }
    }

    static constexpr int ScopeW = ScreenW;
    static constexpr int ScopeTop = 11;
    static constexpr int ScopeH = 34;
    static constexpr int ScopeMid = 28;
    static constexpr int NowX = ScopeW / 2;
    static constexpr int NowStripeHalf = 6;       // stripe = 6 px, the now line, 6 px
    static_assert(NowX + 1 == ScopeHistoryLen, "the history spans x = 0 to now");

    // Past on the left, now in the middle, the forecast on the right.
    void drawScope(Canvas &c, const Channel &ch, const float *history, int historyStart, const ClockForecast &clock,
                   const float *sources) {
        // past: oldest at x = 0, the newest sample (now) at x = NowX
        for (int x = 0; x <= NowX; ++x) {
            _scope[x] = history[(historyStart + x) % ScopeHistoryLen];
        }

        // future: one column per UI frame ahead
        forecast(ch, clock, UiIntervalMs * 0.001f, &_scope[NowX + 1], ScopeW - NowX - 1, sources);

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

    float _scope[ScopeW] = {};                     // the trace being drawn
};

} // namespace modlab
