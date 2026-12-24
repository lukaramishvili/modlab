#pragma once

// CHAIN: clocked waveforms, after the Acid Rain Maestro. A channel loops one
// waveform (WAVE) at one length (LENGTH), or a chain of up to 32 waveforms,
// each with its own length. See doc/modlab/modes/chain.md.
//
// Everything is locked to the clock: the position is the clocks counted since
// the last reset, modulo the chain's length. Changing the waveform, a length
// or the whole chain while it plays never loses the beat.
//
// Lengths are whole numbers of 1/12 clock ("units"), so triplets and dotted
// lengths add up exactly and a loop never drifts. One clock = one step = a 16th.
//
// A chain is stored in one of the channel's pattern slots (StepPattern), as up
// to 16 runs of equal neighbours: time[k] = 0x80 | length code (0 = the end),
// pitch[k] = the waveform, SMOOTH, BIPOLAR and how often it repeats. The 0x80 bit
// tells a chain from a 303 pattern: each mode has its own slots (swapPatterns).

#include "../EngineCommon.h"

namespace modlab {

enum ChainParam { ChWave, ChLength, ChSmooth, ChBipolar, ChTrig };
enum ChainWave { WaveHigh, WaveLow, WaveSquare, WaveRandom, WaveRampUp, WaveRampDown, WaveTriangle, WaveInvTriangle, ChainWaveCount };

// Length codes: base x 3 + modifier. Bases 0..4 are 1/32 .. 1/2 (half a step ..
// 8 steps); 5..9 are the same names with SLOW on, 1/2 .. 1/32 (8 .. 128 steps).
enum ChainMod { ModTriplet, ModPlain, ModDot, ChainModCount };      // x 2/3, x 1, x 3/2
static constexpr int ChainBaseCount = 10;
static constexpr int ChainLengthCount = ChainBaseCount * ChainModCount;
static constexpr int ChainLengthChannel = 31;       // in a chain: the channel's own LENGTH
static constexpr int ChainUnits = 12;               // per clock
static constexpr int ChainMaxSegments = 32;
static constexpr int ChainMaxRepeats = 8;           // per run

inline int chainLengthCode(int base, int mod) { return base * ChainModCount + mod; }
inline int chainLengthBase(int code) { return clampi(code, 0, ChainLengthCount - 1) / ChainModCount; }
inline int chainLengthMod(int code) { return clampi(code, 0, ChainLengthCount - 1) % ChainModCount; }
inline bool chainLengthSlow(int code) { return chainLengthBase(code) >= 5; }
inline int chainLengthUnits(int code) {
    static const int bases[ChainBaseCount] = { 6, 12, 24, 48, 96, 96, 192, 384, 768, 1536 };
    int u = bases[chainLengthBase(code)];
    int mod = chainLengthMod(code);
    return mod == ModTriplet ? u * 2 / 3 : (mod == ModDot ? u * 3 / 2 : u);
}
// The length buttons: button 0..4 = 1/2, 1/4, 1/8, 1/16, 1/32.
inline int chainLengthButton(int code) { int b = chainLengthBase(code); return b >= 5 ? b - 5 : 4 - b; }
inline int chainWithButton(int code, int button) {
    return chainLengthCode(chainLengthSlow(code) ? 5 + button : 4 - button, chainLengthMod(code));
}
inline int chainToggleSlow(int code) { return chainLengthCode(9 - chainLengthBase(code), chainLengthMod(code)); }
inline int chainToggleMod(int code, int mod) {
    return chainLengthCode(chainLengthBase(code), chainLengthMod(code) == mod ? int(ModPlain) : mod);
}

static constexpr int ChainTrigCount = 1 + NumCvInputs + NumChannels;    // OFF, CV1..4 IN, CH1..8 gates

static const ParamInfo chainParams[NumParams] = {
    { "WAVE",   0, ChainWaveCount - 1, WaveRampDown },
    { "LENGTH", 0, ChainLengthCount - 1, 3 * ChainModCount + ModPlain },    // 1/4: 4 steps, a beat
    { "SMOOTH", 0, 1, 0 },
    { "BIPOL",  0, 1, 0 },                  // off: 0..5 V, on: -5..5 V
    { "TRIG",   0, ChainTrigCount - 1, 0 }, // OFF = loop, else one waveform per trigger
};

// ---------------------------------------------------------------------------
// The chain as stored
// ---------------------------------------------------------------------------

static constexpr uint8_t ChainMark = 0x80;          // in time[]
static constexpr uint8_t ChainWaveMask = 0x07;      // in pitch[]
static constexpr uint8_t ChainSmoothBit = 0x08;
static constexpr uint8_t ChainBipolarBit = 0x10;

inline bool patternIsChain(const StepPattern &p) { return p.time[0] & ChainMark; }
inline uint8_t chainWaveByte(int wave, bool smooth, bool bipolar) {
    return uint8_t((wave & ChainWaveMask) | (smooth ? ChainSmoothBit : 0) | (bipolar ? ChainBipolarBit : 0));
}

struct ChainRun {
    int wave;
    bool smooth, bipolar;
    int units;          // length of one segment
    int repeats;
};

// Run k as it plays with these params; false after the last. Without a chain
// (pat null, empty or a 303 pattern) there is one run: the channel's own waveform.
inline bool chainRun(const StepPattern *pat, const int *p, int k, ChainRun &run) {
    if (!pat || !patternIsChain(*pat)) {
        if (k > 0) return false;
        run.wave = clampi(p[ChWave], 0, ChainWaveCount - 1);
        run.smooth = p[ChSmooth];
        run.bipolar = p[ChBipolar];
        run.units = chainLengthUnits(p[ChLength]);
        run.repeats = 1;
        return true;
    }
    if (k >= MaxSteps || !(pat->time[k] & ChainMark)) return false;
    int code = pat->time[k] & 0x1f;
    uint8_t w = pat->pitch[k];
    run.wave = w & ChainWaveMask;
    run.smooth = (w & ChainSmoothBit) || p[ChSmooth];
    run.bipolar = (w & ChainBipolarBit) || p[ChBipolar];
    run.units = chainLengthUnits(code >= ChainLengthCount ? p[ChLength] : code);
    run.repeats = (w >> 5) + 1;
    return true;
}

// The whole loop: its segments and length.
inline void chainMeasure(const StepPattern *pat, const int *p, int &count, int &units) {
    count = units = 0;
    ChainRun run = {};
    for (int k = 0; chainRun(pat, p, k, run); ++k) { count += run.repeats; units += run.repeats * run.units; }
}

// The segment playing at `pos` (units from the loop's start): its run, index and start.
inline void chainFind(const StepPattern *pat, const int *p, int pos, ChainRun &run, int &index, int &start) {
    index = start = 0;
    ChainRun r = {};
    for (int k = 0; chainRun(pat, p, k, r); ++k) {
        run = r;
        int n = (pos - start) / r.units;
        if (n < r.repeats) { index += n; start += n * r.units; return; }
        index += r.repeats;
        start += r.repeats * r.units;
    }
    --index;                                // past the end: the last one
    start -= run.units;
}

// Segment `index` (0..count - 1): its run and start.
inline void chainSegment(const StepPattern *pat, const int *p, int index, ChainRun &run, int &start) {
    start = 0;
    ChainRun r = {};
    for (int k = 0; chainRun(pat, p, k, r); ++k) {
        run = r;
        if (index < r.repeats) { start += index * r.units; return; }
        index -= r.repeats;
        start += r.repeats * r.units;
    }
    start -= run.units;
}

// Building a chain: one more segment at the end. False if it's full (32
// segments, or 16 runs).
inline bool chainAppend(StepPattern &pat, uint8_t waveByte, int lengthCode) {
    int k = 0, count = 0;
    while (k < MaxSteps && (pat.time[k] & ChainMark)) { count += (pat.pitch[k] >> 5) + 1; ++k; }
    if (count >= ChainMaxSegments) return false;
    uint8_t time = uint8_t(ChainMark | (lengthCode & 0x1f));
    if (k > 0 && pat.time[k - 1] == time && (pat.pitch[k - 1] & 0x1f) == waveByte && (pat.pitch[k - 1] >> 5) + 1 < ChainMaxRepeats) {
        pat.pitch[k - 1] = uint8_t(pat.pitch[k - 1] + 0x20);
        return true;
    }
    if (k >= MaxSteps) return false;
    pat.time[k] = time;
    pat.pitch[k] = waveByte;
    return true;
}

// The last segment once more / taken away (the encoder while building).
inline bool chainRepeatLast(StepPattern &pat) {
    int k = 0;
    while (k < MaxSteps && (pat.time[k] & ChainMark)) ++k;
    return k > 0 && chainAppend(pat, pat.pitch[k - 1] & 0x1f, pat.time[k - 1] & 0x1f);
}
inline void chainRemoveLast(StepPattern &pat) {
    int k = 0;
    while (k < MaxSteps && (pat.time[k] & ChainMark)) ++k;
    if (k == 0) return;
    if (pat.pitch[k - 1] >> 5) pat.pitch[k - 1] = uint8_t(pat.pitch[k - 1] - 0x20);
    else pat.time[k - 1] = pat.pitch[k - 1] = 0;
}

// ---------------------------------------------------------------------------
// Playing
// ---------------------------------------------------------------------------

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
struct ChainState {
    int clocks;         // clocks since the reset, -1 before the first
    float sinceClock;   // seconds since the last clock
    int number;         // segments since the reset, -1 before the first (RANDOM's value)
    int segment;        // the segment playing, 0..count - 1
    float pos;          // where in the loop, units
    int seed;           // RANDOM
    int shots;          // TRIG: triggers since the reset
    float shotPos;      // TRIG: units since the last trigger
    bool trigHigh;
};

static const StateField chainStateFields[] = {
    { "clocks",     StateField::Int,   offsetof(ChainState, clocks) },
    { "sinceClock", StateField::Float, offsetof(ChainState, sinceClock) },
    { "number",     StateField::Int,   offsetof(ChainState, number) },
    { "segment",    StateField::Int,   offsetof(ChainState, segment) },
    { "pos",        StateField::Float, offsetof(ChainState, pos) },
    { "seed",       StateField::Int,   offsetof(ChainState, seed) },
    { "shots",      StateField::Int,   offsetof(ChainState, shots) },
    { "shotPos",    StateField::Float, offsetof(ChainState, shotPos) },
    { "trigHigh",   StateField::Bool,  offsetof(ChainState, trigHigh) },
};

inline void chainReset(ChainState &s) {
    s.clocks = -1;
    s.sinceClock = 0.f;
    s.number = -1;
    s.segment = 0;
    s.pos = 0.f;
    s.shots = 0;
    s.shotPos = 0.f;
}

inline void chainInit(ChainState &s, uint32_t seed) {
    chainReset(s);
    s.seed = int(seed & 0x7fffffff);
}

// RANDOM's value of segment `number`, 0..1: a hash, not the shared Rng, so
// the screen can draw the values to come.
inline float chainRandom(int seed, int number) {
    uint32_t h = uint32_t(seed) + uint32_t(number) * 0x9e3779b9u;
    h ^= h >> 16; h *= 0x7feb352du;
    h ^= h >> 15; h *= 0x846ca68bu;
    h ^= h >> 16;
    return (h >> 8) * (1.f / 16777216.f);
}

// The waveform at phase 0..1 (1 = where a one-shot ends and holds), in volts.
inline float chainVolts(const ChainRun &run, float phase, int seed, int number) {
    auto ease = [&run] (float x) { return run.smooth ? 0.5f - 0.5f * std::cos(3.14159265f * x) : x; };
    float y = 0.f;
    switch (run.wave) {
    case WaveHigh:        y = 1.f; break;
    case WaveLow:         y = 0.f; break;
    case WaveSquare:      y = phase < 0.5f ? 1.f : 0.f; break;
    case WaveRandom:
        y = chainRandom(seed, number);
        if (run.smooth) { float from = chainRandom(seed, number - 1); y = from + (y - from) * ease(phase); }
        break;
    case WaveRampUp:      y = ease(phase); break;
    case WaveRampDown:    y = 1.f - ease(phase); break;
    case WaveTriangle:    y = ease(phase < 0.5f ? phase * 2.f : 2.f - phase * 2.f); break;
    case WaveInvTriangle: y = 1.f - ease(phase < 0.5f ? phase * 2.f : 2.f - phase * 2.f); break;
    }
    return run.bipolar ? y * 10.f - 5.f : y * 5.f;
}

static constexpr float ChainTrigVolts = 1.f;            // CV IN as a trigger: above 1 V, again after 0.5 V
static constexpr float ChainTrigRelease = 0.5f;

inline void chainTick(ChainState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    float period = in.clockPeriod > 0.f ? in.clockPeriod : 0.125f;
    if (in.clocks > 0) { s.clocks += in.clocks; s.sinceClock = 0.f; }
    else s.sinceClock += in.dt;

    int count, units;
    chainMeasure(in.pattern, p, count, units);
    ChainRun run = {};
    int index = 0, start = 0, number = -1;
    float phase = 0.f;
    bool playing;
    int trig = clampi(p[ChTrig], 0, ChainTrigCount - 1);
    if (trig == 0) {
        s.shots = 0;
        playing = s.clocks >= 0;
        if (playing) {
            // between clocks: the measured period; a late clock waits, never overshoots
            float sub = clampf(s.sinceClock / period, 0.f, 0.9999f) * ChainUnits;
            int whole = int(sub);
            uint64_t at = uint64_t(s.clocks) * ChainUnits + uint32_t(whole);
            int pos = int(at % uint32_t(units));
            chainFind(in.pattern, p, pos, run, index, start);
            number = int(uint32_t(at / uint32_t(units)) * uint32_t(count)) + index;
            phase = (pos - start + sub - whole) / run.units;
        }
    } else {
        // one-shot: a rising edge plays the next waveform once, then its end holds
        bool high;
        if (trig <= NumCvInputs) {
            float v = in.sources ? in.sources[trig - 1] : 0.f;
            high = v > (s.trigHigh ? ChainTrigRelease : ChainTrigVolts);
        } else {
            high = (in.gates >> (trig - 1 - NumCvInputs)) & 1;
        }
        if (high && !s.trigHigh) { ++s.shots; s.shotPos = 0.f; }
        else if (s.shotPos < 1e6f) s.shotPos += in.dt / period * ChainUnits;
        s.trigHigh = high;
        playing = s.shots > 0;
        if (playing) {
            number = s.shots - 1;
            index = number % count;
            chainSegment(in.pattern, p, index, run, start);
            phase = clampf(s.shotPos / run.units, 0.f, 1.f);
        }
    }
    if (!playing) chainSegment(in.pattern, p, 0, run, start);       // waits at the start

    bool begins = playing && number != s.number;
    s.number = number;
    s.segment = index;
    s.pos = start + phase * run.units;

    out.cv = chainVolts(run, phase, s.seed, number);
    // a gate for the first half of each waveform; LOW is a rest
    bool sounds = run.wave != WaveLow;
    out.gate = playing && sounds && phase < 0.5f;
    if (begins) {
        out.stepped = true;
        out.fired = sounds;
        // a queued pattern takes over as the loop comes round
        if (index == 0) out.lastStep = true;
    }
}

// Random fill (PATT + encoder press): 3 to 8 waveforms of 1 to 4 steps.
inline void chainFill(StepPattern &pat, Rng &rng, const int *) {
    static const uint8_t lengths[] = {
        1 * ChainModCount + ModPlain, 2 * ChainModCount + ModPlain, 2 * ChainModCount + ModPlain,
        2 * ChainModCount + ModDot, 3 * ChainModCount + ModPlain,
    };
    for (int k = 0; k < MaxSteps; ++k) pat.time[k] = pat.pitch[k] = 0;
    int n = 3 + int(rng.next() % 6u);
    for (int i = 0; i < n; ++i) {
        int wave = int((rng.next() >> 8) % uint32_t(ChainWaveCount));
        bool smooth = rng.unit() < 0.25f;
        chainAppend(pat, chainWaveByte(wave, smooth, false), lengths[(rng.next() >> 8) % sizeof(lengths)]);
    }
}

// ---------------------------------------------------------------------------
// Text
// ---------------------------------------------------------------------------

// "1/4", "1/4." dotted, "1/4T" triplet, "S1/4" with SLOW.
inline void chainLengthName(int code, char *buf, int len) {
    static const int den[5] = { 2, 4, 8, 16, 32 };
    int mod = chainLengthMod(code);
    stbsp_snprintf(buf, len, "%s1/%d%s", chainLengthSlow(code) ? "S" : "", den[chainLengthButton(code)],
                   mod == ModTriplet ? "T" : (mod == ModDot ? "." : ""));
}

// Units as steps: "4", "1.5", "0.67".
inline void chainStepsText(int units, char *buf, int len) {
    if (units % ChainUnits == 0) stbsp_snprintf(buf, len, "%d", units / ChainUnits);
    else stbsp_snprintf(buf, len, units * 2 % ChainUnits == 0 ? "%.1f" : "%.2f", double(units) / ChainUnits);
}

// The sum you count: "4+3 = 7", "2x4 = 8"; too long to read: "9 WAVES = 16".
inline void chainSumText(const StepPattern *pat, const int *p, char *buf, int len) {
    int count, units;
    chainMeasure(pat, p, count, units);
    char total[12];
    chainStepsText(units, total, sizeof(total));
    char sum[48];
    int n = 0;
    ChainRun run = {};
    bool more = chainRun(pat, p, 0, run);
    for (int k = 0; more && n < 24; ) {
        // neighbours of one length count together, whatever their waveforms
        int length = run.units, times = 0;
        do { times += run.repeats; more = chainRun(pat, p, ++k, run); } while (more && run.units == length);
        char one[12];
        chainStepsText(length, one, sizeof(one));
        if (n) sum[n++] = '+';
        if (times > 1) n += stbsp_snprintf(sum + n, int(sizeof(sum)) - n, "%dx%s", times, one);
        else n += stbsp_snprintf(sum + n, int(sizeof(sum)) - n, "%s", one);
    }
    sum[n] = 0;
    if (count == 1) stbsp_snprintf(buf, len, "%s STEP%s", total, units == ChainUnits ? "" : "S");
    else if (n > 20) stbsp_snprintf(buf, len, "%d WAVES = %s", count, total);
    else stbsp_snprintf(buf, len, "%s = %s", sum, total);
}

inline void chainFormat(int index, int v, char *buf, int len) {
    static const char *const waves[ChainWaveCount] = { "HIGH", "LOW", "SQUARE", "RANDOM", "RAMP+", "RAMP-", "TRI", "INVTRI" };
    switch (index) {
    case ChWave:    stbsp_snprintf(buf, len, "%s", waves[clampi(v, 0, ChainWaveCount - 1)]); return;
    case ChLength:  chainLengthName(v, buf, len); return;
    case ChSmooth:
    case ChBipolar: stbsp_snprintf(buf, len, "%s", v ? "ON" : "OFF"); return;
    case ChTrig:
        if (v <= 0) stbsp_snprintf(buf, len, "LOOP");
        else if (v <= NumCvInputs) stbsp_snprintf(buf, len, "CV%d IN", v);
        else stbsp_snprintf(buf, len, "CH%d G", v - NumCvInputs);
        return;
    }
    stbsp_snprintf(buf, len, "-");
}

} // namespace modlab
