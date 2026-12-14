#pragma once

// ModLab engines: platform independent, no hardware access.
// Everything here can be compiled and tested on a desktop.

#include <cstdint>
#include <cmath>
#include <cstdio>

namespace modlab {

static constexpr int NumChannels = 8;
static constexpr int NumParams = 5;
static constexpr int MaxSteps = 16;

inline float clampf(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

struct Rng {
    uint32_t s = 0x9e3779b9;
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float unit() { return (next() >> 8) * (1.f / 16777216.f); } // [0, 1)
};

enum class EngineType : uint8_t { Off, Lfo, Turing, Last };

inline const char *engineName(EngineType t) {
    switch (t) {
    case EngineType::Off:    return "OFF";
    case EngineType::Lfo:    return "LFO";
    case EngineType::Turing: return "TURING";
    default:                 return "?";
    }
}

struct ParamInfo {
    const char *name;
    int min, max, def;
};

// ---------------------------------------------------------------------------
// Parameter tables (one row of 5 per engine, mapped to F1..F5)
// ---------------------------------------------------------------------------

enum LfoParam { LfoShape, LfoRate, LfoDepth, LfoOffset, LfoWidth };
enum LfoShapeType { ShapeSine, ShapeTri, ShapeSawUp, ShapeSawDown, ShapeSquare, ShapeSampleHold, ShapeLast };

static const ParamInfo lfoParams[NumParams] = {
    { "SHAPE",  0, ShapeLast - 1, ShapeSine },
    { "RATE",   0, 127, 60 },   // exponential 0.01 Hz .. 20 Hz
    { "DEPTH",  0, 50, 50 },    // 0.0 .. 5.0 V peak
    { "OFFSET", -50, 50, 0 },   // -5.0 .. +5.0 V
    { "WIDTH",  5, 95, 50 },    // skew / pulse width in %
};

enum TuringParam { TmProb, TmLength, TmRange, TmScale, TmDiv };
enum ScaleType { ScaleOff, ScaleChromatic, ScaleMajor, ScaleMinor, ScalePentatonic, ScaleMinorPent, ScaleLast };

static const ParamInfo turingParams[NumParams] = {
    { "FLIP",   0, 100, 10 },   // chance (%) to flip the recycled bit: 0 = locked loop
    { "LENGTH", 2, MaxSteps, 8 },
    { "RANGE",  1, 50, 50 },    // 0.1 .. 5.0 V
    { "SCALE",  0, ScaleLast - 1, ScaleMinorPent },
    { "DIV",    1, 16, 1 },     // clock divider
};

inline const ParamInfo &paramInfo(EngineType type, int index) {
    static const ParamInfo none = { "-", 0, 0, 0 };
    if (type == EngineType::Lfo) return lfoParams[index];
    if (type == EngineType::Turing) return turingParams[index];
    return none;
}

inline float lfoRateHz(int raw) {
    return 0.01f * std::pow(2000.f, raw / 127.f);
}

inline void formatParam(EngineType type, int index, int v, char *buf, int len) {
    static const char *shapes[] = { "SINE", "TRI", "SAW+", "SAW-", "SQUARE", "S&H" };
    static const char *scales[] = { "OFF", "CHROM", "MAJOR", "MINOR", "PENT", "MPENT" };
    if (type == EngineType::Lfo) {
        switch (index) {
        case LfoShape:  snprintf(buf, len, "%s", shapes[v]); return;
        case LfoRate: {
            float hz = lfoRateHz(v);
            if (hz < 1.f) snprintf(buf, len, "%.2fHz", double(hz));
            else snprintf(buf, len, "%.1fHz", double(hz));
            return;
        }
        case LfoDepth:  snprintf(buf, len, "%.1fV", v * 0.1); return;
        case LfoOffset: snprintf(buf, len, "%+.1fV", v * 0.1); return;
        case LfoWidth:  snprintf(buf, len, "%d%%", v); return;
        }
    } else if (type == EngineType::Turing) {
        switch (index) {
        case TmProb:   snprintf(buf, len, v == 0 ? "LOCK" : "%d%%", v); return;
        case TmLength: snprintf(buf, len, "%d", v); return;
        case TmRange:  snprintf(buf, len, "%.1fV", v * 0.1); return;
        case TmScale:  snprintf(buf, len, "%s", scales[v]); return;
        case TmDiv:    snprintf(buf, len, "/%d", v); return;
        }
    }
    snprintf(buf, len, "-");
}

// Quantize volts (1V/oct, 0V = C) to the nearest note in a scale.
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

// ---------------------------------------------------------------------------
// Channel: one CV + gate output pair running one engine
// ---------------------------------------------------------------------------

struct Channel {
    EngineType type = EngineType::Off;
    int params[NumParams] = {};
    uint8_t stepLevel[MaxSteps];     // per-step attenuation for Turing, 0..100 %

    // runtime state (written by the engine task only)
    float phase = 0.f;
    float sampleHold = 0.f;
    uint16_t reg = 0;
    int step = 0;
    int divCounter = 0;
    int gateTimer = 0;               // ms remaining for trigger output
    float cv = 0.f;                  // current output in volts
    bool gate = false;

    Channel() { for (auto &l : stepLevel) l = 100; }

    void setType(EngineType t, Rng &rng) {
        type = t;
        for (int i = 0; i < NumParams; ++i) params[i] = paramInfo(t, i).def;
        reset();
        reg = uint16_t(rng.next());
    }

    void editParam(int index, int delta) {
        const auto &info = paramInfo(type, index);
        params[index] = clampi(params[index] + delta, info.min, info.max);
    }

    void reset() {
        phase = 0.f;
        step = 0;
        divCounter = 0;
    }

    // Called every millisecond. clocks = number of clock pulses since last call.
    // predict = true runs a forecast on a copy: random events (Turing flips,
    // S&H) are assumed not to happen, giving the most likely path.
    void tick(float dt, int clocks, Rng &rng, bool predict = false) {
        switch (type) {
        case EngineType::Off:
            cv = 0.f;
            gate = false;
            break;
        case EngineType::Lfo:
            tickLfo(dt, rng, predict);
            break;
        case EngineType::Turing:
            for (int i = 0; i < clocks; ++i) {
                if (++divCounter >= params[TmDiv]) {
                    divCounter = 0;
                    stepTuring(rng, predict);
                }
            }
            if (gateTimer > 0) --gateTimer;
            gate = gateTimer > 0;
            break;
        default:
            break;
        }
    }

    void tickLfo(float dt, Rng &rng, bool predict) {
        float prev = phase;
        phase += lfoRateHz(params[LfoRate]) * dt;
        if (phase >= 1.f) phase -= std::floor(phase);
        bool wrapped = phase < prev;

        float w = params[LfoWidth] * 0.01f;
        float p = phase;
        float y = 0.f; // bipolar -1..1
        switch (params[LfoShape]) {
        case ShapeSine:
            y = std::sin(2.f * float(M_PI) * p);
            break;
        case ShapeTri: // width moves the peak
            y = p < w ? (p / w) : (1.f - (p - w) / (1.f - w));
            y = y * 2.f - 1.f;
            break;
        case ShapeSawUp:
            y = p * 2.f - 1.f;
            break;
        case ShapeSawDown:
            y = 1.f - p * 2.f;
            break;
        case ShapeSquare:
            y = p < w ? 1.f : -1.f;
            break;
        case ShapeSampleHold:
            if (wrapped && !predict) sampleHold = rng.unit() * 2.f - 1.f;
            y = sampleHold;
            break;
        }

        cv = clampf(params[LfoOffset] * 0.1f + params[LfoDepth] * 0.1f * y, -5.f, 5.f);
        gate = p < w;
    }

    void stepTuring(Rng &rng, bool predict) {
        int len = params[TmLength];
        int bit = (reg >> (len - 1)) & 1;
        if (!predict && rng.unit() * 100.f < params[TmProb]) bit ^= 1;
        reg = uint16_t((reg << 1) | bit);

        step = (step + 1) % len;

        float value = (reg & 0xff) / 255.f;                    // 0..1
        value *= stepLevel[step] * 0.01f;                      // per-step attenuation
        float volts = value * params[TmRange] * 0.1f;          // 0..range V
        cv = clampf(quantize(volts, params[TmScale]), -5.f, 5.f);

        if (reg & 1) gateTimer = 10;                           // 10 ms trigger
    }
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
    Rng unused;
    for (int k = 0; k < count; ++k) {
        ch.tick(dt, clocksBetween(clock, k * dt, (k + 1) * dt), unused, true);
        out[k] = ch.cv;
    }
}

} // namespace modlab
