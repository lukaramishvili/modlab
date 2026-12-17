#pragma once

// SLEW: glides toward a source voltage (a CV input, or another channel's
// output). The glide time is clock-synced: GLIDE x the clock period.
//
//   STEP:  every DIV clocks, sample the source and glide to it. LIN takes
//          exactly the glide time, whatever the jump; EXP is an analog-style
//          curve that is within 1 % after the glide time. GLIDE OFF = a
//          clocked sample & hold.
//   TRACK: follow the source continuously, a classic slew limiter. LIN moves
//          at most 1 V per glide time (constant-rate portamento: an octave
//          takes the glide time); EXP is a one-pole lag with the same 1 %
//          settling time.
//
// Gate: high while the output is moving towards its target.

#include "../EngineCommon.h"

namespace modlab {

enum SlewParam { SlSource, SlGlide, SlCurve, SlMode, SlDiv };
enum SlewCurve { SlewLin, SlewExp, SlewCurveLast };
enum SlewMode { SlewStep, SlewTrack, SlewModeLast };

// GLIDE: the glide time in clock periods, as num/den. Index 0 = OFF.
struct SlewRatio { uint8_t num, den; };
static const SlewRatio slewGlides[] = {
    { 0, 1 },                                               // OFF
    { 1, 16 }, { 1, 8 }, { 1, 4 }, { 1, 3 }, { 1, 2 },
    { 1, 1 },
    { 2, 1 }, { 3, 1 }, { 4, 1 }, { 8, 1 },
};
static constexpr int SlewGlideCount = int(sizeof(slewGlides) / sizeof(slewGlides[0]));
static constexpr int SlewGlideOne = 6;                      // 1:1

static const ParamInfo slewParams[NumParams] = {
    { "SOURCE", 0, NumSources - 1, 0 },                     // IN1..IN4, CH1..CH8
    { "GLIDE",  0, SlewGlideCount - 1, SlewGlideOne },
    { "CURVE",  0, SlewCurveLast - 1, SlewLin },
    { "MODE",   0, SlewModeLast - 1, SlewStep },
    { "DIV",    1, 16, 1 },                                 // STEP: a new target every DIV clocks
};

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
struct SlewState {
    float out;          // the output
    float from;         // STEP: where the current glide started
    float target;       // where the output is heading
    float elapsed;      // STEP: seconds since the current glide started
    int counter;        // STEP: clocks since the last step, 0..DIV-1
};

static const StateField slewStateFields[] = {
    { "out",     StateField::Float, offsetof(SlewState, out) },
    { "from",    StateField::Float, offsetof(SlewState, from) },
    { "target",  StateField::Float, offsetof(SlewState, target) },
    { "elapsed", StateField::Float, offsetof(SlewState, elapsed) },
    { "counter", StateField::Int,   offsetof(SlewState, counter) },
};

// Seconds of the glide at this GLIDE setting; 0 = OFF.
inline float slewGlideTime(int glide, float clockPeriod) {
    const SlewRatio &r = slewGlides[clampi(glide, 0, SlewGlideCount - 1)];
    float period = clockPeriod > 0.f ? clockPeriod : 0.125f;   // the internal clock until one is measured
    return period * r.num / r.den;
}

inline void slewInit(SlewState &, uint32_t) {}

inline void slewReset(SlewState &s) {
    s.counter = 0;
}

inline void slewTick(SlewState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    float source = in.sources ? in.sources[clampi(p[SlSource], 0, NumSources - 1)] : 0.f;
    float time = slewGlideTime(p[SlGlide], in.clockPeriod);
    bool exp = p[SlCurve] == SlewExp;

    if (p[SlMode] == SlewTrack) {
        s.target = source;
        if (time <= 0.f) {
            s.out = source;
        } else if (exp) {
            s.out += (source - s.out) * (1.f - std::exp(-in.dt * 5.f / time));
        } else {
            float maxStep = in.dt / time;                    // 1 V per glide time
            s.out += clampf(source - s.out, -maxStep, maxStep);
        }
    } else {
        int div = clampi(p[SlDiv], 1, 16);
        for (int i = 0; i < in.clocks; ++i) {
            if (s.counter == 0) {
                s.from = s.out;
                s.target = source;
                s.elapsed = 0.f;
                out.stepped = true;
            }
            s.counter = (s.counter + 1) % div;
        }
        if (s.counter >= div) s.counter = 0;                 // DIV was turned down
        if (time <= 0.f) {
            s.out = s.target;
        } else if (exp) {
            s.out += (s.target - s.out) * (1.f - std::exp(-in.dt * 5.f / time));
        } else {
            s.elapsed += in.dt;
            float t = s.elapsed >= time ? 1.f : s.elapsed / time;
            s.out = s.from + (s.target - s.from) * t;
        }
    }
    s.out = clampf(s.out, -5.f, 5.f);
    out.cv = s.out;
    out.gate = std::fabs(s.target - s.out) > 0.001f;
}

inline void slewFormat(int index, int v, char *buf, int len) {
    switch (index) {
    case SlSource:
        if (v < NumCvInputs) stbsp_snprintf(buf, len, "IN%d", v + 1);
        else stbsp_snprintf(buf, len, "CH%d", v - SourceCh0 + 1);
        return;
    case SlGlide: {
        const SlewRatio &r = slewGlides[clampi(v, 0, SlewGlideCount - 1)];
        if (r.num == 0) stbsp_snprintf(buf, len, "OFF");
        else if (r.num == r.den) stbsp_snprintf(buf, len, "1:1");
        else if (r.num == 1) stbsp_snprintf(buf, len, "/%d", r.den);
        else stbsp_snprintf(buf, len, "x%d", r.num);
        return;
    }
    case SlCurve: stbsp_snprintf(buf, len, "%s", v == SlewExp ? "EXP" : "LIN"); return;
    case SlMode:  stbsp_snprintf(buf, len, "%s", v == SlewTrack ? "TRACK" : "STEP"); return;
    case SlDiv:   stbsp_snprintf(buf, len, "/%d", v); return;
    }
    stbsp_snprintf(buf, len, "-");
}

} // namespace modlab
