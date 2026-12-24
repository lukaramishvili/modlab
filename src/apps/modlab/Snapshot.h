#pragma once

// A snapshot of the whole module: everything needed to draw exactly what the
// module shows (screen and LEDs) and to continue running from that moment.
// Plain data, platform independent. ModLabCore.h fills it from a running
// module (captureModule) and loads it back (restoreModule); SnapshotJson.h
// turns it into JSON and back. The doc screenshot generator consumes it.
//
// Format and fields: doc/modlab/features/state-snapshot.md.

#include "Engines.h"
#include "Modulation.h"

#include <new>

namespace modlab {

static constexpr int SnapshotVersion = 1;

static constexpr int UiIntervalMs = 20;     // the UI task runs (and samples the scope) this often
static constexpr int InternalClockMs = 125; // fallback clock at the default tempo: 8 Hz (120 BPM 16ths)

// TEMPO: the internal clock's tempo, in tenths of a BPM (1200 = 120.0 BPM),
// as the sequencer firmware: 1.0 .. 1000.0 BPM. The internal clock runs 16ths
// (4 pulses a beat), used whenever no clock arrives on CLK IN.
static constexpr int DefaultTempo = 1200;
static constexpr int MinTempo = 10;
static constexpr int MaxTempo = 10000;
static constexpr int InternalPulsesPerBeat = 4;

// Milliseconds between internal clock pulses at this tempo (tenths of a BPM).
inline float internalClockPeriodMs(int tempo) {
    if (tempo < MinTempo) tempo = MinTempo;
    if (tempo > MaxTempo) tempo = MaxTempo;
    return 600000.f / (float(tempo) * InternalPulsesPerBeat);
}

// Scope history kept per channel by the UI: one sample per UI frame, from the
// left edge of the screen to "now" in the middle (256 / 2 + 1 samples).
static constexpr int ScopeHistoryLen = 129;

// What turning the encoder edits while a step is held (TURING): nothing until
// an F button chooses, F2 its level, F4 its note (F4 is SCALE: notes).
enum StepField { StepFieldNone, StepFieldLevel, StepFieldNote, StepFieldCount };

struct UiSnapshot {
    int channel = 0;            // selected channel, 0..7 (T1..T8)
    int param = 0;              // selected parameter, 0..9: page 1 F1..F5, page 2 (PAGE) F1..F5
    // each channel's own selection, page x 5 + column (0..9); -1 = not known
    // (then the selected channel takes param, the others page 1, F1)
    int channelParams[NumChannels] = { -1, -1, -1, -1, -1, -1, -1, -1 };
    int heldStep = -1;          // step button held (shows the step view), -1 = none
    int heldTrack = -1;         // T button held (shows and edits that channel's GLIDE), -1 = none
    bool encoderHeld = false;   // encoder pressed: turning changes the engine type
    bool shiftHeld = false;     // SHIFT pressed: x10 editing
    bool midiPage = false;      // the MIDI page is open (PAGE + T4)
    int midiField = 0;          // its selected setting, 0..3 (F1..F4, MidiPage.h)
    int notice = 0;             // a StorageEvent shown in the header for a moment; not saved
    // cross-modulation (Picker.h)
    int picker = 0;             // 0 none, 1 source channels (SHIFT + Fx), 2 one channel's sources,
                                // 3 destination (PAGE + T3)
    int pickerChannel = 0;      // 2: the source channel; 3: the destination channel
    int pickerHover = 0;        // the hovered tile
    int heldParam = -1;         // an F button held over a modulated parameter: turning sets its amount
                                // (MIDI page: 3 = F4 over a velocity with a source)
    bool paused = false;        // PLAY toggled off: the channels stand still
    bool patternPage = false;   // PATT held: the pattern page (pattern engines)
    bool latchHeld = false;     // pattern page: F1 LATCH held (switches wait for its release)
    bool tempoHeld = false;     // TEMPO held: the header shows the tempo, turning changes it
    int stripField = 0;         // the channel strip's selected setting, 0..2 (hold T + F1..F3)
    int stepField = 0;          // what a held step's encoder edits: StepField (hold S + F1 / F2)
    bool genPage = false;       // 303: GEN is open (PERF)
    int genField = 0;           // its selected setting, GenField (page 1 F1..F5, page 2 F1..F4)
    // building a chain (CHAIN, S16): the draft, and what the next waveform gets
    bool chainBuild = false;
    StepPattern chainDraft = {};
    int chainLength = ChainLengthChannel;       // a length code; ChainLengthChannel = the channel's LENGTH
    bool chainSmooth = false;
    bool chainBipolar = false;
    // not part of the UI state, filled in for drawing: the module's TEMPO
    // (tenths of a BPM) and whether a clock on CLK IN overrides it
    int tempo = DefaultTempo;
    bool externalClock = false;
};

// What the SD card storage reports to the UI (ModLabStorage.h).
// The pattern page's notices share the header slot (UiSnapshot::notice).
enum StorageEvent : uint8_t {
    StorageNone, StorageSaved, StorageFailed, StorageLoaded, StorageNoCard,
    NoticeCopied, NoticePasted, NoticeInit, NoticeFilled, NoticeUndone, NoticeNothingToPaste,
    NoticeChainFull, NoticeRootsFull, NoticeGenerated,
};

inline const char *storageEventText(int event) {
    switch (event) {
    case StorageSaved:  return "SAVED";
    case StorageFailed: return "SAVE FAILED";
    case StorageLoaded: return "LOADED FROM SD";
    case StorageNoCard: return "NO SD CARD";
    case NoticeCopied:  return "PATTERN COPIED";
    case NoticePasted:  return "PATTERN PASTED";
    case NoticeInit:    return "PATTERN INITIALIZED";
    case NoticeFilled:  return "RANDOM PATTERN";
    case NoticeUndone:  return "UNDONE";
    case NoticeNothingToPaste: return "NOTHING COPIED";
    case NoticeChainFull: return "CHAIN FULL";
    case NoticeRootsFull: return "ROOTS FULL";
    case NoticeGenerated: return "GENERATED";
    default:            return "";
    }
}

// Front panel names, for doc images ("panel" in the JSON).
static constexpr int NumButtons = 37;       // button indices 0..36, see ARCHITECTURE.md §3
static const char *const buttonNames[NumButtons] = {
    "S9", "S10", "S11", "S12", "S13", "S14", "S15", "S16",
    "S1", "S2", "S3", "S4", "S5", "S6", "S7", "S8",
    "T1", "T2", "T3", "T4", "T5", "T6", "T7", "T8",
    "PLAY", "TEMPO", "PATT", "PERF", "PREV", "NEXT", "SHIFT", "PAGE",
    "F1", "F2", "F3", "F4", "F5",
};

// Jacks as printed on the panel, left to right, then GATE1..8 and CV1..8.
static constexpr int NumJacks = 26;
static const char *const jackNames[NumJacks] = {
    "MIDI IN", "MIDI OUT", "CLK IN", "RST IN", "CLK OUT", "RST OUT",
    "CV1 IN", "CV2 IN", "CV3 IN", "CV4 IN",
    "GATE1", "GATE2", "GATE3", "GATE4", "GATE5", "GATE6", "GATE7", "GATE8",
    "CV1", "CV2", "CV3", "CV4", "CV5", "CV6", "CV7", "CV8",
};

// Marks on the front panel that the module state doesn't hold: hands and
// cables, for doc images only. Read from files, never captured. Buttons the
// UI state holds (ui.heldStep, heldTrack, shiftHeld, encoderHeld) are drawn
// pressed anyway.
struct PanelMarks {
    bool pressed[NumButtons] = {};
    bool encoderPressed = false;
    int turn = 0;               // encoder arrow: +1 clockwise, -1 counter-clockwise, 0 none
    int cable[NumJacks] = {};   // 0 = no cable, else 1 + the order it was listed in (picks its colour)
};

struct ModuleSnapshot {
    // patch data, engine state and last outputs of each channel
    Channel channels[NumChannels];

    // the engine task's random source
    uint32_t rng = Rng().s;

    // the CV inputs, volts (SLEW can follow them)
    float cvIn[NumCvInputs] = {};

    // TEMPO, tenths of a BPM: the internal clock's tempo (part of the patch)
    int tempo = DefaultTempo;

    // clock timing as the engine sees it; drives the scope forecast
    ClockForecast clock;

    UiSnapshot ui;

    // scope history (volts), oldest first; [ScopeHistoryLen - 1] is now
    float history[NumChannels][ScopeHistoryLen];

    // Only read from files, never captured: seconds to run the module forward
    // after loading (runSnapshot), so a hand-written patch shows a live scope.
    float run = 0.f;

    // Only read from files, never captured: hands and cables for doc images.
    PanelMarks panel;

    ModuleSnapshot() {
        for (int i = 0; i < NumChannels; ++i) {
            for (int k = 0; k < ScopeHistoryLen; ++k) history[i][k] = 0.f;
        }
    }
};

// Puts a snapshot back to its defaults where it is. `snap = ModuleSnapshot()`
// would first build a whole ~11 KB snapshot on the stack: more than the module's
// storage task has (4 KB), which overran it and froze the module at start-up.
inline void resetSnapshot(ModuleSnapshot &snap) {
    snap.~ModuleSnapshot();
    new (&snap) ModuleSnapshot();
}

// What the engines follow, as EngineTask builds it: the CV inputs, then each
// channel's last output.
inline void snapshotSources(const ModuleSnapshot &snap, float *sources) {
    for (int i = 0; i < NumCvInputs; ++i) sources[i] = snap.cvIn[i];
    for (int i = 0; i < NumChannels; ++i) sources[SourceCh0 + i] = snap.channels[i].cv;
}

// Runs the module forward by `ms` milliseconds the way EngineTask does: every
// channel ticked each ms with the shared RNG, the clock from the snapshot (or
// the internal clock at the snapshot's tempo when it has none), the scope history sampled every
// UiIntervalMs. Deterministic: the same snapshot always gives the same result.
inline void runSnapshot(ModuleSnapshot &snap, int ms) {
    Rng rng;
    rng.s = snap.rng ? snap.rng : Rng().s;
    // the snapshot's clock (measured, or the internal one as captured), else
    // the internal clock at the tempo; fractional, like the engine task's
    float periodMs = snap.clock.period > 0.f ? snap.clock.period * 1000.f
                                             : internalClockPeriodMs(snap.tempo);
    if (periodMs < 1.f) periodMs = 1.f;
    float period = periodMs * 0.001f;
    float sinceMs = snap.clock.sinceLast * 1000.f;         // fractional: runs can be split up
    for (int t = 0; t < ms; ++t) {
        int clocks = 0;
        sinceMs += 1.f;
        if (sinceMs >= periodMs) {
            sinceMs -= periodMs;
            if (sinceMs >= periodMs) sinceMs = 0.f;
            clocks = 1;
        }
        float sources[NumSources];
        snapshotSources(snap, sources);                     // the CV inputs stay where they are
        ModSources mods;
        collectSources(snap.channels, sources, mods);       // cross-modulation, as the engine task does
        uint8_t gates = channelGates(snap.channels);
        for (int i = 0; i < NumChannels; ++i) {
            int effective[MaxParams];
            modulatedParams(snap.channels[i], mods, effective);
            snap.channels[i].tick(0.001f, clocks, &rng, effective, period, sources, i > 0 ? &snap.channels[i - 1] : nullptr, gates);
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
