#pragma once

// ModLab engines: platform independent, no hardware access.
// Everything here can be compiled and tested on a desktop.
//
// Each engine is plain data and free functions in engines/<Name>.h, described
// by one row of engineTable below. Adding an engine = its header (with a StateField
// list of its state), one EngineType value, one union member, one table row, and tests.

#include "EngineCommon.h"
#include "engines/Lfo.h"
#include "engines/Turing.h"
#include "engines/Slew.h"
#include "engines/Random.h"
#include "engines/Acid.h"
#include "engines/AcidVel.h"

#include <cstdlib>
#include <cstring>

namespace modlab {

// New types go at the end: saved patches store the type as this number.
enum class EngineType : uint8_t { Off, Lfo, Turing, Slew, Random, Acid, AcidVel, Last };

// Every engine's own state. Exactly one member is in use: the one for Channel::type.
union EngineState {
    LfoState lfo;
    TuringState turing;
    SlewState slew;
    RandomState random;
    AcidState acid;
    AcidVelState acidVel;
};

enum EngineFlags : uint8_t {
    HasSteps = 1 << 0,      // uses stepLevel; the UI shows step LEDs and the step view
    UsesClock = 1 << 1,     // advances on clock pulses
    MidiNotes = 1 << 2,     // MIDI out plays its fired steps as notes; other engines send a CC
    UsesPatterns = 1 << 3,  // plays Channel::patterns (PATT + S1..S16); S buttons edit the pattern
    MidiGateNotes = 1 << 4, // MIDI notes end when the gate falls (else at the next step)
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
    float (*stepClocks)(const int *params);                     // step length in clocks (GLIDE's time base)
    // steps on / off (S1..S16), engines with steps only (else nullptr): whether
    // step t fires its gate this loop, and turn it on / off
    bool (*stepOn)(const EngineState &, const int *params, int step);
    void (*toggleStep)(EngineState &, const int *params, int step);
    const StateField *stateFields;                              // every field of the state struct,
    int stateFieldCount;                                        // for saving it (Snapshot.h)
    // what of the state is worth keeping across power-off: a change of this key
    // makes the SD card save it now and then (Storage.h); 0 = nothing (an LFO's
    // phase is not worth a write)
    uint32_t (*saveKey)(const EngineState &, const int *params);
    const TapInfo *taps;                                        // cross-modulation taps (TickOut::taps),
    int tapCount;                                               // at most MaxTaps
    int paramCount;                                             // NumParams (one page) .. MaxParams (two)
    EngineType linkPrev;    // the type the previous channel must run (TickIn::link); Last = none
    void (*fillPattern)(StepPattern &, Rng &, const int *params);   // random fill (UsesPatterns), else nullptr
};

#define MODLAB_FIELDS(table) table, int(sizeof(table) / sizeof(table[0]))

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
        [] (const int *) { return 1.f; },
        nullptr, nullptr,
        nullptr, 0,
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        nullptr, 0,
        NumParams, EngineType::Last, nullptr,
    },
    {
        "LFO", lfoParams, 0,
        [] (EngineState &s, uint32_t seed) { lfoInit(s.lfo, seed); },
        [] (EngineState &s) { lfoReset(s.lfo); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { lfoTick(s.lfo, in, out); },
        lfoFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *) { return 1.f; },
        nullptr, nullptr,
        MODLAB_FIELDS(lfoStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        MODLAB_FIELDS(lfoTaps),
        NumParams, EngineType::Last, nullptr,
    },
    {
        "TURING", turingParams, HasSteps | UsesClock | MidiNotes,
        [] (EngineState &s, uint32_t seed) { turingInit(s.turing, seed); },
        [] (EngineState &s) { turingReset(s.turing); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { turingTick(s.turing, in, out); },
        turingFormat,
        [] (const EngineState &s) { return s.turing.step; },
        [] (const int *p) { return p[TmLength]; },
        [] (const int *p) {
            const ClockRatio &r = turingRates[clampi(p[TmRate], 0, TuringRateCount - 1)];
            return float(r.num) / r.den;
        },
        [] (const EngineState &s, const int *p, int t) { return turingStepOn(s.turing, p, t); },
        [] (EngineState &s, const int *p, int t) { turingToggleStep(s.turing, p, t); },
        MODLAB_FIELDS(turingStateFields),
        [] (const EngineState &s, const int *p) -> uint32_t { return turingSaveKey(s.turing, p); },
        MODLAB_FIELDS(turingTaps),
        NumParams, EngineType::Last, nullptr,
    },
    {
        "SLEW", slewParams, UsesClock,
        [] (EngineState &s, uint32_t seed) { slewInit(s.slew, seed); },
        [] (EngineState &s) { slewReset(s.slew); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { slewTick(s.slew, in, out); },
        slewFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *p) { return float(p[SlMode] == SlewStep ? p[SlDiv] : 1); },
        nullptr, nullptr,
        MODLAB_FIELDS(slewStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        nullptr, 0,
        NumParams, EngineType::Last, nullptr,
    },
    {
        "RANDOM", randomParams, UsesClock,
        [] (EngineState &s, uint32_t seed) { randomInit(s.random, seed); },
        [] (EngineState &s) { randomReset(s.random); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { randomTick(s.random, in, out); },
        randomFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *p) { return float(p[RnDiv]); },
        nullptr, nullptr,
        MODLAB_FIELDS(randomStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        nullptr, 0,
        NumParams, EngineType::Last, nullptr,
    },
    {
        "303", acidParams, HasSteps | UsesClock | MidiNotes | UsesPatterns | MidiGateNotes,
        [] (EngineState &s, uint32_t seed) { acidInit(s.acid, seed); },
        [] (EngineState &s) { acidReset(s.acid); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { acidTick(s.acid, in, out); },
        acidFormat,
        [] (const EngineState &s) { return s.acid.step; },
        [] (const int *p) { return acidLength(p); },
        acidStepClocks,
        nullptr, nullptr,                                       // steps are the pattern's (Channel::stepOn)
        MODLAB_FIELDS(acidStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },   // patterns are patch data
        MODLAB_FIELDS(acidTaps),
        AcidParamCount, EngineType::Last, acidFill,
    },
    {
        "303 VEL", acidVelParams, 0,
        [] (EngineState &s, uint32_t seed) { acidVelInit(s.acidVel, seed); },
        [] (EngineState &s) { acidVelReset(s.acidVel); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { acidVelTick(s.acidVel, in, out); },
        acidVelFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *) { return 1.f; },
        nullptr, nullptr,
        MODLAB_FIELDS(acidVelStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        MODLAB_FIELDS(acidVelTaps),
        NumParams, EngineType::Acid, nullptr,
    },
};

static_assert(sizeof(engineTable) / sizeof(engineTable[0]) == size_t(EngineType::Last),
              "one engineTable row per EngineType");
static_assert(sizeof(lfoTaps) / sizeof(lfoTaps[0]) <= size_t(MaxTaps) &&
              sizeof(turingTaps) / sizeof(turingTaps[0]) <= size_t(MaxTaps) &&
              sizeof(acidTaps) / sizeof(acidTaps[0]) <= size_t(MaxTaps), "at most MaxTaps taps");
static_assert(AcidParamCount <= MaxParams, "at most MaxParams parameters");

#undef MODLAB_FIELDS

inline const EngineDesc &engineDesc(EngineType type) {
    return engineTable[int(type) < int(EngineType::Last) ? int(type) : 0];
}

// ---------------------------------------------------------------------------
// Channel: one CV + gate output pair running one engine
// ---------------------------------------------------------------------------

// GLIDE's time base while no clock period is known: the internal 8 Hz clock.
static constexpr float DefaultClockPeriod = 0.125f;

// What a channel sends on MIDI OUT (set on its MIDI page, see MidiPage.h).
// Note only for engines with MidiNotes; CC for any engine.
enum class MidiMode : uint8_t { Off, Note, Cc, Last };

struct Channel {
    // patch data: edited by the UI, saved later; independent of the engine's internals
    EngineType type = EngineType::Off;
    int params[MaxParams] = {};      // the first desc().paramCount are used
    uint8_t stepLevel[MaxSteps];     // 0..100 %, used by engines with HasSteps
    int glide = 0;                   // -100..+100 %, any engine: <0 slows rises, >0 slows falls;
                                     // |glide| = glide time as a share of one step
    ModSlot mod[MaxParams];          // cross-modulation: one source per parameter (Modulation.h)
    MidiMode midiMode = MidiMode::Cc;
    uint8_t midiChannel = 0;         // 0..15 = MIDI channels 1..16 (SharedState gives channel n MIDI channel n)
    uint8_t midiCc = 1;              // 0..119 (120..127 are channel mode messages)
    uint8_t midiVelocity = 100;      // 1..127, notes
    ModSlot midiVelocityMod;         // the velocity's source and amount (MidiPage.h noteVelocity)
    // patterns (engines with UsesPatterns), kept across type changes like the
    // stock PER|FORMER's patterns: 16 slots, the playing one, one queued to
    // take over at the end of the loop (PATT + S), and the one S1..S16 edit
    StepPattern patterns[NumPatterns];
    uint8_t pattern = 0;             // playing
    int8_t queuedPattern = -1;       // -1 = none (written by the engine task only)
    uint8_t editPattern = 0;         // edited by the S buttons (SHIFT + PATT + S); normally the playing one

    // engine-owned state (written by the engine task only)
    EngineState state;

    // last outputs
    float cv = 0.f;                  // volts, after GLIDE: what the CV jack outputs
    float rawCv = 0.f;               // volts, the engine's own output before GLIDE
    float notePitch = 0.f;           // volts, the pitch of the note playing (MIDI): rawCv, or where a slide goes
    bool gate = false;
    bool gateFell = false;           // this tick: the gate went low
    bool stepped = false;            // this tick: a step happened
    bool fired = false;              // this tick: that step fired the gate
    uint8_t events = 0;              // this tick: SeqEvent bits (sequencers)
    float stepSeconds = 0.f;         // the current step's length (sequencers)
    uint8_t stepEdits = 0;           // S taps so far (wraps): a tap is an edit to save, not a loop change
    int lastParams[MaxParams] = {};  // the params the last tick ran with (after modulation)
    float taps[MaxTaps] = {};        // the engine's taps of the last tick

    Channel() {
        for (auto &l : stepLevel) l = 100;
        std::memset(patterns, 0, sizeof(patterns));
        std::memset(&state, 0, sizeof(state));
    }

    const EngineDesc &desc() const { return engineDesc(type); }
    const ParamInfo &paramInfo(int index) const { return desc().params[clampi(index, 0, desc().paramCount - 1)]; }
    int paramCount() const { return desc().paramCount; }
    int pageCount() const { return (desc().paramCount + NumParams - 1) / NumParams; }

    void setType(EngineType t, Rng &rng) {
        type = t;
        for (int i = 0; i < MaxParams; ++i) params[i] = i < paramCount() ? desc().params[i].def : 0;
        // MIDI: the engine's natural mode (notes if it plays notes), unless MIDI is off
        if (midiMode != MidiMode::Off) midiMode = (desc().flags & MidiNotes) ? MidiMode::Note : MidiMode::Cc;
        std::memset(&state, 0, sizeof(state));
        desc().init(state, rng.next());
        // a sequencer starts with something to play: an empty playing pattern gets a random fill
        if (desc().fillPattern && patternEmpty(patterns[pattern])) desc().fillPattern(patterns[pattern], rng, params);
    }

    void editParam(int index, int delta) {
        if (index < 0 || index >= paramCount()) return;
        const auto &info = paramInfo(index);
        params[index] = clampi(params[index] + delta, info.min, info.max);
    }

    void reset() { desc().reset(state); }

    // Whether this channel runs an engine that links to the channel before it.
    bool linksPrev() const { return desc().linkPrev != EngineType::Last; }
    // Linked: the channel before runs the type this engine links to.
    bool linkedTo(const Channel *prev) const { return linksPrev() && prev && prev->type == desc().linkPrev; }

    // One tick. rng = nullptr runs a forecast (random events don't happen).
    // effective = the params after modulation; nullptr uses the base params.
    // clockPeriod = seconds between clocks as measured; 0 = unknown.
    // sources = NumSources volts (CV inputs, then last tick's channel outputs); nullptr = 0 V.
    // prev = the channel before, already ticked this tick (for linked engines); nullptr = none.
    void tick(float dt, int clocks, Rng *rng, const int *effective = nullptr, float clockPeriod = 0.f,
              const float *sources = nullptr, const Channel *prev = nullptr) {
        TickIn in;
        in.dt = dt;
        in.clocks = clocks;
        in.clockPeriod = clockPeriod;
        in.params = effective ? effective : params;
        in.stepLevel = stepLevel;
        in.sources = sources;
        in.rng = rng;
        in.pattern = &patterns[pattern < NumPatterns ? pattern : 0];
        LinkIn link;
        in.link = nullptr;
        if (linkedTo(prev)) {
            link.cv = prev->rawCv;
            link.gate = prev->gate;
            link.events = prev->events;
            link.stepSeconds = prev->stepSeconds;
            in.link = &link;
        }
        TickOut out;
        out.cv = 0.f;
        out.gate = false;
        out.stepped = false;
        out.fired = false;
        out.events = 0;
        out.stepSeconds = 0.f;
        out.lastStep = false;
        out.pitch = NoPitch;
        for (auto &t : out.taps) t = 0.f;
        desc().tick(state, in, out);
        for (int i = 0; i < MaxParams; ++i) lastParams[i] = in.params[i];
        for (int i = 0; i < MaxTaps; ++i) taps[i] = out.taps[i];
        rawCv = out.cv;
        notePitch = out.pitch != NoPitch ? out.pitch : out.cv;
        cv = applyGlide(out.cv, dt, in.params, clockPeriod);
        gateFell = gate && !out.gate;
        gate = out.gate;
        stepped = out.stepped;
        fired = out.fired;
        events = out.events;
        stepSeconds = out.stepSeconds;
        // a queued pattern takes over as the loop's last step starts, so that
        // step already looks ahead (ties, slides) into the new pattern's first
        if (out.lastStep && queuedPattern >= 0) {
            if (editPattern == pattern) editPattern = uint8_t(queuedPattern);
            pattern = uint8_t(queuedPattern);
            queuedPattern = -1;
        }
    }

    // Pattern switch (PATT + S): at the end of the loop, or now.
    void selectPattern(int index, bool now) {
        if (index < 0 || index >= NumPatterns) return;
        if (now || !(desc().flags & UsesPatterns)) {
            if (editPattern == pattern) editPattern = uint8_t(index);
            pattern = uint8_t(index);
            queuedPattern = -1;
        } else {
            queuedPattern = int8_t(index == pattern ? -1 : index);
        }
    }

    // GLIDE: an exponential slew on rises (glide < 0) or falls (glide > 0); the
    // other direction stays instant. Time = |glide| % of one step (step length
    // in clocks x clock period), so it settles (to ~1 %) by the next step at
    // any tempo. Uses cv, the last output, as its state.
    float applyGlide(float target, float dt, const int *p, float clockPeriod) const {
        if (glide == 0) return target;
        bool rising = target > cv;
        if (rising ? glide > 0 : glide < 0) return target;   // this direction is instant
        float period = clockPeriod > 0.f ? clockPeriod : DefaultClockPeriod;
        float time = std::abs(glide) * 0.01f * desc().stepClocks(p) * period;
        float tau = time * (1.f / 5.f);                       // 5 time constants: within ~1 %
        if (tau < 1e-4f) return target;
        return cv + (target - cv) * (1.f - std::exp(-dt / tau));
    }

    void editGlide(int delta) { glide = clampi(glide + delta, -100, 100); }

    int currentStep() const { return desc().currentStep(state); }
    int stepCount() const { return desc().stepCount(runParams()); }
    // the params the engine runs with: modulated, the last tick's; else the base
    const int *runParams() const {
        for (const auto &m : mod) if (m.source) return lastParams;
        return params;
    }
    // steps on / off (S1..S16): only engines with steps; toggleStep from the engine task.
    // A pattern engine's step is on if the edit pattern plays something there (not a rest).
    bool stepOn(int step) const {
        if (desc().flags & UsesPatterns) {
            return step >= 0 && step < MaxSteps && patterns[editPattern % NumPatterns].time[step] != 0;
        }
        return desc().stepOn && desc().stepOn(state, runParams(), step);
    }
    void toggleStep(int step) {
        if (!desc().toggleStep) return;
        desc().toggleStep(state, runParams(), step);
        ++stepEdits;
    }
    void formatParam(int index, char *buf, int len) const {
        if (index < 0 || index >= paramCount()) { snprintf(buf, len, "-"); return; }
        desc().format(index, params[index], buf, len);
    }
};

// Whether channel `index` may run type t: an engine that links to the channel
// before (303 VEL) only where that channel runs its partner. CH1 never.
inline bool engineAllowed(const Channel *channels, int index, EngineType t) {
    EngineType need = engineDesc(t).linkPrev;
    return need == EngineType::Last || (index > 0 && channels[index - 1].type == need);
}

// The type `steps` places away from channel `index`'s type in the list
// (encoder held + turn), skipping types it may not run; it stops at the ends.
inline EngineType stepEngineType(const Channel *channels, int index, int steps) {
    int t = int(channels[index].type);
    int dir = steps > 0 ? 1 : -1;
    for (int n = std::abs(steps); n > 0; --n) {
        int next = t + dir;
        while (next >= 0 && next < int(EngineType::Last) && !engineAllowed(channels, index, EngineType(next))) next += dir;
        if (next < 0 || next >= int(EngineType::Last)) break;
        t = next;
    }
    return EngineType(t);
}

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
// at (k + 1) * dt seconds from now. The channel itself is not changed. The
// sources are assumed to stay where they are now (nullptr = 0 V), and so are
// modulated params: a modulated channel runs on with the params of its last tick.
// prev = the channel before, for an engine linked to it (copied and run
// alongside, first, as the engine task does); nullptr = none.
inline void forecast(Channel ch, const ClockForecast &clock, float dt, float *out, int count,
                     const float *sources = nullptr, const Channel *prev = nullptr) {
    bool modulated = false;
    for (const auto &slot : ch.mod) if (slot.source) modulated = true;
    int held[MaxParams];
    for (int i = 0; i < MaxParams; ++i) held[i] = ch.lastParams[i];
    if (ch.linkedTo(prev)) {
        Channel p = *prev;
        bool pmod = false;
        for (const auto &slot : p.mod) if (slot.source) pmod = true;
        int pheld[MaxParams];
        for (int i = 0; i < MaxParams; ++i) pheld[i] = p.lastParams[i];
        for (int k = 0; k < count; ++k) {
            int clocks = clocksBetween(clock, k * dt, (k + 1) * dt);
            p.tick(dt, clocks, nullptr, pmod ? pheld : nullptr, clock.period, sources);
            ch.tick(dt, clocks, nullptr, modulated ? held : nullptr, clock.period, sources, &p);
            out[k] = ch.cv;
        }
        return;
    }
    for (int k = 0; k < count; ++k) {
        ch.tick(dt, clocksBetween(clock, k * dt, (k + 1) * dt), nullptr, modulated ? held : nullptr, clock.period, sources);
        out[k] = ch.cv;
    }
}

} // namespace modlab
