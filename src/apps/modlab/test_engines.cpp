// Desktop test for ModLab engines. Build: g++ -std=c++17 -I<modlab dir> test_engines.cpp
#include "Engines.h"
#include <cassert>
#include <cstdio>
#include <set>

using namespace modlab;

int main() {
    Rng rng;

    // LFO: 1 Hz sine, 5V depth -> should hit about +-5V over one second
    Channel lfo;
    lfo.setType(EngineType::Lfo, rng);
    lfo.params[LfoRate] = 0;
    while (lfoRateHz(lfo.params[LfoRate]) < 1.f) lfo.params[LfoRate]++;
    float hz = lfoRateHz(lfo.params[LfoRate]);
    float lo = 10, hi = -10;
    for (int ms = 0; ms < 2000; ++ms) {
        lfo.tick(0.001f, 0, rng);
        lo = std::min(lo, lfo.cv);
        hi = std::max(hi, lfo.cv);
    }
    printf("LFO %.3f Hz sine: min %.2fV max %.2fV\n", hz, lo, hi);
    assert(lo < -4.9f && hi > 4.9f);

    // Offset/clamp
    lfo.params[LfoOffset] = 50;
    for (int ms = 0; ms < 2000; ++ms) { lfo.tick(0.001f, 0, rng); assert(lfo.cv <= 5.f); }

    // Turing locked (FLIP 0): pattern must repeat every LENGTH steps
    Channel tm;
    tm.setType(EngineType::Turing, rng);
    tm.params[TmProb] = 0;
    tm.params[TmLength] = 8;
    tm.params[TmScale] = ScaleChromatic;
    float seq[32];
    for (int i = 0; i < 32; ++i) { tm.tick(0.001f, 1, rng); seq[i] = tm.cv; }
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
        tm.tick(0.001f, 1, rng);
        pcs.insert(((int(std::lround(tm.cv * 12)) % 12) + 12) % 12);
    }
    printf("Minor pent pitch classes:");
    for (int pc : pcs) printf(" %d", pc);
    printf("\n");
    for (int pc : pcs) assert(pc == 0 || pc == 3 || pc == 5 || pc == 7 || pc == 10);

    // Per-step attenuation: step levels 0 -> output 0V on that step
    tm.params[TmScale] = ScaleOff;
    for (auto &l : tm.stepLevel) l = 0;
    for (int i = 0; i < 20; ++i) { tm.tick(0.001f, 1, rng); assert(tm.cv == 0.f); }

    // Clock divider /4: step advances once per 4 clocks
    tm.setType(EngineType::Turing, rng);
    tm.params[TmDiv] = 4;
    int s0 = tm.step;
    for (int i = 0; i < 3; ++i) tm.tick(0.001f, 1, rng);
    assert(tm.step == s0);
    tm.tick(0.001f, 1, rng);
    assert(tm.step == (s0 + 1) % tm.params[TmLength]);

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
        for (int ms = 0; ms < 333; ++ms) l.tick(0.001f, 0, rng);
        float phaseBefore = l.phase;
        float predicted[100];
        forecast(l, ClockForecast(), 0.02f, predicted, 100);
        assert(l.phase == phaseBefore);
        float maxErr = 0.f;
        for (int k = 0; k < 100; ++k) {
            for (int ms = 0; ms < 20; ++ms) l.tick(0.001f, 0, rng);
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
        t.params[TmDiv] = 2;
        // clock every 125 ms; run 1 s so the last clock was 0 ms ago... then 40 ms more
        int ms = 0;
        for (; ms < 1040; ++ms) t.tick(0.001f, (ms % 125) == 0 ? 1 : 0, rng);
        ClockForecast c; c.period = 0.125f; c.sinceLast = ((ms - 1) % 125 + 1) * 0.001f;
        float predicted[150];
        forecast(t, c, 0.02f, predicted, 150);
        for (int k = 0; k < 150; ++k) {
            for (int i = 0; i < 20; ++i, ++ms) t.tick(0.001f, (ms % 125) == 0 ? 1 : 0, rng);
            assert(t.cv == predicted[k]);
        }
        printf("Turing locked forecast: exact over 3 s\n");
    }

    printf("all engine tests passed\n");
    return 0;
}
