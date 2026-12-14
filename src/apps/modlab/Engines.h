#pragma once

// ModLab engines: platform independent, no hardware access.
// Everything here can be compiled and tested on a desktop.
//
// Each engine is plain data and free functions in engines/<Name>.h, described
// by one row of engineTable below. Adding an engine = its header, one
// EngineType value, one union member, one table row, and tests.

#include "EngineCommon.h"
#include "engines/Lfo.h"
#include "engines/Turing.h"

#include <cstring>

namespace modlab {

enum class EngineType : uint8_t { Off, Lfo, Turing, Last };

// Every engine's own state. Exactly one member is in use: the one for Channel::type.
union EngineState {
    LfoState lfo;
    TuringState turing;
};

enum EngineFlags : uint8_t {
    HasSteps = 1 << 0,      // uses stepLevel; the UI shows step LEDs and the step view
    UsesClock = 1 << 1,     // advances on clock pulses
    MidiNotes = 1 << 2,     // MIDI out plays its fired steps as notes; other engines send a CC
};

// Everything about one engine type.
struct EngineDesc {
    const char *name;
    const ParamInfo *params;                                    // NumParams entries
    uint8_t flags;
    void (*init)(EngineState &, uint32_t seed);                 // after the state is zeroed
    void (*reset)(EngineState &);                               // RST IN
    void (*tick)(EngineState &, const TickIn &, TickOut &);
    void (*format)(int param, int value, char *buf, int len);
    int (*currentStep)(const EngineState &);                    // -1 if the engine has no steps
    int (*stepCount)(const int *params);                        // loop length; 0 if no steps
};

static const ParamInfo offParams[NumParams] = {
    { "-", 0, 0, 0 }, { "-", 0, 0, 0 }, { "-", 0, 0, 0 }, { "-", 0, 0, 0 }, { "-", 0, 0, 0 },
};

static const EngineDesc engineTable[] = {
    {
        "OFF", offParams, 0,
        [] (EngineState &, uint32_t) {},
        [] (EngineState &) {},
        [] (EngineState &, const TickIn &, TickOut &out) { out.cv = 0.f; out.gate = false; },
        [] (int, int, char *buf, int len) { snprintf(buf, len, "-"); },
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
    },
    {
        "LFO", lfoParams, 0,
        [] (EngineState &s, uint32_t seed) { lfoInit(s.lfo, seed); },
        [] (EngineState &s) { lfoReset(s.lfo); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { lfoTick(s.lfo, in, out); },
        lfoFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
    },
    {
        "TURING", turingParams, HasSteps | UsesClock | MidiNotes,
        [] (EngineState &s, uint32_t seed) { turingInit(s.turing, seed); },
        [] (EngineState &s) { turingReset(s.turing); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { turingTick(s.turing, in, out); },
        turingFormat,
        [] (const EngineState &s) { return s.turing.step; },
        [] (const int *p) { return p[TmLength]; },
    },
};

static_assert(sizeof(engineTable) / sizeof(engineTable[0]) == size_t(EngineType::Last),
              "one engineTable row per EngineType");

inline const EngineDesc &engineDesc(EngineType type) {
    return engineTable[int(type) < int(EngineType::Last) ? int(type) : 0];
}

// ---------------------------------------------------------------------------
// Channel: one CV + gate output pair running one engine
// ---------------------------------------------------------------------------

struct Channel {
    // patch data: edited by the UI, saved later; independent of the engine's internals
    EngineType type = EngineType::Off;
    int params[NumParams] = {};
    uint8_t stepLevel[MaxSteps];     // 0..100 %, used by engines with HasSteps

    // engine-owned state (written by the engine task only)
    EngineState state;

    // last outputs
    float cv = 0.f;                  // volts
    bool gate = false;
    bool stepped = false;            // this tick: a step happened
    bool fired = false;              // this tick: that step fired the gate

    Channel() {
        for (auto &l : stepLevel) l = 100;
        std::memset(&state, 0, sizeof(state));
    }

    const EngineDesc &desc() const { return engineDesc(type); }
    const ParamInfo &paramInfo(int index) const { return desc().params[index]; }

    void setType(EngineType t, Rng &rng) {
        type = t;
        for (int i = 0; i < NumParams; ++i) params[i] = desc().params[i].def;
        std::memset(&state, 0, sizeof(state));
        desc().init(state, rng.next());
    }

    void editParam(int index, int delta) {
        const auto &info = paramInfo(index);
        params[index] = clampi(params[index] + delta, info.min, info.max);
    }

    void reset() { desc().reset(state); }

    // One tick. rng = nullptr runs a forecast (random events don't happen).
    // effective = the params after modulation; nullptr uses the base params.
    // clockPeriod = seconds between clocks as measured; 0 = unknown.
    void tick(float dt, int clocks, Rng *rng, const int *effective = nullptr, float clockPeriod = 0.f) {
        TickIn in;
        in.dt = dt;
        in.clocks = clocks;
        in.clockPeriod = clockPeriod;
        in.params = effective ? effective : params;
        in.stepLevel = stepLevel;
        in.input = 0.f;
        in.rng = rng;
        TickOut out;
        out.cv = 0.f;
        out.gate = false;
        out.stepped = false;
        out.fired = false;
        desc().tick(state, in, out);
        cv = out.cv;
        gate = out.gate;
        stepped = out.stepped;
        fired = out.fired;
    }

    int currentStep() const { return desc().currentStep(state); }
    int stepCount() const { return desc().stepCount(params); }
    void formatParam(int index, char *buf, int len) const { desc().format(index, params[index], buf, len); }
};

// ---------------------------------------------------------------------------
// Forecast: the channel's expected output over the next seconds (for display)
// ---------------------------------------------------------------------------

// When the next clocks are expected, measured from now.
struct ClockForecast {
    float period = 0.f;     // seconds between clocks; 0 = no clock expected
    float sinceLast = 0.f;  // seconds since the last clock, in [0, period)
};

// Number of clocks expected in (t0, t1] seconds from now.
inline int clocksBetween(const ClockForecast &clock, float t0, float t1) {
    if (clock.period <= 0.f) return 0;
    // clock n >= 1 is expected at n * period - sinceLast
    int a = int(std::floor((t0 + clock.sinceLast) / clock.period));
    int b = int(std::floor((t1 + clock.sinceLast) / clock.period));
    return b > a ? b - a : 0;
}

// Runs a copy of the channel forward: out[k] is the expected output (volts)
// at (k + 1) * dt seconds from now. The channel itself is not changed.
inline void forecast(Channel ch, const ClockForecast &clock, float dt, float *out, int count) {
    for (int k = 0; k < count; ++k) {
        ch.tick(dt, clocksBetween(clock, k * dt, (k + 1) * dt), nullptr, nullptr, clock.period);
        out[k] = ch.cv;
    }
}

} // namespace modlab
