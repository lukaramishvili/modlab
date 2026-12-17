// stb_sprintf, which ModLab formats all text with (EngineCommon.h): built here
#define STB_SPRINTF_IMPLEMENTATION
#include "../../libs/stb/stb_sprintf.h"
#undef STB_SPRINTF_IMPLEMENTATION
// Desktop test for ModLab MIDI out. Build: g++ -std=c++17 -I<modlab dir> test_midi.cpp
#include "ChannelMidi.h"
#include "MidiPage.h"
#include <cstring>
#include "MidiSchedule.h"
#include <cassert>
#include <cstdio>
#include <vector>

using namespace modlab;

struct Sent { uint32_t ms; MidiMsg m; };

// Runs MidiOut for one ms with the given sources, records what it emits.
struct Harness {
    MidiOut out;
    uint32_t ms = 1000;
    std::vector<Sent> sent;

    void tick(const MidiSource *src) {
        out.update(src, MidiChannels, ms);
        MidiMsg buf[32];
        int n = out.take(buf, 32);
        for (int i = 0; i < n; ++i) sent.push_back({ ms, buf[i] });
        ++ms;
    }
    void idle(int count) {
        MidiSource none[MidiChannels];
        for (int i = 0; i < count; ++i) tick(none);
    }
    void clear() { sent.clear(); }
};

static int status(const MidiMsg &m) { return m.data[0] & 0xf0; }
static int chan(const MidiMsg &m) { return m.data[0] & 0x0f; }
static bool isOn(const MidiMsg &m) { return status(m) == 0x90 && m.data[2] > 0; }
static bool isOff(const MidiMsg &m) { return status(m) == 0x80 || (status(m) == 0x90 && m.data[2] == 0); }

// Every note-on is followed by exactly one note-off for it before the next
// note-on on that channel, and nothing is held at the end.
static void checkNotesBalanced(const std::vector<Sent> &sent, const MidiOut &out) {
    int held[16];
    for (auto &h : held) h = -1;
    for (const auto &s : sent) {
        int c = chan(s.m);
        if (isOn(s.m)) { assert(held[c] < 0); held[c] = s.m.data[1]; }
        else if (isOff(s.m)) { assert(held[c] == s.m.data[1]); held[c] = -1; }
    }
    for (int c = 0; c < MidiChannels; ++c) assert(held[c] == out.heldNote(c));
}

int main() {
    // voltsToNote: 0 V = C4 = 60, 1 V/oct, clamped
    assert(voltsToNote(0.f) == 60);
    assert(voltsToNote(1.f) == 72);
    assert(voltsToNote(-1.f) == 48);
    for (int s = -24; s <= 24; ++s) assert(voltsToNote(s / 12.f) == 60 + s);
    assert(voltsToNote(-20.f) == 0);
    assert(voltsToNote(20.f) == 127);

    // voltsToCc: -5 V -> 0, 0 V -> 64, +5 V -> 127, clamped
    assert(voltsToCc(-5.f) == 0);
    assert(voltsToCc(0.f) == 64);
    assert(voltsToCc(5.f) == 127);
    assert(voltsToCc(-9.f) == 0);
    assert(voltsToCc(9.f) == 127);
    printf("voltsToNote / voltsToCc ok\n");

    // Start-up: All Notes Off (CC 123) on all 16 channels, exactly once
    {
        Harness h;
        h.idle(100);
        assert(h.sent.size() == 16);
        for (int c = 0; c < 16; ++c) {
            const auto &m = h.sent[c].m;
            assert(m.data[0] == (0xb0 | c) && m.data[1] == 123 && m.data[2] == 0);
            assert(h.sent[c].ms == 1000);
        }
        printf("start-up All Notes Off ok\n");
    }

    // TURING on a steady clock: note-on per fired step, off at the next step,
    // rests (steps that don't fire) only end the previous note
    {
        Harness h;
        h.idle(10);
        h.clear();
        MidiSource src[MidiChannels];
        src[1].mode = MidiSource::Notes;
        src[1].engine = 2;
        const bool fires[] = { true, true, false, true, false, false, true, true };
        int ons = 0, offs = 0, expectedOns = 0;
        for (int step = 0; step < 64; ++step) {
            for (int ms = 0; ms < 125; ++ms) {
                bool stepNow = ms == 0;
                src[1].stepped = stepNow;
                src[1].fired = stepNow && fires[step % 8];
                src[1].cv = (step % 12) / 12.f;
                if (src[1].fired) ++expectedOns;
                h.tick(src);
            }
        }
        for (const auto &s : h.sent) {
            assert(chan(s.m) == 1);
            if (isOn(s.m)) { ++ons; assert(s.m.data[2] == MidiOut::Velocity); }
            if (isOff(s.m)) ++offs;
        }
        checkNotesBalanced(h.sent, h.out);
        assert(ons == expectedOns);
        assert(offs == ons - (h.out.heldNote(1) >= 0 ? 1 : 0));
        // pitch: step 7 fires at cv 7/12 -> note 67
        bool found67 = false;
        for (const auto &s : h.sent) if (isOn(s.m) && s.m.data[1] == 67) found67 = true;
        assert(found67);
        printf("TURING notes: %d on, %d off, balanced\n", ons, offs);
    }

    // Type change, mode change to None (OFF) and releaseAll (RST IN) release a held note
    {
        for (int scenario = 0; scenario < 3; ++scenario) {
            Harness h;
            h.idle(10);
            MidiSource src[MidiChannels];
            src[3].mode = MidiSource::Notes;
            src[3].engine = 2;
            src[3].stepped = src[3].fired = true;
            src[3].cv = 0.f;
            h.tick(src);
            src[3].stepped = src[3].fired = false;
            h.tick(src);
            assert(h.out.heldNote(3) == 60);
            h.clear();
            if (scenario == 0) { src[3].engine = 1; src[3].mode = MidiSource::Cc; }
            if (scenario == 1) { src[3].engine = 0; src[3].mode = MidiSource::None; }
            if (scenario == 2) h.out.releaseAll();
            h.tick(src);
            assert(h.out.heldNote(3) == -1);
            assert(!h.sent.empty() && isOff(h.sent[0].m) && chan(h.sent[0].m) == 3 && h.sent[0].m.data[1] == 60);
        }
        printf("type change / OFF / reset release held notes\n");
    }

    // LFO: no CC while the value doesn't change; at most one CC per 20 ms per channel
    {
        Harness h;
        h.idle(10);
        h.clear();
        MidiSource src[MidiChannels];
        src[0].mode = MidiSource::Cc;
        src[0].engine = 1;
        src[0].cv = 1.f;
        for (int ms = 0; ms < 200; ++ms) h.tick(src);
        assert(h.sent.size() == 1);
        assert(h.sent[0].m.data[0] == 0xb0 && h.sent[0].m.data[1] == MidiOut::LfoCc && h.sent[0].m.data[2] == voltsToCc(1.f));
        h.clear();

        // a fast ramp: changes every ms, but sent at most every 20 ms, newest value
        for (int ms = 0; ms < 1000; ++ms) {
            src[0].cv = -5.f + (ms % 500) * 0.02f;
            h.tick(src);
        }
        assert(h.sent.size() >= 45 && h.sent.size() <= 51);
        for (size_t i = 1; i < h.sent.size(); ++i) assert(h.sent[i].ms - h.sent[i - 1].ms >= 20);
        printf("LFO CC: %zu CCs in 1 s of ramp\n", h.sent.size());
    }

    // CCs of the 8 channels are staggered, not all on one tick
    {
        Harness h;
        MidiSource src[MidiChannels];
        for (int c = 0; c < MidiChannels; ++c) { src[c].mode = MidiSource::Cc; src[c].engine = 1; }
        for (int ms = 0; ms < 2000; ++ms) {
            for (int c = 0; c < MidiChannels; ++c) src[c].cv = std::sin(ms * 0.01f + c) * 5.f;
            h.tick(src);
        }
        int perTick[2000 + 1000] = {};
        for (const auto &s : h.sent) if (status(s.m) == 0xb0 && s.m.data[1] == 1) perTick[s.ms - 1000]++;
        int maxPerTick = 0;
        for (int i = 100; i < 2000; ++i) maxPerTick = std::max(maxPerTick, perTick[i]);
        assert(maxPerTick <= 2);
        printf("8 LFOs: at most %d CC per tick after start-up\n", maxPerTick);
    }

    // Budget: all 8 channels busy (fast notes + LFOs). After the initial burst,
    // bytes per window never exceed the refill rate, and no note-off is lost.
    {
        Harness h;
        MidiSource src[MidiChannels];
        for (int c = 0; c < 4; ++c) { src[c].mode = MidiSource::Notes; src[c].engine = 2; }
        for (int c = 4; c < 8; ++c) { src[c].mode = MidiSource::Cc; src[c].engine = 1; }
        const int Ms = 3000;
        std::vector<int> bytes(Ms, 0);
        for (int ms = 0; ms < Ms; ++ms) {
            for (int c = 0; c < 4; ++c) {
                bool step = ms % (5 + c) == 0;     // a 200 Hz-ish clock storm
                src[c].stepped = step;
                src[c].fired = step;
                src[c].cv = ((ms / 7 + c) % 24) / 12.f;
            }
            for (int c = 4; c < 8; ++c) src[c].cv = std::sin(ms * 0.01f + c) * 5.f;
            size_t before = h.sent.size();
            h.tick(src);
            for (size_t i = before; i < h.sent.size(); ++i) bytes[ms] += h.sent[i].m.length;
        }
        // any window of W ms carries at most cap + W * rate bytes
        for (int w : { 1, 10, 100, 1000 }) {
            for (int s = 0; s + w <= Ms; ++s) {
                int sum = 0;
                for (int i = s; i < s + w; ++i) sum += bytes[i];
                assert(sum <= MidiOut::BudgetCap + w * MidiOut::BytesPerMs);
            }
        }
        // after 1 s the sustained rate is at most 3 bytes/ms
        int late = 0;
        for (int i = 1000; i < Ms; ++i) late += bytes[i];
        assert(late <= (Ms - 1000) * MidiOut::BytesPerMs + MidiOut::BudgetCap);

        // stop and drain: every note-on got its note-off
        for (auto &s : src) { s.stepped = s.fired = false; }
        for (int i = 0; i < 1000; ++i) h.tick(src);
        h.out.releaseAll();
        h.idle(1000);
        assert(h.out.queued() == 0);
        checkNotesBalanced(h.sent, h.out);
        for (int c = 0; c < MidiChannels; ++c) assert(h.out.heldNote(c) == -1);
        printf("budget: %d bytes in the last 2 s (limit %d), notes balanced\n", late, (Ms - 1000) * MidiOut::BytesPerMs);
    }

    // End to end with real engines: CH1 LFO, CH2 TURING (default patch), 8 Hz clock.
    // One note per fired step at the quantized pitch, all balanced; CC 1 on channel 1.
    {
        Rng rng;
        Channel chs[MidiChannels];
        for (int c = 0; c < MidiChannels; ++c) chs[c].midiChannel = uint8_t(c);   // as SharedState does
        chs[0].setType(EngineType::Lfo, rng);
        chs[1].setType(EngineType::Turing, rng);
        assert(midiSourceOf(chs[0]).mode == MidiSource::Cc);
        assert(midiSourceOf(chs[1]).mode == MidiSource::Notes);
        assert(midiSourceOf(chs[2]).mode == MidiSource::None);

        Harness h;
        int fired = 0;
        std::vector<int> firedNotes;
        MidiSource src[MidiChannels];
        for (int ms = 0; ms < 10000; ++ms) {
            for (int c = 0; c < MidiChannels; ++c) {
                chs[c].tick(0.001f, ms % 125 == 0 ? 1 : 0, &rng);
                src[c] = midiSourceOf(chs[c]);
            }
            if (chs[1].fired) { ++fired; firedNotes.push_back(voltsToNote(chs[1].cv)); }
            if (ms == 5000) {                       // switch TURING off mid-run: its note ends
                h.tick(src);
                chs[1].setType(EngineType::Off, rng);
                for (int c = 0; c < MidiChannels; ++c) src[c] = midiSourceOf(chs[c]);
            }
            h.tick(src);
        }
        h.idle(100);
        checkNotesBalanced(h.sent, h.out);
        assert(h.out.heldNote(1) == -1);
        std::vector<int> playedNotes;
        int ccs = 0;
        for (const auto &s : h.sent) {
            if (isOn(s.m)) { assert(chan(s.m) == 1); playedNotes.push_back(s.m.data[1]); }
            if (status(s.m) == 0xb0 && s.m.data[1] == MidiOut::LfoCc) { assert(chan(s.m) == 0); ++ccs; }
        }
        assert(playedNotes == firedNotes);
        assert(fired > 5 && ccs > 100);
        printf("end to end: %d TURING notes, %d LFO CCs, balanced\n", fired, ccs);
    }

    // MIDI page: modes per engine, field limits, names, routing
    {
        Rng rng;
        Channel ch;
        ch.midiChannel = 4;
        ch.setType(EngineType::Turing, rng);
        assert(ch.midiMode == MidiMode::Note);              // engines with notes start on NOTE
        editMidiField(ch, MfMode, 1);
        assert(ch.midiMode == MidiMode::Cc);
        editMidiField(ch, MfMode, 5);
        assert(ch.midiMode == MidiMode::Cc);                // stops at the end
        editMidiField(ch, MfMode, -2);
        assert(ch.midiMode == MidiMode::Off);
        ch.setType(EngineType::Slew, rng);
        assert(ch.midiMode == MidiMode::Off);               // OFF survives an engine change
        editMidiField(ch, MfMode, 1);
        assert(ch.midiMode == MidiMode::Note);              // every mode can play notes (THRESH)
        assert(ch.midiThreshold == 0);                      // SLEW: no own gate, 0.0 V
        editMidiField(ch, MfThreshold, -100);
        assert(ch.midiThreshold == MidiThresholdMin);       // no GATE below -5.0 V
        editMidiField(ch, MfMode, -1);
        assert(ch.midiMode == MidiMode::Off);
        editMidiField(ch, MfMode, 2);
        ch.setType(EngineType::Turing, rng);
        assert(ch.midiMode == MidiMode::Note && ch.midiThreshold == MidiThresholdGate);
        ch.setType(EngineType::Slew, rng);
        assert(ch.midiMode == MidiMode::Cc && ch.midiThreshold == 0);   // the natural mode is CC
        ch.setType(EngineType::Lfo, rng);
        assert(ch.midiThreshold == MidiThresholdGate);      // the LFO has its own gate
        assert(ch.midiMode == MidiMode::Cc);                // the LFO can play notes but starts on CC
        editMidiField(ch, MfMode, -1);
        assert(ch.midiMode == MidiMode::Note);              // OFF, NOTE, CC
        assert(midiFieldActive(ch, MfVelocity) && midiFieldActive(ch, MfThreshold));
        char tb[16];
        formatMidiField(ch, MfThreshold, tb, sizeof(tb)); assert(std::strcmp(tb, "GATE") == 0);
        editMidiField(ch, MfThreshold, 16);
        formatMidiField(ch, MfThreshold, tb, sizeof(tb)); assert(std::strcmp(tb, "-3.5V") == 0);
        editMidiField(ch, MfThreshold, -100);
        assert(ch.midiThreshold == MidiThresholdGate);
        editMidiField(ch, MfMode, 1);
        assert(ch.midiMode == MidiMode::Cc);

        editMidiField(ch, MfChannel, 100);  assert(ch.midiChannel == 15);
        editMidiField(ch, MfChannel, -100); assert(ch.midiChannel == 0);
        editMidiField(ch, MfCc, 500);       assert(ch.midiCc == 119);   // never a channel mode message
        editMidiField(ch, MfCc, -500);      assert(ch.midiCc == 0);
        editMidiField(ch, MfVelocity, -500); assert(ch.midiVelocity == 1);

        char buf[32];
        midiCcName(1, buf, sizeof(buf));   assert(std::strcmp(buf, "MOD WHEEL") == 0);
        midiCcName(74, buf, sizeof(buf));  assert(std::strcmp(buf, "CUTOFF (BRIGHTNESS)") == 0);
        midiCcName(17, buf, sizeof(buf));  assert(std::strcmp(buf, "GENERAL PURPOSE 2") == 0);
        midiCcName(81, buf, sizeof(buf));  assert(std::strcmp(buf, "GENERAL PURPOSE 6") == 0);
        midiCcName(39, buf, sizeof(buf));  assert(std::strcmp(buf, "LSB OF CC 7") == 0);
        midiCcName(3, buf, sizeof(buf));   assert(std::strcmp(buf, "UNDEFINED") == 0);
        midiNoteName(60, buf, sizeof(buf)); assert(std::strcmp(buf, "C4") == 0);
        midiNoteName(61, buf, sizeof(buf)); assert(std::strcmp(buf, "C#4") == 0);
        midiNoteName(0, buf, sizeof(buf));  assert(std::strcmp(buf, "C-1") == 0);

        // the settings reach the wire: CC 74 on MIDI channel 10
        ch.midiChannel = 9;
        ch.midiCc = 74;
        Harness h;
        h.idle(50);
        h.clear();
        MidiSource src[MidiChannels];
        for (int ms = 0; ms < 200; ++ms) {
            ch.tick(0.001f, 0, &rng);
            src[2] = midiSourceOf(ch);
            h.tick(src);
        }
        assert(!h.sent.empty());
        for (const auto &s : h.sent) assert(s.m.data[0] == (0xb0 | 9) && s.m.data[1] == 74);

        // a held note ends on its own MIDI channel when the channel is changed; velocity is used
        Harness n;
        n.idle(50);
        n.clear();
        MidiSource t[MidiChannels];
        t[0].mode = MidiSource::Notes; t[0].engine = 2; t[0].channel = 3; t[0].velocity = 42;
        t[0].stepped = t[0].fired = true;
        n.tick(t);
        t[0].stepped = t[0].fired = false;
        t[0].channel = 7;
        n.tick(t);
        n.idle(10);
        assert(n.sent.size() == 2);
        assert(n.sent[0].m.data[0] == (0x90 | 3) && n.sent[0].m.data[2] == 42);
        assert(n.sent[1].m.data[0] == (0x80 | 3) && n.sent[1].m.data[1] == n.sent[0].m.data[1]);
        printf("MIDI page: modes, limits, CC names, channel and CC routing ok\n");
    }

    // Browser scheduling (MidiSchedule): the simulator runs in frame-sized bursts
    // of 1 ms ticks; scheduled times must restore the even spacing.
    {
        assert(MidiSchedule::isRelease(0x81, 60, 0));
        assert(MidiSchedule::isRelease(0x91, 60, 0));
        assert(!MidiSchedule::isRelease(0x91, 60, 100));
        assert(MidiSchedule::isRelease(0xb3, 123, 0));
        assert(!MidiSchedule::isRelease(0xb3, 1, 64));

        MidiSchedule sched;
        Rng rng;
        const double start = 5000.0;        // page time when simulator tick 0 ran
        uint32_t tick = 0;
        double frame = start;
        std::vector<double> sent;           // scheduled times of the messages (one every 125 ticks)
        double maxAhead = 0.0;
        while (tick < 10000) {
            frame += 16.7 + (rng.unit() - 0.5) * 8.0;          // jittery animation frames
            double now = frame;
            uint32_t until = uint32_t(frame - start);           // the front-end catches up to here
            for (; tick < until; ++tick) {
                now += 0.005;                                   // running a tick takes a little time
                sched.observe(tick, now);
                if (tick % 125 == 0) {
                    double at = sched.at(tick, now, false);
                    assert(at >= now);
                    maxAhead = std::max(maxAhead, at - now);
                    sent.push_back(at);
                }
            }
        }
        // tick t runs once the page clock passes start + t + 1, so the offset
        // settles just above start + 1 ms: a constant, which spacing ignores
        assert(sched.offset() >= start + 1.0 && sched.offset() < start + 2.0);
        double worst = 0.0;
        for (size_t i = 2; i < sent.size(); ++i) {            // after the first frame
            worst = std::max(worst, std::fabs(sent[i] - sent[i - 1] - 125.0));
        }
        assert(worst < 1.0);
        assert(maxAhead <= MidiSchedule::LatencyMs + 1.0);
        printf("browser schedule: %zu messages, spacing error %.3f ms, at most %.1f ms ahead\n",
               sent.size(), worst, maxAhead);

        // A hidden tab: no frames for 2 s, then a catch-up. Stale messages are
        // dropped, except releases, which go out at once.
        frame += 2000.0;
        double now = frame;
        uint32_t until = uint32_t(frame - start);
        int dropped = 0, kept = 0, releases = 0;
        for (; tick < until; ++tick) {
            now += 0.005;
            sched.observe(tick, now);
            if (tick % 125 == 0) {
                double at = sched.at(tick, now, false);
                if (at < 0) ++dropped; else ++kept;
                double rel = sched.at(tick, now, true);
                assert(rel >= now);
                ++releases;
            }
        }
        assert(dropped >= 14 && kept <= 2);
        printf("hidden tab catch-up: %d stale dropped, %d kept, %d releases sent\n", dropped, kept, releases);
    }

    // velocity from a source: VEL without one; at +100 % the source alone over 1..127
    {
        Rng r;
        Channel chs[NumChannels];
        chs[0].setType(EngineType::Turing, r);
        chs[1].setType(EngineType::Lfo, r);
        chs[0].midiVelocity = 90;
        float cvIn[NumCvInputs] = { 0.f, 0.f, 0.f, 0.f };
        ModSources s;
        collectSources(chs, cvIn, s);
        assert(noteVelocity(chs[0], &s) == 90 && noteVelocity(chs[0], nullptr) == 90);

        chs[0].midiVelocityMod.source = cvInSource(0);          // CV IN 1, bipolar
        chs[0].midiVelocityMod.amount = DefaultVelocityModAmount;
        cvIn[0] = -5.f; collectSources(chs, cvIn, s); assert(noteVelocity(chs[0], &s) == 1);
        cvIn[0] = 0.f;  collectSources(chs, cvIn, s); assert(noteVelocity(chs[0], &s) == 64);
        cvIn[0] = 5.f;  collectSources(chs, cvIn, s); assert(noteVelocity(chs[0], &s) == 127);
        cvIn[0] = 9.f;  collectSources(chs, cvIn, s); assert(noteVelocity(chs[0], &s) == 127);  // clamped

        chs[0].midiVelocityMod.source = channelSource(1, SrcGate);  // CH2 GATE: accents
        chs[1].gate = false; collectSources(chs, cvIn, s); assert(noteVelocity(chs[0], &s) == 1);
        chs[1].gate = true;  collectSources(chs, cvIn, s); assert(noteVelocity(chs[0], &s) == 127);
        chs[0].midiVelocityMod.amount = 25;                         // half the add zone: VEL + a quarter of the range
        assert(noteVelocity(chs[0], &s) == 90 + 32);
        chs[0].midiVelocityMod.amount = 0;                          // no amount: VEL
        assert(noteVelocity(chs[0], &s) == 90);

        // midiSourceOf carries it; MidiOut plays it on the note-on
        chs[0].midiVelocityMod.amount = 100;
        chs[0].midiMode = MidiMode::Note;
        chs[0].noteStart = true;                                   // a note starts this tick
        MidiSource src[NumChannels];
        for (int c = 0; c < NumChannels; ++c) src[c] = midiSourceOf(chs[c], &s);
        assert(src[0].velocity == 127);
        MidiOut out;
        MidiMsg m[64];
        while (out.take(m, 64) > 0) {}                              // the start-up All Notes Off
        bool found = false;
        for (int ms = 0; ms < 40 && !found; ++ms) {                 // the wire rate frees the budget
            out.update(src, NumChannels, 1000 + ms);
            src[0].stepped = src[0].fired = false;
            int n = out.take(m, 64);
            for (int k = 0; k < n; ++k) if ((m[k].data[0] & 0xf0) == 0x90) { assert(m[k].data[2] == 127); found = true; }
        }
        assert(found);

        // the MIDI page shows the source next to the name
        char buf[16];
        formatMidiField(chs[0], MfVelocity, buf, sizeof(buf));
        assert(std::strcmp(buf, "90") == 0);
        printf("Velocity source: CV IN / gate / amount mapped to 1..127, sent on the note-on\n");
    }

    // LFO in NOTE mode: a note per gate, the pitch of the CV at the rise, off at the fall
    {
        Rng r;
        Channel chs[NumChannels];
        chs[0].setType(EngineType::Lfo, r);
        chs[0].midiMode = MidiMode::Note;
        chs[0].params[LfoShape] = ShapeSampleHold;            // a new random pitch every cycle
        chs[0].params[LfoRate] = 100;                          // ~4 Hz
        chs[0].params[LfoWidth] = 25;                          // the note lasts a quarter cycle
        chs[1].setType(EngineType::Turing, r);
        chs[1].midiMode = MidiMode::Off;
        chs[0].midiVelocityMod.source = channelSource(1, SrcCv);   // velocity from CH2's CV
        chs[0].midiVelocityMod.amount = 100;
        MidiOut out;
        MidiMsg m[64];
        int ons = 0, offs = 0, held = -1, pitches[64] = {}, distinct = 0;
        int onMs = 0, lengthMs = 0;
        bool velocityOk = true;
        for (int ms = 0; ms < 3000; ++ms) {
            for (int c = 0; c < NumChannels; ++c) chs[c].tick(0.001f, ms % 125 == 0 ? 1 : 0, &r);
            ModSources now;
            float cvIn[NumCvInputs] = {};
            collectSources(chs, cvIn, now);
            MidiSource src[NumChannels];
            for (int c = 0; c < NumChannels; ++c) src[c] = midiSourceOf(chs[c], &now);
            int expectedNote = voltsToNote(chs[0].rawCv);
            int expectedVel = noteVelocity(chs[0], &now);
            out.update(src, NumChannels, uint32_t(ms));
            int n = out.take(m, 64);
            for (int k = 0; k < n; ++k) {
                if (m[k].data[0] == 0x90 && m[k].data[2] > 0) {
                    assert(held < 0);                          // never two at once
                    assert(m[k].data[1] == expectedNote);
                    if (m[k].data[2] != expectedVel) velocityOk = false;
                    held = m[k].data[1];
                    onMs = ms;
                    bool seen = false;
                    for (int i = 0; i < distinct; ++i) seen |= pitches[i] == held;
                    if (!seen && distinct < 64) pitches[distinct++] = held;
                    ++ons;
                } else if ((m[k].data[0] == 0x80 || (m[k].data[0] == 0x90 && m[k].data[2] == 0)) && m[k].data[1] == held) {
                    held = -1;
                    lengthMs = ms - onMs;
                    ++offs;
                }
            }
        }
        float period = 1.f / lfoRateHz(100);
        assert(ons >= int(3.f / period) - 1 && ons <= int(3.f / period) + 1);
        assert(offs >= ons - 1);
        assert(std::fabs(lengthMs - period * 250.f) < 3.f);   // WIDTH 25 %: a quarter of the cycle
        assert(distinct > 3);                                  // S&H: the pitch changes
        assert(velocityOk);
        printf("LFO notes: %d notes over 3 s, %d pitches, %d ms long (WIDTH 25%%), velocity from CH2\n",
               ons, distinct, lengthMs);
    }

    // THRESH: notes while the CV is above it; a clocked step while above retriggers
    {
        Rng r;
        Channel rn;
        rn.setType(EngineType::Random, r);
        rn.params[RnGlide] = 0;                                  // stepped values
        rn.midiMode = MidiMode::Note;
        assert(rn.midiThreshold == MidiThresholdGate);           // its own gate by default
        rn.midiThreshold = 10;                                   // +1.0 V
        int starts = 0, ends = 0, stepsAbove = 0;
        bool on = false;
        for (int ms = 0; ms < 20000; ++ms) {
            bool clock = ms % 125 == 0;
            rn.tick(0.001f, clock ? 1 : 0, &r);
            bool above = on ? rn.rawCv > 1.f - MidiThresholdHysteresis : rn.rawCv > 1.f;
            if (clock && above) ++stepsAbove;
            if (rn.noteStart) { assert(above && rn.noteCv == rn.rawCv); ++starts; on = true; }
            if (rn.noteEnd) { assert(!above); ++ends; on = false; }
            assert(rn.noteOn == on);
            if (!clock) assert(!rn.noteStart && !rn.noteEnd);    // stepped values change only on a step
            MidiSource src = midiSourceOf(rn);
            assert(src.mode == MidiSource::Notes && src.fired == rn.noteStart);
        }
        assert(starts == stepsAbove && starts > 20);             // one note per step above +1 V
        assert(ends > 5 && ends <= starts);

        // THRESH GATE: RANDOM's own gate (its THRESH, RETRIG): a note per gate
        rn.midiThreshold = MidiThresholdGate;
        rn.params[RnThresh] = 10;
        rn.params[RnGates] = RandomRetrig;
        int gateStarts = 0, gateRises = 0;
        bool wasGate = rn.gate;
        on = rn.noteOn;
        for (int ms = 0; ms < 20000; ++ms) {
            rn.tick(0.001f, ms % 125 == 0 ? 1 : 0, &r);
            if (rn.gate && !wasGate) ++gateRises;
            wasGate = rn.gate;
            gateStarts += rn.noteStart;
        }
        assert(gateRises > 20 && gateStarts == gateRises);       // RETRIG gaps make new notes
        rn.params[RnGates] = RandomTie;
        gateStarts = gateRises = 0;
        int clocksAbove = 0;
        for (int ms = 0; ms < 20000; ++ms) {
            bool clock = ms % 125 == 0;
            bool before = rn.state.random.gate;
            rn.tick(0.001f, clock ? 1 : 0, &r);
            if (clock && before && rn.state.random.gate) ++clocksAbove;
            if (rn.gate && !wasGate) ++gateRises;
            wasGate = rn.gate;
            gateStarts += rn.noteStart;
        }
        assert(clocksAbove > 10 && gateStarts == gateRises);     // TIE: held steps make no new note

        // SLEW TRACK ramping slowly through THRESH: one note, no chatter
        Channel sl;
        sl.setType(EngineType::Slew, r);
        sl.params[SlMode] = SlewTrack;
        sl.params[SlGlide] = 10;                                 // x8: 1 V per second at 8 Hz
        sl.midiMode = MidiMode::Note;
        sl.midiThreshold = 0;
        float src[NumSources] = {};
        src[0] = -1.f;
        for (int ms = 0; ms < 2000; ++ms) sl.tick(0.001f, 0, &r, nullptr, 0.125f, src);
        src[0] = 1.f;
        int slStarts = 0, slEnds = 0;
        for (int ms = 0; ms < 3000; ++ms) {
            sl.tick(0.001f, 0, &r, nullptr, 0.125f, src);
            slStarts += sl.noteStart;
        }
        src[0] = -1.f;
        for (int ms = 0; ms < 3000; ++ms) {
            sl.tick(0.001f, 0, &r, nullptr, 0.125f, src);
            slEnds += sl.noteEnd;
        }
        assert(slStarts == 1 && slEnds == 1);
        printf("THRESH: RANDOM %d notes (one per step above +1 V), SLEW one note per crossing\n", starts);
    }

    // 303: a slide overlaps (note-on, then the old note's off), a tie sends
    // nothing, the note ends when the gate falls; velocity from the linked
    // 303 VEL, or without one 127 on accents
    for (int linked = 1; linked >= 0; --linked) {
        Rng r;
        Channel chs[NumChannels];
        StepPattern &pat = chs[0].patterns[0];
        const uint8_t times[5] = { AcidNote, AcidNote, AcidTie, AcidRest, AcidNote };
        for (int k = 0; k < 5; ++k) pat.time[k] = times[k];
        pat.pitch[0] = acidMakePitch(0, 0, false, true);    // C, slides
        pat.pitch[1] = acidMakePitch(7, 0, false, false);   // G
        pat.pitch[2] = acidMakePitch(0, 0, true, false);    // C, accent
        chs[0].setType(EngineType::Acid, r);
        chs[0].params[AcLength] = 5;
        if (linked) chs[1].setType(EngineType::AcidVel, r);
        assert(midiSourceOf(chs[0]).mode == MidiSource::Notes);
        Harness h;
        h.idle(30);
        h.clear();
        for (int ms = 0; ms < 5 * 125; ++ms) {
            for (int c = 0; c < 2; ++c) chs[c].tick(0.001f, ms % 125 == 0 ? 1 : 0, &r, nullptr, 0.125f, nullptr, c ? &chs[0] : nullptr);
            MidiSource src[MidiChannels];
            for (int c = 0; c < NumChannels; ++c) src[c] = midiSourceOf(chs[c], nullptr, c + 1 < NumChannels ? &chs[c + 1] : nullptr);
            h.tick(src);
        }
        std::vector<Sent> notes;
        for (const auto &s : h.sent) if (chan(s.m) == 0 && (isOn(s.m) || isOff(s.m))) notes.push_back(s);
        assert(notes.size() == 6);
        assert(isOn(notes[0].m) && notes[0].m.data[1] == 60);
        assert(isOn(notes[1].m) && notes[1].m.data[1] == 67 && notes[1].ms >= 1000 + 30 + 125);      // the slide: on first
        assert(isOff(notes[2].m) && notes[2].m.data[1] == 60 && notes[2].ms == notes[1].ms);          // then the old off
        assert(isOff(notes[3].m) && notes[3].m.data[1] == 67);                                           // the gate falls in the tie
        assert(notes[3].ms >= 1000 + 30 + 250 + 62 && notes[3].ms <= 1000 + 30 + 250 + 66);
        assert(isOn(notes[4].m) && notes[4].m.data[1] == 60 && notes[4].ms >= 1000 + 30 + 500);
        assert(isOff(notes[5].m) && notes[5].m.data[1] == 60 && notes[5].ms <= 1000 + 30 + 500 + 66);   // its gate fell
        if (linked) {
            assert(notes[0].m.data[2] == 64);               // NORM 50 % = 2.5 V
            assert(notes[4].m.data[2] > 64 && notes[4].m.data[2] < 127);
        } else {
            assert(notes[0].m.data[2] == 100 && notes[4].m.data[2] == 127);
        }
    }
    printf("303: slides overlap, ties send nothing, notes end with the gate, velocity from 303 VEL\n");

    printf("all MIDI tests passed\n");
    return 0;
}
