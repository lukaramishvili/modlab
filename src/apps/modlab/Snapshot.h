#pragma once

// A snapshot of the whole module: everything needed to draw exactly what the
// module shows (screen and LEDs) and to continue running from that moment.
// Plain data, platform independent. ModLabCore.h fills it from a running
// module (captureModule) and loads it back (restoreModule); SnapshotJson.h
// turns it into JSON and back. The doc screenshot generator consumes it.
//
// Format and fields: doc/modlab/features/state-snapshot.md.

#include "Engines.h"

namespace modlab {

static constexpr int SnapshotVersion = 1;

static constexpr int UiIntervalMs = 20;     // the UI task runs (and samples the scope) this often
static constexpr int InternalClockMs = 125; // fallback clock: 8 Hz (120 BPM 16ths)

// Scope history kept per channel by the UI: one sample per UI frame, from the
// left edge of the screen to "now" in the middle (256 / 2 + 1 samples).
static constexpr int ScopeHistoryLen = 129;

struct UiSnapshot {
    int channel = 0;            // selected channel, 0..7 (T1..T8)
    int param = 0;              // selected parameter, 0..4 (F1..F5)
    int heldStep = -1;          // step button held (shows the step view), -1 = none
    int heldTrack = -1;         // T button held (shows and edits that channel's GLIDE), -1 = none
    bool encoderHeld = false;   // encoder pressed: turning changes the engine type
    bool shiftHeld = false;     // SHIFT pressed: x10 editing
};

struct ModuleSnapshot {
    // patch data, engine state and last outputs of each channel
    Channel channels[NumChannels];

    // the engine task's random source
    uint32_t rng = Rng().s;

    // clock timing as the engine sees it; drives the scope forecast
    ClockForecast clock;

    UiSnapshot ui;

    // scope history (volts), oldest first; [ScopeHistoryLen - 1] is now
    float history[NumChannels][ScopeHistoryLen];

    // Only read from files, never captured: seconds to run the module forward
    // after loading (runSnapshot), so a hand-written patch shows a live scope.
    float run = 0.f;

    ModuleSnapshot() {
        for (int i = 0; i < NumChannels; ++i) {
            for (int k = 0; k < ScopeHistoryLen; ++k) history[i][k] = 0.f;
        }
    }
};

// Runs the module forward by `ms` milliseconds the way EngineTask does: every
// channel ticked each ms with the shared RNG, the clock from the snapshot (or
// the internal 8 Hz clock when it has none), the scope history sampled every
// UiIntervalMs. Deterministic: the same snapshot always gives the same result.
inline void runSnapshot(ModuleSnapshot &snap, int ms) {
    Rng rng;
    rng.s = snap.rng ? snap.rng : Rng().s;
    float period = snap.clock.period > 0.f ? snap.clock.period : InternalClockMs * 0.001f;
    int periodMs = int(std::lround(period * 1000.f));
    if (periodMs < 1) periodMs = 1;
    int sinceMs = int(std::lround(snap.clock.sinceLast * 1000.f));
    for (int t = 0; t < ms; ++t) {
        int clocks = 0;
        if (++sinceMs >= periodMs) { sinceMs = 0; clocks = 1; }
        for (int i = 0; i < NumChannels; ++i) {
            snap.channels[i].tick(0.001f, clocks, &rng, nullptr, period);
        }
        if ((t + 1) % UiIntervalMs == 0) {
            for (int i = 0; i < NumChannels; ++i) {
                float *h = snap.history[i];
                for (int k = 0; k + 1 < ScopeHistoryLen; ++k) h[k] = h[k + 1];
                h[ScopeHistoryLen - 1] = snap.channels[i].cv;
            }
        }
    }
    snap.rng = rng.s;
    snap.clock.period = period;
    snap.clock.sinceLast = sinceMs * 0.001f;
}

// Pointer to one state field inside a channel's engine state.
inline void *stateFieldPtr(EngineState &state, const StateField &field) {
    return reinterpret_cast<uint8_t *>(&state) + field.offset;
}
inline const void *stateFieldPtr(const EngineState &state, const StateField &field) {
    return reinterpret_cast<const uint8_t *>(&state) + field.offset;
}

} // namespace modlab
