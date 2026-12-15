#pragma once

// What every ModLab engine shares: sizes, helpers, the random source, parameter
// descriptions, and the data passed into and out of an engine each tick.
// Platform independent: no hardware, no OS, no heap. C++11.

#include <cstddef>
#include <cstdint>
#include <cmath>
#include <cstdio>

namespace modlab {

static constexpr int NumChannels = 8;
static constexpr int NumParams = 5;
static constexpr int MaxSteps = 16;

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

// What an engine is given each tick.
struct TickIn {
    float dt;                   // seconds since the last tick
    int clocks;                 // raw clock pulses since the last tick; engines apply their own rates
    float clockPeriod;          // seconds between clocks as measured; 0 = unknown
    const int *params;          // NumParams effective values (base + modulation, clamped)
    const uint8_t *stepLevel;   // MaxSteps levels, 0..100 %
    const float *sources;       // NumSources volts (see above); nullptr = all 0 V
    Rng *rng;                   // nullptr = forecast: random events don't happen
    // the channel's output stage (POLAR, LEVEL) as jack volts = cv x outScale +
    // outOffset, for engines that compare their output with a threshold
    float outScale;
    float outOffset;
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
};

// ---------------------------------------------------------------------------
// Scales and quantizer (1 V/oct, 0 V = C)
// ---------------------------------------------------------------------------

enum ScaleType { ScaleOff, ScaleChromatic, ScaleMajor, ScaleMinor, ScalePentatonic, ScaleMinorPent, ScaleLast };

inline const char *scaleName(int scale) {
    static const char *names[] = { "OFF", "CHROM", "MAJOR", "MINOR", "PENT", "MPENT" };
    return names[clampi(scale, 0, ScaleLast - 1)];
}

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

} // namespace modlab
