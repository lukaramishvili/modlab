#pragma once

// When to save the module to the SD card. Pure logic, like Engines.h: no
// files, no clock reads. ModLabStorage.h does the file work and asks this.
//
// An SD card wears with every write, and a small file rewrite also rewrites
// the FAT and directory sectors. So ModLab writes only when something it
// would lose has changed, and not at a fixed rate:
//
//   - the patch (engine types, params, step levels, GLIDE, MIDI settings,
//     cross-mod routing, S taps that turn steps on / off, 303 patterns):
//     saved EditDelayMs after the last edit, so a burst of encoder turns
//     is one write
//   - engine state worth keeping (TURING loops, EngineDesc::saveKey): saved at
//     most every StateIntervalMs, and only while it changes; a locked loop
//     doesn't count as changing, so a still patch writes nothing at all
//   - PAGE + T1: saved at once
//
// A failed save (no card) waits RetryMs before the next automatic try.
// See doc/modlab/features/sd-card-storage.md.

#include "Engines.h"
#include "Snapshot.h"           // DefaultTempo

namespace modlab {

// 8.3 names: FatFs is built without long file names. Saves go to the temp
// file first, then replace the main file; loading falls back to the temp file.
static const char *const SaveFile = "MODLAB.JSN";
static const char *const SaveTempFile = "MODLAB.TMP";

// One document of the save file as text: 8 channels x 16 full 303 slots with 16
// roots each need ~37 KB (CHAIN ~24 KB); test_engines.cpp checks that they fit.
static constexpr int SaveJsonSize = 39 * 1024;

inline uint32_t fnv1a(uint32_t h, const void *data, int len) {
    const uint8_t *p = static_cast<const uint8_t *>(data);
    for (int i = 0; i < len; ++i) { h ^= p[i]; h *= 16777619u; }
    return h;
}

// The patch: what the user set (TEMPO included).
inline uint32_t patchKey(const Channel *channels, int count, int tempo = DefaultTempo) {
    uint32_t h = 2166136261u;
    h = fnv1a(h, &tempo, int(sizeof(tempo)));
    for (int i = 0; i < count; ++i) {
        const Channel &ch = channels[i];
        uint8_t type = uint8_t(ch.type);
        uint8_t midi[7] = { uint8_t(ch.midiMode), ch.midiChannel, ch.midiCc, ch.midiVelocity,
                            ch.midiVelocityMod.source, uint8_t(ch.midiVelocityMod.amount),
                            uint8_t(int8_t(ch.midiThreshold)) };
        h = fnv1a(h, &type, 1);
        h = fnv1a(h, ch.params, int(sizeof(ch.params)));
        h = fnv1a(h, ch.stepLevel, int(sizeof(ch.stepLevel)));
        h = fnv1a(h, ch.stepGate, int(sizeof(ch.stepGate)));
        h = fnv1a(h, ch.stepNote, int(sizeof(ch.stepNote)));
        h = fnv1a(h, &ch.glide, int(sizeof(ch.glide)));
        h = fnv1a(h, &ch.polar, 1);
        h = fnv1a(h, &ch.level, int(sizeof(ch.level)));
        h = fnv1a(h, midi, 7);
        h = fnv1a(h, &ch.stepEdits, 1);
        // patterns only where an engine uses them (they stay when the type changes)
        if (ch.desc().flags & UsesPatterns) {
            h = fnv1a(h, ch.patterns, int(sizeof(ch.patterns)));
            h = fnv1a(h, &ch.pattern, 1);
            h = fnv1a(h, ch.gen.v, int(sizeof(ch.gen.v)));
            h = fnv1a(h, &ch.gen.seed, int(sizeof(ch.gen.seed)));
        }
        for (const auto &slot : ch.mod) {
            uint8_t m[2] = { slot.source, uint8_t(slot.amount) };
            h = fnv1a(h, m, 2);
        }
    }
    return h;
}

// The engine state worth keeping (TURING loops).
inline uint32_t stateKey(const Channel *channels, int count) {
    uint32_t h = 2166136261u;
    for (int i = 0; i < count; ++i) {
        uint32_t k = channels[i].desc().saveKey(channels[i].state, channels[i].params);
        h = fnv1a(h, &k, 4);
    }
    return h;
}

class SavePolicy {
public:
    static constexpr uint32_t EditDelayMs = 5 * 1000;
    static constexpr uint32_t StateIntervalMs = 5 * 60 * 1000;
    static constexpr uint32_t RetryMs = 60 * 1000;

    // What is on the card now (after loading it, or at start-up without a file).
    void baseline(uint32_t now, uint32_t patch, uint32_t state) {
        _savedPatch = _seenPatch = patch;
        _savedState = state;
        _lastSave = _lastChange = now;
        _retryAt = now;
    }

    // Called regularly with the current keys. True: start a save now.
    bool due(uint32_t now, uint32_t patch, uint32_t state, bool manual) {
        if (patch != _seenPatch) { _seenPatch = patch; _lastChange = now; }
        if (manual) return true;
        if (int32_t(now - _retryAt) < 0) return false;
        // unsaved edits: wait until the encoder rests (the state goes along with them)
        if (patch != _savedPatch) return now - _lastChange >= EditDelayMs;
        return state != _savedState && now - _lastSave >= StateIntervalMs;
    }

    // The keys of what was written (taken from the saved copy, not the live module).
    void saved(uint32_t now, uint32_t patch, uint32_t state) {
        _savedPatch = patch;
        _savedState = state;
        _lastSave = now;
    }

    void failed(uint32_t now) { _retryAt = now + RetryMs; }

private:
    uint32_t _savedPatch = 0, _seenPatch = 0, _savedState = 0;
    uint32_t _lastSave = 0, _lastChange = 0, _retryAt = 0;
};

} // namespace modlab
