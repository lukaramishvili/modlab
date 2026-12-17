#pragma once

// RANDOM: a new random voltage on every clock (TEMPO or CLK IN sets the rate).
// The values are rolled in advance (a queue of the next RandomQueue values),
// so each glide knows where it is going and **arrives exactly on the next
// step** instead of starting late. GLIDE is the share of the step spent
// gliding: 0 % = stepped (sample & hold), 100 % = always moving.
//
// If the clock comes early (the tempo went up), the step still takes its
// value at once: the real step wins over the prediction. The scope forecast
// shows the queued values exactly, then holds.
//
// Gate: high while the output (at the jack: after the channel's POLAR and
// LEVEL) is above THRESH (0.05 V hysteresis). A step
// that stays above retriggers it (a 2 ms low gap) with GATES on RETRIG, or
// keeps it high with TIE. MIDI notes (THRESH GATE) follow this gate.
//
// The output swings -RANGE..+RANGE; the channel's POLAR (UNI) makes it
// 0..RANGE (randomSwing).

#include "../EngineCommon.h"

namespace modlab {

enum RandomParam { RnThresh, RnGlide, RnCurve, RnRange, RnGates };
enum RandomCurve { RandomLin, RandomSmooth, RandomCurveLast };
enum RandomGates { RandomRetrig, RandomTie, RandomGatesLast };

static const ParamInfo randomParams[NumParams] = {
    { "THRESH", -50, 50, 0 },               // -5.0 .. +5.0 V: the gate is high above it
    { "GLIDE",  0, 100, 50 },               // % of the step spent gliding into the next value
    { "CURVE",  0, RandomCurveLast - 1, RandomSmooth },
    { "RANGE",  1, 50, 50 },                // 0.1 .. 5.0 V
    { "GATES",  0, RandomGatesLast - 1, RandomRetrig },   // a step above THRESH: a new gate, or tied
};

static constexpr int RandomQueue = 4;
static constexpr int RandomGapMs = 2;           // RETRIG: the gate's low gap at a new step
static constexpr float RandomHysteresis = 0.05f;

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
// Values are 0..1 here; RANGE turns them into volts at the output.
struct RandomState {
    float value;                // this step's value: the output holds it, then glides on
    float next[RandomQueue];    // the values of the coming steps, next[0] first
    float sinceStep;            // seconds since the last step
    bool gate;                  // above THRESH (the gate, but for a RETRIG gap)
    int gapTimer;               // ms left of a RETRIG gap
};

static const StateField randomStateFields[] = {
    { "value",     StateField::Float, offsetof(RandomState, value) },
    { "next0",     StateField::Float, offsetof(RandomState, next[0]) },
    { "next1",     StateField::Float, offsetof(RandomState, next[1]) },
    { "next2",     StateField::Float, offsetof(RandomState, next[2]) },
    { "next3",     StateField::Float, offsetof(RandomState, next[3]) },
    { "sinceStep", StateField::Float, offsetof(RandomState, sinceStep) },
    { "gate",      StateField::Bool,  offsetof(RandomState, gate) },
    { "gapTimer",  StateField::Int,   offsetof(RandomState, gapTimer) },
};
static_assert(RandomQueue == 4, "randomStateFields lists next0..next3");

inline void randomInit(RandomState &s, uint32_t seed) {
    Rng r;
    r.s = seed ? seed : 1u;
    s.value = r.unit();
    for (int i = 0; i < RandomQueue; ++i) s.next[i] = r.unit();
}

inline void randomReset(RandomState &s) {
    s.sinceStep = 0.f;
}

// The next value arrives: it becomes this step's value, and a new one is
// rolled onto the end of the queue. A forecast (no rng) repeats the last
// queued value instead, so it holds once the queue runs out.
inline void randomStep(RandomState &s, Rng *rng) {
    s.value = s.next[0];
    for (int i = 0; i + 1 < RandomQueue; ++i) s.next[i] = s.next[i + 1];
    if (rng) s.next[RandomQueue - 1] = rng->unit();
    s.sinceStep = 0.f;
}

// The channel's POLAR: the output swings around 0 by RANGE.
inline void randomSwing(const int *p, float &centre, float &amplitude) {
    centre = 0.f;
    amplitude = clampi(p[RnRange], 1, 50) * 0.1f;
}

inline void randomTick(RandomState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    bool step = false;
    for (int i = 0; i < in.clocks; ++i) {
        randomStep(s, in.rng);
        step = true;
    }

    // where in the step we are: hold, then glide so the next value arrives on the next step
    float stepLen = in.clockPeriod > 0.f ? in.clockPeriod : 0.125f;
    float glideLen = clampi(p[RnGlide], 0, 100) * 0.01f * stepLen;
    float u = s.value;
    if (glideLen > 0.f) {
        float t = (s.sinceStep - (stepLen - glideLen)) / glideLen;
        if (t > 0.f) {
            if (t > 1.f) t = 1.f;                           // the clock is late: wait at the target
            if (p[RnCurve] == RandomSmooth) t = t * t * (3.f - 2.f * t);   // ease in and out
            u = s.value + (s.next[0] - s.value) * t;
        }
    }
    s.sinceStep += in.dt;

    float range = clampi(p[RnRange], 1, 50) * 0.1f;
    out.cv = clampf((u * 2.f - 1.f) * range, -5.f, 5.f);

    // the gate: above THRESH; a step that stays above retriggers it (RETRIG) or not (TIE)
    // (in jack volts: after the channel's POLAR and LEVEL)
    float threshold = clampi(p[RnThresh], -50, 50) * 0.1f;
    float jack = clampf(out.cv * in.outScale + in.outOffset, -5.f, 5.f);
    bool above = s.gate ? jack > threshold - RandomHysteresis : jack > threshold;
    bool rise = above && !s.gate;
    bool fall = !above && s.gate;
    bool retrig = step && above && s.gate && p[RnGates] == RandomRetrig;
    if (retrig) s.gapTimer = RandomGapMs;
    s.gate = above;
    out.gate = above && s.gapTimer == 0;
    if (s.gapTimer > 0) --s.gapTimer;
    // MIDI notes (THRESH GATE): a note per gate, as the gate goes
    out.stepped = rise || fall || retrig;
    out.fired = rise || retrig;
}

inline void randomFormat(int index, int v, char *buf, int len) {
    switch (index) {
    case RnThresh: stbsp_snprintf(buf, len, "%+.1fV", v * 0.1); return;
    case RnGlide: stbsp_snprintf(buf, len, "%d%%", v); return;
    case RnCurve: stbsp_snprintf(buf, len, "%s", v == RandomSmooth ? "SMOOTH" : "LIN"); return;
    case RnRange: stbsp_snprintf(buf, len, "%.1fV", v * 0.1); return;
    case RnGates: stbsp_snprintf(buf, len, "%s", v == RandomTie ? "TIE" : "RETRIG"); return;
    }
    stbsp_snprintf(buf, len, "-");
}

} // namespace modlab
