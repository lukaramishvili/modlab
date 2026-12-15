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
#include <vector>
#include <initializer_list>
#include <cstdlib>

using namespace modlab;

static constexpr int KeyTrack0Test = 16;    // T1 (ModLabCore.h needs drivers, so not included here)

// Golden test: 60 s of 8 varied channels, ticked exactly like EngineTask does
// (shared Rng, channels in order, 1 ms ticks, clock every 125 ms), with
// parameter edits and a reset along the way. Every cv and gate goes into a
// checksum. Refactors must keep it identical. If a change is *meant* to alter
// outputs, update GoldenChecksum in the same commit and say why.
static constexpr uint64_t GoldenChecksum = 0xe24cc024524e2b8bull;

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
        static_assert(int(EngineType::Last) <= NumChannels - 1, "channel 5 can be TURING and every type still appears");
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
        assert(p.due(t + 1, patchKey(chs, NumChannels), stateKey(chs, NumChannels), true));     // SHIFT + T1 always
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

    printf("all engine tests passed\n");
    return 0;
}
