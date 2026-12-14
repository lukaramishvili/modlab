#pragma once

// When to send a MIDI message from the browser simulator (Web MIDI).
//
// In the browser, the simulator does not run once per millisecond: each
// animation frame (~16.7 ms) it catches up on all the 1 ms ticks since the
// last frame. Sent as they come, messages would leave in frame-sized bursts.
// Web MIDI's output.send(data, timestamp) can schedule them instead, so each
// message is given the real time its tick stands for, plus a fixed latency.
//
// Simulator tick t runs at wall time start + t ms (the front-end advances the
// simulator to its performance clock), so offset = start is the smallest
// (now - tick) ever seen: the newest tick of a burst comes closest to it.
//
// Pure: no browser, no OS. Tested in test_midi.cpp.

#include <cstdint>

namespace modlab {

class MidiSchedule {
public:
    static constexpr double LatencyMs = 20.0;   // > one 60 Hz frame, so bursts are absorbed
    static constexpr double StaleMs = 200.0;    // later than this: drop (a hidden tab catching up)

    // A note-off or All Notes Off: never dropped, so no note sticks.
    static bool isRelease(uint8_t status, uint8_t data0, uint8_t data1) {
        uint8_t kind = status & 0xf0;
        return kind == 0x80 || (kind == 0x90 && data1 == 0) || (kind == 0xb0 && data0 == 123);
    }

    // Call on every simulator tick, messages or not, so the offset settles
    // within the first frame (messages alone are too sparse for that).
    void observe(uint32_t tick, double nowMs) {
        double lag = nowMs - double(tick);
        if (!_known || lag < _offset) {
            _offset = lag;
            _known = true;
        }
    }

    // The time (on nowMs's clock) to send a message made in simulator tick
    // `tick`, or a negative value to drop it.
    double at(uint32_t tick, double nowMs, bool release) {
        observe(tick, nowMs);
        double ideal = double(tick) + _offset;      // when the tick happened in real time
        if (nowMs - ideal > StaleMs) return release ? nowMs : -1.0;
        double t = ideal + LatencyMs;
        return t > nowMs ? t : nowMs;
    }

    double offset() const { return _offset; }

private:
    bool _known = false;
    double _offset = 0.0;
};

} // namespace modlab
