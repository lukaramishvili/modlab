#pragma once

// The ModLab screen, drawn from state alone: the selected channel, the UI
// selection, the scope history and the clock timing. No drivers, no OS, no
// clock reads, so the same pixels come out on the module, in the simulator
// and in the doc screenshot renderer (doc_screens.cpp).

#include "core/gfx/Canvas.h"
#include "core/utils/StringBuilder.h"

#include "Engines.h"
#include "Snapshot.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace modlab {

static constexpr int ScreenW = 256;
static constexpr int ScreenH = 64;

class Screen {
public:
    // history: ScopeHistoryLen samples (volts) of the selected channel, a ring
    // whose oldest sample is at index historyStart (0 for a snapshot's history).
    void draw(Canvas &c, const Channel &ch, const UiSnapshot &ui,
              const float *history, int historyStart, const ClockForecast &clock) {
        c.setBlendMode(BlendMode::Set);
        c.setColor(Color::None);
        c.fill();
        c.setFont(Font::Tiny);

        // header
        c.setColor(Color::Bright);
        c.fillRect(0, 0, ScreenW, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("CH%d  %s", ui.channel + 1, ch.desc().name);
        c.drawText(2, 7, title);
        // GLIDE: shown while set, and while a T button is held (to edit it)
        if (ch.glide != 0 || ui.heldTrack >= 0) {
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
            drawScope(c, ch, history, historyStart, clock);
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
    static constexpr int ScopeW = ScreenW;
    static constexpr int ScopeTop = 11;
    static constexpr int ScopeH = 34;
    static constexpr int ScopeMid = 28;
    static constexpr int NowX = ScopeW / 2;
    static constexpr int NowStripeHalf = 6;       // stripe = 6 px, the now line, 6 px
    static_assert(NowX + 1 == ScopeHistoryLen, "the history spans x = 0 to now");

    // Past on the left, now in the middle, the forecast on the right.
    void drawScope(Canvas &c, const Channel &ch, const float *history, int historyStart, const ClockForecast &clock) {
        // past: oldest at x = 0, the newest sample (now) at x = NowX
        for (int x = 0; x <= NowX; ++x) {
            _scope[x] = history[(historyStart + x) % ScopeHistoryLen];
        }

        // future: one column per UI frame ahead
        forecast(ch, clock, UiIntervalMs * 0.001f, &_scope[NowX + 1], ScopeW - NowX - 1);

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
