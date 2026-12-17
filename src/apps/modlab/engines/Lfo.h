#pragma once

// LFO: sine, triangle, saw up/down, square, sample & hold.
//
// Gate: high for the first WIDTH % of each cycle. MIDI NOTE mode: a note
// starts when the gate rises (pitch = the CV then) and ends when it falls.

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
    bool gate;          // the last tick's gate, for its edges (MIDI notes)
};

static const StateField lfoStateFields[] = {
    { "phase",      StateField::Float, offsetof(LfoState, phase) },
    { "sampleHold", StateField::Float, offsetof(LfoState, sampleHold) },
    { "gate",       StateField::Bool,  offsetof(LfoState, gate) },
};

inline float lfoRateHz(int raw) {
    return 0.01f * std::pow(2000.f, raw / 127.f);
}

inline void lfoInit(LfoState &, uint32_t) {}

inline void lfoReset(LfoState &s) {
    s.phase = 0.f;
}

// Cross-modulation taps: PHASE (the cycle position, a 0..1 ramp whatever the
// shape) and QUAD (the same shape a quarter cycle later, -1..1).
enum LfoTap { LfoTapPhase, LfoTapQuad };
static const TapInfo lfoTaps[] = {
    { "PHASE", 'P', false },
    { "QUAD",  'Q', true },
};

// The shape at phase ph (0..1), -1..1. S&H returns the held value.
inline float lfoShape(int shape, float ph, float w, float sampleHold) {
    float y = 0.f;
    switch (shape) {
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
        y = sampleHold;
        break;
    }
    return y;
}

inline void lfoTick(LfoState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    float prev = s.phase;
    s.phase += lfoRateHz(p[LfoRate]) * in.dt;
    if (s.phase >= 1.f) s.phase -= std::floor(s.phase);
    bool wrapped = s.phase < prev;

    float w = p[LfoWidth] * 0.01f;
    float ph = s.phase;
    // in a forecast (no rng) the held value stays: the most likely path
    if (p[LfoShape] == ShapeSampleHold && wrapped && in.rng) s.sampleHold = in.rng->unit() * 2.f - 1.f;
    float y = lfoShape(p[LfoShape], ph, w, s.sampleHold);    // bipolar -1..1

    out.cv = clampf(p[LfoOffset] * 0.1f + p[LfoDepth] * 0.1f * y, -5.f, 5.f);
    out.gate = ph < w;
    // MIDI notes: a rising gate starts one (also a new cycle that skipped the
    // low part, at very high rates), a falling gate ends it
    bool rise = out.gate && (!s.gate || wrapped);
    bool fall = !out.gate && s.gate;
    out.stepped = rise || fall;
    out.fired = rise;
    s.gate = out.gate;
    out.taps[LfoTapPhase] = ph;
    float quad = ph + 0.25f;
    out.taps[LfoTapQuad] = lfoShape(p[LfoShape], quad >= 1.f ? quad - 1.f : quad, w, s.sampleHold);
}

inline void lfoFormat(int index, int v, char *buf, int len) {
    static const char *shapes[] = { "SINE", "TRI", "SAW+", "SAW-", "SQUARE", "S&H" };
    switch (index) {
    case LfoShape:  stbsp_snprintf(buf, len, "%s", shapes[clampi(v, 0, ShapeLast - 1)]); return;
    case LfoRate: {
        float hz = lfoRateHz(v);
        if (hz < 1.f) stbsp_snprintf(buf, len, "%.2fHz", double(hz));
        else stbsp_snprintf(buf, len, "%.1fHz", double(hz));
        return;
    }
    case LfoDepth:  stbsp_snprintf(buf, len, "%.1fV", v * 0.1); return;
    case LfoOffset: stbsp_snprintf(buf, len, "%+.1fV", v * 0.1); return;
    case LfoWidth:  stbsp_snprintf(buf, len, "%d%%", v); return;
    }
    stbsp_snprintf(buf, len, "-");
}

} // namespace modlab
