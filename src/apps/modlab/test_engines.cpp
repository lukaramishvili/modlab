// stb_sprintf, which ModLab formats all text with (EngineCommon.h): built here
#define STB_SPRINTF_IMPLEMENTATION
#include "../../libs/stb/stb_sprintf.h"
#undef STB_SPRINTF_IMPLEMENTATION
// Desktop test for ModLab engines. Build: g++ -std=c++17 -I<modlab dir> test_engines.cpp
#include "Engines.h"
#include "CommandQueue.h"
#include "SnapshotJson.h"
#include "Storage.h"
#include "Modulation.h"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <set>
#include <string>
#include <vector>
#include <initializer_list>
#include <cstdlib>
#include <memory>

using namespace modlab;

static constexpr int KeyTrack0Test = 16;    // T1 (ModLabCore.h needs drivers, so not included here)

// Golden test: 60 s of 8 varied channels, ticked exactly like EngineTask does
// (shared Rng, channels in order, 1 ms ticks, clock every 125 ms), with
// parameter edits and a reset along the way. Every cv and gate goes into a
// checksum. Refactors must keep it identical. If a change is *meant* to alter
// outputs, update GoldenChecksum in the same commit and say why.
static constexpr uint64_t GoldenChecksum = 0x6f03de2429db9451ull;

static void tickChannel(Channel &ch, int clocks, Rng &rng) {
    ch.tick(0.001f, clocks, &rng);
}

static uint64_t goldenRun() {
    Rng rng;
    Channel chs[NumChannels];
    for (int i = 0; i < 6; ++i) {                 // every LFO shape
        chs[i].setType(EngineType::Lfo, rng);
        chs[i].params[LfoShape] = i;
        chs[i].params[LfoRate] = 40 + i * 13;
        chs[i].params[LfoDepth] = 10 + i * 8;
        chs[i].params[LfoOffset] = -20 + i * 7;
        chs[i].params[LfoWidth] = 15 + i * 14;
    }
    chs[6].setType(EngineType::Turing, rng);      // evolving, divided, quantized
    chs[6].params[TmProb] = 30;
    chs[6].params[TmLength] = 11;
    chs[6].params[TmScale] = ScaleMajor;
    chs[6].params[TmRate] = turingRateIndex(3, 1);
    for (int s = 0; s < MaxSteps; ++s) chs[6].stepLevel[s] = uint8_t((s * 37) % 101);
    chs[7].setType(EngineType::Turing, rng);      // locked, unquantized, full range
    chs[7].params[TmProb] = 0;
    chs[7].params[TmLength] = 16;
    chs[7].params[TmRange] = 50;
    chs[7].params[TmScale] = ScaleOff;

    uint64_t h = 1469598103934665603ull;          // FNV-1a
    auto mix = [&h] (uint32_t v) {
        for (int b = 0; b < 4; ++b) { h ^= (v >> (b * 8)) & 0xff; h *= 1099511628211ull; }
    };
    for (int ms = 0; ms < 60000; ++ms) {
        int clocks = ms % 125 == 0 ? 1 : 0;
        if (ms == 20000) { chs[0].params[LfoShape] = ShapeSampleHold; chs[7].params[TmScale] = ScaleMinorPent; }
        if (ms == 30000) for (auto &ch : chs) ch.reset();
        if (ms == 40000) { chs[6].params[TmLength] = 5; chs[3].params[LfoRate] = 127; }
        for (auto &ch : chs) {
            tickChannel(ch, clocks, rng);
            uint32_t bits; std::memcpy(&bits, &ch.cv, 4);
            mix(bits);
            mix(ch.gate ? 1 : 0);
        }
    }
    return h;
}

// ---------------------------------------------------------------------------
// 303 and 303 VEL
// ---------------------------------------------------------------------------

// The random fill a new 303 once got: kept as the golden run's patterns.
static void acidFill(StepPattern &pat, Rng &rng, const int *p) {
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

// A pattern from text, as in the snapshot JSON: time "NTR..", pitch "C C+> D#/ ..".
static StepPattern acidPattern(const char *time, const char *pitch) {
    StepPattern pat;
    std::memset(&pat, 0, sizeof(pat));
    for (int k = 0; time[k] && k < MaxSteps; ++k) pat.time[k] = time[k] == 'N' ? AcidNote : (time[k] == 'T' ? AcidTie : AcidRest);
    const char *q = pitch;
    for (int k = 0; *q && k < MaxSteps; ++k) {
        while (*q == ' ') ++q;
        if (!*q) break;
        bool ok = snapshotjson::parsePitchToken(q, pat.pitch[k]);
        assert(ok);
    }
    return pat;
}

// A 303 on CH1 (index 0) and, if vel, a 303 VEL on CH2, ticked like EngineTask.
struct AcidRig {
    Channel ch[2];
    Rng rng;
    int periodMs;
    int ms = 0;
    AcidRig(const char *time, const char *pitch, int periodMs_ = 125, bool vel = true) : periodMs(periodMs_) {
        ch[0].patterns[0] = acidPattern(time, pitch);   // not empty: setType keeps it
        ch[0].setType(EngineType::Acid, rng);
        if (vel) ch[1].setType(EngineType::AcidVel, rng);
    }
    // one ms; a clock every periodMs, the first at ms 0
    void tick() {
        int clocks = ms % periodMs == 0 ? 1 : 0;
        float period = ms >= periodMs ? periodMs * 0.001f : 0.f;    // measured after two clocks
        ch[0].tick(0.001f, clocks, &rng, nullptr, period);
        ch[1].tick(0.001f, clocks, &rng, nullptr, period, nullptr, &ch[0]);
        ++ms;
    }
    void run(int n) { for (int i = 0; i < n; ++i) tick(); }
    // the VEL CV at each note start (STEP mode), for `steps` steps
    std::vector<float> noteVelocities(int steps) {
        std::vector<float> v;
        for (int i = 0; i < steps * periodMs; ++i) {
            tick();
            if ((ch[0].events & EvStep) && (ch[0].events & EvNote)) v.push_back(ch[1].cv);
        }
        return v;
    }
};

// The 303 engines' own golden run (60 s of a 303 + VEL pair and a triplet 303).
// Like GoldenChecksum: update it only for a change meant to alter their output.
static constexpr uint64_t AcidGoldenChecksum = 0x47e14284aed9a28bull;

static uint64_t acidGoldenRun() {
    Rng rng;
    Channel chs[3];
    chs[0].setType(EngineType::Acid, rng);
    acidFill(chs[0].patterns[0], rng, chs[0].params);
    chs[0].params[AcSlide] = 8;
    chs[1].setType(EngineType::AcidVel, rng);
    chs[2].setType(EngineType::Acid, rng);
    acidFill(chs[2].patterns[0], rng, chs[2].params);
    chs[2].params[AcTime] = 1;                       // triplets, transposed
    chs[2].params[AcRoot] = 5;
    chs[2].params[AcOct] = -1;
    uint64_t h = 1469598103934665603ull;
    auto mix = [&h] (uint32_t v) { for (int b = 0; b < 4; ++b) { h ^= (v >> (b * 8)) & 0xff; h *= 1099511628211ull; } };
    for (int ms = 0; ms < 60000; ++ms) {
        int clocks = ms % 125 == 0 ? 1 : 0;
        if (ms == 20000) chs[1].params[AvMode] = AcidVelEnv;
        if (ms == 30000) chs[0].selectPattern(3, false);   // empty: silence after the loop
        if (ms == 40000) { chs[0].selectPattern(0, true); chs[0].reset(); }
        for (int i = 0; i < 3; ++i) {
            chs[i].tick(0.001f, clocks, &rng, nullptr, 0.125f, nullptr, i ? &chs[i - 1] : nullptr);
            uint32_t cv;
            std::memcpy(&cv, &chs[i].cv, 4);
            mix(cv);
            mix(chs[i].gate);
        }
    }
    return h;
}

static void test303() {
    {   // the golden run of the 303 engines
        uint64_t g = acidGoldenRun();
        printf("303 golden checksum: 0x%016llx\n", (unsigned long long)g);
        assert(g == AcidGoldenChecksum);
        assert(g == acidGoldenRun());               // deterministic
    }
    {   // random fill: deterministic, near its rates, starts on a note
        Rng a, b;
        int params[MaxParams] = {};
        for (int i = 0; i < AcidParamCount; ++i) params[i] = acidParams[i].def;
        StepPattern p1 = {}, p2 = {};
        acidFill(p1, a, params);
        acidFill(p2, b, params);
        assert(std::memcmp(&p1, &p2, sizeof(p1)) == 0);
        int notes = 0, accents = 0, slides = 0, pitches = 0, ties = 0;
        for (int n = 0; n < 2000; ++n) {
            StepPattern p;
            acidFill(p, a, params);
            assert(p.time[0] == AcidNote);
            for (int k = 0; k < MaxSteps; ++k) {
                notes += p.time[k] == AcidNote;
                ties += p.time[k] == AcidTie;
                assert(!(k == 0 || p.time[k - 1] != AcidRest) ? p.time[k] != AcidTie : true);
                accents += (p.pitch[k] & AcidAccent) != 0;
                slides += (p.pitch[k] & AcidSlideBit) != 0;
                ++pitches;
                int note = acidNote(p.pitch[k]) % 12;
                assert(acidScales[AcidScaleMinor].mask & (1 << note));   // MINOR (the default SCALE)
            }
        }
        float nr = notes / float(pitches), ar = accents / float(pitches), sr = slides / float(pitches);
        assert(nr > 0.55f && nr < 0.70f && ties > 0);
        assert(ar > 0.11f && ar < 0.19f);
        assert(sr > 0.13f && sr < 0.21f);
        printf("303 fill: notes %.0f%%, accents %.0f%%, slides %.0f%% of entries\n", nr * 100, ar * 100, sr * 100);
    }
    {   // pitch: ROOT and OCT shift every note; octave marks
        AcidRig r("NN", "C D+", 125, false);
        r.ch[0].params[AcRoot] = 3;
        r.ch[0].params[AcOct] = 1;
        r.run(2);
        assert(std::fabs(r.ch[0].cv - (3 + 12) / 12.f) < 1e-5f);
        r.run(125);
        assert(std::fabs(r.ch[0].cv - (2 + 3 + 24) / 12.f) < 1e-5f);
    }
    {   // gate: rises one tick after the CV, high 50 % + 2 ms; triplet 62.5 % + 2 ms
        for (int trip = 0; trip < 2; ++trip) {
            AcidRig r("NNNN", "C D E F", 120, false);
            r.ch[0].params[AcTime] = trip;
            int stepMs = trip ? 160 : 120;
            r.run(400);                              // the clock period is known
            while (!(r.ch[0].events & EvAttack)) r.tick();
            assert(!r.ch[0].gate);                   // CV first, the gate one tick later
            int high = 0;
            r.tick();
            while (r.ch[0].gate) { ++high; r.tick(); }
            int want = int(stepMs * (trip ? 0.625f : 0.5f)) + 2;
            if (std::abs(high - (want - 1)) > 1) printf("gate high %d ms, want %d\n", high, want - 1);
            assert(std::abs(high - (want - 1)) <= 1);
        }
    }
    {   // slide: the gate holds into the next note, and the CV glides (~SLIDE ms); a plain note jumps
        AcidRig r("NNN", "C/ G C", 125, false);
        r.run(1);
        r.run(125);                                  // step 2 starts at ms 125
        int fell = 0;
        float at60 = 0.f;
        for (int i = 0; i < 124; ++i) {             // ms 126..249
            r.tick();
            if (!r.ch[0].gate && i < 60) ++fell;
            if (i == 60) at60 = r.ch[0].cv;
        }
        assert(fell == 0);
        assert(at60 > 7 / 12.f * 0.9f && at60 < 7 / 12.f);
        r.tick();                                    // ms 250, step 3: no slide: a jump
        assert(std::fabs(r.ch[0].cv) < 1e-6f && (r.ch[0].events & EvAttack));
    }
    {   // tie: no gate fall across it, pitch unchanged; slide between equal pitches = one note
        AcidRig r("NTN", "C D", 125, false);
        r.run(126);
        // the gate held from the note through the tie's first half (it falls at its 50 %: a note follows)
        for (int i = 0; i < 55; ++i) { r.tick(); assert(r.ch[0].gate && std::fabs(r.ch[0].cv) < 1e-6f); }
        r.run(10);
        assert(!r.ch[0].gate);
        AcidRig s("NN", "C/ C", 125, false);
        s.run(126);
        assert(s.ch[0].gate && !s.ch[0].fired && !(s.ch[0].events & EvLegato) && (s.ch[0].events & EvNote));
    }
    {   // the two lists: notes take pitches in order, ties and rests take none
        AcidRig r("NTRN", "C D E", 125, false);
        r.run(3 * 125 + 2);
        assert(std::fabs(r.ch[0].cv - 2 / 12.f) < 1e-6f);    // the 2nd note plays D
    }
    {   // pattern switch: at the loop's end (its last step looks ahead into the new one), or now
        AcidRig r("NNNN", "C C C C", 125, false);
        r.ch[0].patterns[1] = acidPattern("NNNN", "G G G G");
        r.ch[0].params[AcLength] = 4;
        r.run(130);                                  // step 2
        r.ch[0].selectPattern(1, false);
        assert(r.ch[0].queuedPattern == 1 && r.ch[0].pattern == 0);
        r.run(125);                                  // step 3
        assert(r.ch[0].pattern == 0 && std::fabs(r.ch[0].cv) < 1e-6f);
        r.run(125);                                  // step 4, the last: the queued one takes over
        assert(r.ch[0].pattern == 1 && r.ch[0].queuedPattern < 0 && r.ch[0].editPattern == 1);
        assert(std::fabs(r.ch[0].cv) < 1e-6f);       // still playing the old step 4
        r.run(125);                                  // the new pattern's step 1
        assert(std::fabs(r.ch[0].cv - 7 / 12.f) < 1e-6f);
        r.ch[0].selectPattern(0, true);
        assert(r.ch[0].pattern == 0 && r.ch[0].queuedPattern < 0);
    }
    {   // accent line: held over ties and rests, falls at the next plain note
        AcidRig r("NTRNN", "C> D E>", 125, false);
        r.ch[0].params[AcLength] = 5;
        bool line[5];
        for (int s = 0; s < 5; ++s) { r.run(60); line[s] = r.ch[0].events & EvAccent; r.run(65); }
        assert(line[0] && line[1] && line[2] && !line[3] && line[4]);
    }
    {   // step edits: rest <-> note removes / inserts a pitch, the other notes keep theirs
        StepPattern p = acidPattern("NNN", "C D E");
        acidEdit(p, 1, AcidEditTap, 0);              // D's step -> rest
        assert(p.time[1] == AcidRest && acidNote(p.pitch[acidPitchIndex(p, 2)]) == 4);
        acidEdit(p, 1, AcidEditTap, 0);              // back to a note: a copy of the note before
        assert(acidNote(p.pitch[acidPitchIndex(p, 1)]) == 0 && acidNote(p.pitch[acidPitchIndex(p, 2)]) == 4);
        acidEdit(p, 2, AcidEditPitch, 9);            // E + 9 = C#' -> C# UP
        assert(acidNote(p.pitch[2]) == 1 && acidOct(p.pitch[2]) == 1);
        acidEdit(p, 2, AcidEditOct, 0);              // UP -> DOWN
        assert(acidOct(p.pitch[2]) == -1);
        acidEdit(p, 0, AcidEditAccent, 0);
        acidEdit(p, 0, AcidEditSlide, 0);
        assert((p.pitch[0] & AcidAccent) && (p.pitch[0] & AcidSlideBit));
        acidEdit(p, 0, AcidEditTime, 0);             // NOTE -> TIE: its pitch leaves the list
        assert(p.time[0] == AcidTie && !(p.pitch[0] & AcidAccent));
        acidEdit(p, 5, AcidEditAccent, 0);           // a rest has no pitch: nothing
        assert(p.time[5] == AcidRest);
    }
    {   // VEL: a single accent, ACCENT 100 %, SWEEP 0: 2x NORM; plain notes NORM
        AcidRig r("NN", "C> D");
        r.ch[1].params[AvAccent] = 100;
        r.ch[1].params[AvSweep] = 0;
        r.ch[1].params[AvNorm] = 40;
        std::vector<float> v = r.noteVelocities(2);
        assert(v.size() == 2 && std::fabs(v[0] - 4.f) < 0.01f && std::fabs(v[1] - 2.f) < 1e-5f);
    }
    {   // build-up: a run of accents climbs; SWEEP 0 doesn't; a pause resets it; slower builds less
        auto run = [] (int period, int sweep, int gapMs) {
            AcidRig r("NNNN", "C> C> C> C>", period);
            r.ch[1].params[AvSweep] = sweep;
            r.ch[0].params[AcLength] = 4;
            std::vector<float> v = r.noteVelocities(4);
            if (gapMs) {
                r.ch[0].selectPattern(5, true);      // an empty pattern: a pause
                r.run(gapMs);
                r.ch[0].selectPattern(0, true);
                r.ch[0].reset();
                std::vector<float> w = r.noteVelocities(1);
                v.push_back(w[0]);
            }
            return v;
        };
        std::vector<float> fast = run(125, 70, 2000);
        assert(fast[0] < fast[1] && fast[1] < fast[2] && fast[2] < fast[3]);
        assert(fast[3] / fast[0] > 1.1f);
        assert(std::fabs(fast[4] - fast[0]) < 0.02f * fast[0]);   // after 2 s: back to the start
        std::vector<float> flat = run(125, 0, 0);
        for (float x : flat) assert(std::fabs(x - flat[0]) < 1e-4f);
        std::vector<float> slow = run(250, 70, 0);
        assert(slow[3] / slow[0] < fast[3] / fast[0]);
        printf("303 VEL build-up at 120 BPM 16ths: %.2f %.2f %.2f %.2f V (8ths: %.2f -> %.2f V)\n",
               fast[0], fast[1], fast[2], fast[3], slow[0], slow[3]);
    }
    {   // an accent slid into: the accent line rises, no new envelope, lower than a fresh one
        AcidRig slid("NN", "C/ D>"), fresh("NN", "C D>");
        std::vector<float> a = slid.noteVelocities(2), b = fresh.noteVelocities(2);
        assert(a.size() == 2 && b.size() == 2 && a[1] < b[1] && a[1] > a[0]);
    }
    {   // edge order: VEL's gate (accent) and velocity change in the tick before the 303's gate rises
        AcidRig r("RN", "C>");
        r.run(125);
        r.tick();
        assert(r.ch[1].gate && r.ch[1].cv > 2.5f && !r.ch[0].gate);
        r.tick();
        assert(r.ch[0].gate);
    }
    {   // linking: VEL only after a 303; unlinked it outputs 0 V and gate low, and keeps its settings
        Rng rng;
        Channel chs[NumChannels];
        assert(!engineAllowed(chs, 0, EngineType::AcidVel) && !engineAllowed(chs, 1, EngineType::AcidVel));
        chs[0].setType(EngineType::Acid, rng);
        assert(engineAllowed(chs, 1, EngineType::AcidVel) && !engineAllowed(chs, 2, EngineType::AcidVel));
        chs[1].type = EngineType::Random;
        assert(stepEngineType(chs, 1, 1) == EngineType::Acid);
        chs[1].type = EngineType::Acid;
        assert(stepEngineType(chs, 1, 1) == EngineType::AcidVel);
        chs[1].type = EngineType::Acid;
        chs[2].type = EngineType::Random;
        assert(stepEngineType(chs, 2, 2) == EngineType::AcidVel);   // CH2 is a 303
        chs[3].type = EngineType::Random;
        assert(stepEngineType(chs, 3, 5) == EngineType::Acid);      // CH3 isn't: stops at 303
        assert(stepEngineType(chs, 0, -10) == EngineType::Off);
        AcidRig r("N", "C>");
        r.ch[1].params[AvNorm] = 77;
        r.run(10);
        assert(r.ch[1].gate);
        r.ch[0].setType(EngineType::Lfo, r.rng);
        r.run(10);
        assert(!r.ch[1].gate && r.ch[1].cv == 0.f && r.ch[1].params[AvNorm] == 77 && !r.ch[1].linkedTo(&r.ch[0]));
        r.ch[0].setType(EngineType::Acid, r.rng);
        assert(r.ch[1].linkedTo(&r.ch[0]));
    }
    {   // forecast: a 303 (and a VEL with its 303) equals its real run
        AcidRig r("NTRNNNTN", "C D/ E> F G");
        r.ch[1].params[AvMode] = AcidVelEnv;
        r.run(1000);
        ClockForecast clock;
        clock.period = 0.125f;
        clock.sinceLast = (r.ms - 1) % 125 * 0.001f;
        float f0[200], f1[200];
        forecast(r.ch[0], clock, 0.001f, f0, 200);
        forecast(r.ch[1], clock, 0.001f, f1, 200, nullptr, &r.ch[0]);
        for (int k = 0; k < 200; ++k) {
            r.tick();
            assert(std::fabs(f0[k] - r.ch[0].cv) < 1e-5f && std::fabs(f1[k] - r.ch[1].cv) < 1e-5f);
        }
    }
    {   // reset (RST IN, SHIFT + PLAY, power-up): shown on step 1, the next clock plays
        // step 1 at any RATE, once, and a locked TURING loop starts over
        for (int len : { 2, 5, 8, 16 }) for (int rate = 0; rate < TuringRateCount; ++rate) for (int at : { 0, 1, 3, 130, 1000, 1377 }) {
            Rng rng;
            Channel t, a;
            t.setType(EngineType::Turing, rng);
            t.params[TmProb] = 0; t.params[TmLength] = len; t.params[TmRate] = rate;
            a.setType(EngineType::Acid, rng);
            acidFill(a.patterns[0], rng, a.params);
            a.params[AcRate] = rate; a.params[AcLength] = len;
            auto run = [&] (int ms, std::vector<float> *out) {
                for (int i = 0; i < ms; ++i) {
                    int clocks = i % 125 == 0;
                    t.tick(0.001f, clocks, &rng, nullptr, 0.125f);
                    a.tick(0.001f, clocks, &rng, nullptr, 0.125f);
                    if (i == 0 && out) assert(t.state.turing.step == 0 && a.state.acid.step == 0);
                    if (out) { out->push_back(t.rawCv); out->push_back(t.gate); out->push_back(a.gate); }
                }
            };
            run(4000, nullptr);
            t.reset(); a.reset();
            std::vector<float> first, again;
            run(1500, &first);
            t.reset(); a.reset();
            run(at, nullptr);
            t.reset(); a.reset();
            assert(t.currentStep() == 0 && a.currentStep() == 0);
            uint16_t reg = t.state.turing.reg;
            t.reset();                                      // twice = once
            assert(t.state.turing.reg == reg);
            run(1500, &again);
            assert(first == again);
        }
        printf("reset: step 1 next, loops start over\n");
    }
    {   // which note a step belongs to (303 VEL's S buttons), and its accent
        StepPattern p = acidPattern("TNTTRTN", "C> D");
        int want[7] = { -1, 1, 1, 1, -1, -1, 6 };
        for (int s = 0; s < 7; ++s) {
            assert(acidNoteStep(p, s) == want[s]);
            assert(acidAccented(p, s) == (want[s] == 1));
        }
        acidEdit(p, acidNoteStep(p, 3), AcidEditAccent, 0);     // a tie: its note's
        assert(!acidAccented(p, 1) && !acidAccented(p, 6));
        StepPattern before = p;
        acidEdit(p, acidNoteStep(p, 4), AcidEditAccent, 0);     // a rest: nothing
        assert(std::memcmp(&before, &p, sizeof(p)) == 0);
    }
    {   // the screen's velocities (acidVelPattern) = what a looping 303 VEL really puts out
        float worst = 0.f;
        for (int period : { 60, 125, 500 }) for (int mode : { AcidVelStep, AcidVelEnv }) for (int decay = 0; decay < 3; ++decay)
        for (int len : { 1, 7, 16 }) {
            AcidRig r("NNTNNRNNNTNNRNNN", "C> C> D#/ C> G- C C+> A#/ G> C> D# F/ C> C C C", period);
            r.ch[0].params[AcLength] = len;
            r.ch[1].params[AvMode] = mode;
            r.ch[1].params[AvDecay] = decay;
            int loop = len * period, loops = 6000 / loop + 2;
            r.run(loops * loop);                        // settled; the next tick starts step 1
            std::vector<float> real;
            for (int i = 0; i < loop; ++i) { r.tick(); real.push_back(r.ch[1].cv); }
            int calls = 0;
            acidVelPattern(r.ch[0].patterns[0], len, period * 0.001f, r.ch[1].params, [] (int) { return 15; },
                           [&] (int s, int k, float v) {
                ++calls;
                worst = std::max(worst, std::fabs(v - real[s * period + k * period / 15]));
            });
            assert(calls == len * 15);
        }
        printf("303 VEL screen velocities: max error %.3f V\n", worst);
        assert(worst < 0.09f);                          // half a pixel (28 px = 5 V)
    }
    {   // snapshot JSON: patterns, slots, 7 params, a page-2 mod tag round trip
        std::unique_ptr<ModuleSnapshot> snap(new ModuleSnapshot()), back(new ModuleSnapshot());
        Rng rng;
        snap->channels[0].setType(EngineType::Acid, rng);
        snap->channels[0].patterns[4] = acidPattern("NTRNNR", "C'> D#+/ A- B");
        snap->channels[0].pattern = 4;
        snap->channels[0].queuedPattern = 2;
        snap->channels[0].editPattern = 7;
        snap->channels[0].params[AcRate] = 3;
        snap->channels[0].params[AcScale] = 2;
        snap->channels[1].setType(EngineType::AcidVel, rng);
        snap->channels[2].setType(EngineType::Lfo, rng);
        snap->channels[2].mod[LfoRate].source = channelSource(0, SrcParam0 + AcScale);
        snap->channels[2].mod[LfoRate].amount = 40;
        snap->ui.param = 6;
        snap->ui.patternPage = true;
        std::vector<char> buf(SnapshotJsonMaxSize);
        int len = writeSnapshotJson(*snap, buf.data(), int(buf.size()));
        assert(len < int(buf.size()));
        const char *err = nullptr;
        bool ok = readSnapshotJson(buf.data(), *back, &err);
        if (!ok) printf("%s\n", err);
        assert(ok);
        const Channel &a = snap->channels[0], &b = back->channels[0];
        assert(std::memcmp(a.patterns, b.patterns, sizeof(a.patterns)) == 0);
        assert(b.pattern == 4 && b.queuedPattern == 2 && b.editPattern == 7);
        for (int k = 0; k < AcidParamCount; ++k) assert(a.params[k] == b.params[k]);
        assert(back->channels[1].type == EngineType::AcidVel);
        assert(back->channels[2].mod[LfoRate].source == channelSource(0, SrcParam0 + AcScale));
        assert(back->ui.param == 6 && back->ui.patternPage);
        char tag[8];
        sourceTag(channelSource(0, SrcParam0 + AcScale), snap->channels, tag, sizeof(tag));
        assert(std::strcmp(tag, "1.7") == 0);
        // a hand-written 303 without "patterns" is empty
        const char *json = "{ \"format\": \"modlab-state\", \"version\": 1, \"channels\": [ { \"type\": \"303\" } ] }";
        ok = readSnapshotJson(json, *back, &err);
        assert(ok && patternEmpty(back->channels[0].patterns[0]));
        // the save key notices a pattern edit
        uint32_t k1 = patchKey(snap->channels, NumChannels);
        acidEdit(snap->channels[0].patterns[9], 0, AcidEditTap, 0);
        assert(patchKey(snap->channels, NumChannels) != k1);
    }
    printf("303: timing, slides, ties, two lists, switching, accent line, VEL build-up, linking, forecast, JSON\n");
}

// ---------------------------------------------------------------------------
// CHAIN
// ---------------------------------------------------------------------------

// A chain from the snapshot's text ("2UbDc.").
static StepPattern chainPattern(const char *text) {
    StepPattern pat;
    char quoted[128];
    std::snprintf(quoted, sizeof(quoted), "\"%s\"", text);
    snapshotjson::Reader r;
    r.p = r.start = quoted;
    bool ok = snapshotjson::readChain(r, pat);
    assert(ok);
    return pat;
}

// A CHAIN ticked like EngineTask: a clock every 120 ms, the first at ms 0.
struct ChainRig {
    Channel ch;
    Rng rng;
    int ms = 0;
    ChainRig(const char *chain) {
        ch.setType(EngineType::Chain, rng);
        ch.params[ChWave] = WaveRampUp;
        ch.patterns[0] = chainPattern(chain);
    }
    void tick(const float *sources = nullptr, uint8_t gates = 0) {
        ch.tick(0.001f, ms % 120 == 0 ? 1 : 0, &rng, nullptr, 0.12f, sources, nullptr, gates);
        ++ms;
    }
};

// Roots (PREV / NEXT): the pattern plays once per root, then the list repeats.
static void testRoots() {
    auto rig = [] (const char *time, const char *pitch, int len, std::initializer_list<int> roots) {
        AcidRig r(time, pitch, 125, false);
        r.ch[0].params[AcLength] = len;
        StepPattern &pat = r.ch[0].patterns[0];
        for (int o : roots) pat.roots[pat.extraRoots++] = int8_t(o);
        return r;
    };
    // the pitch of each of the next n notes, semitones
    auto notes = [] (AcidRig &r, int n) {
        std::vector<int> v;
        for (int guard = 0; int(v.size()) < n && guard < 100000; ++guard) {
            r.tick();
            if (r.ch[0].events & EvNote) v.push_back(int(std::lround(r.ch[0].notePitch * 12.f)));
        }
        return v;
    };
    typedef std::vector<int> V;
    {   // in order, wrapping; ROOT moves them all; LENGTH 1 = a root per step
        AcidRig r = rig("NN", "C D", 2, { 7, -5 });
        assert(notes(r, 8) == (V{ 0, 2, 7, 9, -5, -3, 0, 2 }));
        r.ch[0].reset();
        r.ch[0].params[AcRoot] = 2;
        assert(notes(r, 4) == (V{ 2, 4, 9, 11 }));      // a reset starts on root 1
        AcidRig one = rig("N", "C", 1, { 7, 12 });
        assert(notes(one, 5) == (V{ 0, 7, 12, 0, 7 }));
        AcidRig alone = rig("NN", "C D", 2, {});
        assert(notes(alone, 4) == (V{ 0, 2, 0, 2 }));
    }
    {   // ROOT modulated: every root moves with it
        AcidRig r = rig("N", "C", 1, { 7 });
        int eff[MaxParams];
        for (int i = 0; i < MaxParams; ++i) eff[i] = r.ch[0].params[i];
        eff[AcRoot] = 3;
        V v;
        for (int ms = 0; ms < 500; ++ms) {
            r.ch[0].tick(0.001f, ms % 125 == 0, &r.rng, eff, 0.125f);
            if (r.ch[0].events & EvNote) v.push_back(int(std::lround(r.ch[0].notePitch * 12.f)));
        }
        assert(v == (V{ 3, 10, 3, 10 }));
    }
    {   // a slide out of the last step goes to the first note of the next root, gate held
        AcidRig r = rig("NN", "C C/", 2, { 7 });
        r.run(126 + 125);
        bool held = true;
        for (int i = 0; i < 55; ++i) { r.tick(); held = held && r.ch[0].gate; }
        assert(held && std::fabs(r.ch[0].notePitch - 7 / 12.f) < 1e-5f && std::fabs(r.ch[0].cv - 7 / 12.f) < 0.1f);
    }
    {   // a queued pattern starts on its root 1; NOW: root 1 for the rest of the loop and the next one
        AcidRig r = rig("NN", "C D", 2, { 7 });
        r.ch[0].patterns[1] = acidPattern("NN", "E F");
        r.ch[0].patterns[1].extraRoots = 1;
        r.ch[0].patterns[1].roots[0] = 5;
        assert(notes(r, 3) == (V{ 0, 2, 7 }));
        r.ch[0].selectPattern(1, false);
        assert(notes(r, 5) == (V{ 9, 4, 5, 9, 10 }));
        assert(notes(r, 3) == (V{ 4, 5, 9 }));          // now in the middle of root 2
        r.ch[0].selectPattern(0, true);
        assert(notes(r, 5) == (V{ 2, 0, 2, 7, 9 }));
    }
    {   // removing roots while they play: back to the first at the loop's end
        AcidRig r = rig("NN", "C D", 2, { 7, 5, 3 });
        assert(notes(r, 7) == (V{ 0, 2, 7, 9, 5, 7, 3 }));
        r.ch[0].removeRoot();
        r.ch[0].removeRoot();
        assert(notes(r, 4) == (V{ 2, 0, 2, 7 }));
    }
    {   // editing: a fifth each, folded; at most 16; the first stays; the view follows the rules
        Channel ch;
        Rng rng;
        ch.setType(EngineType::Acid, rng);
        const StepPattern &pat = ch.patterns[0];
        for (int i = 0; i < 3; ++i) ch.addRoot();
        assert(patternRootCount(pat) == 4 && pat.roots[0] == 7 && pat.roots[1] == 2 && pat.roots[2] == 9 && ch.editRoot == 3);
        ch.showRoot(4);
        assert(ch.editRoot == 3);
        ch.showRoot(1);
        ch.moveRoot(-12);
        assert(pat.roots[0] == -5);
        ch.moveRoot(100);
        assert(pat.roots[0] == 12);
        ch.showRoot(-1);
        ch.moveRoot(3);                                 // root 1 is the ROOT parameter
        assert(ch.editRoot == 0 && ch.params[AcRoot] == 0 && pat.roots[0] == 12);
        for (int i = 0; i < 30; ++i) ch.addRoot();
        assert(patternRootCount(pat) == MaxRoots && ch.editRoot == MaxRoots - 1);
        ch.setEditPattern(0);
        assert(ch.editRoot == MaxRoots - 1);
        ch.setEditPattern(2);
        assert(ch.editRoot == 0);
        ch.setEditPattern(0);
        for (int i = 0; i < 30; ++i) ch.removeRoot();
        assert(patternRootCount(pat) == 1 && ch.editRoot == 0);
    }
    {   // JSON: round trip (a slot with roots alone too), bad files refused, a shown root that isn't there
        std::unique_ptr<ModuleSnapshot> a(new ModuleSnapshot()), b(new ModuleSnapshot());
        Rng rng;
        Channel &ch = a->channels[0];
        ch.patterns[0] = acidPattern("NN", "C D");
        ch.setType(EngineType::Acid, rng);
        ch.addRoot(); ch.addRoot();
        ch.patterns[0].roots[1] = -5;
        ch.patterns[4].extraRoots = 2;                  // offsets 0
        static char json[64 * 1024];
        assert(writeSnapshotJson(*a, json, sizeof(json)) < int(sizeof(json)));
        assert(std::strstr(json, "\"roots\": \"+7-5\"") && std::strstr(json, "\"roots\": \"+0+0\""));
        assert(readSnapshotJson(json, *b));
        assert(std::memcmp(ch.patterns, b->channels[0].patterns, sizeof(ch.patterns)) == 0 && b->channels[0].editRoot == 2);
        for (const char *bad : { "+13", "7", "+", "+1x", "+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1+1" }) {
            char text[256];
            stbsp_snprintf(text, sizeof(text), "{ \"version\": 1, \"channels\": [ { \"type\": \"303\", \"patterns\": [ { \"slot\": 0, \"roots\": \"%s\" } ] } ] }", bad);
            resetSnapshot(*b);
            assert(!readSnapshotJson(text, *b));
        }
        resetSnapshot(*b);
        assert(readSnapshotJson("{ \"version\": 1, \"channels\": [ { \"type\": \"303\", \"editRoot\": 5, \"patterns\": [ { \"slot\": 0, \"time\": \"N\" } ] } ] }", *b));
        assert(b->channels[0].editRoot == 0 && patternRootCount(b->channels[0].patterns[0]) == 1);
        // every 303 slot full, 16 roots each, still fits the card's buffer
        resetSnapshot(*a);
        for (auto &c : a->channels) {
            c.setType(EngineType::Acid, rng);
            for (auto &pat : c.patterns) {
                std::memset(pat.time, AcidNote, sizeof(pat.time));
                std::memset(pat.pitch, acidMakePitch(1, 1, true, true), sizeof(pat.pitch));
                pat.extraRoots = MaxRoots - 1;
                std::memset(pat.roots, 0xf4, sizeof(pat.roots));    // -12
            }
        }
        int len = writeSnapshotJson(*a, json, sizeof(json), false);
        printf("303: every slot full, 16 roots each, saves %d bytes\n", len);
        assert(len < SaveJsonSize);
    }
    printf("303 roots: order, reset, slides, switches, removing, editing, JSON\n");
}

// GEN (AcidGen.h): a pattern from settings.
static void testGen() {
    int params[MaxParams] = {};
    for (int i = 0; i < AcidParamCount; ++i) params[i] = acidParams[i].def;
    auto make = [&params] (std::initializer_list<int> v, uint32_t seed = 5) {
        GenSettings g;
        int k = 0;
        for (int x : v) g.v[k++] = uint8_t(x);
        g.seed = seed;
        StepPattern p = {};
        acidGenerate(p, g, params);
        return p;
    };
    auto time = [] (const StepPattern &p, int len = MaxSteps) {
        std::string s;
        for (int k = 0; k < len; ++k) s += p.time[k] == AcidNote ? 'N' : (p.time[k] == AcidTie ? 'T' : 'R');
        return s;
    };
    const int R = GenNotesRoot, All = GenShareCount - 1;
    // the defaults: the root on every step, plain
    assert(time(make({})) == "NNNNNNNNNNNNNNNN");
    for (auto b : make({}).pitch) assert(b == 0);
    // rhythms
    assert(time(make({ R, 0, 4 })) == "NRRRNRRRNRRRNRRR");
    assert(time(make({ R, 0, 5 })) == "NRRRNRRNRRNRRNRR");
    assert(time(make({ R, 0, 4, 0, 0, GenOffbeat })) == "RRNRRRNRRRNRRRNR");
    assert(time(make({ R, 0, 8, 0, 0, GenOffbeat })) == "RNRNRNRNRNRNRNRN");
    assert(time(make({ R, 0, 1, 0, 0, GenThird })) == "NRRNRRNRRNRRNRRN");
    assert(time(make({ R, 0, 1, 0, 0, GenGallop })) == "NRNNNRNNNRNNNRNN");
    assert(time(make({ R, 0, 4, 0, 0, GenEven, GenGapTie })) == "NTTTNTTTNTTTNTTT");
    params[AcLength] = 6;       // past LENGTH the loop repeats
    assert(time(make({ R, 0, 2 })) == "NRRNRRNRRNRRNRRN");
    params[AcLength] = MaxSteps;

    Rng rng;
    for (int run = 0; run < 20000; ++run) {
        GenSettings g;
        for (int k = 0; k < GenStoredCount; ++k) {
            g.v[k] = uint8_t(genFields[k].min + int(rng.next() % uint32_t(genFields[k].max - genFields[k].min + 1)));
        }
        g.seed = rng.next() >> 1;
        params[AcLength] = 1 + int(rng.next() % MaxSteps);
        params[AcScale] = int(rng.next() % uint32_t(AcidScaleCount));
        int len = params[AcLength];
        StepPattern p = {}, q = {};
        p.extraRoots = 1;
        p.roots[0] = -5;
        acidGenerate(p, g, params);
        assert(p.extraRoots == 1 && p.roots[0] == -5);                  // the roots stay
        acidGenerate(q, g, params);
        assert(std::memcmp(p.time, q.time, MaxSteps) == 0 && std::memcmp(p.pitch, q.pitch, MaxSteps) == 0);
        int n = 0, accents = 0, slides = 0, jumps = 0;
        for (int k = 0; k < len; ++k) {
            if (p.time[k] != AcidNote) continue;
            uint8_t b = p.pitch[n++];
            accents += (b & AcidAccent) != 0;
            slides += (b & AcidSlideBit) != 0;
            jumps += acidOct(b) != 0;
            int note = acidNote(b);
            if (g.v[GenNotes] == GenNotesRoot) assert(note == 0);
            if (g.v[GenNotes] == GenNotesFifth) assert(note == 0 || note == 7);
            if (g.v[GenNotes] == GenNotesChord) assert(note == 0 || note == 3 || note == 4 || note == 7);
            if (g.v[GenNotes] == GenNotesRandom) assert(acidScales[params[AcScale]].mask & (1 << note));
            if (b & AcidSlideBit) {                                     // a slide reaches the next note
                int next = (k + 1) % len;
                while (p.time[next] == AcidTie && next != k) next = (next + 1) % len;
                assert(p.time[next] == AcidNote);
            }
        }
        if (genUsesDens(g)) assert(n == std::min<int>(g.v[GenDens], len));
        auto share = [n] (int s) {
            if (genShares[s].num == 0) return 0;
            return std::max(1, int(std::floor(float(n) * genShares[s].num / genShares[s].den + 0.5f + 1e-4f)));
        };
        assert(accents == share(g.v[GenAccent]) && slides == share(g.v[GenSlide]));
        assert(jumps == (g.v[GenOct] == GenOctOff ? 0 : share(g.v[GenJumps])));
        // layers: accents and slides don't move the notes
        g.v[GenAccent] = uint8_t(All - g.v[GenAccent]);
        acidGenerate(q, g, params);
        for (int k = 0; k < MaxSteps; ++k) assert(p.time[k] == q.time[k] && (p.pitch[k] | AcidAccent) == (q.pitch[k] | AcidAccent));
    }
    {   // a new 303 is empty; TRIPLT switches TIME and LENGTH, and back; DENS stops at LENGTH
        Channel ch;
        Rng r;
        ch.setType(EngineType::Acid, r);
        assert(patternEmpty(ch.patterns[0]));
        ch.params[AcLength] = 14;
        ch.editGen(GenRhythm, 4);
        assert(ch.params[AcTime] == 0 && ch.params[AcLength] == 14);
        ch.editGen(GenRhythm, 1);
        assert(ch.params[AcTime] == 1 && ch.params[AcLength] == GenTripletLength);
        ch.editGen(GenRhythm, 1);
        ch.generate();
        assert(time(ch.patterns[0], 12) == "NNNNNNNNNNNN");
        ch.editGen(GenDens, -1);
        assert(ch.gen.v[GenDens] == 11);
        ch.editGen(GenRhythm, -1);
        assert(ch.params[AcTime] == 0 && ch.params[AcLength] == 14);
        ch.editGen(GenScale, 1);
        assert(ch.params[AcScale] == AcidScaleMinor + 1);
        char text[16];
        genFormat(GenDens, ch.gen, ch.params, text, sizeof(text));
        assert(std::strcmp(text, "11/14") == 0);
        // without effect: "-", and a turn changes nothing
        genFormat(GenJumps, ch.gen, ch.params, text, sizeof(text));
        assert(std::strcmp(text, "-") == 0);
        ch.editGen(GenJumps, 1);
        assert(ch.gen.v[GenJumps] == genFields[GenJumps].def);
        ch.editGen(GenOct, 1);
        ch.editGen(GenJumps, 1);
        assert(ch.gen.v[GenJumps] == genFields[GenJumps].def + 1);
    }
    {   // JSON
        std::unique_ptr<ModuleSnapshot> a(new ModuleSnapshot()), b(new ModuleSnapshot());
        Rng r;
        Channel &ch = a->channels[2];
        ch.setType(EngineType::Acid, r);
        ch.editGen(GenRhythm, 9);
        ch.editGen(GenAccent, 3);
        ch.gen.seed = 0x7fffffff;
        ch.generate();
        a->ui.genPage = true;
        a->ui.genField = GenJumps;
        uint32_t before = patchKey(a->channels, NumChannels);
        ch.gen.seed--;
        assert(patchKey(a->channels, NumChannels) != before);
        static char json[64 * 1024];
        writeSnapshotJson(*a, json, sizeof(json));
        assert(readSnapshotJson(json, *b));
        const GenSettings &g = b->channels[2].gen;
        assert(std::memcmp(g.v, ch.gen.v, sizeof(g.v)) == 0 && g.seed == ch.gen.seed && g.oldTime == 0 && g.oldLength == MaxSteps);
        assert(b->ui.genPage && b->ui.genField == GenJumps && genIsDefault(b->channels[0].gen));
    }
    printf("303 GEN: rhythms, shares, slides that arrive, layers, TRIPLT, JSON\n");
}

static void testChain() {
    const int plain[MaxParams] = { WaveRampUp, chainLengthCode(3, ModPlain), 0, 0, 0 };
    {   // the Maestro's table: steps per length, plain and slow; dotted, triplet
        const float want[2][5] = { { 8, 4, 2, 1, 0.5f }, { 8, 16, 32, 64, 128 } };
        for (int slow = 0; slow < 2; ++slow) {
            for (int b = 0; b < 5; ++b) {
                int code = chainWithButton(chainLengthCode(slow ? 9 : 0, ModPlain), b);
                assert(chainLengthSlow(code) == bool(slow) && chainLengthButton(code) == b);
                float steps = want[slow][b];
                assert(chainLengthUnits(code) == steps * ChainUnits);
                assert(chainLengthUnits(chainToggleMod(code, ModDot)) == steps * 1.5f * ChainUnits);
                assert(chainLengthUnits(chainToggleMod(code, ModTriplet)) * 3 == steps * 2 * ChainUnits);
                assert(chainToggleSlow(chainToggleSlow(code)) == code && chainLengthButton(chainToggleSlow(code)) == b);
                assert(chainToggleMod(chainToggleMod(code, ModDot), ModDot) == code);
            }
        }
    }
    {   // counting: 4+1, 4+3, 1/2+1/2+3/3 of a beat, and how they read
        struct { const char *chain; int units; const char *text; } sums[] = {
            { "UbUd", 5 * 12, "4+1 = 5" }, { "UbUc.", 7 * 12, "4+3 = 7" }, { "UbDb", 8 * 12, "2x4 = 8" },
            { "8Ud8Ud", 16 * 12, "16x1 = 16" }, { "2Uc3Uct", 8 * 12, "2x2+3x1.33 = 8" }, { "", 4 * 12, "4 STEPS" },
        };
        for (auto &t : sums) {
            StepPattern pat = chainPattern(t.chain);
            int count, units;
            chainMeasure(&pat, plain, count, units);
            char text[40];
            chainSumText(&pat, plain, text, sizeof(text));
            if (units != t.units || std::strcmp(text, t.text)) printf("chain %s: %d units, %s\n", t.chain, units, text);
            assert(units == t.units && std::strcmp(text, t.text) == 0);
        }
    }
    {   // building: equal neighbours share a run, 32 at most, and taking away undoes adding
        StepPattern pat = {}, before;
        for (int i = 0; i < 32; ++i) { bool ok = chainAppend(pat, chainWaveByte(WaveRampUp, false, false), 4); assert(ok); }
        assert(!chainAppend(pat, chainWaveByte(WaveLow, false, false), 4) && !chainRepeatLast(pat));
        int count, units;
        chainMeasure(&pat, plain, count, units);
        assert(count == 32);
        for (int i = 0; i < 31; ++i) chainRemoveLast(pat);
        chainMeasure(&pat, plain, count, units);
        assert(count == 1 && patternIsChain(pat));
        before = pat;
        bool added = chainAppend(pat, chainWaveByte(WaveLow, true, true), ChainLengthChannel);
        assert(added);
        chainRemoveLast(pat);
        assert(std::memcmp(&before, &pat, sizeof(pat)) == 0);
        chainRemoveLast(pat);
        assert(patternEmpty(pat));
        chainRemoveLast(pat);                       // empty: nothing happens
        for (int i = 0; i < 16; ++i) { bool ok = chainAppend(pat, chainWaveByte(i % 2, false, false), 4); assert(ok); }
        assert(!chainAppend(pat, chainWaveByte(WaveHigh, false, false), 4));     // 16 runs
    }
    {   // timing: halves and thirds of a beat start on the ms, over 1000 loops, with no drift
        ChainRig r("2Uc3Uct");
        const int at[5] = { 0, 240, 480, 640, 800 };        // loop = 8 clocks = 960 ms
        int starts = 0;
        for (int i = 0; i < 960 * 1000; ++i) {
            r.tick();
            if (!r.ch.stepped || !r.ch.fired) continue;
            int want = (starts / 5) * 960 + at[starts % 5];
            if (std::abs(i - want) > 1) printf("chain start %d at %d ms, want %d\n", starts, i, want);
            assert(std::abs(i - want) <= 1 && r.ch.gate);
            ++starts;
        }
        assert(starts == 5000);
    }
    {   // the clock decides: when it stops, the waveform waits before the next step
        ChainRig r("");
        for (int i = 0; i < 121; ++i) r.tick();
        for (int i = 0; i < 1000; ++i) r.ch.tick(0.001f, 0, &r.rng, nullptr, 0.12f);
        assert(r.ch.cv > 2.4f && r.ch.cv <= 2.5f);          // the end of step 2 of 4
    }
    {   // in sync after an edit: a chain put in while playing is where it would have been
        ChainRig a("Ua"), b("UbUc.");
        for (int i = 0; i < 5000; ++i) { a.tick(); b.tick(); }
        a.ch.patterns[0] = b.ch.patterns[0];
        a.tick(); b.tick();
        assert(a.ch.cv == b.ch.cv && a.ch.gate == b.ch.gate);
        a.ch.reset();
        a.ch.tick(0.001f, 0, &a.rng, nullptr, 0.12f);
        assert(a.ch.cv == 0.f && !a.ch.gate);               // waits at the start
    }
    {   // waveforms: range, where they end, SMOOTH, BIPOLAR; LOW is a rest
        for (int w = 0; w < ChainWaveCount; ++w) for (int smooth = 0; smooth < 2; ++smooth) for (int bi = 0; bi < 2; ++bi) {
            ChainRun run = { w, bool(smooth), bool(bi), 48, 1 };
            for (int i = 0; i <= 100; ++i) {
                float v = chainVolts(run, i * 0.01f, 12345, 7);
                assert(v >= (bi ? -5.f : 0.f) - 1e-4f && v <= 5.0001f);
            }
        }
        ChainRun up = { WaveRampUp, false, false, 48, 1 };
        assert(chainVolts(up, 0.f, 0, 0) == 0.f && chainVolts(up, 1.f, 0, 0) == 5.f);
        ChainRun rnd = { WaveRandom, true, false, 48, 1 };      // smooth random joins up
        assert(std::fabs(chainVolts(rnd, 1.f, 9, 3) - chainVolts(rnd, 0.f, 9, 4)) < 1e-4f);
        ChainRig r("HdLd");
        int gates = 0, fired = 0;
        for (int i = 0; i < 2400; ++i) { r.tick(); gates += r.ch.gate; fired += r.ch.fired; }
        assert(fired == 10 && std::abs(gates - 600) <= 10);
    }
    {   // TRIG: a CV above 1 V steps through the chain, each end holds; then a gate
        ChainRig r("UdDd");
        r.ch.params[ChTrig] = 1;
        float sources[NumSources] = {};
        for (int i = 0; i < 500; ++i) { r.tick(sources); assert(!r.ch.gate && r.ch.cv == 0.f); }
        for (int shot = 0; shot < 4; ++shot) {
            sources[0] = 5.f;
            r.tick(sources);
            assert(r.ch.fired && r.ch.state.chain.segment == shot % 2);
            for (int i = 0; i < 300; ++i) { if (i == 50) sources[0] = 0.f; r.tick(sources); assert(!r.ch.fired); }
            assert(r.ch.cv == (shot % 2 ? 0.f : 5.f) && !r.ch.gate);
        }
        r.ch.params[ChTrig] = 1 + NumCvInputs + 2;          // CH3's gate
        r.tick(sources, 1 << 1);
        assert(!r.ch.fired);
        r.tick(sources, 1 << 2);
        assert(r.ch.fired);
    }
    {   // the forecast is the real run, RANDOM included: every sample within 2 ms of it
        ChainRig r("RdRc~Udt");
        for (int i = 0; i < 1000; ++i) r.tick();
        ClockForecast clock;
        clock.period = 0.12f;
        clock.sinceLast = ((r.ms - 1) % 120) * 0.001f;
        float out[600], real[600];
        forecast(r.ch, clock, 0.001f, out, 600);
        for (int i = 0; i < 600; ++i) { r.tick(); real[i] = r.ch.cv; }
        for (int i = 2; i < 598; ++i) {
            float best = 99.f;
            for (int k = i - 2; k <= i + 2; ++k) best = std::min(best, std::fabs(out[i] - real[k]));
            assert(best < 0.1f);
        }
    }
    {   // each mode has its own slots: 303 patterns and chains never meet
        Rng rng;
        Channel ch;
        PatternBank parked;
        auto go = [&] (EngineType t) { bool swapped = swapPatterns(ch, parked, t); ch.setType(t, rng); return swapped; };
        assert(!go(EngineType::Acid));
        ch.patterns[3] = acidPattern("NTRN", "C D E");
        ch.pattern = ch.editPattern = 3;
        StepPattern first = ch.patterns[0], acid = ch.patterns[3];
        assert(!go(EngineType::Lfo) && ch.patternsOf == EngineType::Acid);  // no patterns of its own: they stay
        assert(go(EngineType::Chain) && ch.pattern == 0 && ch.editPattern == 0);
        for (auto &p : ch.patterns) assert(patternEmpty(p));
        ch.patterns[0] = chainPattern("UbUd");
        StepPattern chain = ch.patterns[0];
        assert(!go(EngineType::Turing) && go(EngineType::Acid) && ch.pattern == 3);
        assert(!std::memcmp(&ch.patterns[3], &acid, sizeof(acid)) && !std::memcmp(&ch.patterns[0], &first, sizeof(first)));
        assert(go(EngineType::Chain) && ch.pattern == 0 && !std::memcmp(&ch.patterns[0], &chain, sizeof(chain)));
        assert(patternEmpty(ch.patterns[3]));
        // a file from before that, with both in one set: sorted when loaded
        for (int type = 0; type < 3; ++type) {
            Channel old;
            PatternBank other;
            old.patterns[0] = acid;
            old.patterns[1] = chain;
            old.type = type == 0 ? EngineType::Chain : (type == 1 ? EngineType::Acid : EngineType::Lfo);
            sortPatterns(old, other);
            bool isChain = type == 0;
            assert(old.patternsOf == (isChain ? EngineType::Chain : EngineType::Acid));
            assert(other.of == (isChain ? EngineType::Acid : EngineType::Chain));
            assert(patternEmpty(old.patterns[isChain ? 0 : 1]) && !patternEmpty(old.patterns[isChain ? 1 : 0]));
            assert(patternEmpty(other.patterns[isChain ? 1 : 0]) && !patternEmpty(other.patterns[isChain ? 0 : 1]));
        }
    }
    {   // a queued switch waits for the loop to come round
        ChainRig r("UbUd");
        r.ch.patterns[1] = chainPattern("Dd");
        for (int i = 0; i < 100; ++i) r.tick();
        r.ch.selectPattern(1, false);
        while (r.ch.pattern == 0 && r.ms < 5000) r.tick();
        assert(r.ms == 601);                                // 5 steps of 120 ms
        Channel chs[NumChannels];
        chs[0].type = EngineType::Lfo;
        assert(stepEngineType(chs, 0, 1) == EngineType::Chain && stepEngineType(chs, 0, 2) == EngineType::Turing);
    }
    {   // random fill is a chain; JSON round trip, a draft too; every slot full still fits the card's buffer
        std::unique_ptr<ModuleSnapshot> a(new ModuleSnapshot()), b(new ModuleSnapshot());
        Rng rng;
        a->channels[0].setType(EngineType::Chain, rng);
        a->channels[0].patterns[0] = chainPattern("8UbDc.~3R-!TAt");
        chainFill(a->channels[0].patterns[3], rng, plain);
        assert(patternIsChain(a->channels[0].patterns[3]));
        a->ui.chainBuild = true;
        a->ui.chainDraft = chainPattern("2VeH-");
        a->ui.chainLength = chainLengthCode(7, ModDot);
        a->ui.chainSmooth = true;
        static char json[64 * 1024];
        int len = writeSnapshotJson(*a, json, sizeof(json));
        assert(len < int(sizeof(json)));
        const char *err = nullptr;
        bool ok = readSnapshotJson(json, *b, &err);
        if (!ok) printf("chain JSON: %s\n", err);
        assert(ok && std::memcmp(a->channels[0].patterns, b->channels[0].patterns, sizeof(a->channels[0].patterns)) == 0);
        assert(b->ui.chainBuild && std::memcmp(&a->ui.chainDraft, &b->ui.chainDraft, sizeof(StepPattern)) == 0);
        assert(b->ui.chainLength == a->ui.chainLength && b->ui.chainSmooth && !b->ui.chainBipolar);
        resetSnapshot(*a);
        for (auto &ch : a->channels) {
            ch.setType(EngineType::Chain, rng);
            for (auto &pat : ch.patterns) for (int k = 0; k < MaxSteps; ++k) {
                pat.time[k] = uint8_t(ChainMark | chainLengthCode(9 - k % 5, ModTriplet));
                pat.pitch[k] = uint8_t(chainWaveByte(k % 8, true, true) | (1 << 5));
            }
        }
        len = writeSnapshotJson(*a, json, sizeof(json), false);
        printf("CHAIN: every slot full saves %d bytes\n", len);
        assert(len < SaveJsonSize);
    }
    printf("CHAIN: lengths, counting, building, sync, one-shot, forecast, slots, JSON\n");
}

int main() {
    uint64_t golden = goldenRun();
    printf("golden checksum: 0x%016llx\n", (unsigned long long)golden);
    assert(golden == GoldenChecksum);

    Rng rng;

    // LFO: 1 Hz sine, 5V depth -> should hit about +-5V over one second
    Channel lfo;
    lfo.setType(EngineType::Lfo, rng);
    lfo.params[LfoRate] = 0;
    while (lfoRateHz(lfo.params[LfoRate]) < 1.f) lfo.params[LfoRate]++;
    float hz = lfoRateHz(lfo.params[LfoRate]);
    float lo = 10, hi = -10;
    for (int ms = 0; ms < 2000; ++ms) {
        lfo.tick(0.001f, 0, &rng);
        lo = std::min(lo, lfo.cv);
        hi = std::max(hi, lfo.cv);
    }
    printf("LFO %.3f Hz sine: min %.2fV max %.2fV\n", hz, lo, hi);
    assert(lo < -4.9f && hi > 4.9f);

    // Offset/clamp
    lfo.params[LfoOffset] = 50;
    for (int ms = 0; ms < 2000; ++ms) { lfo.tick(0.001f, 0, &rng); assert(lfo.cv <= 5.f); }

    // Turing locked (FLIP 0): pattern must repeat every LENGTH steps
    Channel tm;
    tm.setType(EngineType::Turing, rng);
    tm.params[TmProb] = 0;
    tm.params[TmLength] = 8;
    tm.params[TmScale] = ScaleChromatic;
    float seq[32];
    for (int i = 0; i < 32; ++i) { tm.tick(0.001f, 1, &rng); seq[i] = tm.cv; }
    for (int i = 8; i < 32; ++i) assert(seq[i] == seq[i - 8]);
    printf("Turing locked len 8:");
    for (int i = 0; i < 8; ++i) printf(" %.3f", seq[i]);
    printf("\n");

    // Quantized output lands on semitones
    for (int i = 0; i < 32; ++i) {
        float semis = seq[i] * 12.f;
        assert(std::fabs(semis - std::round(semis)) < 1e-4f);
    }

    // Minor pentatonic only produces C Eb F G Bb
    tm.params[TmScale] = ScaleMinorPent;
    tm.params[TmProb] = 50;
    std::set<int> pcs;
    for (int i = 0; i < 500; ++i) {
        tm.tick(0.001f, 1, &rng);
        pcs.insert(((int(std::lround(tm.cv * 12)) % 12) + 12) % 12);
    }
    printf("Minor pent pitch classes:");
    for (int pc : pcs) printf(" %d", pc);
    printf("\n");
    for (int pc : pcs) assert(pc == 0 || pc == 3 || pc == 5 || pc == 7 || pc == 10);

    // Per-step attenuation: step levels 0 -> output 0V on that step
    tm.params[TmScale] = ScaleOff;
    for (auto &l : tm.stepLevel) l = 0;
    for (int i = 0; i < 20; ++i) { tm.tick(0.001f, 1, &rng); assert(tm.cv == 0.f); }

    // Clock divider /4: step advances once per 4 clocks
    tm.setType(EngineType::Turing, rng);
    tm.params[TmRate] = turingRateIndex(4, 1);
    int s0 = tm.currentStep();
    for (int i = 0; i < 3; ++i) tm.tick(0.001f, 1, &rng);
    assert(tm.currentStep() == s0);
    tm.tick(0.001f, 1, &rng);
    assert(tm.currentStep() == (s0 + 1) % tm.params[TmLength]);

    // clocksBetween: 125 ms period, last clock 25 ms ago -> clocks at 100, 225, 350 ms
    {
        ClockForecast c; c.period = 0.125f; c.sinceLast = 0.025f;
        assert(clocksBetween(c, 0.f, 0.08f) == 0);
        assert(clocksBetween(c, 0.08f, 0.1f) == 1);
        assert(clocksBetween(c, 0.1f, 0.12f) == 0);
        assert(clocksBetween(c, 0.f, 0.4f) == 3);
        assert(clocksBetween(ClockForecast(), 0.f, 10.f) == 0);
    }

    // Forecast of an LFO matches what it actually does, and leaves the channel alone
    {
        Channel l;
        l.setType(EngineType::Lfo, rng);
        l.params[LfoRate] = 70;
        for (int ms = 0; ms < 333; ++ms) l.tick(0.001f, 0, &rng);
        float phaseBefore = l.state.lfo.phase;
        float predicted[100];
        forecast(l, ClockForecast(), 0.02f, predicted, 100);
        assert(l.state.lfo.phase == phaseBefore);
        float maxErr = 0.f;
        for (int k = 0; k < 100; ++k) {
            for (int ms = 0; ms < 20; ++ms) l.tick(0.001f, 0, &rng);
            maxErr = std::max(maxErr, std::fabs(l.cv - predicted[k]));
        }
        printf("LFO forecast max error over 2 s: %.4fV\n", maxErr);
        assert(maxErr < 0.05f);
    }

    // Forecast of a locked Turing loop on a steady clock is exact
    {
        Channel t;
        t.setType(EngineType::Turing, rng);
        t.params[TmProb] = 0;
        t.params[TmRate] = turingRateIndex(2, 1);
        // clock every 125 ms; run 1 s so the last clock was 0 ms ago... then 40 ms more
        int ms = 0;
        for (; ms < 1040; ++ms) t.tick(0.001f, (ms % 125) == 0 ? 1 : 0, &rng);
        ClockForecast c; c.period = 0.125f; c.sinceLast = ((ms - 1) % 125 + 1) * 0.001f;
        float predicted[150];
        forecast(t, c, 0.02f, predicted, 150);
        for (int k = 0; k < 150; ++k) {
            for (int i = 0; i < 20; ++i, ++ms) t.tick(0.001f, (ms % 125) == 0 ? 1 : 0, &rng);
            assert(t.cv == predicted[k]);
        }
        printf("Turing locked forecast: exact over 3 s\n");
    }

    // RATE (step length in clocks): steps per 8 clocks, clock every 125 ms
    {
        auto countSteps = [] (int num, int den, float period) {
            Rng r;
            Channel t;
            t.setType(EngineType::Turing, r);
            t.params[TmLength] = 16;
            t.params[TmRate] = turingRateIndex(num, den);
            assert(t.params[TmRate] >= 0);
            int last = t.currentStep();
            std::vector<int> at;                       // ms of each step (repeated if several)
            for (int ms = 0; ms < 1000; ++ms) {        // clocks at 0, 125, ..., 875
                t.tick(0.001f, ms % 125 == 0 ? 1 : 0, &r, nullptr, period);
                int n = (t.currentStep() - last + 16) % 16;
                for (int k = 0; k < n; ++k) at.push_back(ms);
                last = t.currentStep();
            }
            return at;
        };
        assert(countSteps(1, 1, 0.125f).size() == 8);
        assert(countSteps(4, 1, 0.125f).size() == 2);
        assert(countSteps(3, 2, 0.125f).size() == 5);  // 16 half-clocks, a step every 3
        auto half = countSteps(1, 2, 0.125f);
        assert(half.size() == 16);
        for (size_t i = 0; i < half.size(); ++i) {      // evenly spaced: 0, 62, 125, 187, ...
            int expected = int(i / 2) * 125 + (i % 2 ? 62 : 0);
            assert(std::abs(half[i] - expected) <= 1);
        }
        assert(countSteps(2, 3, 0.125f).size() == 12);
        assert(countSteps(1, 4, 0.125f).size() == 32);
        // period unknown: the steps between clocks arrive together on the next clock
        auto bunched = countSteps(1, 4, 0.f);
        assert(bunched.size() == 29);                     // 1 on the first clock, then 4 on each of 7 more
        assert(bunched[1] == 125 && bunched[4] == 125);
        printf("Turing RATE: 1/1 4/1 6/4 1/2 2/3 1/4 step counts ok, 1/2 evenly spaced\n");
    }

    // Turing step events (for MIDI out): stepped exactly on every 2nd clock (RATE 2/1),
    // fired exactly when the step starts a gate; LFO never steps
    {
        Channel t;
        t.setType(EngineType::Turing, rng);
        t.params[TmRate] = turingRateIndex(2, 1);
        int steps = 0, fires = 0;
        bool prevGate = false;
        for (int ms = 0; ms < 5000; ++ms) {
            bool clock = ms % 125 == 0;
            t.tick(0.001f, clock ? 1 : 0, &rng);
            if (!clock) assert(!t.stepped);
            if (t.fired) assert(t.stepped && t.gate);
            if (t.stepped && !t.fired) assert(!t.gate);     // 10 ms gate ended long before
            if (t.gate && !prevGate) assert(t.fired);       // every gate starts with a fired step
            steps += t.stepped;
            fires += t.fired;
            prevGate = t.gate;
        }
        assert(steps == 20);                                // 40 clocks / 2
        assert(fires > 0 && fires < steps);
        Channel l;
        l.setType(EngineType::Lfo, rng);
        // the LFO steps on its gate's edges only: fired on the rise, not on the fall
        int lfoRises = 0;
        bool lfoGate = false;
        for (int ms = 0; ms < 1000; ++ms) {
            l.tick(0.001f, 1, &rng);
            assert(l.stepped == (l.gate != lfoGate));
            assert(l.fired == (l.gate && !lfoGate));
            lfoRises += l.fired;
            lfoGate = l.gate;
        }
        assert(lfoRises >= 1);
        printf("Turing step events: %d steps, %d fired\n", steps, fires);

        // fractional rates: steps between clocks (period known), or several in
        // one tick (period unknown). A gate never starts without a fired step.
        for (float period : { 0.125f, 0.f }) {
            Channel f;
            f.setType(EngineType::Turing, rng);
            f.params[TmProb] = 50;
            f.params[TmRate] = turingRateIndex(1, 4);
            int between = 0, fsteps = 0;
            prevGate = false;
            for (int ms = 0; ms < 5000; ++ms) {
                bool clock = ms % 125 == 0;
                f.tick(0.001f, clock ? 1 : 0, &rng, nullptr, period);
                if (f.stepped && !clock) ++between;
                if (f.gate && !prevGate) assert(f.fired);
                if (f.fired) assert(f.stepped && f.gate);
                fsteps += f.stepped;
                prevGate = f.gate;
            }
            if (period > 0.f) assert(between > 0 && fsteps == 160);   // 4 per clock
            else assert(between == 0 && fsteps == 40);                // bunched on the clocks
        }
    }

    // GLIDE: CCW slows rises, CW slows falls; settles by the next step; raw pitch untouched
    for (int g : { -100, 100 }) {
        Rng r;
        Channel t;
        t.setType(EngineType::Turing, r);
        t.params[TmProb] = 0;
        t.params[TmScale] = ScaleChromatic;
        t.glide = g;
        int slewed = 0, instant = 0;
        for (int ms = 0; ms < 4000; ++ms) {
            float before = t.cv;
            t.tick(0.001f, ms % 125 == 0 ? 1 : 0, &r, nullptr, 0.125f);
            if (ms % 125 == 0 && t.rawCv != before) {
                bool rising = t.rawCv > before;
                bool slow = (g < 0) == rising;                   // the slowed direction
                if (slow) {
                    ++slewed;
                    assert(t.cv != t.rawCv);                       // not there yet
                } else {
                    ++instant;
                    assert(t.cv == t.rawCv);                       // jumps at once
                }
            }
            if (ms % 125 == 124) {                                 // just before the next step
                float jump = 5.f;
                assert(std::fabs(t.cv - t.rawCv) < 0.015f * jump); // settled within ~1 %
            }
        }
        assert(slewed > 0 && instant > 0);
    }
    {
        // no clock period known: GLIDE times against the internal 8 Hz clock
        Rng r; Channel t; t.setType(EngineType::Lfo, r); t.glide = -50;
        int lagging = 0;
        for (int ms = 0; ms < 3000; ++ms) {
            float before = t.cv;
            t.tick(0.001f, 0, &r);
            if (t.rawCv > before) { assert(t.cv <= t.rawCv); if (t.cv < t.rawCv) ++lagging; }   // rise: slewed
            else assert(t.cv == t.rawCv);                                                       // fall: instant
        }
        assert(lagging > 100);
    }
    printf("GLIDE: rises/falls slewed or instant as set, settled by the next step\n");

    // Command queue: FIFO order, drops when full, keeps working after wrap-around
    {
        CommandQueue<4> q;
        Command c, out;
        c.kind = Command::StepEngineType;
        for (int round = 0; round < 3; ++round) {
            for (int i = 0; i < 4; ++i) { c.channel = uint8_t(i); c.value = int16_t(round); assert(q.push(c)); }
            c.channel = 9;
            assert(!q.push(c));                           // full
            for (int i = 0; i < 4; ++i) { assert(q.pop(out)); assert(out.channel == i && out.value == round); }
            assert(!q.pop(out));                          // empty
        }
        printf("Command queue: FIFO, full and wrap-around ok\n");
    }

    // Snapshot JSON: write -> read -> write is identical, and a loaded module
    // runs on exactly like the original (every engine type, all state fields)
    {
        static char json[SnapshotJsonMaxSize], json2[SnapshotJsonMaxSize];
        static ModuleSnapshot a, b;
        Rng r;
        for (int i = 0; i < NumChannels; ++i) {
            a.channels[i].setType(EngineType(i % int(EngineType::Last)), r);   // every type
        }
        a.channels[5].setType(EngineType::Turing, r);    // (the type the edits below assume)
        a.channels[0].setType(EngineType::Acid, r);      // (channel 5's own type, in place of OFF: OFF has no state)
        static_assert(int(EngineType::Last) <= NumChannels && int(EngineType::Acid) == 5, "every type but OFF still appears");
        a.channels[1].params[LfoShape] = ShapeSampleHold;
        a.channels[2].params[TmRate] = turingRateIndex(1, 3);
        a.channels[5].params[TmProb] = 40;
        a.channels[5].glide = -35;
        a.channels[1].glide = 60;
        a.channels[1].polar = PolarUni;                  // the channel strip
        a.channels[1].level = -70;
        a.channels[5].midiVelocityMod.source = channelSource(1, SrcTap0);   // CH2 LFO PHASE
        a.channels[5].midiVelocityMod.amount = -40;
        for (int s = 0; s < MaxSteps; ++s) a.channels[5].stepLevel[s] = uint8_t(s * 6);
        a.channels[5].stepGate[2] = StepGateOn;          // step edits
        a.channels[5].stepGate[6] = StepGateOff;
        a.channels[5].stepNote[2] = -3;
        a.ui.stepField = StepFieldLevel;
        for (int ms = 0; ms < 3337; ++ms) {
            for (int i = 0; i < NumChannels; ++i) {
                a.channels[i].tick(0.001f, ms % 125 == 0 ? 1 : 0, &r, nullptr, 0.125f);
                if (ms % 20 == 0) {
                    for (int k = 0; k + 1 < ScopeHistoryLen; ++k) a.history[i][k] = a.history[i][k + 1];
                    a.history[i][ScopeHistoryLen - 1] = a.channels[i].cv;
                }
            }
        }
        a.rng = r.s;
        a.clock.period = 0.125f;
        a.clock.sinceLast = 0.087f;
        a.ui.channel = 2; a.ui.param = 4; a.ui.heldStep = 3; a.ui.heldTrack = 5; a.ui.shiftHeld = true;
        a.ui.stripField = StripLevel;

        int len = writeSnapshotJson(a, json, sizeof(json));
        assert(len > 0 && len < int(sizeof(json)));
        const char *error = nullptr;
        int offset = -1;
        bool ok = readSnapshotJson(json, b, &error, &offset);
        if (!ok) printf("snapshot read error: %s at %d\n", error, offset);
        assert(ok);
        assert(writeSnapshotJson(b, json2, sizeof(json2)) == len);
        assert(std::strcmp(json, json2) == 0);
        assert(b.ui.channel == 2 && b.ui.param == 4 && b.ui.heldStep == 3 && b.ui.heldTrack == 5 && b.ui.shiftHeld && !b.ui.encoderHeld);
        assert(b.channels[5].glide == -35 && b.channels[1].rawCv == a.channels[1].rawCv);
        assert(b.channels[5].stepGate[2] == StepGateOn && b.channels[5].stepGate[6] == StepGateOff
               && b.channels[5].stepGate[3] == StepGateMachine && b.channels[5].stepNote[2] == -3
               && b.ui.stepField == StepFieldLevel);
        assert(b.channels[1].polar == PolarUni && b.channels[1].level == -70 && b.ui.stripField == StripLevel);
        assert(b.channels[5].midiVelocityMod.source == a.channels[5].midiVelocityMod.source
               && b.channels[5].midiVelocityMod.amount == -40);
        assert(b.clock.period == a.clock.period && b.clock.sinceLast == a.clock.sinceLast);
        assert(std::memcmp(a.history, b.history, sizeof(a.history)) == 0);

        Rng ra, rb;
        ra.s = a.rng; rb.s = b.rng;
        for (int ms = 0; ms < 5000; ++ms) {
            for (int i = 0; i < NumChannels; ++i) {
                int clocks = ms % 125 == 38 ? 1 : 0;
                a.channels[i].tick(0.001f, clocks, &ra, nullptr, 0.125f);
                b.channels[i].tick(0.001f, clocks, &rb, nullptr, 0.125f);
                assert(a.channels[i].cv == b.channels[i].cv && a.channels[i].gate == b.channels[i].gate);
            }
        }

        // too small a buffer: cut off, terminated, and the needed length is returned
        char small[64];
        assert(writeSnapshotJson(a, small, sizeof(small)) == writeSnapshotJson(a, json, sizeof(json)));
        assert(std::strlen(small) == sizeof(small) - 1);
        printf("Snapshot JSON: %d bytes, round trip exact, reloaded module runs identically\n", len);
    }

    // Snapshot JSON written by hand: missing keys get defaults, bad input is refused
    {
        static ModuleSnapshot s;
        const char *minimal =
            "{ \"version\": 1, \"ui\": { \"channel\": 1 },\n"
            "  \"channels\": [ { \"type\": \"LFO\" },\n"
            "                { \"params\": [20, 4, 50, 1, 3], \"cv\": 1.5, \"type\": \"TURING\",\n"
            "                  \"state\": { \"step\": 2, \"future\": [1, {\"x\": null}] }, \"comment\": \"skipped\" } ] }";
        const char *error = nullptr;
        bool ok = readSnapshotJson(minimal, s, &error);
        if (!ok) printf("snapshot read error: %s\n", error);
        assert(ok);
        assert(s.ui.channel == 1 && s.ui.param == 0 && s.ui.heldStep == -1);
        assert(s.channels[0].type == EngineType::Lfo && s.channels[0].params[LfoRate] == lfoParams[LfoRate].def);
        const Channel &t = s.channels[1];
        assert(t.type == EngineType::Turing && t.params[TmLength] == 4 && t.state.turing.step == 2);
        assert(t.state.turing.reg != 0);                          // freshly seeded
        assert(t.stepLevel[15] == 100 && t.cv == 1.5f && t.rawCv == 1.5f && t.glide == 0 && s.history[1][0] == 1.5f);
        assert(s.channels[2].type == EngineType::Off);
        assert(s.clock.period == 0.f);

        const char *bad[] = {
            "",
            "{ \"channels\": [] }",                                                     // no version
            "{ \"version\": 99 }",                                                      // newer
            "{ \"version\": 1, \"channels\": [ { \"type\": \"NOPE\" } ] }",
            "{ \"version\": 1, \"channels\": [ { \"params\": [1] } ] }",            // no type
            "{ \"version\": 1, \"channels\": [ { \"type\": \"LFO\", \"params\": [99] } ] }",  // out of range
            "{ \"version\": 1, \"channels\": [ { \"type\": \"LFO\", \"history\": [1, 2] } ] }",
            "{ \"version\": 1, \"clock\": { \"period\": 0.1, \"sinceLast\": 0.2 } }",
            "{ \"version\": 1, \"rng\": 0 }",
            "{ \"version\": 1 } trailing",
            "{ \"version\": 1, \"ui\": { \"channel\": 8 } }",
            "{ \"version\": 1, \"channels\": [ { \"type\": \"LFO\", \"glide\": 101 } ] }",
            "{ \"version\": 1 \"ui\": {} }",                                            // missing comma
        };
        for (const char *j : bad) {
            error = nullptr;
            assert(!readSnapshotJson(j, s, &error));
            assert(error);
        }
        // "run": the patch runs forward like the engine task, deterministically
        const char *running = "{ \"version\": 1, \"run\": 3, \"channels\": [ { \"type\": \"LFO\", \"params\": [0, 90, 50, 0, 50] }, { \"type\": \"TURING\" } ] }";
        static ModuleSnapshot r1, r2;
        assert(readSnapshotJson(running, r1) && readSnapshotJson(running, r2) && r1.run == 3.f);
        runSnapshot(r1, 3000);
        runSnapshot(r2, 3000);
        assert(std::memcmp(r1.history, r2.history, sizeof(r1.history)) == 0 && r1.rng == r2.rng);
        assert(r1.clock.period == 0.125f && r1.clock.sinceLast < 0.125f);
        assert(r1.history[0][ScopeHistoryLen - 1] == r1.channels[0].cv);
        float lo = 10.f, hi = -10.f;                              // 2.2 Hz sine: the history swings
        for (int k = 0; k < ScopeHistoryLen; ++k) { lo = std::min(lo, r1.history[0][k]); hi = std::max(hi, r1.history[0][k]); }
        assert(lo < -4.f && hi > 4.f);
        assert(r1.channels[1].state.turing.clocked && r1.channels[1].currentStep() >= 0);
        assert(!readSnapshotJson("{ \"version\": 1, \"run\": -1 }", r1));

        // "panel": hands and cables for doc images
        const char *panel = "{ \"version\": 1, \"panel\": { \"press\": [\"T2\", \"S1\", \"F5\", \"ENCODER\"], \"turn\": \"ccw\", \"patch\": [\"CLK IN\", \"CV8\"] } }";
        assert(readSnapshotJson(panel, r1));
        assert(r1.panel.pressed[KeyTrack0Test + 1] && r1.panel.pressed[8] && r1.panel.pressed[36] && r1.panel.encoderPressed);
        assert(!r1.panel.pressed[0] && r1.panel.turn == -1);
        assert(r1.panel.cable[2] == 1 && r1.panel.cable[25] == 2 && r1.panel.cable[0] == 0);
        assert(!readSnapshotJson("{ \"version\": 1, \"panel\": { \"press\": [\"T9\"] } }", r1));
        assert(!readSnapshotJson("{ \"version\": 1, \"panel\": { \"patch\": [\"CV9\"] } }", r1));
        assert(!readSnapshotJson("{ \"version\": 1, \"panel\": { \"turn\": \"left\" } }", r1));

        printf("Snapshot JSON: defaults for hand-written files, %d malformed inputs refused\n", int(sizeof(bad) / sizeof(bad[0])));
    }

    // SD card saving: what counts as a change, when a save is due, the saved file
    {
        // a locked TURING loop keeps its save key while it rotates; a flip changes it
        Rng rng;
        Channel tm;
        tm.setType(EngineType::Turing, rng);
        tm.params[TmProb] = 0;
        uint32_t key = tm.desc().saveKey(tm.state, tm.params);
        for (int ms = 0; ms < 5000; ++ms) {
            tm.tick(0.001f, ms % 125 == 0 ? 1 : 0, &rng);
            assert(tm.desc().saveKey(tm.state, tm.params) == key);
        }
        tm.state.turing.reg ^= 1;   // as a flip would
        assert(tm.desc().saveKey(tm.state, tm.params) != key);
        Channel lfo;
        lfo.setType(EngineType::Lfo, rng);
        assert(lfo.desc().saveKey(lfo.state, lfo.params) == 0);   // a phase is not worth a write

        // the policy: edits wait 5 s after the last one, state saves are rare, failures back off
        Channel chs[NumChannels];
        chs[1].setType(EngineType::Turing, rng);
        SavePolicy p;
        uint32_t t = 1000;
        p.baseline(t, patchKey(chs, NumChannels), stateKey(chs, NumChannels));
        assert(!p.due(t + 600000, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));   // nothing changed: never
        t += 600000;
        chs[1].editParam(TmLength, 1);
        for (int k = 0; k < 4; ++k) { chs[1].editParam(TmProb, 1); assert(!p.due(t + k * 1000, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false)); }
        uint32_t lastEdit = t + 3000;
        assert(!p.due(lastEdit + SavePolicy::EditDelayMs - 1, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));
        assert(p.due(lastEdit + SavePolicy::EditDelayMs, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));
        t = lastEdit + SavePolicy::EditDelayMs;
        p.failed(t);
        assert(!p.due(t + SavePolicy::RetryMs - 1, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));
        assert(p.due(t + 1, patchKey(chs, NumChannels), stateKey(chs, NumChannels), true));     // PAGE + T1 always
        t += SavePolicy::RetryMs;
        assert(p.due(t, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));
        p.saved(t, patchKey(chs, NumChannels), stateKey(chs, NumChannels));
        // engine type, routing and S taps are edits: saved EditDelayMs after them
        auto editSaves = [&] (const char *what) {
            uint32_t at = t + 1000;
            assert(!p.due(at, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));
            assert(p.due(at + SavePolicy::EditDelayMs, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));
            t = at + SavePolicy::EditDelayMs;
            p.saved(t, patchKey(chs, NumChannels), stateKey(chs, NumChannels));
            (void)what;
        };
        chs[2].setType(EngineType::Lfo, rng);                                 editSaves("engine type");
        chs[1].mod[TmRange] = { channelSource(2, SrcCv), DefaultModAmount };  editSaves("routing");
        chs[1].mod[TmRange].amount = 80;                                      editSaves("amount");
        chs[1].toggleStep(2);                                                 editSaves("step tap");
        chs[1].state.turing.reg ^= 3;                                         // the loop changed
        assert(!p.due(t + SavePolicy::StateIntervalMs - 1, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));
        assert(p.due(t + SavePolicy::StateIntervalMs, patchKey(chs, NumChannels), stateKey(chs, NumChannels), false));

        // the saved file: no scope history, small, loads back the same patch and loops
        ModuleSnapshot snap;
        snap.channels[0].setType(EngineType::Lfo, rng);
        snap.channels[1].setType(EngineType::Turing, rng);
        snap.channels[3].setType(EngineType::Turing, rng);
        snap.channels[3].midiCc = 74;
        snap.channels[3].midiMode = MidiMode::Cc;
        snap.channels[3].glide = -40;
        snap.channels[1].mod[TmProb] = { channelSource(0, SrcTap0 + LfoTapQuad), -70 };   // "1Q"
        snap.channels[3].mod[TmRange] = { cvInSource(2), 35 };                             // "I3"
        for (int i = 0; i < NumChannels; ++i) snap.channels[i].midiChannel = uint8_t(i);
        static char buf[SnapshotJsonMaxSize];
        int n = writeSnapshotJson(snap, buf, sizeof(buf), false);
        assert(n < 8192 && std::strstr(buf, "history") == nullptr);
        static ModuleSnapshot back;
        back = ModuleSnapshot();
        assert(readSnapshotJson(buf, back));
        assert(patchKey(back.channels, NumChannels) == patchKey(snap.channels, NumChannels));
        assert(stateKey(back.channels, NumChannels) == stateKey(snap.channels, NumChannels));
        assert(back.channels[3].state.turing.reg == snap.channels[3].state.turing.reg);
        assert(back.channels[1].mod[TmProb].source == channelSource(0, SrcTap0 + LfoTapQuad) && back.channels[1].mod[TmProb].amount == -70);
        assert(std::strstr(buf, "[\"1Q\", -70]") && std::strstr(buf, "[\"I3\", 35]"));
        printf("SD saving: TURING loops kept, edits debounced, saved file %d bytes, loads back\n", n);
    }

    // SLEW STEP, LIN: samples the source on the clock, glides there in exactly GLIDE x period
    {
        Rng r;
        Channel sl;
        sl.setType(EngineType::Slew, r);
        float src[NumSources] = {};
        src[0] = 2.f;                                     // IN1
        assert(sl.params[SlGlide] == SlewGlideOne && sl.params[SlMode] == SlewStep);
        sl.tick(0.001f, 1, &r, nullptr, 0.125f, src);     // the step: target 2 V, glide 125 ms
        assert(sl.gate);
        src[0] = -3.f;                                    // between clocks: ignored in STEP
        for (int ms = 1; ms < 62; ++ms) sl.tick(0.001f, 0, &r, nullptr, 0.125f, src);
        assert(std::fabs(sl.cv - 1.f) < 0.02f);           // half way at half the glide time
        for (int ms = 62; ms < 125; ++ms) sl.tick(0.001f, 0, &r, nullptr, 0.125f, src);
        assert(std::fabs(sl.cv - 2.f) < 1e-5f && !sl.gate);
        sl.tick(0.001f, 1, &r, nullptr, 0.125f, src);     // next clock samples -3 V
        assert(sl.state.slew.target == -3.f);

        // GLIDE OFF: a clocked sample & hold
        sl.params[SlGlide] = 0;
        src[0] = 1.5f;
        sl.tick(0.001f, 1, &r, nullptr, 0.125f, src);
        assert(sl.cv == 1.5f);
        src[0] = 4.f;
        sl.tick(0.001f, 0, &r, nullptr, 0.125f, src);
        assert(sl.cv == 1.5f);

        // DIV 3: a new target on every 3rd clock only
        sl.params[SlDiv] = 3;
        sl.reset();
        int steps = 0;
        for (int c = 0; c < 9; ++c) {
            src[0] = float(c % 5) - 2.f;
            sl.tick(0.001f, 1, &r, nullptr, 0.125f, src);
            if (sl.stepped) ++steps;
        }
        assert(steps == 3);

        // SOURCE CH3: follows another channel's output
        sl.params[SlSource] = SourceCh0 + 2;
        sl.params[SlDiv] = 1;
        src[SourceCh0 + 2] = -1.25f;
        sl.tick(0.001f, 1, &r, nullptr, 0.125f, src);
        assert(sl.state.slew.target == -1.25f);
        char name[16];
        sl.formatParam(SlSource, name, sizeof(name));
        assert(std::strcmp(name, "CH3") == 0);
        printf("SLEW STEP: lands in exactly GLIDE x period, OFF = S&H, DIV, CH sources ok\n");
    }

    // SLEW TRACK: LIN moves 1 V per glide time; EXP is within 1 %% after the glide time
    {
        Rng r;
        Channel sl;
        sl.setType(EngineType::Slew, r);
        sl.params[SlMode] = SlewTrack;
        float src[NumSources] = {};
        src[0] = 4.f;
        int ms = 0;
        while (sl.cv < 4.f && ms < 2000) { sl.tick(0.001f, 0, &r, nullptr, 0.125f, src); ++ms; }
        assert(std::abs(ms - 500) <= 1);                  // 4 V at 8 V/s
        sl.params[SlCurve] = SlewExp;
        src[0] = 0.f;
        for (int i = 0; i < 125; ++i) sl.tick(0.001f, 0, &r, nullptr, 0.125f, src);
        assert(std::fabs(sl.cv) < 0.04f && std::fabs(sl.cv) > 0.f);
        printf("SLEW TRACK: LIN 1 V per glide time, EXP settles in the glide time\n");
    }

    // RANDOM: pre-rolled values arrive exactly on the step; the forecast knows them
    {
        Rng r;
        Channel rn;
        rn.setType(EngineType::Random, r);
        rn.params[RnGlide] = 100;
        rn.params[RnCurve] = RandomLin;
        rn.polar = PolarUni;                              // the channel strip's POLAR
        rn.params[RnRange] = 50;                          // UNI: volts = value x 5
        float maxJump = 0.f, prev = 0.f;
        for (int ms = 0; ms < 3000; ++ms) {
            bool clock = ms % 125 == 0;
            float expected = rn.state.random.next[0] * 5.f;    // the value this step will bring
            rn.tick(0.001f, clock ? 1 : 0, &r, nullptr, 0.125f);
            if (clock && ms > 0) assert(std::fabs(rn.cv - expected) < 1e-5f);  // on time
            if (ms > 1) maxJump = std::max(maxJump, std::fabs(rn.cv - prev));
            prev = rn.cv;
        }
        assert(maxJump < 5.f / 125.f + 1e-4f);           // 100 % glide: never jumps
        printf("RANDOM: lands on every step, never jumps at GLIDE 100%% (max %.4f V/ms)\n", maxJump);

        // the forecast shows the queued steps exactly
        float predicted[600];
        ClockForecast c; c.period = 0.125f; c.sinceLast = ((3000 - 1) % 125) * 0.001f;
        Channel copy = rn;
        // 1 ms steps for an exact comparison
        for (int k = 0; k < 600; ++k) {
            copy.tick(0.001f, clocksBetween(c, k * 0.001f, (k + 1) * 0.001f), nullptr, nullptr, 0.125f);
            predicted[k] = copy.cv;
        }
        int ms = 3000;
        int exactFor = 0;
        for (int k = 0; k < 600; ++k, ++ms) {
            rn.tick(0.001f, ms % 125 == 0 ? 1 : 0, &r, nullptr, 0.125f);
            if (rn.cv != predicted[k]) break;
            ++exactFor;
        }
        assert(exactFor >= 3 * 125);                      // at least the next 3 steps, exactly
        printf("RANDOM: forecast exact for %d ms ahead\n", exactFor);

        // GLIDE 0: stepped, constant between steps; BI stays within +-RANGE
        rn.params[RnGlide] = 0;
        rn.polar = PolarBi;
        rn.params[RnRange] = 20;
        float held = 0.f, lo = 10.f, hi = -10.f;
        for (int k = 0; k < 20000; ++k) {
            bool clock = k % 125 == 0;
            rn.tick(0.001f, clock ? 1 : 0, &r, nullptr, 0.125f);
            if (clock) held = rn.cv;
            assert(rn.cv == held);
            lo = std::min(lo, rn.cv); hi = std::max(hi, rn.cv);
        }
        assert(lo >= -2.f && hi <= 2.f && lo < -1.5f && hi > 1.5f);
        printf("RANDOM: GLIDE 0 is stepped, BI 2.0 V spans %.2f..%.2f V\n", lo, hi);

        // the gate: high exactly while above THRESH; RETRIG = a 2 ms gap at a
        // step that stays above, TIE = none
        for (int gates = 0; gates < RandomGatesLast; ++gates) {
            rn.params[RnThresh] = 0;
            rn.params[RnGates] = gates;
            int gaps = 0, holds = 0, wrong = 0;
            bool wasAbove = rn.state.random.gate;        // carried over from the run before
            for (int k = 0; k < 40000; ++k) {
                bool clock = k % 125 == 0;
                rn.tick(0.001f, clock ? 1 : 0, &r, nullptr, 0.125f);
                bool above = wasAbove ? rn.cv > -RandomHysteresis : rn.cv > 0.f;
                int intoStep = k % 125;
                if (above && wasAbove && clock) ++holds;
                if (above && !rn.gate) {
                    if (intoStep < RandomGapMs && gates == RandomRetrig) { if (intoStep == 0) ++gaps; }
                    else ++wrong;
                }
                if (!above && rn.gate) ++wrong;
                wasAbove = above;
            }
            assert(wrong == 0 && holds > 50);
            assert(gates == RandomRetrig ? gaps == holds : gaps == 0);
        }
        // THRESH +5 V: never above, the gate stays low
        rn.params[RnThresh] = 50;
        for (int k = 0; k < 5000; ++k) { rn.tick(0.001f, k % 125 == 0, &r, nullptr, 0.125f); assert(!rn.gate); }
        // THRESH is in jack volts: POLAR UNI, RANGE 2 V puts the output at 0..2 V;
        // THRESH +1 V: high exactly while the jack is above 1 V
        rn.params[RnThresh] = 10;
        rn.params[RnRange] = 20;
        rn.polar = PolarUni;
        int highs = 0;
        bool high = rn.state.random.gate;
        for (int k = 0; k < 20000; ++k) {
            rn.tick(0.001f, k % 125 == 0, &r, nullptr, 0.125f);
            assert(rn.cv >= 0.f && rn.cv <= 2.f);
            high = high ? rn.cv > 1.f - RandomHysteresis : rn.cv > 1.f;
            assert(rn.state.random.gate == high);
            highs += high;
        }
        assert(highs > 5000 && highs < 15000);
        rn.polar = PolarBi;
        printf("RANDOM: gate high above THRESH (jack volts); RETRIG gaps a held step, TIE does not\n");
    }

    // The channel strip: POLAR UNI moves the swing above its centre, LEVEL scales
    {
        Rng r;
        Channel lfo;
        lfo.setType(EngineType::Lfo, r);
        lfo.params[LfoDepth] = 40;
        lfo.params[LfoOffset] = 10;                       // +1 V +-4 V: -3..+5
        assert(lfo.outputStage(5.f, lfo.params) == 5.f);  // BI 100 %: as the engine makes it
        lfo.polar = PolarUni;                             // +1..+5
        assert(std::fabs(lfo.outputStage(5.f, lfo.params) - 5.f) < 1e-5f);
        assert(std::fabs(lfo.outputStage(-3.f, lfo.params) - 1.f) < 1e-5f);
        assert(std::fabs(lfo.outputStage(1.f, lfo.params) - 3.f) < 1e-5f);
        lfo.level = -50;
        assert(std::fabs(lfo.outputStage(5.f, lfo.params) + 2.5f) < 1e-5f);
        // TURING has no fixed swing: POLAR does nothing
        Channel tm;
        tm.setType(EngineType::Turing, r);
        tm.polar = PolarUni;
        assert(tm.outputStage(-2.f, tm.params) == -2.f);
        char buf[16];
        formatStrip(tm, StripPolar, buf, sizeof(buf));
        assert(std::strcmp(buf, "-") == 0);
        // editing: coarse 5 %, fine 1 %, clamped
        tm.editStrip(StripLevel, -3, false);
        assert(tm.level == 85);
        tm.editStrip(StripLevel, 100, true);
        assert(tm.level == 100);
        tm.editStrip(StripPolar, -1, false);
        assert(tm.polar == PolarBi);
        tm.editStrip(StripGlide, 2, false);
        assert(tm.glide == 10);
        formatStrip(tm, StripGlide, buf, sizeof(buf));
        assert(std::strcmp(buf, "FALL 10%") == 0);
        printf("STRIP: POLAR UNI, LEVEL, editing\n");
    }

    // Cross-modulation: the two-zone amount dial (the plan's worked examples)
    {
        ParamInfo flip = { "FLIP", 0, 100, 10 };
        assert(modulate(20, flip, 1.f, true, 0) == 20);
        // +25 %: base + 0.5 x v x 50
        assert(modulate(20, flip, 1.f, true, 25) == 45);
        assert(modulate(20, flip, -1.f, true, 25) == 0);        // clamped
        // +50 %: base + v x 50, the full add zone
        assert(modulate(20, flip, 1.f, true, 50) == 70);
        assert(modulate(20, flip, 0.5f, true, 50) == 45);
        // +100 %: the source alone; -100 %: inverted
        for (float v = -1.f; v <= 1.f; v += 0.25f) {
            assert(modulate(20, flip, v, true, 100) == int(std::lround((v + 1.f) * 50.f)));
            assert(modulate(20, flip, v, true, -100) == int(std::lround(100.f - (v + 1.f) * 50.f)));
            assert(modulate(73, flip, v, true, 100) == modulate(20, flip, v, true, 100));   // base no longer matters
        }
        // -50 %: subtracts
        assert(modulate(80, flip, 1.f, true, -50) == 30);
        // continuous across 50 %: no jump from 50 to 51 %, for any base and v
        for (int base = 0; base <= 100; base += 10) {
            for (float v = -1.f; v <= 1.f; v += 0.1f) {
                for (int sign = -1; sign <= 1; sign += 2) {
                    int a = modulate(base, flip, v, true, sign * 50), b = modulate(base, flip, v, true, sign * 51);
                    assert(std::abs(a - b) <= 2);
                }
            }
        }
        // unipolar sources: a gate at +100 % switches between min and max
        assert(modulate(20, flip, 0.f, false, 100) == 0 && modulate(20, flip, 1.f, false, 100) == 100);
        // list params land on real entries; fixed params ("-") never move
        ParamInfo list = { "SHAPE", 0, 5, 0 };
        for (float v = 0.f; v <= 1.f; v += 0.05f) { int r = modulate(2, list, v, false, 100); assert(r >= 0 && r <= 5); }
        ParamInfo fixed = { "-", 0, 0, 0 };
        assert(modulate(0, fixed, 1.f, true, 100) == 0);
        printf("Cross-mod: two-zone amount (examples, continuity at 50 %%, inversion, lists)\n");
    }

    // Cross-modulation: source tags, taps, a live patch, feedback
    {
        Rng rng;
        Channel chs[NumChannels];
        chs[0].setType(EngineType::Lfo, rng);
        chs[1].setType(EngineType::Turing, rng);
        const char *tags[] = { "1C", "1G", "1P", "1Q", "2R", "2B", "1.2", "8.5", "I1", "I4", "" };
        for (const char *t : tags) {
            uint8_t id;
            char back[8];
            assert(parseSourceTag(t, chs, id));
            sourceTag(id, chs, back, sizeof(back));
            assert(std::strcmp(back, t) == 0);
        }
        uint8_t id;
        assert(!parseSourceTag("1R", chs, id));      // the LFO has no RAW tap
        assert(!parseSourceTag("9C", chs, id) && !parseSourceTag("I5", chs, id) && !parseSourceTag("1.6", chs, id));

        // CH1's LFO (sine, 1 Hz-ish) drives CH2's FLIP at +100 %: FLIP sweeps 0..100;
        // CH2 also drives CH1's RATE (a feedback loop): fine, sources are last tick's
        chs[1].mod[TmProb] = { channelSource(0, SrcCv), 100 };
        chs[0].mod[LfoRate] = { channelSource(1, SrcGate), 30 };
        ModSources src;
        int lo = 100, hi = 0;
        float phaseLo = 1.f, phaseHi = 0.f;
        for (int ms = 0; ms < 20000; ++ms) {
            collectSources(chs, nullptr, src);
            for (int c = 0; c < NumChannels; ++c) {
                int eff[NumParams];
                modulatedParams(chs[c], src, eff);
                for (int p = 0; p < NumParams; ++p) assert(eff[p] >= chs[c].paramInfo(p).min && eff[p] <= chs[c].paramInfo(p).max);
                chs[c].tick(0.001f, ms % 125 == 0 ? 1 : 0, &rng, eff);
            }
            lo = std::min(lo, chs[1].lastParams[TmProb]);
            hi = std::max(hi, chs[1].lastParams[TmProb]);
            phaseLo = std::min(phaseLo, chs[0].taps[LfoTapPhase]);
            phaseHi = std::max(phaseHi, chs[0].taps[LfoTapPhase]);
            assert(chs[1].params[TmProb] == 10);     // the base value is never touched
        }
        assert(lo <= 2 && hi >= 98);
        assert(phaseLo < 0.01f && phaseHi > 0.99f);
        // a tap of an engine that doesn't have it: no effect
        chs[2].mod[0] = { channelSource(0, SrcTap0 + 3), 100 };
        collectSources(chs, nullptr, src);
        float v; bool bp;
        assert(!sourceValue(channelSource(0, SrcTap0 + 3), src, v, bp));
        printf("Cross-mod: tags round trip, LFO -> TURING FLIP sweeps %d..%d, feedback ok\n", lo, hi);
    }

    // steps on / off (S1..S16): the LEDs show the loop's gates, a tap turns a
    // step on / off, and it stays so until FLIP changes that step
    {
        Rng rng;
        Channel tm;
        tm.setType(EngineType::Turing, rng);
        tm.params[TmProb] = 0;                       // locked
        tm.params[TmLength] = 8;
        auto step = [&] () {                         // one clock; returns whether the step fired
            bool fired = false;
            for (int ms = 0; ms < 20; ++ms) { tm.tick(0.001f, ms == 0 ? 1 : 0, &rng); fired |= tm.fired; }
            return fired;
        };
        for (int i = 0; i < 8; ++i) step();
        // the LEDs predict the next loop
        bool predicted[8], seen[8];
        for (int t = 0; t < 8; ++t) predicted[t] = tm.stepOn(t);
        for (int i = 0; i < 8; ++i) { bool f = step(); seen[tm.currentStep()] = f; }
        for (int t = 0; t < 8; ++t) assert(seen[t] == predicted[t]);
        assert(!tm.stepOn(8) && !tm.stepOn(15));    // outside the loop
        // toggle step 3 (not the one playing): the next two loops follow it, the others don't change
        int t3 = (tm.currentStep() + 3) % 8;
        bool was = tm.stepOn(t3);
        tm.toggleStep(t3);
        assert(tm.stepOn(t3) == !was);
        for (int loop = 0; loop < 2; ++loop) {
            for (int i = 0; i < 8; ++i) { bool f = step(); seen[tm.currentStep()] = f; }
            for (int t = 0; t < 8; ++t) assert(seen[t] == (t == t3 ? !was : predicted[t]));
        }
        // FLIP 100 %: every step flips as it comes round; the machine's change replaces the user's
        tm.params[TmProb] = 100;
        for (int i = 0; i < 8; ++i) { bool f = step(); seen[tm.currentStep()] = f; }
        assert(seen[t3] == was);
        for (int t = 0; t < 8; ++t) assert(seen[t] == !(t == t3 ? !was : predicted[t]));
        // engines without steps: nothing
        Channel lfo;
        lfo.setType(EngineType::Lfo, rng);
        assert(!lfo.stepOn(0));
        lfo.toggleStep(0);
        printf("Steps on / off: LEDs predict the loop, a tap holds until FLIP changes the step\n");
    }

    // step edits (tap S, hold S + turn): only the edited step changes, every
    // other step's gate and CV stay exactly as the machine plays them
    {
        Rng rng;
        for (int len : { 16, 8, 5 }) {
            for (int scale : { int(ScaleMinorPent), int(ScaleOff) }) {
                Channel tm;
                tm.setType(EngineType::Turing, rng);
                tm.params[TmProb] = 0;                   // locked: the same loop every time
                tm.params[TmLength] = len;
                tm.params[TmScale] = scale;
                tm.params[TmRange] = 20;
                tm.state.turing.reg = 0xb5a3;
                // one loop: each step's gate and CV, by step position
                auto loop = [&] (bool *gate, float *cv) {
                    for (int i = 0; i < len; ++i) {
                        bool fired = false;
                        for (int ms = 0; ms < 20; ++ms) { tm.tick(0.001f, ms == 0 ? 1 : 0, &rng); fired |= tm.fired; }
                        gate[tm.currentStep()] = fired;
                        cv[tm.currentStep()] = tm.rawCv;
                    }
                };
                bool g0[16], g1[16];
                float c0[16], c1[16];
                loop(g0, c0);                            // (a short loop settles in its first pass)
                loop(g0, c0);
                uint16_t reg = tm.state.turing.reg;
                int t = 3;
                // a tap: only step 3's gate flips; all CVs, all other gates the same, loop after loop
                tm.tapStep(t);
                assert(tm.stepOn(t) == !g0[t] && tm.stepGate[t] != StepGateMachine);
                for (int n = 0; n < 3; ++n) {
                    loop(g1, c1);
                    for (int k = 0; k < len; ++k) {
                        assert(g1[k] == (k == t ? !g0[k] : g0[k]));
                        assert(c1[k] == c0[k]);
                    }
                }
                assert(tm.state.turing.reg == reg);      // the machine untouched
                // a second tap: back to the machine's own gate, the edit is gone
                tm.tapStep(t);
                assert(tm.stepGate[t] == StepGateMachine && tm.stepEditCount() == 0);
                // the machine's note at each step, as the engine predicts it, is the one it plays
                for (int k = 0; k < len; ++k) assert(tm.heardStepNote(k) == c0[k]);
                // hold S + F4 + turn: the first detent takes the previous step's
                // note, the next one a note of the scale higher; only step 3 changes
                // (a note edit is a semitone: SCALE OFF's in-between voltage rounds to the nearest)
                float prevNote = std::lround(c0[t - 1] * 12.f) / 12.f;
                if (scale != ScaleOff) assert(prevNote == c0[t - 1]);
                tm.editStepNote(t, 1);
                assert(tm.stepNote[t] != StepNoteNone && tm.heardStepNote(t) == prevNote);
                tm.editStepNote(t, 1);
                float expected = scaleShift(prevNote, scale, 1);
                assert(std::fabs(tm.heardStepNote(t) - expected) < 1e-6f);
                loop(g1, c1);
                for (int k = 0; k < len; ++k) {
                    assert(g1[k] == g0[k]);
                    if (k != t) assert(c1[k] == c0[k]);
                }
                assert(std::fabs(c1[t] - expected) < 1e-6f);
                if (scale == ScaleOff) assert(std::fabs(c1[t] - prevNote - 1.f / 12.f) < 1e-5f);
                // your note stays when the machine changes (FLIP): absolute, not an offset
                tm.state.turing.reg ^= 0x00ff;
                loop(g1, c1);
                assert(std::fabs(c1[t] - expected) < 1e-6f);
                tm.state.turing.reg ^= 0x00ff;
                loop(g1, c1);
                // the forecast includes the edits
                ClockForecast fc; fc.period = 0.02f; fc.sinceLast = 0.019f;
                Channel copy = tm;
                float predicted[400];
                for (int k = 0; k < 400; ++k) {
                    copy.tick(0.001f, clocksBetween(fc, k * 0.001f, (k + 1) * 0.001f), nullptr, nullptr, 0.02f);
                    predicted[k] = copy.rawCv;
                }
                for (int k = 0; k < 400; ++k) {
                    tm.tick(0.001f, clocksBetween(fc, k * 0.001f, (k + 1) * 0.001f), &rng, nullptr, 0.02f);
                    assert(tm.rawCv == predicted[k]);
                }
                // F5 clears; SHIFT + tap writes into the machine (the old behaviour:
                // the register changes, so later steps' notes may move)
                tm.clearStepEdits(t);
                assert(tm.stepEditCount() == 0);
                // an edit, then SHIFT + tap: flips back to the machine's own gate,
                // nothing to write; the edit goes
                tm.tapStep(t);
                uint16_t kept = tm.state.turing.reg;
                tm.toggleStep(t);
                assert(tm.stepEditCount() == 0 && tm.state.turing.reg == kept);
                bool heard = tm.stepOn(t);
                uint16_t before = tm.state.turing.reg;
                tm.toggleStep(t);
                assert(tm.stepOn(t) == !heard && tm.stepGate[t] == StepGateMachine);
                uint16_t changed = uint16_t(tm.state.turing.reg ^ before);
                assert(changed != 0 && (changed & (changed - 1)) == 0);   // one bit of the machine
            }
        }
        // scaleShift: the next scale notes, both ways; SCALE OFF in semitones
        assert(scaleShift(0.f, ScaleMajor, 1) == 2 / 12.f);           // C -> D
        assert(scaleShift(0.f, ScaleMajor, 3) == 5 / 12.f);           // C -> F
        assert(scaleShift(0.f, ScaleMajor, -1) == -1 / 12.f);         // C -> B below
        assert(scaleShift(0.f, ScaleMinorPent, 5) == 1.f);            // an octave: 5 notes
        assert(std::fabs(scaleShift(0.1f, ScaleOff, -3) - (0.1f - 0.25f)) < 1e-6f);
        int semis = 0;
        assert(snapshotjson::parseNoteName("C4", semis) && semis == 0);
        assert(snapshotjson::parseNoteName("F#3", semis) && semis == -6);
        assert(snapshotjson::parseNoteName("Bb2", semis) && semis == -14);
        assert(snapshotjson::parseNoteName("C-1", semis) && semis == -60);
        assert(!snapshotjson::parseNoteName("H2", semis) && !snapshotjson::parseNoteName("C", semis) && !snapshotjson::parseNoteName("C4x", semis));
        printf("Step edits: a tap or a note edit changes only its step; the machine is untouched\n");
    }

    // TEMPO: the internal clock's period, fractional tempos, the JSON key, the save key
    {
        assert(internalClockPeriodMs(DefaultTempo) == 125.f);         // 120 BPM 16ths = 8 Hz
        assert(std::fabs(internalClockPeriodMs(900) - 166.6667f) < 0.001f);
        assert(internalClockPeriodMs(1) == internalClockPeriodMs(MinTempo));   // clamped
        assert(internalClockPeriodMs(MaxTempo) == 15.f);

        // 133.3 BPM: 533.2 pulses a minute, on whole ms, exact on average
        ModuleSnapshot snap;
        Rng r;
        snap.channels[0].setType(EngineType::Slew, r);      // STEP, DIV 1: a step per pulse
        snap.tempo = 1333;
        int pulses = 0;
        for (int ms = 0; ms < 60000; ++ms) {
            runSnapshot(snap, 1);
            pulses += snap.channels[0].stepped;
        }
        assert(pulses == 533);
        assert(std::fabs(snap.clock.period - internalClockPeriodMs(1333) * 0.001f) < 1e-6f);

        // runSnapshot follows the tempo: at 60 BPM a pulse-stepped channel steps half as often as at 120
        auto steps = [] (int tempo) {
            ModuleSnapshot sn;
            Rng rr;
            sn.channels[0].setType(EngineType::Slew, rr);
            sn.tempo = tempo;
            int n = 0;
            for (int ms = 0; ms < 4000; ++ms) {
                runSnapshot(sn, 1);
                n += sn.channels[0].stepped;
            }
            return n;
        };
        int at120 = steps(1200), at60 = steps(600), at90 = steps(900);
        assert(at120 == 32 && at60 == 16 && at90 == 24);

        // JSON: "tempo": 98.5 round trip; out of range refused
        static char json[SnapshotJsonMaxSize];
        ModuleSnapshot a;
        a.tempo = 985;
        writeSnapshotJson(a, json, sizeof(json));
        assert(std::strstr(json, "\"tempo\": 98.5,"));
        ModuleSnapshot b;
        assert(readSnapshotJson(json, b) && b.tempo == 985);
        ModuleSnapshot c;
        assert(readSnapshotJson("{\"version\": 1}", c) && c.tempo == DefaultTempo);
        assert(!readSnapshotJson("{\"version\": 1, \"tempo\": 0.5}", c));
        assert(!readSnapshotJson("{\"version\": 1, \"tempo\": 1000.1}", c));
        assert(readSnapshotJson("{\"version\": 1, \"tempo\": 1000}", c) && c.tempo == MaxTempo);
        a.ui.tempoHeld = true;
        writeSnapshotJson(a, json, sizeof(json));
        assert(readSnapshotJson(json, b) && b.ui.tempoHeld);

        // a tempo change is a patch change (saved to the SD card)
        Channel chs[NumChannels];
        assert(patchKey(chs, NumChannels, 1200) != patchKey(chs, NumChannels, 1201));
        assert(patchKey(chs, NumChannels) == patchKey(chs, NumChannels, DefaultTempo));
        printf("TEMPO: 120 BPM = 125 ms, %d pulses in a minute at 133.3 BPM, steps 16/24/32 at 60/90/120, JSON, save key\n", pulses);
    }
    // each channel's page and column (PAGE) round-trip in the ui object; left
    // out, nothing is written and the reader keeps -1 (unknown)
    {
        static char json[SnapshotJsonMaxSize];
        ModuleSnapshot a;
        writeSnapshotJson(a, json, sizeof(json));
        assert(!std::strstr(json, "channelParams"));
        ModuleSnapshot b;
        assert(readSnapshotJson(json, b) && b.ui.channelParams[0] == -1);
        a.ui.channelParams[0] = 6;       // CH1: page 2, F2
        a.ui.channelParams[5] = 3;       // CH6: page 1, F4
        writeSnapshotJson(a, json, sizeof(json));
        assert(std::strstr(json, "\"channelParams\": [6, 0, 0, 0, 0, 3, 0, 0]"));
        assert(readSnapshotJson(json, b) && b.ui.channelParams[0] == 6 && b.ui.channelParams[5] == 3 && b.ui.channelParams[1] == 0);
        assert(!readSnapshotJson("{\"version\": 1, \"ui\": { \"channelParams\": [10] }}", b));
        printf("PAGE: each channel's page and column round-trip in the ui JSON\n");
    }
    test303();
    testRoots();
    testGen();
    testChain();

    printf("all engine tests passed\n");
    return 0;
}
