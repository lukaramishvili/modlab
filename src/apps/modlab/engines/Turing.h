#pragma once

// TURING: a 16-bit shift register looping LENGTH steps. Each step recycles the
// bit at LENGTH-1, flips it with probability FLIP %, and shifts it in. The low
// 8 bits become the output (x step level x RANGE, then quantized). A step whose
// new bit is 1 fires a 10 ms gate. RATE is the step length in clocks (1/1 = one
// step per clock); fractions below 1/1 and 6/4 place steps between clock pulses.

#include "../EngineCommon.h"

namespace modlab {

enum TuringParam { TmProb, TmLength, TmRange, TmScale, TmRate };

// RATE: step length in clocks, as a fraction num/den. The param is an index into this list.
// label is what the screen shows (1.5 clocks reads as 6/4).
struct ClockRatio { uint8_t num, den; const char *label; };
static const ClockRatio turingRates[] = {
    { 1, 4, "1/4" }, { 1, 3, "1/3" }, { 1, 2, "1/2" }, { 2, 3, "2/3" }, { 3, 4, "3/4" },
    { 1, 1, "1/1" },
    { 3, 2, "6/4" }, { 2, 1, "2/1" }, { 3, 1, "3/1" }, { 4, 1, "4/1" }, { 6, 1, "6/1" },
    { 8, 1, "8/1" }, { 12, 1, "12/1" }, { 16, 1, "16/1" },
};
static constexpr int TuringRateCount = int(sizeof(turingRates) / sizeof(turingRates[0]));
static constexpr int TuringRateOne = 5;     // 1/1: one step per clock

// Index of a step length in turingRates, or -1.
inline int turingRateIndex(int num, int den) {
    for (int i = 0; i < TuringRateCount; ++i) {
        if (turingRates[i].num == num && turingRates[i].den == den) return i;
    }
    return -1;
}

static const ParamInfo turingParams[NumParams] = {
    { "FLIP",   0, 100, 10 },   // chance (%) to flip the recycled bit: 0 = locked loop
    { "LENGTH", 2, MaxSteps, 8 },
    { "RANGE",  1, 50, 50 },    // 0.1 .. 5.0 V
    { "SCALE",  0, ScaleLast - 1, ScaleMinorPent },
    { "RATE",   0, TuringRateCount - 1, TuringRateOne },   // step length in clocks, see turingRates
};

static constexpr int TuringGateMs = 10;

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
struct TuringState {
    uint16_t reg;
    int step;
    int subCount;       // sub-clocks since the last step; a step is every `num` sub-clocks
    int subInClock;     // sub-clocks already placed between the last clock and the next
    float sinceClock;   // seconds since the last clock pulse
    bool clocked;       // a clock has come since the engine started
    int gateTimer;      // ms left of the gate
    float cv;           // held between steps
};

static const StateField turingStateFields[] = {
    { "reg",        StateField::U16,   offsetof(TuringState, reg) },
    { "step",       StateField::Int,   offsetof(TuringState, step) },
    { "subCount",   StateField::Int,   offsetof(TuringState, subCount) },
    { "subInClock", StateField::Int,   offsetof(TuringState, subInClock) },
    { "sinceClock", StateField::Float, offsetof(TuringState, sinceClock) },
    { "clocked",    StateField::Bool,  offsetof(TuringState, clocked) },
    { "gateTimer",  StateField::Int,   offsetof(TuringState, gateTimer) },
    { "cv",         StateField::Float, offsetof(TuringState, cv) },
};

inline void turingInit(TuringState &s, uint32_t seed) {
    s.reg = uint16_t(seed);
}

// RST IN, SHIFT + PLAY, power-up: the next clock plays step 1, and the loop is
// back at its start: the register is turned to where it stands before step 1
// (each step keeps its bit, see turingStepBit), so a locked loop repeats
// exactly. Bits above LENGTH repeat the loop, as they do once it has run.
inline void turingReset(TuringState &s, const int *p) {
    int len = clampi(p[TmLength], 2, MaxSteps);
    uint32_t reg = 0;
    for (int i = 0; i < 16; ++i) {
        int t = len - 1 - i % len;                      // the step this bit belongs to
        int bit = ((s.step - t) % len + len) % len;     // where it is now
        reg |= uint32_t((s.reg >> bit) & 1) << i;
    }
    s.reg = uint16_t(reg);
    s.step = -1;
    s.subCount = turingRates[clampi(p[TmRate], 0, TuringRateCount - 1)].num - 1;    // no waiting for a slow RATE's step
    s.subInClock = 0;
    s.clocked = false;                                  // no catching up on the first clock
    s.gateTimer = 0;
}

// Cross-modulation taps: RAW (the register's value before step level, range
// and scale, 0..1) and BIT (register bit 3 as a gate, 0 or 1).
enum TuringTap { TuringTapRaw, TuringTapBit };
static const TapInfo turingTaps[] = {
    { "RAW", 'R', false },
    { "BIT", 'B', false },
};

inline void turingStep(TuringState &s, const TickIn &in, TickOut &out) {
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
    float note = quantize(volts, p[TmScale]);
    // the user's edits on top (S1..S16): only this step changes, the register
    // (and so every other step) stays as the machine made it
    if (in.stepNote && in.stepNote[s.step] != StepNoteNone) note = in.stepNote[s.step] / 12.f;
    s.cv = clampf(note, -5.f, 5.f);
    bool gate = s.reg & 1;
    if (in.stepGate && in.stepGate[s.step] == StepGateOn) gate = true;
    if (in.stepGate && in.stepGate[s.step] == StepGateOff) gate = false;

    // several steps can land in one tick (fast rates, or sub-clocks caught up
    // on a pulse): fired then means any of them fired, like the gate
    out.stepped = true;
    if (gate) {
        out.fired = true;
        s.gateTimer = TuringGateMs;
    }
}

// One sub-clock: each clock is split into `den` sub-clocks, and a step happens
// every `num` of them. With den = 1 this is a plain clock divider.
inline void turingSubClock(TuringState &s, const TickIn &in, TickOut &out, int num) {
    if (++s.subCount >= num) {
        s.subCount = 0;
        turingStep(s, in, out);
    }
}

inline void turingTick(TuringState &s, const TickIn &in, TickOut &out) {
    const ClockRatio &rate = turingRates[clampi(in.params[TmRate], 0, TuringRateCount - 1)];
    int num = rate.num, den = rate.den;

    for (int i = 0; i < in.clocks; ++i) {
        // the clock came: place any sub-clocks of the last period that are still
        // missing (period unknown, or the clock sped up), then the one on the clock
        if (s.clocked) {
            for (int k = s.subInClock; k < den - 1; ++k) turingSubClock(s, in, out, num);
        }
        s.clocked = true;
        turingSubClock(s, in, out, num);
        s.subInClock = 0;
        s.sinceClock = 0.f;
    }
    if (in.clocks == 0) s.sinceClock += in.dt;

    // between clocks: sub-clocks at equal spacing, from the measured clock period
    if (den > 1 && in.clockPeriod > 0.f && s.clocked) {
        while (s.subInClock < den - 1 && s.sinceClock >= (s.subInClock + 1) * in.clockPeriod / den) {
            ++s.subInClock;
            turingSubClock(s, in, out, num);
        }
    }
    if (s.gateTimer > 0) --s.gateTimer;
    out.cv = s.cv;
    out.gate = s.gateTimer > 0;
    out.taps[TuringTapRaw] = (s.reg & 0xff) / 255.f;
    out.taps[TuringTapBit] = float((s.reg >> 3) & 1);
}

// Steps on / off (the S buttons). A step's gate is the register bit shifted
// in at that step: at the current step s it is bit 0, and step t's is bit
// (s - t) mod LENGTH, which stays its bit until the step comes round again and
// recycles it (and FLIP may flip it: the machine's change replaces the user's).
inline int turingStepBit(const TuringState &s, const int *p, int t) {
    int len = clampi(p[TmLength], 2, MaxSteps);
    if (t < 0 || t >= len) return -1;
    return ((s.step - t) % len + len) % len;
}

// The note the machine plays at step t on the coming loop (as the LEDs
// predict its gate): the 8 bits of steps t, t-1, .. t-7 as they stand.
inline float turingStepNote(const TuringState &s, const int *p, const uint8_t *stepLevel, int t) {
    int len = clampi(p[TmLength], 2, MaxSteps);
    if (t < 0 || t >= len) return 0.f;
    int raw = 0;
    for (int i = 0; i < 8; ++i) {
        int j = ((t - i) % len + len) % len;                // the step i steps before t, round the loop
        raw |= ((s.reg >> turingStepBit(s, p, j)) & 1) << i;
    }
    float value = raw / 255.f;                             // (as turingStep, to the last bit)
    value *= stepLevel[t] * 0.01f;
    float volts = value * p[TmRange] * 0.1f;
    return clampf(quantize(volts, p[TmScale]), -5.f, 5.f);
}

inline bool turingStepOn(const TuringState &s, const int *p, int t) {
    int bit = turingStepBit(s, p, t);
    return bit >= 0 && ((s.reg >> bit) & 1);
}

// Writes step t's gate into the machine (SHIFT + tap): flips its register bit.
// The bit is also part of the next 7 steps' CV (the low 8 bits), as in any
// Turing machine: their pitches change along with the gate. (A plain tap is a
// step edit instead, Channel::tapStep, which changes only that step.)
inline void turingToggleStep(TuringState &s, const int *p, int t) {
    int bit = turingStepBit(s, p, t);
    if (bit >= 0) s.reg = uint16_t(s.reg ^ (1u << bit));
}

inline void turingFormat(int index, int v, char *buf, int len) {
    switch (index) {
    case TmProb:   stbsp_snprintf(buf, len, v == 0 ? "LOCK" : "%d%%", v); return;
    case TmLength: stbsp_snprintf(buf, len, "%d", v); return;
    case TmRange:  stbsp_snprintf(buf, len, "%.1fV", v * 0.1); return;
    case TmScale:  stbsp_snprintf(buf, len, "%s", scaleName(v)); return;
    case TmRate:   stbsp_snprintf(buf, len, "%s", turingRates[clampi(v, 0, TuringRateCount - 1)].label); return;
    }
    stbsp_snprintf(buf, len, "-");
}

// What of the state is worth keeping across power-off (Storage.h): the loop,
// i.e. the low LENGTH bits of the register, up to rotation. A locked loop only
// rotates each step, so it keeps its key and doesn't count as a change.
inline uint32_t turingSaveKey(const TuringState &s, const int *p) {
    int len = clampi(p[TmLength], 2, 16);
    uint32_t mask = (1u << len) - 1u;
    uint32_t r = s.reg & mask, best = r;
    for (int i = 1; i < len; ++i) {
        r = ((r << 1) | (r >> (len - 1))) & mask;
        if (r < best) best = r;
    }
    return (best + 1u) | (uint32_t(len) << 16);
}

} // namespace modlab
