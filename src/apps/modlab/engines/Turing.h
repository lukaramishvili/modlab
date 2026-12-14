#pragma once

// TURING: a 16-bit shift register looping LENGTH steps. Each step recycles the
// bit at LENGTH-1, flips it with probability FLIP %, and shifts it in. The low
// 8 bits become the output (x step level x RANGE, then quantized). A step whose
// new bit is 1 fires a 10 ms gate. DIV divides the clock.

#include "../EngineCommon.h"

namespace modlab {

enum TuringParam { TmProb, TmLength, TmRange, TmScale, TmDiv };

static const ParamInfo turingParams[NumParams] = {
    { "FLIP",   0, 100, 10 },   // chance (%) to flip the recycled bit: 0 = locked loop
    { "LENGTH", 2, MaxSteps, 8 },
    { "RANGE",  1, 50, 50 },    // 0.1 .. 5.0 V
    { "SCALE",  0, ScaleLast - 1, ScaleMinorPent },
    { "DIV",    1, 16, 1 },     // clock divider
};

static constexpr int TuringGateMs = 10;

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
struct TuringState {
    uint16_t reg;
    int step;
    int divCounter;
    int gateTimer;      // ms left of the gate
    float cv;           // held between steps
};

inline void turingInit(TuringState &s, uint32_t seed) {
    s.reg = uint16_t(seed);
}

inline void turingReset(TuringState &s) {
    s.step = 0;
    s.divCounter = 0;
}

inline void turingStep(TuringState &s, const TickIn &in) {
    const int *p = in.params;
    int len = p[TmLength];
    int bit = (s.reg >> (len - 1)) & 1;
    // in a forecast (no rng) nothing flips: the most likely path
    if (in.rng && in.rng->unit() * 100.f < p[TmProb]) bit ^= 1;
    s.reg = uint16_t((s.reg << 1) | bit);

    s.step = (s.step + 1) % len;

    float value = (s.reg & 0xff) / 255.f;                  // 0..1
    value *= in.stepLevel[s.step] * 0.01f;                 // per-step attenuation
    float volts = value * p[TmRange] * 0.1f;               // 0..range V
    s.cv = clampf(quantize(volts, p[TmScale]), -5.f, 5.f);

    if (s.reg & 1) s.gateTimer = TuringGateMs;
}

inline void turingTick(TuringState &s, const TickIn &in, TickOut &out) {
    for (int i = 0; i < in.clocks; ++i) {
        if (++s.divCounter >= in.params[TmDiv]) {
            s.divCounter = 0;
            turingStep(s, in);
        }
    }
    if (s.gateTimer > 0) --s.gateTimer;
    out.cv = s.cv;
    out.gate = s.gateTimer > 0;
}

inline void turingFormat(int index, int v, char *buf, int len) {
    switch (index) {
    case TmProb:   snprintf(buf, len, v == 0 ? "LOCK" : "%d%%", v); return;
    case TmLength: snprintf(buf, len, "%d", v); return;
    case TmRange:  snprintf(buf, len, "%.1fV", v * 0.1); return;
    case TmScale:  snprintf(buf, len, "%s", scaleName(v)); return;
    case TmDiv:    snprintf(buf, len, "/%d", v); return;
    }
    snprintf(buf, len, "-");
}

} // namespace modlab
