#pragma once

// 303: a TB-303 style sequencer. Plays the channel's stored pattern (PATT +
// S1..S16 switches, see doc/modlab/modes/303.md): pitch CV with the 303's
// slide, and the 303's gate. Research and design: doc/modlab/features/303-plan.md.
//
// The pattern is the 303's two lists (StepPattern): a time list (note, tie or
// rest per step) and a pitch list. Each NOTE step takes the next pitch: the
// n-th note of the loop plays pitch[n]. Ties and rests take none. Accent,
// slide and octave belong to the pitch.
//
//   note  the CV jumps at the step start; the gate rises one tick later (the
//         VCO sees the pitch first). Slid into (the note before had SLIDE and
//         the gate is still up): no new gate, the CV glides (RC, as on the 303)
//   tie   the note before goes on (gate held)
//   rest  gate low, the CV holds
//   gate  falls at 50 % of the step + 2 ms (3/4 time: 62.5 %), the 303's
//         measured timing; it stays up into a tie, or into the next note when
//         the current note has SLIDE
//
// Roots: the pattern plays once per root (StepPattern::roots), transposed to
// it, then the list repeats. The root changes as step 1 starts. After a pattern
// switch the first whole loop plays root 1.
//
// The accent line (held over ties and rests until the next unaccented note)
// and the slide line go out as events, for a linked 303 VEL channel
// (AcidVel.h), and as taps for cross-modulation.

#include "../EngineCommon.h"
#include "Turing.h"         // RATE: turingRates

namespace modlab {

enum AcidParam { AcRoot, AcLength, AcTime, AcOct, AcSlide, AcRate, AcScale, AcidParamCount };

// Time list entries (StepPattern::time). 0 = rest, as for every pattern engine.
enum AcidTime : uint8_t { AcidRest = 0, AcidNote = 1, AcidTie = 2 };

// Pitch list entries (StepPattern::pitch): note 0..12 (C..C'), octave, accent, slide.
static constexpr uint8_t AcidNoteMask = 0x0f;
static constexpr uint8_t AcidOctUp = 0x10;
static constexpr uint8_t AcidOctDown = 0x20;
static constexpr uint8_t AcidAccent = 0x40;
static constexpr uint8_t AcidSlideBit = 0x80;

inline int acidNote(uint8_t p) { return clampi(p & AcidNoteMask, 0, 12); }
inline int acidOct(uint8_t p) { return (p & AcidOctUp) ? 1 : ((p & AcidOctDown) ? -1 : 0); }
inline uint8_t acidMakePitch(int note, int oct, bool accent, bool slide) {
    return uint8_t(clampi(note, 0, 12) | (oct > 0 ? AcidOctUp : (oct < 0 ? AcidOctDown : 0)) |
                   (accent ? AcidAccent : 0) | (slide ? AcidSlideBit : 0));
}

// SCALE: the notes random fill picks from (playback is never quantized: the 303 is chromatic).
struct AcidScale { const char *name; uint16_t mask; };     // bit n = semitone n above C
static const AcidScale acidScales[] = {
    { "CHROM", 0xfff },
    { "MINOR", (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10) },
    { "PHRYG", (1 << 0) | (1 << 1) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 8) | (1 << 10) },
    { "DORIAN", (1 << 0) | (1 << 2) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 10) },
    { "MPENT", (1 << 0) | (1 << 3) | (1 << 5) | (1 << 7) | (1 << 10) },
    { "MAJOR", (1 << 0) | (1 << 2) | (1 << 4) | (1 << 5) | (1 << 7) | (1 << 9) | (1 << 11) },
};
static constexpr int AcidScaleCount = int(sizeof(acidScales) / sizeof(acidScales[0]));
static constexpr int AcidScaleMinor = 1;

// Page 1: the 303's own sequencer controls (its transpose = ROOT, step count,
// normal/triplet) plus OCT and SLIDE. Page 2 (PAGE): RATE and SCALE.
static const ParamInfo acidParams[AcidParamCount] = {
    { "ROOT",   0, 12, 0 },                                 // C..C': where a pattern's C plays (the 303's transpose)
    { "LENGTH", 1, MaxSteps, MaxSteps },                    // steps in the loop
    { "TIME",   0, 1, 0 },                                  // 4/4, 3/4 (triplet: a step is 4/3 long, gate 62.5 %)
    { "OCT",    -2, 2, 0 },
    { "SLIDE",  0, 50, 6 },                                 // x 10 ms: time of a slide; 60 ms = the 303's
    { "RATE",   0, TuringRateCount - 1, TuringRateOne },    // step length in clocks (TURING's list)
    { "SCALE",  0, AcidScaleCount - 1, AcidScaleMinor },    // notes for random fill
};

static constexpr float AcidGateOffLatency = 0.002f;     // the 303 drops its gate ~2 ms late
static constexpr float AcidSlideTauDiv = 2.7f;           // tau = SLIDE / 2.7: 60 ms -> 22 ms, the 303's RC
static constexpr float AcidDefaultClockPeriod = 0.125f;  // step timing before a clock period is known

// Plain data, no initialisers: it lives in a union, zeroed by Channel.
struct AcidState {
    int step;           // the playing step, -1 before the first
    int subCount;       // sub-clocks since the last step
    int subInClock;     // sub-clocks already placed between the last clock and the next
    float sinceClock;   // seconds since the last clock pulse
    bool clocked;       // a clock has come since the engine started
    float sinceStep;    // seconds since the step started
    float stepSec;      // the step's length
    float cv;           // output, volts
    float target;       // the current note's pitch, volts
    int curTime;        // AcidTime of the playing step
    bool gate;
    bool riseNext;      // raise the gate on the next tick
    bool gateDone;      // this step's gate-off check has run
    bool sliding;       // the CV glides to target (the note was slid into)
    bool slide;         // the slide line: the current note slides into the next
    bool accent;        // the accent line
    int root;           // which of the pattern's roots plays, -1 = the first, and again on the next loop
    int slot;           // the pattern slot that played last, -1 = none yet
};

static const StateField acidStateFields[] = {
    { "step",       StateField::Int,   offsetof(AcidState, step) },
    { "subCount",   StateField::Int,   offsetof(AcidState, subCount) },
    { "subInClock", StateField::Int,   offsetof(AcidState, subInClock) },
    { "sinceClock", StateField::Float, offsetof(AcidState, sinceClock) },
    { "clocked",    StateField::Bool,  offsetof(AcidState, clocked) },
    { "sinceStep",  StateField::Float, offsetof(AcidState, sinceStep) },
    { "stepSec",    StateField::Float, offsetof(AcidState, stepSec) },
    { "cv",         StateField::Float, offsetof(AcidState, cv) },
    { "target",     StateField::Float, offsetof(AcidState, target) },
    { "curTime",    StateField::Int,   offsetof(AcidState, curTime) },
    { "gate",       StateField::Bool,  offsetof(AcidState, gate) },
    { "riseNext",   StateField::Bool,  offsetof(AcidState, riseNext) },
    { "gateDone",   StateField::Bool,  offsetof(AcidState, gateDone) },
    { "sliding",    StateField::Bool,  offsetof(AcidState, sliding) },
    { "slide",      StateField::Bool,  offsetof(AcidState, slide) },
    { "accent",     StateField::Bool,  offsetof(AcidState, accent) },
    { "root",       StateField::Int,   offsetof(AcidState, root) },
    { "slot",       StateField::Int,   offsetof(AcidState, slot) },
};

// Cross-modulation taps: the accent line and the slide line, 0 or 1.
enum AcidTap { AcidTapAccent, AcidTapSlide };
static const TapInfo acidTaps[] = {
    { "ACC", 'A', false },
    { "SLD", 'S', false },
};

inline void acidInit(AcidState &s, uint32_t) {
    s.step = -1;
    s.root = -1;
    s.slot = -1;
    s.stepSec = AcidDefaultClockPeriod;
}

// RST IN: the next clock plays step 1 on root 1. The accent line stays (on the 303 it is latched).
inline void acidReset(AcidState &s) {
    s.step = -1;
    s.root = -1;
    s.subCount = 0;
    s.subInClock = 0;
    s.clocked = false;          // no catching up on sub-clocks at the first clock
    s.sinceStep = 0.f;
    s.gate = false;
    s.riseNext = false;
}

inline int acidGcd(int a, int b) { while (b) { int t = a % b; a = b; b = t; } return a; }

// Step length in clocks as num/den: RATE, x 4/3 in 3/4 time.
inline void acidStepRatio(const int *p, int &num, int &den) {
    const ClockRatio &r = turingRates[clampi(p[AcRate], 0, TuringRateCount - 1)];
    num = r.num;
    den = r.den;
    if (p[AcTime]) { num *= 4; den *= 3; }
    int g = acidGcd(num, den);
    num /= g;
    den /= g;
}

inline float acidStepClocks(const int *p) {
    int num, den;
    acidStepRatio(p, num, den);
    return float(num) / den;
}

inline int acidLength(const int *p) { return clampi(p[AcLength], 1, MaxSteps); }

// The pitch list entry step `step` plays: the number of notes before it.
inline int acidPitchIndex(const StepPattern &pat, int step) {
    int n = 0;
    for (int i = 0; i < step && i < MaxSteps; ++i) if (pat.time[i] == AcidNote) ++n;
    return n < MaxSteps ? n : MaxSteps - 1;
}

// The NOTE step that sounds at `step`: itself, or the note a tie extends; -1 at
// a rest (and at a tie with no note before it).
inline int acidNoteStep(const StepPattern &pat, int step) {
    if (step < 0 || step >= MaxSteps) return -1;
    while (step >= 0 && pat.time[step] == AcidTie) --step;
    return step >= 0 && pat.time[step] == AcidNote ? step : -1;
}

inline bool acidAccented(const StepPattern &pat, int step) {
    int note = acidNoteStep(pat, step);
    return note >= 0 && (pat.pitch[acidPitchIndex(pat, note)] & AcidAccent);
}

// root: semitones from ROOT (patternRootOffset)
inline float acidVolts(uint8_t pitch, const int *p, int root) {
    return (acidNote(pitch) + p[AcRoot] + root + 12 * (acidOct(pitch) + p[AcOct])) / 12.f;
}

inline void acidStep(AcidState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    int len = acidLength(p);
    s.step = s.step < 0 ? 0 : (s.step + 1) % len;
    if (s.step == 0) {                          // a new loop: the next root, or the first again
        ++s.root;
        if (!in.pattern || s.root >= patternRootCount(*in.pattern)) s.root = 0;
    }
    int num, den;
    acidStepRatio(p, num, den);
    float period = in.clockPeriod > 0.f ? in.clockPeriod : AcidDefaultClockPeriod;
    s.stepSec = float(num) / den * period;
    s.sinceStep = 0.f;
    s.gateDone = false;
    out.events |= EvStep;
    if (s.step == len - 1) out.lastStep = true;

    int t = in.pattern ? in.pattern->time[s.step] : AcidRest;
    if (t > AcidTie) t = AcidRest;
    s.curTime = t;
    if (t == AcidNote) {
        uint8_t pitch = in.pattern->pitch[acidPitchIndex(*in.pattern, s.step)];
        float target = acidVolts(pitch, p, patternRootOffset(*in.pattern, s.root));
        bool slidInto = s.slide && s.gate;
        out.events |= EvNote;
        if (slidInto) {
            // gate held: no new envelope; glide (SLIDE 0 = jump, legato)
            s.sliding = p[AcSlide] > 0;
            if (!s.sliding) s.cv = target;
            if (target != s.target) {
                out.events |= EvLegato;
                out.stepped = true;     // MIDI: an overlapping note (a slide of one pitch is a tie)
                out.fired = true;
            }
        } else {
            s.cv = target;
            s.sliding = false;
            s.gate = false;
            s.riseNext = true;
            out.events |= EvAttack;
            out.stepped = true;
            out.fired = true;
        }
        s.target = target;
        s.accent = pitch & AcidAccent;
        s.slide = pitch & AcidSlideBit;
    } else if (t == AcidRest) {
        s.gate = false;
        s.riseNext = false;
        s.slide = false;
        out.events |= EvRest;
        out.stepped = true;
    }
    // a tie: the note before goes on (or the rest before stays silent)
}

// One sub-clock: each clock is split into `den` sub-clocks, and a step plays
// on every `num`-th, the first on the first (so a reset's next clock is step 1).
inline void acidSubClock(AcidState &s, const TickIn &in, TickOut &out, int num) {
    if (s.subCount == 0) acidStep(s, in, out);
    s.subCount = (s.subCount + 1) % num;
}

inline void acidTick(AcidState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    if (in.patternSlot != s.slot) {
        // another pattern: root 1, now and for its first whole loop. (Not after
        // loading a state without a slot: that one goes on where it was.)
        if (s.slot >= 0) s.root = -1;
        s.slot = in.patternSlot;
    }
    if (s.riseNext) {
        s.gate = true;
        s.riseNext = false;
    }

    int num, den;
    acidStepRatio(p, num, den);
    if (s.subCount >= num) s.subCount = 0;
    for (int i = 0; i < in.clocks; ++i) {
        if (s.clocked) {
            for (int k = s.subInClock; k < den - 1; ++k) acidSubClock(s, in, out, num);
        }
        s.clocked = true;
        acidSubClock(s, in, out, num);
        s.subInClock = 0;
        s.sinceClock = 0.f;
    }
    if (in.clocks == 0) s.sinceClock += in.dt;
    if (den > 1 && in.clockPeriod > 0.f && s.clocked) {
        while (s.subInClock < den - 1 && s.sinceClock >= (s.subInClock + 1) * in.clockPeriod / den) {
            ++s.subInClock;
            acidSubClock(s, in, out, num);
        }
    }
    if (!(out.events & EvStep)) s.sinceStep += in.dt;      // a step this tick starts at 0

    // gate off at 50 % (3/4 time: 62.5 %) of the step + 2 ms, unless it
    // carries on into the next step: a tie, or a slide into a note
    if (s.step >= 0 && !s.gateDone && s.sinceStep >= (p[AcTime] ? 0.625f : 0.5f) * s.stepSec + AcidGateOffLatency) {
        s.gateDone = true;
        int next = (s.step + 1) % acidLength(p);
        int nt = in.pattern ? in.pattern->time[next] : AcidRest;
        bool hold = (s.gate || s.riseNext) && (nt == AcidTie || (s.slide && nt == AcidNote));
        if (!hold) {
            s.gate = false;
            s.riseNext = false;
        }
    }

    if (s.sliding) {
        float tau = p[AcSlide] * 0.01f / AcidSlideTauDiv;
        s.cv += (s.target - s.cv) * (1.f - std::exp(-in.dt / tau));
    }

    out.cv = s.cv;
    out.pitch = s.target;           // MIDI plays where a slide goes
    out.gate = s.gate;
    out.stepSeconds = s.stepSec;
    if (s.accent) out.events |= EvAccent;
    if (s.slide) out.events |= EvSlide;
    out.taps[AcidTapAccent] = s.accent ? 1.f : 0.f;
    out.taps[AcidTapSlide] = s.slide ? 1.f : 0.f;
}

// ---------------------------------------------------------------------------
// Random fill (PATT + encoder press): a new 303-style pattern. The rules
// come from TB-3PO (the O&C acid generator), tuned by ear. Time and pitch
// lists are drawn independently, as on the 303.
// ---------------------------------------------------------------------------

inline void acidFill(StepPattern &pat, Rng &rng, const int *p) {
    uint16_t mask = acidScales[clampi(p[AcScale], 0, AcidScaleCount - 1)].mask;
    int degrees[12], count = 0;
    for (int n = 0; n < 12; ++n) if (mask & (1 << n)) degrees[count++] = n;
    if (count == 0) degrees[count++] = 0;

    bool any = false;
    for (int i = 0; i < MaxSteps; ++i) {
        bool sounding = i > 0 && pat.time[i - 1] != AcidRest;
        if (rng.unit() < 0.6f) pat.time[i] = AcidNote;
        else pat.time[i] = (sounding && rng.unit() < 0.35f) ? AcidTie : AcidRest;
        if (pat.time[i] == AcidNote) any = true;
    }
    if (!any || pat.time[0] != AcidNote) pat.time[0] = AcidNote;   // start on a note

    bool accent = false, slide = false;
    for (int i = 0; i < MaxSteps; ++i) {
        int note, oct;
        if (i > 0 && rng.unit() < 0.3f) {
            note = acidNote(pat.pitch[i - 1]);
            oct = acidOct(pat.pitch[i - 1]);
        } else {
            note = degrees[rng.next() % uint32_t(count)];
            if (note == 0 && rng.unit() < 0.3f) note = 12;
            float o = rng.unit();
            oct = o < 0.2f ? 1 : (o < 0.4f ? -1 : 0);
        }
        accent = rng.unit() < (accent ? 0.07f : 0.16f);
        slide = rng.unit() < (slide ? 0.10f : 0.18f);
        pat.pitch[i] = acidMakePitch(note, oct, accent, slide);
    }
}

// ---------------------------------------------------------------------------
// Step editing (hold S1..S16). The UI's view: each step is a note (with its
// pitch, octave, accent, slide), a tie or a rest. Turning a step into a note
// inserts a pitch into the pitch list, and the reverse removes it, so the
// other notes keep their pitches.
// ---------------------------------------------------------------------------

enum AcidEditOp {
    AcidEditTap,        // note <-> rest (a tie becomes a rest)
    AcidEditTime,       // cycle NOTE -> TIE -> REST
    AcidEditAccent,     // toggle (notes only)
    AcidEditSlide,      // toggle (notes only)
    AcidEditOct,        // cycle 0 -> UP -> DOWN (notes only)
    AcidEditPitch,      // arg semitones (notes only)
};

inline void acidSetTime(StepPattern &pat, int step, int time) {
    if (step < 0 || step >= MaxSteps) return;
    int old = pat.time[step];
    int idx = acidPitchIndex(pat, step);
    if (old == AcidNote && time != AcidNote) {
        for (int i = idx; i + 1 < MaxSteps; ++i) pat.pitch[i] = pat.pitch[i + 1];
    } else if (old != AcidNote && time == AcidNote) {
        // the new note starts as a plain copy of the note before it (C if none)
        uint8_t fresh = idx > 0 ? uint8_t(pat.pitch[idx - 1] & (AcidNoteMask | AcidOctUp | AcidOctDown)) : 0;
        for (int i = MaxSteps - 1; i > idx; --i) pat.pitch[i] = pat.pitch[i - 1];
        pat.pitch[idx] = fresh;
    }
    pat.time[step] = uint8_t(time);
}

inline void acidEdit(StepPattern &pat, int step, int op, int arg) {
    if (step < 0 || step >= MaxSteps) return;
    int t = pat.time[step];
    switch (op) {
    case AcidEditTap:  acidSetTime(pat, step, t == AcidNote ? AcidRest : AcidNote); return;
    case AcidEditTime: acidSetTime(pat, step, t == AcidNote ? AcidTie : (t == AcidTie ? AcidRest : AcidNote)); return;
    default: break;
    }
    if (t != AcidNote) return;
    uint8_t &pitch = pat.pitch[acidPitchIndex(pat, step)];
    int note = acidNote(pitch), oct = acidOct(pitch);
    bool accent = pitch & AcidAccent, slide = pitch & AcidSlideBit;
    switch (op) {
    case AcidEditAccent: accent = !accent; break;
    case AcidEditSlide:  slide = !slide; break;
    case AcidEditOct:    oct = oct == 0 ? 1 : (oct > 0 ? -1 : 0); break;
    case AcidEditPitch: {
        int semis = clampi(note + 12 * oct + arg, -12, 24);
        if (semis > 12) { oct = 1; note = semis - 12; }
        else if (semis < 0) { oct = -1; note = semis + 12; }
        else { oct = 0; note = semis; }
        break;
    }
    default: break;
    }
    pitch = acidMakePitch(note, oct, accent, slide);
}

// A root as text: ROOT plus an offset, -12..24 semitones. Its octave is not shown.
inline const char *acidRootName(int semis) {
    static const char *const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    return names[((semis % 12) + 12) % 12];
}

// A step's pitch as text: "C", "C#'" (UP), "C," (DOWN): 303 style; note 12 is C'.
inline void acidPitchName(uint8_t pitch, char *buf, int len) {
    static const char *const names[13] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "C'" };
    int oct = acidOct(pitch);
    stbsp_snprintf(buf, len, "%s%s", names[acidNote(pitch)], oct > 0 ? "+" : (oct < 0 ? "-" : ""));
}

inline void acidFormat(int index, int v, char *buf, int len) {
    static const char *const notes[13] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B", "C'" };
    switch (index) {
    case AcRoot:   stbsp_snprintf(buf, len, "%s", notes[clampi(v, 0, 12)]); return;
    case AcLength: stbsp_snprintf(buf, len, "%d", v); return;
    case AcTime:   stbsp_snprintf(buf, len, "%s", v ? "3/4" : "4/4"); return;
    case AcOct:    stbsp_snprintf(buf, len, v ? "%+d" : "%d", v); return;
    case AcSlide:  stbsp_snprintf(buf, len, v ? "%dMS" : "OFF", v * 10); return;
    case AcRate:   stbsp_snprintf(buf, len, "%s", turingRates[clampi(v, 0, TuringRateCount - 1)].label); return;
    case AcScale:  stbsp_snprintf(buf, len, "%s", acidScales[clampi(v, 0, AcidScaleCount - 1)].name); return;
    }
    stbsp_snprintf(buf, len, "-");
}

} // namespace modlab
