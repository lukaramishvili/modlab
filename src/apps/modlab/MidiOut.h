#pragma once

// ModLab MIDI out: turns channel outputs into MIDI messages.
// Pure logic, like Engines.h: no drivers, no OS, no heap. The caller sends
// what take() returns through the platform's Midi driver.
//
// It does not read engines directly. Each tick the caller fills one
// MidiSource per channel (what the engine did), so this file stays
// independent of the engine code:
//
//   Notes (TURING) -> note-on on MIDI channel n when a step fires its gate,
//                     note-off when the next step starts
//   Cc (LFO)       -> CC 1 on MIDI channel n (on change, at most every 20 ms)
//   None (OFF)     -> nothing
//
// A token bucket keeps the output under the MIDI wire rate, so the hardware
// driver's 64-byte TX buffer never fills (its send() busy-waits when full).
// See doc/modlab/features/desktop-midi-out.md.

#include <cmath>
#include <cstdint>

namespace modlab {

static constexpr int MidiChannels = 8;

inline int midiClamp(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

// 1 V/oct, 0 V = C4 = 60
inline int voltsToNote(float volts) {
    return midiClamp(60 + int(std::lround(volts * 12.f)), 0, 127);
}

// -5 V .. +5 V -> 0 .. 127
inline int voltsToCc(float volts) {
    return midiClamp(int(std::lround((volts + 5.f) / 10.f * 127.f)), 0, 127);
}

// What one channel did this tick, as far as MIDI cares.
struct MidiSource {
    enum Mode : uint8_t { None, Notes, Cc };
    Mode mode = None;
    uint8_t engine = 0;     // engine type id: a change releases the held note
    float cv = 0.f;         // output in volts (quantized pitch for Notes)
    bool stepped = false;   // Notes: a step happened this tick
    bool fired = false;     // Notes: that step fired the gate
};

struct MidiMsg {
    uint8_t data[3];
    uint8_t length;
};

class MidiOut {
public:
    static constexpr int BytesPerMs = 3;        // 31250 baud = 3.125 bytes/ms
    static constexpr int BudgetCap = 48;        // stays under the driver's 64-byte TX buffer
    static constexpr int CcIntervalMs = 20;     // per channel
    static constexpr int CcStaggerMs = 2;       // channel i starts its CC slots at i * 2 ms
    static constexpr int Velocity = 100;
    static constexpr int LfoCc = 1;             // mod wheel
    static constexpr int QueueSize = 64;        // note messages waiting for budget

    MidiOut() { reset(); }

    // Forget everything and queue All Notes Off (CC 123) on channels 1-8.
    void reset() {
        for (auto &v : _voices) v = Voice();
        _head = _count = 0;
        _budget = BudgetCap;
        _started = false;
        _ccCursor = 0;
        for (int i = 0; i < MidiChannels; ++i) push(cc(i, 123, 0));
    }

    // Release every held note (RST IN). The next steps play normally.
    void releaseAll() {
        for (int i = 0; i < MidiChannels; ++i) releaseNote(i);
    }

    // Once per engine tick, after all channels ticked. nowMs counts milliseconds.
    void update(const MidiSource *sources, int numChannels, uint32_t nowMs) {
        if (!_started) {
            _started = true;
            _lastMs = nowMs;
            for (int i = 0; i < MidiChannels; ++i) _voices[i].nextCcMs = nowMs + i * CcStaggerMs;
        }
        uint32_t elapsed = nowMs - _lastMs;
        _lastMs = nowMs;
        _budget = elapsed >= uint32_t(BudgetCap) ? BudgetCap : midiClamp(_budget + int(elapsed) * BytesPerMs, 0, BudgetCap);

        if (numChannels > MidiChannels) numChannels = MidiChannels;

        // note-offs for every channel first, then note-ons
        for (int i = 0; i < numChannels; ++i) {
            const auto &src = sources[i];
            auto &v = _voices[i];
            if (src.engine != v.lastEngine || src.mode != v.lastMode) {
                releaseNote(i);
                v.lastEngine = src.engine;
                v.lastMode = src.mode;
                v.lastCc = -1;
                v.ccValue = -1;
            }
            if (src.mode == MidiSource::Notes && src.stepped) releaseNote(i);
        }
        for (int i = 0; i < numChannels; ++i) {
            const auto &src = sources[i];
            auto &v = _voices[i];
            if (src.mode == MidiSource::Notes && src.stepped && src.fired) {
                // keep room for one note-off per channel, so offs are never lost
                if (QueueSize - _count > MidiChannels) {
                    int note = voltsToNote(src.cv);
                    push(msg(0x90 | i, note, Velocity));
                    v.heldNote = int8_t(note);
                }
            } else if (src.mode == MidiSource::Cc) {
                v.ccValue = int16_t(voltsToCc(src.cv));
            }
        }
    }

    // Messages to send now, within the byte budget. Returns how many were written.
    int take(MidiMsg *out, int max) {
        int n = 0;
        // notes (and the start-up All Notes Off) in order
        while (n < max && _count > 0 && _budget >= _queue[_head].length) {
            out[n++] = _queue[_head];
            _budget -= _queue[_head].length;
            _head = (_head + 1) % QueueSize;
            --_count;
        }
        if (_count > 0) return n;   // CCs wait until the notes are out

        // CCs, round robin so no channel starves, newest value only
        for (int k = 0; k < MidiChannels && n < max && _budget >= 3; ++k) {
            int i = (_ccCursor + k) % MidiChannels;
            auto &v = _voices[i];
            if (v.ccValue < 0 || v.ccValue == v.lastCc) continue;
            if (int32_t(_lastMs - v.nextCcMs) < 0) continue;
            out[n++] = cc(i, LfoCc, v.ccValue);
            _budget -= 3;
            v.lastCc = v.ccValue;
            v.nextCcMs = _lastMs + CcIntervalMs;
            _ccCursor = (i + 1) % MidiChannels;
        }
        return n;
    }

    int heldNote(int channel) const { return _voices[channel].heldNote; }
    int queued() const { return _count; }

private:
    struct Voice {
        int8_t heldNote = -1;
        int16_t lastCc = -1;                    // last CC value sent, -1 = none
        int16_t ccValue = -1;                   // value to send, -1 = none
        uint32_t nextCcMs = 0;
        uint8_t lastEngine = 0;
        MidiSource::Mode lastMode = MidiSource::None;
    };

    static MidiMsg msg(int status, int d0, int d1) {
        return MidiMsg{ { uint8_t(status), uint8_t(d0), uint8_t(d1) }, 3 };
    }
    static MidiMsg cc(int channel, int number, int value) { return msg(0xb0 | channel, number, value); }

    void releaseNote(int channel) {
        auto &v = _voices[channel];
        if (v.heldNote >= 0) {
            push(msg(0x80 | channel, v.heldNote, 0));
            v.heldNote = -1;
        }
    }

    bool push(const MidiMsg &m) {
        if (_count >= QueueSize) return false;
        _queue[(_head + _count) % QueueSize] = m;
        ++_count;
        return true;
    }

    Voice _voices[MidiChannels];
    MidiMsg _queue[QueueSize];
    int _head = 0;
    int _count = 0;
    int _budget = BudgetCap;
    bool _started = false;
    uint32_t _lastMs = 0;
    int _ccCursor = 0;
};

} // namespace modlab
