#pragma once

// LFO: sine, triangle, saw up/down, square, sample & hold.

#include "../EngineCommon.h"

namespace modlab {

enum LfoParam { LfoShape, LfoRate, LfoDepth, LfoOffset, LfoWidth };
enum LfoShapeType { ShapeSine, ShapeTri, ShapeSawUp, ShapeSawDown, ShapeSquare, ShapeSampleHold, ShapeLast };

static const ParamInfo lfoParams[NumParams] = {
    { "SHAPE",  0, ShapeLast - 1, ShapeSine },
    { "RATE",   0, 127, 60 },   // exponential 0.01 Hz .. 20 Hz
    { "DEPTH",  0, 50, 50 },    // 0.0 .. 5.0 V peak
    { "OFFSET", -50, 50, 0 },   // -5.0 .. +5.0 V
    { "WIDTH",  5, 95, 50 },    // skew / pulse width in %
};

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
struct LfoState {
    float phase;
    float sampleHold;
};

static const StateField lfoStateFields[] = {
    { "phase",      StateField::Float, offsetof(LfoState, phase) },
    { "sampleHold", StateField::Float, offsetof(LfoState, sampleHold) },
};

inline float lfoRateHz(int raw) {
    return 0.01f * std::pow(2000.f, raw / 127.f);
}

inline void lfoInit(LfoState &, uint32_t) {}

inline void lfoReset(LfoState &s) {
    s.phase = 0.f;
}

inline void lfoTick(LfoState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    float prev = s.phase;
    s.phase += lfoRateHz(p[LfoRate]) * in.dt;
    if (s.phase >= 1.f) s.phase -= std::floor(s.phase);
    bool wrapped = s.phase < prev;

    float w = p[LfoWidth] * 0.01f;
    float ph = s.phase;
    float y = 0.f; // bipolar -1..1
    switch (p[LfoShape]) {
    case ShapeSine:
        y = std::sin(2.f * float(M_PI) * ph);
        break;
    case ShapeTri: // width moves the peak
        y = ph < w ? (ph / w) : (1.f - (ph - w) / (1.f - w));
        y = y * 2.f - 1.f;
        break;
    case ShapeSawUp:
        y = ph * 2.f - 1.f;
        break;
    case ShapeSawDown:
        y = 1.f - ph * 2.f;
        break;
    case ShapeSquare:
        y = ph < w ? 1.f : -1.f;
        break;
    case ShapeSampleHold:
        // in a forecast (no rng) the held value stays: the most likely path
        if (wrapped && in.rng) s.sampleHold = in.rng->unit() * 2.f - 1.f;
        y = s.sampleHold;
        break;
    }

    out.cv = clampf(p[LfoOffset] * 0.1f + p[LfoDepth] * 0.1f * y, -5.f, 5.f);
    out.gate = ph < w;
}

inline void lfoFormat(int index, int v, char *buf, int len) {
    static const char *shapes[] = { "SINE", "TRI", "SAW+", "SAW-", "SQUARE", "S&H" };
    switch (index) {
    case LfoShape:  snprintf(buf, len, "%s", shapes[clampi(v, 0, ShapeLast - 1)]); return;
    case LfoRate: {
        float hz = lfoRateHz(v);
        if (hz < 1.f) snprintf(buf, len, "%.2fHz", double(hz));
        else snprintf(buf, len, "%.1fHz", double(hz));
        return;
    }
    case LfoDepth:  snprintf(buf, len, "%.1fV", v * 0.1); return;
    case LfoOffset: snprintf(buf, len, "%+.1fV", v * 0.1); return;
    case LfoWidth:  snprintf(buf, len, "%d%%", v); return;
    }
    snprintf(buf, len, "-");
}

} // namespace modlab
