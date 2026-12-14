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

// Scope history kept per channel by the UI: one sample per UI frame, from the
// left edge of the screen to "now" in the middle (256 / 2 + 1 samples).
static constexpr int ScopeHistoryLen = 129;

struct UiSnapshot {
    int channel = 0;            // selected channel, 0..7 (T1..T8)
    int param = 0;              // selected parameter, 0..4 (F1..F5)
    int heldStep = -1;          // step button held (shows the step view), -1 = none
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

    ModuleSnapshot() {
        for (int i = 0; i < NumChannels; ++i) {
            for (int k = 0; k < ScopeHistoryLen; ++k) history[i][k] = 0.f;
        }
    }
};

// Pointer to one state field inside a channel's engine state.
inline void *stateFieldPtr(EngineState &state, const StateField &field) {
    return reinterpret_cast<uint8_t *>(&state) + field.offset;
}
inline const void *stateFieldPtr(const EngineState &state, const StateField &field) {
    return reinterpret_cast<const uint8_t *>(&state) + field.offset;
}

} // namespace modlab
