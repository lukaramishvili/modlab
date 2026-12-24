#pragma once

// GEN: writes a 303 pattern from settings (PERF on a 303 channel, see
// doc/modlab/modes/303.md). Pure: the same settings, seed and parameters
// always give the same pattern.
//
// The pattern is made in layers: the rhythm, then the notes, octave jumps,
// accents and slides over the notes it has. Each layer draws from a random
// stream of its own, so changing one setting leaves the other layers alone.
// Jumps, accents and slides are spread evenly over the notes; the seed only
// picks where they start.

#include "Acid.h"

#include <algorithm>

namespace modlab {

// Page 1: F1..F5, page 2: F1..F4. GenScale is not in GenSettings: it is the
// channel's SCALE parameter.
enum GenField { GenNotes, GenOct, GenDens, GenAccent, GenSlide, GenRhythm, GenGaps, GenJumps, GenScale, GenFieldCount };
static constexpr int GenStoredCount = GenScale;

enum GenNotesValue { GenNotesRoot, GenNotesFifth, GenNotesChord, GenNotesRandom, GenNotesCount };
enum GenOctValue { GenOctOff, GenOctUp, GenOctDown, GenOctBoth, GenOctCount };
// TRIPLT last: turning past it would switch TIME and LENGTH for a moment
enum GenRhythmValue { GenEven, GenOffbeat, GenThird, GenGallop, GenRandom, GenTriplet, GenRhythmCount };
enum GenGapsValue { GenGapRest, GenGapTie, GenGapMix, GenGapsCount };

// ACCENT, SLIDE, JUMPS: a share of the notes.
struct GenShare { uint8_t num, den; };
static const GenShare genShares[] = { { 0, 1 }, { 1, 8 }, { 1, 4 }, { 1, 3 }, { 1, 2 }, { 2, 3 }, { 3, 4 }, { 1, 1 } };
static constexpr int GenShareCount = int(sizeof(genShares) / sizeof(genShares[0]));

static const ParamInfo genFields[GenFieldCount] = {
    { "NOTES",  0, GenNotesCount - 1, GenNotesRoot },
    { "OCT",    0, GenOctCount - 1, GenOctOff },            // where a jumping note goes
    { "DENS",   1, MaxSteps, MaxSteps },                    // notes per loop (at most LENGTH)
    { "ACCENT", 0, GenShareCount - 1, 0 },
    { "SLIDE",  0, GenShareCount - 1, 0 },
    { "RHYTHM", 0, GenRhythmCount - 1, GenEven },
    { "GAPS",   0, GenGapsCount - 1, GenGapRest },          // between notes
    { "JUMPS",  1, GenShareCount - 1, 4 },                  // how many notes take the OCT jump
    { "SCALE",  0, AcidScaleCount - 1, AcidScaleMinor },
};

static constexpr int GenTripletLength = 12;

struct GenSettings {
    uint8_t v[GenStoredCount];
    uint8_t oldTime, oldLength;     // TIME and LENGTH from before TRIPLT, put back when it is left
    uint32_t seed;                  // 31 bits
    GenSettings() : oldTime(0), oldLength(MaxSteps), seed(0) {
        for (int i = 0; i < GenStoredCount; ++i) v[i] = uint8_t(genFields[i].def);
    }
};

inline bool genIsDefault(const GenSettings &g) {
    for (int i = 0; i < GenStoredCount; ++i) if (g.v[i] != genFields[i].def) return false;
    return g.seed == 0;
}

// 3RD and GALLOP have a rhythm of their own.
inline bool genUsesDens(const GenSettings &g) { return g.v[GenRhythm] != GenThird && g.v[GenRhythm] != GenGallop; }

// A setting without effect now: shown as "-", and turning it does nothing.
inline bool genIdle(int field, const GenSettings &g) {
    return (field == GenDens && !genUsesDens(g)) || (field == GenJumps && g.v[GenOct] == GenOctOff);
}

inline Rng genStream(uint32_t seed, int layer) {
    Rng r;
    r.s = (seed + 1) * 2654435761u ^ (uint32_t(layer + 1) * 0x85ebca6bu);
    if (r.s == 0) r.s = 1;
    for (int i = 0; i < 4; ++i) r.next();
    return r;
}

// The Euclidean rhythm: `hits` of `len` places as evenly as they go, the first at 0.
inline bool genEven(int i, int hits, int len) { return (i * hits) % len < hits; }

// Whether note i of n belongs to the share (at least one does, unless it is 0).
inline bool genInShare(int i, int n, int share, int start) {
    const GenShare &s = genShares[clampi(share, 0, GenShareCount - 1)];
    if (s.num == 0) return false;
    int count = clampi((2 * n * s.num + s.den) / (2 * s.den), 1, n);
    return genEven((i + start) % n, count, n);
}

// Which steps of the loop start a note. Returns how many.
inline int genRhythm(const GenSettings &g, int len, bool *hit) {
    int k = clampi(g.v[GenDens], 1, len);
    int shift = g.v[GenRhythm] == GenOffbeat ? std::max(1, len / k / 2) : 0;
    Rng rng = genStream(g.seed, 0);
    int n = 0, left = k;
    for (int i = 0; i < len; ++i) {
        switch (g.v[GenRhythm]) {
        case GenThird:  hit[i] = i % 3 == 0; break;
        case GenGallop: hit[i] = i % 4 != 1; break;
        case GenRandom:     // exactly k of them
            hit[i] = int(rng.next() % uint32_t(len - i)) < left;
            if (hit[i]) --left;
            break;
        default: hit[i] = genEven((i + len - shift % len) % len, k, len); break;
        }
        n += hit[i];
    }
    return n;
}

// Writes the steps; the pattern's roots stay. params: the channel's (LENGTH, SCALE).
inline void acidGenerate(StepPattern &pat, const GenSettings &g, const int *params) {
    int len = acidLength(params);
    bool hit[MaxSteps];
    int n = genRhythm(g, len, hit);                 // 1..len notes

    uint16_t mask = acidScales[clampi(params[AcScale], 0, AcidScaleCount - 1)].mask;
    int degrees[12], count = 0;
    switch (g.v[GenNotes]) {
    case GenNotesFifth: degrees[count++] = 0; degrees[count++] = 7; break;
    case GenNotesChord:
        degrees[count++] = 0;
        degrees[count++] = (mask & (1 << 4)) && !(mask & (1 << 3)) ? 4 : 3;     // major only in a major scale
        degrees[count++] = 7;
        break;
    case GenNotesRandom: for (int d = 0; d < 12; ++d) if (mask & (1 << d)) degrees[count++] = d; break;
    default: degrees[count++] = 0; break;
    }

    Rng notes = genStream(g.seed, 1), octaves = genStream(g.seed, 2), accents = genStream(g.seed, 3),
        slides = genStream(g.seed, 4), gaps = genStream(g.seed, 5);
    int jumpAt = int(octaves.next() % uint32_t(n)), accentAt = int(accents.next() % uint32_t(n)),
        slideAt = int(slides.next() % uint32_t(n));
    uint8_t pitch[MaxSteps];
    bool tied[MaxSteps];                            // the gap after note i
    for (int i = 0; i < n; ++i) {
        int note = degrees[notes.next() % uint32_t(count)];
        if (i == 0 && g.v[GenNotes] != GenNotesRandom) note = 0;        // a line starts on its root
        bool down = octaves.next() & 0x100, tie = gaps.next() & 0x100;
        int oct = 0;
        if (g.v[GenOct] != GenOctOff && genInShare(i, n, g.v[GenJumps], jumpAt)) {
            oct = g.v[GenOct] == GenOctUp ? 1 : (g.v[GenOct] == GenOctDown ? -1 : (down ? -1 : 1));
        }
        bool slide = genInShare(i, n, g.v[GenSlide], slideAt);
        pitch[i] = acidMakePitch(note, oct, genInShare(i, n, g.v[GenAccent], accentAt), slide);
        // a slide needs its note held up to the next one: into a rest it would not be heard
        tied[i] = slide || g.v[GenGaps] == GenGapTie || (g.v[GenGaps] == GenGapMix && tie);
    }
    // the steps before the first note continue the last one; past LENGTH the loop repeats
    int at = n - 1;
    for (int i = 0; i < MaxSteps; ++i) {
        if (hit[i % len]) {
            pat.time[i] = AcidNote;
            at = (at + 1) % n;
        } else {
            pat.time[i] = tied[at] ? AcidTie : AcidRest;
        }
        pat.pitch[i] = pitch[i % n];
    }
}

inline void genFormat(int field, const GenSettings &g, const int *params, char *buf, int len) {
    static const char *const notes[GenNotesCount] = { "ROOT", "R+5", "CHORD", "RANDOM" };
    static const char *const octs[GenOctCount] = { "OFF", "+1", "-1", "+-1" };
    static const char *const rhythms[GenRhythmCount] = { "EVEN", "OFFBT", "3RD", "GALLOP", "RANDOM", "TRIPLT" };
    static const char *const gapNames[GenGapsCount] = { "REST", "TIE", "MIX" };
    if (field == GenScale) { acidFormat(AcScale, params[AcScale], buf, len); return; }
    int v = clampi(g.v[clampi(field, 0, GenStoredCount - 1)], genFields[field].min, genFields[field].max);
    if (genIdle(field, g)) { stbsp_snprintf(buf, len, "-"); return; }
    const char *text = "";
    switch (field) {
    case GenNotes:  text = notes[v]; break;
    case GenOct:    text = octs[v]; break;
    case GenRhythm: text = rhythms[v]; break;
    case GenGaps:   text = gapNames[v]; break;
    case GenDens:
        stbsp_snprintf(buf, len, "%d/%d", std::min(v, acidLength(params)), acidLength(params));
        return;
    default: {
        const GenShare &s = genShares[v];
        if (s.num == 0) text = "OFF";
        else if (s.den == 1) text = "ALL";
        else { stbsp_snprintf(buf, len, "%d/%d", s.num, s.den); return; }
        break;
    }
    }
    stbsp_snprintf(buf, len, "%s", text);
}

} // namespace modlab
