#pragma once

// What every ModLab engine shares: sizes, helpers, the random source, parameter
// descriptions, and the data passed into and out of an engine each tick.
// Platform independent: no hardware, no OS, no heap. C++11.

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstdio>

// All text formatting in ModLab goes through stb_sprintf (stbsp_snprintf), never
// the C library's snprintf: the firmware links newlib-nano, whose printf has no
// floats (%f, %g print nothing). stb_sprintf prints them, uses no heap and is
// safe from any task. Built once in src/libs/stb/stb_sprintf.c.
#include "../../libs/stb/stb_sprintf.h"

namespace modlab {

static constexpr int NumChannels = 8;
static constexpr int NumParams = 5;         // parameters per page (F1..F5)
static constexpr int MaxParams = 10;        // at most 2 pages (PAGE switches); EngineDesc::paramCount
static constexpr int MaxSteps = 16;
static constexpr int NumPatterns = 16;      // pattern slots per channel (PATT + S1..S16)

// Voltages an engine can follow (SLEW's SOURCE, later cross-modulation):
// the 4 CV inputs, then the 8 channel outputs of the previous tick. Reading
// the previous tick makes the order of the channels irrelevant and keeps a
// channel that follows itself from feeding back within a tick.
static constexpr int NumCvInputs = 4;
static constexpr int SourceCh0 = NumCvInputs;           // CH1's output
static constexpr int NumSources = NumCvInputs + NumChannels;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Rng {
    uint32_t s = 0x9e3779b9;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float unit() { return (next() >> 8) * (1.f / 16777216.f); } // [0, 1)
};

// One parameter: an int edited with the encoder, converted to units where used.
struct ParamInfo {
    const char *name;   // at most 6 characters (fits a 51 px column)
    int min, max, def;
};

// One field of an engine's state struct, so the state can be saved and loaded
// by name (see Snapshot.h). Every engine lists all of its state fields.
struct StateField {
    enum Kind : uint8_t { Float, Int, U16, Bool };
    const char *name;
    Kind kind;
    uint16_t offset;    // offsetof(<Engine>State, field)
};

// One stored pattern of a sequencer engine (the 303): a pitch list and a
// time list, one byte per entry, meaning defined by the engine. A time byte of
// 0 is a rest for every engine, so a zeroed pattern is empty (silent).
// The 303 also plays it through a list of roots, one loop each: the channel's
// ROOT, then `extraRoots` more, each as semitones from ROOT. Zeroed: ROOT alone.
static constexpr int MaxRoots = 16;
static constexpr int MaxRootOffset = 12;

struct StepPattern {
    uint8_t pitch[MaxSteps];
    uint8_t time[MaxSteps];
    uint8_t extraRoots;             // 0..MaxRoots - 1
    int8_t roots[MaxRoots - 1];     // -MaxRootOffset..MaxRootOffset
};

inline int patternRootCount(const StepPattern &p) { return 1 + clampi(p.extraRoots, 0, MaxRoots - 1); }
// Root `index`'s semitones from the channel's ROOT; 0 for the first (and before it, -1).
inline int patternRootOffset(const StepPattern &p, int index) {
    return index > 0 && index < patternRootCount(p) ? p.roots[index - 1] : 0;
}

inline bool patternEmpty(const StepPattern &p) {
    for (auto t : p.time) if (t) return false;
    return true;
}

// Sequencer events of a tick (TickOut::events), for a linked channel
// (EngineDesc::linkPrev) and MIDI. Engines without steps leave them 0.
enum SeqEvent : uint8_t {
    EvStep   = 1 << 0,      // a step started this tick
    EvNote   = 1 << 1,      // that step is a note (it has a pitch); else a tie or a rest
    EvAttack = 1 << 2,      // that note starts a new envelope (not slid into)
    EvAccent = 1 << 3,      // the accent line (held, not only on the step)
    EvSlide  = 1 << 4,      // the slide line: the current note slides into the next
    EvRest   = 1 << 5,      // that step is a rest
    EvLegato = 1 << 6,      // that note was slid into from a different pitch (MIDI: overlap)
};

// What a linked channel sees of the channel before it (this tick, already ticked).
struct LinkIn {
    float cv;
    bool gate;
    uint8_t events;         // SeqEvent bits
    float stepSeconds;      // the length of its current step
};

// What an engine is given each tick.
struct TickIn {
    float dt;                   // seconds since the last tick
    int clocks;                 // raw clock pulses since the last tick; engines apply their own rates
    float clockPeriod;          // seconds between clocks as measured; 0 = unknown
    const int *params;          // MaxParams effective values (base + modulation, clamped)
    const uint8_t *stepLevel;   // MaxSteps levels, 0..100 %
    // the user's step edits, on top of the machine (S1..S16): a gate forced on /
    // off (StepGate), a note of your own (semitones from 0 V, StepNoteNone =
    // the machine's); nullptr = none
    const uint8_t *stepGate;
    const int8_t *stepNote;
    const float *sources;       // NumSources volts (see above); nullptr = all 0 V
    Rng *rng;                   // nullptr = forecast: random events don't happen
    const StepPattern *pattern; // the channel's playing pattern (engines with UsesPatterns)
    int patternSlot;            // which slot that is: a change means another pattern took over
    const LinkIn *link;         // the previous channel, if this engine links to it (linkPrev); else nullptr
    // the channel's output stage (POLAR, LEVEL) as jack volts = cv x outScale +
    // outOffset, for engines that compare their output with a threshold
    float outScale;
    float outOffset;
    uint8_t gates;              // the channels' gates of the previous tick, bit n = CH n+1 (CHAIN's TRIG)
};

// One parameter's cross-modulation: a source (Modulation.h's SourceId, 0 =
// none) and an amount, -100..+100 %.
struct ModSlot {
    uint8_t source = 0;
    int8_t amount = 0;
};

// Extra signals an engine offers as cross-modulation sources ("taps", e.g. an
// LFO's phase), declared in its EngineDesc::taps.
static constexpr int MaxTaps = 4;

struct TapInfo {
    const char *name;           // picker title, at most 6 characters
    char tag;                   // the source tag after the channel number ("1P")
    bool bipolar;               // value -1..1; else 0..1
};

// What an engine produces each tick.
struct TickOut {
    float cv;                   // volts
    bool gate;
    bool stepped;               // a step happened this tick (clocked engines)
    bool fired;                 // that step fired the gate (a new note, for MIDI out)
    float taps[MaxTaps];        // the engine's taps, in its TapInfo order (zeroed before the tick)
    uint8_t events;             // SeqEvent bits (zeroed before the tick)
    float stepSeconds;          // the current step's length (sequencers), else 0
    bool lastStep;              // this tick entered the loop's last step: a queued pattern takes over
    float pitch;                // the note's pitch for MIDI, volts, if not cv (a 303 gliding to it);
                                // NoPitch = cv
};

static constexpr float NoPitch = 1e9f;

// ---------------------------------------------------------------------------
// Scales and quantizer (1 V/oct, 0 V = C)
// ---------------------------------------------------------------------------

enum ScaleType { ScaleOff, ScaleChromatic, ScaleMajor, ScaleMinor, ScalePentatonic, ScaleMinorPent, ScaleLast };

inline const char *scaleName(int scale) {
    static const char *names[] = { "OFF", "CHROM", "MAJOR", "MINOR", "PENT", "MPENT" };
    return names[clampi(scale, 0, ScaleLast - 1)];
}

// A step's gate as the user set it: the machine's, or forced on / off.
enum StepGate : uint8_t { StepGateMachine, StepGateOn, StepGateOff, StepGateLast };
// A step's note as the user set it: semitones from 0 V (C4), -60..+60 (+-5 V),
// or StepNoteNone: the machine's note.
static constexpr int StepNoteNone = -128;
static constexpr int MinStepNote = -60;
static constexpr int MaxStepNote = 60;

// Quantize volts to the nearest note in a scale.
inline float quantize(float volts, int scale) {
    static const uint16_t masks[] = {
        0xfff,                       // off (unused)
        0xfff,                       // chromatic
        0b101010110101,              // major      (bit n = semitone n)
        0b010110101101,              // minor
        0b001010010101,              // pentatonic
        0b010010101001,              // minor pentatonic
    };
    if (scale == ScaleOff) return volts;
    uint16_t mask = masks[scale];
    int semis = int(std::floor(volts * 12.f + 0.5f));
    // search outward for the nearest semitone contained in the scale
    for (int d = 0; d < 12; ++d) {
        for (int sgn = -1; sgn <= 1; sgn += 2) {
            int s = semis + sgn * d;
            int pc = ((s % 12) + 12) % 12;
            if (mask & (1 << pc)) return s / 12.f;
        }
    }
    return semis / 12.f;
}

// Moves a note (volts, on the scale already) by `degrees` notes of the scale;
// SCALE OFF moves by semitones.
inline float scaleShift(float volts, int scale, int degrees) {
    if (degrees == 0) return volts;
    int semis = int(std::floor(volts * 12.f + 0.5f));
    if (scale <= ScaleChromatic) return volts + degrees / 12.f;
    int dir = degrees > 0 ? 1 : -1;
    for (int n = degrees * dir; n > 0; --n) {
        // the next semitone of the scale in that direction (at most 12 away)
        for (int d = 1; d <= 12; ++d) {
            if (quantize((semis + dir * d) / 12.f, scale) * 12.f == float(semis + dir * d)) { semis += dir * d; break; }
        }
    }
    return semis / 12.f;
}

} // namespace modlab
