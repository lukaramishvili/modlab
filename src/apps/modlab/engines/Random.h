#pragma once

// RANDOM: a new random voltage every DIV clocks. The values are rolled in
// advance (a queue of the next RandomQueue values), so each glide knows
// where it is going and **arrives exactly on the next step** instead of
// starting late. GLIDE is the share of the step spent gliding: 0 % = stepped
// (sample & hold), 100 % = always moving (smooth random).
//
// If the clock comes early (the tempo went up), the step still takes its
// value at once: the real step wins over the prediction. The scope forecast
// shows the queued values exactly, then holds.
//
// Gate: a 10 ms trigger on each step.

#include "../EngineCommon.h"

namespace modlab {

enum RandomParam { RnDiv, RnGlide, RnCurve, RnRange, RnPolar };
enum RandomCurve { RandomLin, RandomSmooth, RandomCurveLast };
enum RandomPolar { RandomUni, RandomBi, RandomPolarLast };

static const ParamInfo randomParams[NumParams] = {
    { "DIV",    1, 16, 1 },                 // a new value every DIV clocks
    { "GLIDE",  0, 100, 50 },               // % of the step spent gliding into the next value
    { "CURVE",  0, RandomCurveLast - 1, RandomSmooth },
    { "RANGE",  1, 50, 50 },                // 0.1 .. 5.0 V
    { "POLAR",  0, RandomPolarLast - 1, RandomBi },
};

static constexpr int RandomQueue = 4;
static constexpr int RandomGateMs = 10;

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
// Values are 0..1 here; RANGE and POLAR turn them into volts at the output.
struct RandomState {
    float value;                // this step's value: the output holds it, then glides on
    float next[RandomQueue];    // the values of the coming steps, next[0] first
    float sinceStep;            // seconds since the last step
    int counter;                // clocks since the last step, 0..DIV-1
    int gateTimer;              // ms left of the gate
};

static const StateField randomStateFields[] = {
    { "value",     StateField::Float, offsetof(RandomState, value) },
    { "next0",     StateField::Float, offsetof(RandomState, next[0]) },
    { "next1",     StateField::Float, offsetof(RandomState, next[1]) },
    { "next2",     StateField::Float, offsetof(RandomState, next[2]) },
    { "next3",     StateField::Float, offsetof(RandomState, next[3]) },
    { "sinceStep", StateField::Float, offsetof(RandomState, sinceStep) },
    { "counter",   StateField::Int,   offsetof(RandomState, counter) },
    { "gateTimer", StateField::Int,   offsetof(RandomState, gateTimer) },
};
static_assert(RandomQueue == 4, "randomStateFields lists next0..next3");

inline void randomInit(RandomState &s, uint32_t seed) {
    Rng r;
    r.s = seed ? seed : 1u;
    s.value = r.unit();
    for (int i = 0; i < RandomQueue; ++i) s.next[i] = r.unit();
}

inline void randomReset(RandomState &s) {
    s.counter = 0;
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
    s.gateTimer = RandomGateMs;
}

inline void randomTick(RandomState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    int div = clampi(p[RnDiv], 1, 16);
    for (int i = 0; i < in.clocks; ++i) {
        if (s.counter == 0) {
            randomStep(s, in.rng);
            out.stepped = true;
            out.fired = true;
        }
        s.counter = (s.counter + 1) % div;
    }
    if (s.counter >= div) s.counter = 0;                    // DIV was turned down

    // where in the step we are: hold, then glide so the next value arrives on the next step
    float period = in.clockPeriod > 0.f ? in.clockPeriod : 0.125f;
    float stepLen = div * period;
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
    float volts = p[RnPolar] == RandomBi ? (u * 2.f - 1.f) * range : u * range;
    out.cv = clampf(volts, -5.f, 5.f);
    if (s.gateTimer > 0) --s.gateTimer;
    out.gate = s.gateTimer > 0;
}

inline void randomFormat(int index, int v, char *buf, int len) {
    switch (index) {
    case RnDiv:   snprintf(buf, len, "/%d", v); return;
    case RnGlide: snprintf(buf, len, "%d%%", v); return;
    case RnCurve: snprintf(buf, len, "%s", v == RandomSmooth ? "SMOOTH" : "LIN"); return;
    case RnRange: snprintf(buf, len, "%.1fV", v * 0.1); return;
    case RnPolar: snprintf(buf, len, "%s", v == RandomBi ? "BI" : "UNI"); return;
    }
    snprintf(buf, len, "-");
}

} // namespace modlab
