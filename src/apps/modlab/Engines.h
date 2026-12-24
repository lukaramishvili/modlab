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
#include "engines/AcidGen.h"
#include "engines/AcidVel.h"
#include "engines/Chain.h"

#include <utility>
#include <cstdlib>
#include <cstring>

namespace modlab {

// New types go at the end: saved patches store the type as this number.
enum class EngineType : uint8_t { Off, Lfo, Turing, Slew, Random, Acid, AcidVel, Chain, Last };

// Every engine's own state. Exactly one member is in use: the one for Channel::type.
union EngineState {
    LfoState lfo;
    TuringState turing;
    SlewState slew;
    RandomState random;
    AcidState acid;
    AcidVelState acidVel;
    ChainState chain;
};

enum EngineFlags : uint8_t {
    HasSteps = 1 << 0,      // uses stepLevel; the UI shows step LEDs and the step view
    UsesClock = 1 << 1,     // advances on clock pulses
    MidiNotes = 1 << 2,     // MIDI's natural mode is NOTE (else CC); every engine can play notes
    NoteGates = 1 << 3,     // its own gate can play the notes (stepped/fired): THRESH offers GATE
    UsesPatterns = 1 << 4,  // plays Channel::patterns (PATT + S1..S16)
    MidiGateNotes = 1 << 5, // with THRESH GATE, a note also ends when the gate falls (else at the next step)
    EditsNotes = 1 << 6,    // the S buttons edit the pattern's steps as 303 notes; roots (PREV / NEXT) and GEN (PERF)
};

// Everything about one engine type.
struct EngineDesc {
    const char *name;
    const ParamInfo *params;                                    // NumParams entries
    uint8_t flags;
    void (*init)(EngineState &, uint32_t seed);                 // after the state is zeroed
    void (*reset)(EngineState &, const int *params);            // RST IN, SHIFT + PLAY, power-up
    void (*tick)(EngineState &, const TickIn &, TickOut &);
    void (*format)(int param, int value, char *buf, int len);
    int (*currentStep)(const EngineState &);                    // -1 before the first step, or if there are none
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
    // the output's swing for the channel's POLAR: it moves between centre -
    // amplitude and centre + amplitude; nullptr = no fixed swing (POLAR does nothing)
    void (*swing)(const int *params, float &centre, float &amplitude);
    int paramCount;                                             // NumParams (one page) .. MaxParams (two)
    EngineType linkPrev;    // the type the previous channel must run (TickIn::link); Last = none
    void (*fillPattern)(StepPattern &, Rng &, const int *params);   // random fill (CHAIN), else nullptr (303: GEN)
    // the note the machine plays at a step on the coming loop (engines with
    // steps; for a new note edit, Channel::editStepNote), else nullptr
    float (*stepNote)(const EngineState &, const int *params, const uint8_t *stepLevel, int step);
};

#define MODLAB_FIELDS(table) table, int(sizeof(table) / sizeof(table[0]))

static const ParamInfo offParams[NumParams] = {
    { "-", 0, 0, 0 }, { "-", 0, 0, 0 }, { "-", 0, 0, 0 }, { "-", 0, 0, 0 }, { "-", 0, 0, 0 },
};

static const EngineDesc engineTable[] = {
    {
        "OFF", offParams, 0,
        [] (EngineState &, uint32_t) {},
        [] (EngineState &, const int *) {},
        [] (EngineState &, const TickIn &, TickOut &out) { out.cv = 0.f; out.gate = false; },
        [] (int, int, char *buf, int len) { stbsp_snprintf(buf, len, "-"); },
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *) { return 1.f; },
        nullptr, nullptr,
        nullptr, 0,
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        nullptr, 0,
        nullptr,                                                // no swing: POLAR does nothing
        NumParams, EngineType::Last, nullptr,
    },
    {
        "LFO", lfoParams, NoteGates,
        [] (EngineState &s, uint32_t seed) { lfoInit(s.lfo, seed); },
        [] (EngineState &s, const int *) { lfoReset(s.lfo); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { lfoTick(s.lfo, in, out); },
        lfoFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *) { return 1.f; },
        nullptr, nullptr,
        MODLAB_FIELDS(lfoStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        MODLAB_FIELDS(lfoTaps),
        [] (const int *p, float &c, float &a) { c = p[LfoOffset] * 0.1f; a = p[LfoDepth] * 0.1f; },
        NumParams, EngineType::Last, nullptr,
    },
    {
        "TURING", turingParams, HasSteps | UsesClock | MidiNotes | NoteGates,
        [] (EngineState &s, uint32_t seed) { turingInit(s.turing, seed); },
        [] (EngineState &s, const int *p) { turingReset(s.turing, p); },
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
        nullptr,
        NumParams, EngineType::Last, nullptr,
        [] (const EngineState &s, const int *p, const uint8_t *levels, int t) { return turingStepNote(s.turing, p, levels, t); },
    },
    {
        "SLEW", slewParams, UsesClock,
        [] (EngineState &s, uint32_t seed) { slewInit(s.slew, seed); },
        [] (EngineState &s, const int *) { slewReset(s.slew); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { slewTick(s.slew, in, out); },
        slewFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *p) { return float(p[SlMode] == SlewStep ? p[SlDiv] : 1); },
        nullptr, nullptr,
        MODLAB_FIELDS(slewStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        nullptr, 0,
        nullptr,
        NumParams, EngineType::Last, nullptr,
    },
    {
        "RANDOM", randomParams, UsesClock | NoteGates,
        [] (EngineState &s, uint32_t seed) { randomInit(s.random, seed); },
        [] (EngineState &s, const int *) { randomReset(s.random); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { randomTick(s.random, in, out); },
        randomFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *) { return 1.f; },
        nullptr, nullptr,
        MODLAB_FIELDS(randomStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        nullptr, 0,
        [] (const int *p, float &c, float &a) { randomSwing(p, c, a); },
        NumParams, EngineType::Last, nullptr,
    },
    {
        "303", acidParams, HasSteps | UsesClock | MidiNotes | NoteGates | UsesPatterns | MidiGateNotes | EditsNotes,
        [] (EngineState &s, uint32_t seed) { acidInit(s.acid, seed); },
        [] (EngineState &s, const int *) { acidReset(s.acid); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { acidTick(s.acid, in, out); },
        acidFormat,
        [] (const EngineState &s) { return s.acid.step; },
        [] (const int *p) { return acidLength(p); },
        acidStepClocks,
        nullptr, nullptr,                                       // steps are the pattern's (Channel::stepOn)
        MODLAB_FIELDS(acidStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },   // patterns are patch data
        MODLAB_FIELDS(acidTaps),
        nullptr,                                                // a pitch: POLAR does nothing
        AcidParamCount, EngineType::Last, nullptr,              // GEN writes its patterns (Channel::generate)
    },
    {
        "303 VEL", acidVelParams, 0,
        [] (EngineState &s, uint32_t seed) { acidVelInit(s.acidVel, seed); },
        [] (EngineState &s, const int *) { acidVelReset(s.acidVel); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { acidVelTick(s.acidVel, in, out); },
        acidVelFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *) { return 1.f; },
        nullptr, nullptr,
        MODLAB_FIELDS(acidVelStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },
        MODLAB_FIELDS(acidVelTaps),
        nullptr,                                                // 0..5 V velocity: POLAR does nothing
        NumParams, EngineType::Acid, nullptr,
    },
    {
        "CHAIN", chainParams, UsesClock | NoteGates | UsesPatterns | MidiGateNotes,
        [] (EngineState &s, uint32_t seed) { chainInit(s.chain, seed); },
        [] (EngineState &s, const int *) { chainReset(s.chain); },
        [] (EngineState &s, const TickIn &in, TickOut &out) { chainTick(s.chain, in, out); },
        chainFormat,
        [] (const EngineState &) { return -1; },
        [] (const int *) { return 0; },
        [] (const int *p) { return float(chainLengthUnits(p[ChLength])) / ChainUnits; },
        nullptr, nullptr,
        MODLAB_FIELDS(chainStateFields),
        [] (const EngineState &, const int *) -> uint32_t { return 0; },   // chains are patch data
        nullptr, 0,
        nullptr,                                                // BIPOL instead of POLAR
        NumParams, EngineType::Last, chainFill,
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
// The channel strip (hold T1..T8): settings every channel has, whatever its mode.
enum StripField { StripGlide, StripPolar, StripLevel, StripFieldCount };
static const char *const stripNames[StripFieldCount] = { "GLIDE", "POLAR", "LEVEL" };
enum ChannelPolar : uint8_t { PolarBi, PolarUni, PolarLast };

// NOTE or CC for any engine (OFF sends nothing).
enum class MidiMode : uint8_t { Off, Note, Cc, Last };

// NOTE mode's THRESH (Channel::midiThreshold): tenths of a volt, -50..+50: a
// note sounds while the CV is above it. MidiThresholdGate: the engine's own
// gate plays the notes (engines with NoteGates: TURING's fired steps, the LFO's WIDTH).
static constexpr int MidiThresholdGate = -51;
static constexpr int MidiThresholdMin = -50;
static constexpr int MidiThresholdMax = 50;
static constexpr float MidiThresholdHysteresis = 0.05f;   // volts below THRESH to end a note

struct Channel {
    // patch data: edited by the UI, saved later; independent of the engine's internals
    EngineType type = EngineType::Off;
    int params[MaxParams] = {};      // the first desc().paramCount are used
    uint8_t stepLevel[MaxSteps];     // 0..100 %, used by engines with HasSteps
    // the user's step edits on top of the machine (TURING; S1..S16): kept
    // until cleared, and when the mode changes
    uint8_t stepGate[MaxSteps];      // StepGate: the machine's, forced on, forced off
    int8_t stepNote[MaxSteps];       // a note of your own, semitones from 0 V; StepNoteNone = the machine's
    int glide = 0;                   // -100..+100 %, any engine: <0 slows rises, >0 slows falls;
                                     // |glide| = glide time as a share of one step
    // the channel strip (hold T + F1..F3): GLIDE above, and the output stage
    uint8_t polar = 0;               // ChannelPolar: BI as the engine makes it, UNI moved above its centre
    int level = 100;                 // -100..+100 %: output scaling (negative inverts)
    ModSlot mod[MaxParams];          // cross-modulation: one source per parameter (Modulation.h)
    MidiMode midiMode = MidiMode::Cc;
    uint8_t midiChannel = 0;         // 0..15 = MIDI channels 1..16 (SharedState gives channel n MIDI channel n)
    uint8_t midiCc = 1;              // 0..119 (120..127 are channel mode messages)
    uint8_t midiVelocity = 100;      // 1..127, notes
    ModSlot midiVelocityMod;         // the velocity's source and amount (MidiPage.h noteVelocity)
    int midiThreshold = 0;           // NOTE: THRESH, tenths of a volt, or MidiThresholdGate
    // patterns (engines with UsesPatterns), the current mode's own (swapPatterns
    // changes them with the mode): 16 slots, the playing one, one queued to
    // take over at the end of the loop (PATT + S), and the one S1..S16 edit
    StepPattern patterns[NumPatterns];
    uint8_t pattern = 0;             // playing
    int8_t queuedPattern = -1;       // -1 = none (written by the engine task only)
    uint8_t editRoot = 0;            // the root of the edit pattern the screen shows (PREV / NEXT), 0 = ROOT
    uint8_t editPattern = 0;         // edited by the S buttons (SHIFT + PATT + S); normally the playing one
    GenSettings gen;                 // GEN's settings (303)
    EngineType patternsOf = EngineType::Last;   // the mode the slots belong to; Last = none yet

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
    // MIDI notes (NOTE mode), from THRESH or the engine's gate: this tick a note
    // starts / ends; one sounding now at the pitch noteCv (volts)
    bool noteStart = false;
    bool noteEnd = false;
    bool noteOn = false;
    float noteCv = 0.f;
    bool noteAbove = false;          // THRESH: the CV was above it last tick
    uint8_t stepEdits = 0;           // S taps so far (wraps): a tap is an edit to save, not a loop change
    int lastParams[MaxParams] = {};  // the params the last tick ran with (after modulation)
    float taps[MaxTaps] = {};        // the engine's taps of the last tick

    Channel() {
        for (auto &l : stepLevel) l = 100;
        std::memset(stepGate, 0, sizeof(stepGate));
        for (auto &n : stepNote) n = StepNoteNone;
        std::memset(patterns, 0, sizeof(patterns));
        std::memset(&state, 0, sizeof(state));
    }

    const EngineDesc &desc() const { return engineDesc(type); }
    const ParamInfo &paramInfo(int index) const { return desc().params[clampi(index, 0, desc().paramCount - 1)]; }
    int paramCount() const { return desc().paramCount; }
    int pageCount() const { return (desc().paramCount + NumParams - 1) / NumParams; }

    // The slots belong to one mode: before this, swapPatterns gives the channel
    // the new mode's own (without it, another mode's are dropped).
    void setType(EngineType t, Rng &rng) {
        type = t;
        if (desc().flags & UsesPatterns) {
            if (patternsOf != t && patternsOf != EngineType::Last) std::memset(patterns, 0, sizeof(patterns));
            patternsOf = t;
        }
        for (int i = 0; i < MaxParams; ++i) params[i] = i < paramCount() ? desc().params[i].def : 0;
        // MIDI: the engine's natural mode (notes if it plays notes, unless it
        // prefers CC like the LFO), unless MIDI is off
        if (midiMode != MidiMode::Off) midiMode = (desc().flags & MidiNotes) ? MidiMode::Note : MidiMode::Cc;
        // THRESH: the engine's own gate where it has one, else 0 V
        midiThreshold = (desc().flags & NoteGates) ? MidiThresholdGate : 0;
        noteStart = noteEnd = noteOn = noteAbove = false;
        std::memset(&state, 0, sizeof(state));
        desc().init(state, rng.next());
        gen = GenSettings();
    }

    void editParam(int index, int delta) {
        if (index < 0 || index >= paramCount()) return;
        const auto &info = paramInfo(index);
        params[index] = clampi(params[index] + delta, info.min, info.max);
    }

    void reset() { desc().reset(state, runParams()); }

    // Whether this channel runs an engine that links to the channel before it.
    bool linksPrev() const { return desc().linkPrev != EngineType::Last; }
    // Linked: the channel before runs the type this engine links to.
    bool linkedTo(const Channel *prev) const { return linksPrev() && prev && prev->type == desc().linkPrev; }

    // One tick. rng = nullptr runs a forecast (random events don't happen).
    // effective = the params after modulation; nullptr uses the base params.
    // clockPeriod = seconds between clocks as measured; 0 = unknown.
    // sources = NumSources volts (CV inputs, then last tick's channel outputs); nullptr = 0 V.
    // prev = the channel before, already ticked this tick (for linked engines); nullptr = none.
    // gates = every channel's gate of the previous tick (channelGates).
    void tick(float dt, int clocks, Rng *rng, const int *effective = nullptr, float clockPeriod = 0.f,
              const float *sources = nullptr, const Channel *prev = nullptr, uint8_t gates = 0) {
        TickIn in;
        in.dt = dt;
        in.clocks = clocks;
        in.clockPeriod = clockPeriod;
        in.params = effective ? effective : params;
        in.stepLevel = stepLevel;
        in.stepGate = stepGate;
        in.stepNote = stepNote;
        in.sources = sources;
        in.gates = gates;
        in.rng = rng;
        outputLine(in.params, in.outScale, in.outOffset);
        in.patternSlot = pattern < NumPatterns ? pattern : 0;
        in.pattern = &patterns[in.patternSlot];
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
        rawCv = outputStage(out.cv, in.params);
        notePitch = out.pitch != NoPitch ? outputStage(out.pitch, in.params) : rawCv;
        cv = applyGlide(rawCv, dt, in.params, clockPeriod);
        gateFell = gate && !out.gate;
        gate = out.gate;
        stepped = out.stepped;
        fired = out.fired;
        events = out.events;
        stepSeconds = out.stepSeconds;
        updateNotes();
        // a queued pattern takes over as the loop's last step starts, so that
        // step already looks ahead (ties, slides) into the new pattern's first
        if (out.lastStep && queuedPattern >= 0) {
            if (editPattern == pattern) setEditPattern(queuedPattern);
            pattern = uint8_t(queuedPattern);
            queuedPattern = -1;
        }
    }

    // Another edit pattern shows its first root; the same one keeps the root shown.
    void setEditPattern(int index) {
        if (index != editPattern) editRoot = 0;
        editPattern = uint8_t(index);
    }

    // The edit pattern's roots (engines with EditsNotes). PREV / NEXT: show another.
    void showRoot(int index) {
        editRoot = uint8_t(clampi(index, 0, patternRootCount(patterns[editPattern % NumPatterns]) - 1));
    }
    // SHIFT + NEXT: one more at the end, a fifth above the last (within an octave), shown.
    void addRoot() {
        StepPattern &pat = patterns[editPattern % NumPatterns];
        int n = patternRootCount(pat);
        if (n < MaxRoots) {
            pat.roots[n - 1] = int8_t((patternRootOffset(pat, n - 1) + 7 + 12) % 12);
            pat.extraRoots = uint8_t(n);
        }
        showRoot(MaxRoots);
    }
    // SHIFT + PREV: the last one goes (never the first), and the new last is shown.
    void removeRoot() {
        StepPattern &pat = patterns[editPattern % NumPatterns];
        int n = patternRootCount(pat);
        if (n > 1) {
            pat.extraRoots = uint8_t(n - 2);
            pat.roots[n - 2] = 0;
        }
        showRoot(MaxRoots);
    }
    // F1 + turn on root 2 and up (root 1 is the ROOT parameter).
    void moveRoot(int delta) {
        StepPattern &pat = patterns[editPattern % NumPatterns];
        if (editRoot < 1 || editRoot >= patternRootCount(pat)) return;
        int8_t &r = pat.roots[editRoot - 1];
        r = int8_t(clampi(r + delta, -MaxRootOffset, MaxRootOffset));
    }

    // GEN: writes the edit pattern's steps from the settings.
    void generate() { acidGenerate(patterns[editPattern % NumPatterns], gen, params); }

    // One setting of GEN. RHYTHM TRIPLT is the 303's triplet time: TIME 3/4 and
    // LENGTH 12 while it is chosen, then back to what they were.
    void editGen(int field, int delta) {
        if (field < 0 || field >= GenFieldCount || genIdle(field, gen)) return;
        if (field == GenScale) { editParam(AcScale, delta); return; }
        const ParamInfo &info = genFields[field];
        int max = field == GenDens ? acidLength(params) : info.max;
        int old = clampi(gen.v[field], info.min, max), now = clampi(old + delta, info.min, max);
        gen.v[field] = uint8_t(now);
        if (field != GenRhythm || (old == GenTriplet) == (now == GenTriplet)) return;
        if (now == GenTriplet) {
            gen.oldTime = uint8_t(params[AcTime]);
            gen.oldLength = uint8_t(params[AcLength]);
            params[AcTime] = 1;
            params[AcLength] = GenTripletLength;
        } else {
            params[AcTime] = gen.oldTime ? 1 : 0;
            params[AcLength] = clampi(gen.oldLength, 1, MaxSteps);
        }
    }

    // Pattern switch (PATT + S): at the end of the loop, or now.
    void selectPattern(int index, bool now) {
        if (index < 0 || index >= NumPatterns) return;
        if (now || !(desc().flags & UsesPatterns)) {
            if (editPattern == pattern) setEditPattern(index);
            pattern = uint8_t(index);
            queuedPattern = -1;
        } else {
            queuedPattern = int8_t(index == pattern ? -1 : index);
        }
    }

    // Note events for MIDI out. THRESH GATE: the engine's steps (a fired step
    // starts a note, the next step ends it). A voltage: a note starts when the
    // engine's CV (before GLIDE) rises above it, and again on each clocked step
    // while above; it ends when the CV falls 0.05 V below. A note's pitch is
    // notePitch (a 303 slide: where it goes, not the glide).
    void updateNotes() {
        bool useGate = midiThreshold == MidiThresholdGate && (desc().flags & NoteGates);
        if (useGate) {
            noteStart = stepped && fired;
            noteEnd = stepped && !fired;
            // MidiGateNotes (the 303): a note also ends as the gate falls
            if ((desc().flags & MidiGateNotes) && gateFell) noteEnd = true;
            noteAbove = false;
        } else {
            float threshold = clampi(midiThreshold, MidiThresholdMin, MidiThresholdMax) * 0.1f;
            bool above = noteAbove ? rawCv > threshold - MidiThresholdHysteresis : rawCv > threshold;
            bool step = stepped && (desc().flags & UsesClock);
            noteStart = above && (!noteAbove || step);
            noteEnd = !above && noteAbove;
            noteAbove = above;
        }
        if (type == EngineType::Off) noteStart = noteEnd = false;
        if (noteStart) { noteOn = true; noteCv = notePitch; }
        else if (noteEnd) noteOn = false;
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

    // The output stage, after the engine and before GLIDE: POLAR, then LEVEL.
    // UNI moves the swing above its centre (centre .. centre + amplitude, the
    // same top); LEVEL scales the result around 0 V. BI at 100 % changes nothing.
    // Both are a straight line: v x scale + offset.
    void outputLine(const int *p, float &scale, float &offset) const {
        scale = 1.f;
        offset = 0.f;
        if (polar == PolarUni && desc().swing) {
            float centre, amplitude;
            desc().swing(p, centre, amplitude);
            scale = 0.5f;                                   // centre + (v - centre + amplitude) / 2
            offset = (centre + amplitude) * 0.5f;
        }
        if (level != 100) {
            float l = clampi(level, -100, 100) * 0.01f;
            scale *= l;
            offset *= l;
        }
    }
    float outputStage(float v, const int *p) const {
        float scale, offset;
        outputLine(p, scale, offset);
        return clampf(v * scale + offset, -5.f, 5.f);
    }

    // The channel strip: hold T1..T8, F1..F3 choose, turn edits (fine: 1 %).
    void editStrip(int field, int delta, bool fine) {
        switch (field) {
        case StripGlide: editGlide(delta * (fine ? 1 : 5)); break;
        case StripPolar: polar = uint8_t(clampi(polar + delta, 0, PolarLast - 1)); break;
        case StripLevel: level = clampi(level + delta * (fine ? 1 : 5), -100, 100); break;
        }
    }

    // the step playing; before the first clock (reset, power-up) step 1, where it waits; -1 = no steps
    int currentStep() const { return (desc().flags & HasSteps) ? std::max(0, desc().currentStep(state)) : -1; }
    int stepCount() const { return desc().stepCount(runParams()); }
    // the params the engine runs with: modulated, the last tick's; else the base
    const int *runParams() const {
        for (const auto &m : mod) if (m.source) return lastParams;
        return params;
    }
    // steps on / off (S1..S16): only engines with steps; toggleStep from the engine task.
    // A pattern engine's step is on if the edit pattern plays something there (not a rest).
    bool stepOn(int step) const {
        if (desc().flags & EditsNotes) {
            return step >= 0 && step < MaxSteps && patterns[editPattern % NumPatterns].time[step] != 0;
        }
        if (step >= 0 && step < MaxSteps && stepGate[step] != StepGateMachine) return stepGate[step] == StepGateOn;
        return machineStepOn(step);
    }
    // the machine's own gate at a step, without the user's edit
    bool machineStepOn(int step) const {
        return desc().stepOn && desc().stepOn(state, runParams(), step);
    }
    // A tap (engine task): flips the gate you hear at that step, as an edit on
    // top of the machine; back to the machine's own gate, the edit goes.
    void tapStep(int step) {
        if (!desc().stepOn || step < 0 || step >= MaxSteps) return;      // (beyond LENGTH: the engine says off)
        bool want = !stepOn(step);
        stepGate[step] = want == machineStepOn(step) ? StepGateMachine : (want ? StepGateOn : StepGateOff);
        ++stepEdits;
    }
    // SHIFT + tap (engine task): writes the flipped gate into the machine (its
    // register: the next steps' notes change too, as in a Turing machine);
    // the step's gate edit goes, its note edit stays.
    void toggleStep(int step) {
        if (!desc().toggleStep || step < 0 || step >= MaxSteps) return;
        bool want = !stepOn(step);
        stepGate[step] = StepGateMachine;
        if (machineStepOn(step) != want) desc().toggleStep(state, runParams(), step);
        ++stepEdits;
    }
    // hold S + F5: the step back to the machine (gate and note)
    void clearStepEdits(int step) {
        if (step < 0 || step >= MaxSteps) return;
        stepGate[step] = StepGateMachine;
        stepNote[step] = StepNoteNone;
    }
    bool stepEdited(int step) const {
        return step >= 0 && step < MaxSteps && (stepGate[step] != StepGateMachine || stepNote[step] != StepNoteNone);
    }
    int stepEditCount() const {
        int n = 0;
        for (int k = 0; k < stepCount() && k < MaxSteps; ++k) n += stepEdited(k);
        return n;
    }
    // The note heard at a step on the coming loop: your note, else the machine's.
    float heardStepNote(int step) const {
        if (step < 0 || step >= MaxSteps) return 0.f;
        if (stepNote[step] != StepNoteNone) return stepNote[step] / 12.f;
        return desc().stepNote ? desc().stepNote(state, runParams(), stepLevel, step) : 0.f;
    }
    // hold S + F4 + turn: the step's note. The first detent takes the previous
    // step's note (as heard); then each detent is a note of the scale.
    void editStepNote(int step, int delta) {
        if (step < 0 || step >= MaxSteps || delta == 0) return;
        int scale = type == EngineType::Turing ? runParams()[TmScale] : int(ScaleChromatic);
        int n = stepNote[step];
        if (n == StepNoteNone) {
            int len = stepCount() > 0 ? stepCount() : 1;
            n = int(std::lround(heardStepNote(((step - 1) % len + len) % len) * 12.f));
        } else {
            n = int(std::lround(scaleShift(n / 12.f, scale, delta) * 12.f));
        }
        stepNote[step] = int8_t(clampi(n, MinStepNote, MaxStepNote));
        ++stepEdits;
    }
    void formatParam(int index, char *buf, int len) const {
        if (index < 0 || index >= paramCount()) { stbsp_snprintf(buf, len, "-"); return; }
        desc().format(index, params[index], buf, len);
    }
};

// Whether channel `index` may run type t: an engine that links to the channel
// before (303 VEL) only where that channel runs its partner. CH1 never.
inline bool engineAllowed(const Channel *channels, int index, EngineType t) {
    EngineType need = engineDesc(t).linkPrev;
    return need == EngineType::Last || (index > 0 && channels[index - 1].type == need);
}

// Every channel's gate as a bit (TickIn::gates); read before the channels tick.
inline uint8_t channelGates(const Channel *channels) {
    uint8_t gates = 0;
    for (int i = 0; i < NumChannels; ++i) if (channels[i].gate) gates |= uint8_t(1 << i);
    return gates;
}

// The pattern slots of the mode a channel is not in (SharedState::parked), so
// each pattern mode has 16 slots of its own while a channel carries one set.
// One parked set is enough for the two modes with patterns, 303 and CHAIN.
struct PatternBank {
    StepPattern patterns[NumPatterns];
    uint8_t pattern = 0, editPattern = 0;
    EngineType of = EngineType::Last;       // whose slots; Last = none
    PatternBank() { std::memset(patterns, 0, sizeof(patterns)); }
};

inline void exchangePatterns(Channel &ch, PatternBank &bank) {
    for (int i = 0; i < NumPatterns; ++i) std::swap(ch.patterns[i], bank.patterns[i]);
    std::swap(ch.pattern, bank.pattern);
    std::swap(ch.editPattern, bank.editPattern);
    ch.editRoot = 0;
    std::swap(ch.patternsOf, bank.of);
    ch.queuedPattern = -1;
}

// Before the channel's mode becomes `t`: its slots are parked and it gets t's
// own (empty the first time). Modes without patterns leave them alone.
// Returns whether the slots changed.
inline bool swapPatterns(Channel &ch, PatternBank &parked, EngineType t) {
    if (!(engineDesc(t).flags & UsesPatterns) || ch.patternsOf == t) return false;
    if (ch.patternsOf == EngineType::Last && parked.of != t) return false;     // nothing to park or fetch
    exchangePatterns(ch, parked);
    if (ch.patternsOf != t) {
        std::memset(ch.patterns, 0, sizeof(ch.patterns));
        ch.pattern = ch.editPattern = 0;
        ch.patternsOf = t;
    }
    return true;
}

inline EngineType patternKind(const StepPattern &p) {
    return patternEmpty(p) ? EngineType::Last : (patternIsChain(p) ? EngineType::Chain : EngineType::Acid);
}

// After loading: whose slots these are (files don't say; the patterns do). Files
// from before each mode had its own slots can mix them: the other mode's go to `parked`.
inline void sortPatterns(Channel &ch, PatternBank &parked) {
    EngineType owner = (ch.desc().flags & UsesPatterns) ? ch.type : EngineType::Last;
    for (int i = 0; i < NumPatterns && owner == EngineType::Last; ++i) owner = patternKind(ch.patterns[i]);
    for (int i = 0; i < NumPatterns; ++i) {
        EngineType kind = patternKind(ch.patterns[i]);
        if (kind == EngineType::Last || kind == owner) continue;
        if (patternEmpty(parked.patterns[i])) parked.patterns[i] = ch.patterns[i];
        std::memset(&ch.patterns[i], 0, sizeof(StepPattern));
    }
    ch.patternsOf = owner;
    parked.of = EngineType::Last;
    for (int i = 0; i < NumPatterns && parked.of == EngineType::Last; ++i) parked.of = patternKind(parked.patterns[i]);
}

// The order of the types when choosing one (EngineType's own order is the saved
// numbering).
static const EngineType engineOrder[] = {
    EngineType::Off, EngineType::Lfo, EngineType::Chain, EngineType::Turing, EngineType::Slew,
    EngineType::Random, EngineType::Acid, EngineType::AcidVel,
};
static_assert(sizeof(engineOrder) / sizeof(engineOrder[0]) == size_t(EngineType::Last), "every type can be chosen");

// The type `steps` places away from channel `index`'s type in the list
// (encoder held + turn), skipping types it may not run; it stops at the ends.
inline EngineType stepEngineType(const Channel *channels, int index, int steps) {
    int t = 0;
    while (t + 1 < int(EngineType::Last) && engineOrder[t] != channels[index].type) ++t;
    int dir = steps > 0 ? 1 : -1;
    for (int n = std::abs(steps); n > 0; --n) {
        int next = t + dir;
        while (next >= 0 && next < int(EngineType::Last) && !engineAllowed(channels, index, engineOrder[next])) next += dir;
        if (next < 0 || next >= int(EngineType::Last)) break;
        t = next;
    }
    return engineOrder[t];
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

// A channel strip setting as text.
inline void formatStrip(const Channel &ch, int field, char *buf, int len) {
    switch (field) {
    case StripGlide:
        if (ch.glide == 0) stbsp_snprintf(buf, len, "OFF");
        else stbsp_snprintf(buf, len, "%s %d%%", ch.glide < 0 ? "RISE" : "FALL", ch.glide < 0 ? -ch.glide : ch.glide);
        return;
    case StripPolar:
        if (!ch.desc().swing) stbsp_snprintf(buf, len, "-");
        else stbsp_snprintf(buf, len, "%s", ch.polar == PolarUni ? "UNI" : "BI");
        return;
    case StripLevel: stbsp_snprintf(buf, len, "%d%%", ch.level); return;
    }
    stbsp_snprintf(buf, len, "-");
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
