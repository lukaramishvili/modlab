#pragma once

// The whole front panel as an image, for doc screenshots (doc_screens.cpp):
// the simulator's panel artwork, the screen (Screen.h), the LEDs (panelLeds),
// pressed buttons, the encoder, and the doc-only marks of PanelMarks (hands
// and cables). Positions come from the simulator's layout table
// (sim/frontend/Frontpanel.h, in mm). Desktop only: uses the heap and stb.

#include "Screen.h"
#include "Snapshot.h"

#include "sim/frontend/Frontpanel.h"

#include "stb_image.h"                          // nanovg's copy (src/platform/sim/libs/nanovg/src)
#include "libs/stb/stb_image_write.h"

#include <cmath>
#include <vector>

namespace modlab {

class ModulePanel {
public:
    // Scale chosen so the 82 mm wide screen is exactly 2 x 256 pixels.
    static constexpr int LcdScale = 2;
    static constexpr double PxPerMm = ScreenW * LcdScale / 82.0;

    struct Rgb { float r, g, b; };

    ModulePanel() :
        _w(int(std::ceil(sim::Frontpanel::width * PxPerMm))),
        _h(int(std::ceil(sim::Frontpanel::height * PxPerMm))) {}

    int width() const { return _w; }
    int height() const { return _h; }

    // The panel print (white on black), as coverage, scaled to this size once.
    bool loadArtwork(const char *path) {
        int w, h, n;
        unsigned char *data = stbi_load(path, &w, &h, &n, 4);
        if (!data) return false;
        _print.assign(size_t(_w) * _h, 0.f);
        // box filter: 4 x 4 samples per output pixel
        double sx = double(w) / _w, sy = double(h) / _h;
        for (int y = 0; y < _h; ++y) {
            for (int x = 0; x < _w; ++x) {
                float sum = 0.f;
                for (int j = 0; j < 4; ++j) {
                    for (int i = 0; i < 4; ++i) {
                        int px = std::min(w - 1, int((x + (i + 0.5) / 4.0) * sx));
                        int py = std::min(h - 1, int((y + (j + 0.5) / 4.0) * sy));
                        const unsigned char *p = &data[(size_t(py) * w + px) * 4];
                        sum += (p[0] + p[1] + p[2]) / (3.f * 255.f) * (p[3] / 255.f);   // white print on black
                    }
                }
                _print[size_t(y) * _w + x] = sum / 16.f;
            }
        }
        stbi_image_free(data);
        return true;
    }

    // The module in this state, as an RGB PNG. screen = 256 x 64 levels 0..15.
    std::vector<uint8_t> renderPng(const ModuleSnapshot &snap, const uint8_t *screen) {
        _px.assign(size_t(_w) * _h * 3, 0.f);
        for (size_t i = 0; i < _print.size(); ++i) {
            Rgb c = mix(PanelColor, PrintColor, _print[i]);
            _px[i * 3] = c.r; _px[i * 3 + 1] = c.g; _px[i * 3 + 2] = c.b;
        }

        const UiSnapshot &ui = snap.ui;
        const PanelMarks &marks = snap.panel;
        PanelLeds leds;
        panelLeds(snap.channels, ui.channel, leds, !ui.paused, ui.patternPage, -1, &ui);

        // buttons held in the UI state are drawn pressed, plus the doc's own presses
        bool pressed[NumButtons];
        for (int i = 0; i < NumButtons; ++i) pressed[i] = marks.pressed[i];
        if (ui.heldStep >= 0) pressed[stepToKey(ui.heldStep)] = true;
        if (ui.heldTrack >= 0) pressed[KeyTrack0 + ui.heldTrack] = true;
        if (ui.shiftHeld) pressed[KeyShift] = true;
        if (ui.tempoHeld) pressed[KeyTempo] = true;
        bool encoderPressed = ui.encoderHeld || marks.encoderPressed;

        using sim::Frontpanel::Widget;
        using sim::Frontpanel::Signal;
        for (const auto &info : sim::Frontpanel::infos) {
            double x = info.x * PxPerMm, y = info.y * PxPerMm;
            double rx = info.w * 0.5 * PxPerMm, ry = info.h * 0.5 * PxPerMm;
            switch (info.widget) {
            case Widget::Lcd:     drawLcd(x, y, screen); break;
            case Widget::Jack:    drawJack(x, y, rx); break;
            case Widget::Led:     if (info.index < NumLeds) drawLed(x, y, rx, leds.red[info.index], leds.green[info.index]); break;
            case Widget::CButton: drawRoundButton(x, y, rx, info.index < NumButtons && pressed[info.index]); break;
            case Widget::RButton: drawRectButton(x, y, rx, ry, info.index < NumButtons && pressed[info.index]); break;
            case Widget::Encoder: drawEncoder(x, y, rx, encoderPressed, marks.turn); break;
            }
        }

        // cables on top of everything
        for (const auto &info : sim::Frontpanel::infos) {
            if (info.widget != Widget::Jack) continue;
            int jack = jackIndex(info.signal, info.index);
            if (jack >= 0 && marks.cable[jack]) {
                drawPlug(info.x * PxPerMm, info.y * PxPerMm, info.w * 0.5 * PxPerMm, marks.cable[jack] - 1);
            }
        }

        std::vector<uint8_t> rgb(_px.size());
        for (size_t i = 0; i < _px.size(); ++i) {
            rgb[i] = uint8_t(std::lround(std::min(1.f, std::max(0.f, _px[i])) * 255.f));
        }
        std::vector<uint8_t> png;
        stbi_write_png_to_func([] (void *context, void *data, int size) {
            auto &out = *static_cast<std::vector<uint8_t> *>(context);
            out.insert(out.end(), static_cast<uint8_t *>(data), static_cast<uint8_t *>(data) + size);
        }, &png, _w, _h, 3, rgb.data(), _w * 3);
        return png;
    }

private:
    static constexpr Rgb PanelColor  = { 0.055f, 0.055f, 0.06f };
    static constexpr Rgb PrintColor  = { 0.93f, 0.93f, 0.93f };
    static constexpr Rgb Accent      = { 0.25f, 0.75f, 1.0f };   // hands: pressed buttons, the encoder arrow

    static Rgb mix(Rgb a, Rgb b, float t) { return { a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t }; }
    static Rgb scale(Rgb a, float k) { return { a.r * k, a.g * k, a.b * k }; }

    // Index into jackNames for a layout entry, or -1.
    static int jackIndex(sim::Frontpanel::Signal signal, int index) {
        using sim::Frontpanel::Signal;
        switch (signal) {
        case Signal::MidiInput:     return 0;
        case Signal::MidiOutput:    return 1;
        case Signal::DigitalInput:  return 2 + index;       // CLK IN, RST IN
        case Signal::DigitalOutput: return 4 + index;       // CLK OUT, RST OUT
        case Signal::CvInput:       return 6 + index;
        case Signal::GateOutput:    return 10 + index;
        case Signal::CvOutput:      return 18 + index;
        default:                    return -1;
        }
    }

    void blend(int x, int y, Rgb c, float a) {
        if (x < 0 || y < 0 || x >= _w || y >= _h || a <= 0.f) return;
        float *p = &_px[(size_t(y) * _w + x) * 3];
        p[0] += (c.r - p[0]) * a;
        p[1] += (c.g - p[1]) * a;
        p[2] += (c.b - p[2]) * a;
    }

    // Fills a shape with 4 x 4 supersampled coverage. inside(dx, dy) is
    // relative to (cx, cy); r bounds the shape.
    template<typename Inside>
    void fill(double cx, double cy, double r, Rgb c, float alpha, Inside inside) {
        int x0 = int(std::floor(cx - r)) - 1, x1 = int(std::ceil(cx + r)) + 1;
        int y0 = int(std::floor(cy - r)) - 1, y1 = int(std::ceil(cy + r)) + 1;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int n = 0;
                for (int j = 0; j < 4; ++j) {
                    for (int i = 0; i < 4; ++i) {
                        if (inside(x + (i + 0.5) / 4.0 - cx, y + (j + 0.5) / 4.0 - cy)) ++n;
                    }
                }
                if (n) blend(x, y, c, alpha * n / 16.f);
            }
        }
    }

    void disc(double cx, double cy, double r, Rgb c, float alpha = 1.f) {
        fill(cx, cy, r, c, alpha, [r] (double dx, double dy) { return dx * dx + dy * dy <= r * r; });
    }

    void ring(double cx, double cy, double r0, double r1, Rgb c, float alpha = 1.f) {
        fill(cx, cy, r1, c, alpha, [r0, r1] (double dx, double dy) {
            double d = dx * dx + dy * dy;
            return d >= r0 * r0 && d <= r1 * r1;
        });
    }

    void roundRect(double cx, double cy, double rx, double ry, double radius, Rgb c, float alpha = 1.f) {
        fill(cx, cy, std::max(rx, ry), c, alpha, [rx, ry, radius] (double dx, double dy) {
            double qx = std::fabs(dx) - (rx - radius), qy = std::fabs(dy) - (ry - radius);
            if (qx <= 0.0 || qy <= 0.0) return std::fabs(dx) <= rx && std::fabs(dy) <= ry;
            return qx * qx + qy * qy <= radius * radius;
        });
    }

    // Soft glow: alpha falls off linearly from r0 to r1.
    void glow(double cx, double cy, double r0, double r1, Rgb c, float alpha) {
        int x0 = int(cx - r1) - 1, x1 = int(cx + r1) + 1, y0 = int(cy - r1) - 1, y1 = int(cy + r1) + 1;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                double dx = x + 0.5 - cx, dy = y + 0.5 - cy;
                double d = std::sqrt(dx * dx + dy * dy);
                if (d < r1) blend(x, y, c, alpha * float(d <= r0 ? 1.0 : (r1 - d) / (r1 - r0)));
            }
        }
    }

    void drawLcd(double x, double y, const uint8_t *screen) {
        int ox = int(std::lround(x)), oy = int(std::lround(y));
        int w = ScreenW * LcdScale, h = ScreenH * LcdScale;
        int bezel = int(std::lround(1.2 * PxPerMm));
        for (int py = oy - bezel; py < oy + h + bezel; ++py) {
            for (int px = ox - bezel; px < ox + w + bezel; ++px) blend(px, py, { 0.015f, 0.015f, 0.02f }, 1.f);
        }
        for (int py = 0; py < h; ++py) {
            for (int px = 0; px < w; ++px) {
                float v = std::min(15, int(screen[(py / LcdScale) * ScreenW + px / LcdScale])) / 15.f;
                blend(ox + px, oy + py, { 0.94f * v, 0.96f * v, 1.f * v }, 1.f);
            }
        }
    }

    void drawJack(double x, double y, double r) {
        // hex nut, then the socket
        fill(x, y, r * 1.2, { 0.42f, 0.43f, 0.45f }, 1.f, [r] (double dx, double dy) {
            double ax = std::fabs(dx), ay = std::fabs(dy), R = r * 1.08;
            return ay <= R * 0.866 && ax * 0.866 + ay * 0.5 <= R * 0.866;
        });
        disc(x, y, r * 0.78, { 0.62f, 0.63f, 0.65f });
        disc(x, y, r * 0.52, { 0.02f, 0.02f, 0.02f });
    }

    void drawLed(double x, double y, double r, bool red, bool green) {
        Rgb lit = red && green ? Rgb{ 1.f, 0.78f, 0.15f } : red ? Rgb{ 1.f, 0.16f, 0.1f } : Rgb{ 0.2f, 1.f, 0.3f };
        disc(x, y, r, { 0.2f, 0.2f, 0.21f });
        if (red || green) {
            glow(x, y, r * 0.8, r * 2.4, lit, 0.35f);
            disc(x, y, r * 0.82, lit);
            disc(x - r * 0.25, y - r * 0.25, r * 0.3, mix(lit, { 1.f, 1.f, 1.f }, 0.6f), 0.8f);
        } else {
            disc(x, y, r * 0.82, { 0.12f, 0.1f, 0.1f });
        }
    }

    void drawRoundButton(double x, double y, double r, bool down) {
        if (down) ring(x, y, r * 0.98, r * 1.2, Accent);   // tight: the labels sit close on the left
        disc(x, y, r, { 0.16f, 0.16f, 0.17f });
        disc(x, y, r * 0.86, down ? Rgb{ 0.72f, 0.74f, 0.76f } : Rgb{ 0.34f, 0.34f, 0.36f });
    }

    void drawRectButton(double x, double y, double rx, double ry, bool down) {
        double m = 0.6 * PxPerMm;
        if (down) roundRect(x, y, rx + 2 * m, ry + 2 * m, 1.5 * PxPerMm, Accent);
        roundRect(x, y, rx + (down ? m : 0), ry + (down ? m : 0), 1.0 * PxPerMm, down ? Accent : PanelColor);
        roundRect(x, y, rx, ry, 0.9 * PxPerMm, { 0.16f, 0.16f, 0.17f });
        roundRect(x, y, rx * 0.9, ry * 0.8, 0.7 * PxPerMm, down ? Rgb{ 0.72f, 0.74f, 0.76f } : Rgb{ 0.34f, 0.34f, 0.36f });
    }

    void drawEncoder(double x, double y, double r, bool down, int turn) {
        if (down) ring(x, y, r * 1.08, r * 1.24, Accent);
        disc(x, y, r, { 0.1f, 0.1f, 0.11f });
        ring(x, y, r * 0.86, r, { 0.24f, 0.24f, 0.26f });
        disc(x, y, r * 0.86, down ? Rgb{ 0.3f, 0.3f, 0.32f } : Rgb{ 0.18f, 0.18f, 0.19f });
        // pointer line, straight up
        fill(x, y, r, { 0.85f, 0.85f, 0.85f }, 1.f, [r] (double dx, double dy) {
            return std::fabs(dx) <= r * 0.06 && dy <= -r * 0.25 && dy >= -r * 0.8;
        });
        if (turn) drawTurnArrow(x, y, r * 2.05, turn);
    }

    // An arc over the encoder from -55 to +55 degrees (0 = up) with an arrowhead
    // at the end it turns towards. Only + - * / and sqrt (exact in IEEE), no
    // trig calls: those can differ in the last bit between macOS and glibc,
    // which would change pixels and fail the CI check.
    void drawTurnArrow(double x, double y, double radius, int turn) {
        const double cosHalf = 0.573576436351046, sinHalf = 0.819152044288992;   // 55 degrees
        const double thick = 0.45 * PxPerMm;
        fill(x, y, radius + thick, Accent, 1.f, [radius, thick, cosHalf] (double dx, double dy) {
            double d = std::sqrt(dx * dx + dy * dy);
            return std::fabs(d - radius) <= thick && -dy >= d * cosHalf;   // within 55 degrees of up
        });
        double sinA = turn * sinHalf, cosA = cosHalf;                     // arrow tip at +-55 degrees
        double tx = x + radius * sinA, ty = y - radius * cosA;
        double fx = cosA * turn, fy = sinA * turn;                         // tangent, in the turn direction
        double nx = sinA, ny = -cosA;                                      // outward normal
        double len = 2.2 * PxPerMm, wid = 1.4 * PxPerMm;
        fill(tx, ty, len + wid, Accent, 1.f, [fx, fy, nx, ny, len, wid] (double dx, double dy) {
            double u = dx * fx + dy * fy;           // along the tangent: 0 at the base, len at the point
            double v = dx * nx + dy * ny;
            return u >= 0.0 && u <= len && std::fabs(v) <= wid * (1.0 - u / len);
        });
    }

    // A patch cable's plug: a coloured cap over the jack.
    void drawPlug(double x, double y, double r, int order) {
        static const Rgb colors[] = {
            { 0.95f, 0.3f, 0.25f }, { 0.25f, 0.6f, 1.f }, { 1.f, 0.8f, 0.2f },
            { 0.35f, 0.85f, 0.45f }, { 0.85f, 0.45f, 0.95f }, { 1.f, 0.55f, 0.15f },
        };
        Rgb c = colors[order % int(sizeof(colors) / sizeof(colors[0]))];
        glow(x, y, r * 1.2, r * 1.6, { 0.f, 0.f, 0.f }, 0.5f);
        disc(x, y, r * 1.18, scale(c, 0.55f));
        disc(x, y, r * 1.02, c);
        disc(x, y, r * 0.42, scale(c, 0.7f));
        disc(x - r * 0.4, y - r * 0.4, r * 0.28, mix(c, { 1.f, 1.f, 1.f }, 0.55f), 0.7f);
    }

    int _w, _h;
    std::vector<float> _print;      // panel print coverage, 0..1 per pixel
    std::vector<float> _px;         // RGB being drawn
};

} // namespace modlab
