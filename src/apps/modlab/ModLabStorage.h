#pragma once

// Saving the module to the SD card and loading it at start-up. Runs in its
// own low-priority task (FatFs is not thread-safe: only this task touches
// the card). When to save: Storage.h. What: the whole module as JSON
// (SnapshotJson.h) without the scope history, about 3 KB (up to ~17 KB with
// every 303 pattern slot filled), in MODLAB.JSN.
// See doc/modlab/features/sd-card-storage.md.

#include "ModLabCore.h"
#include "SnapshotJson.h"
#include "Storage.h"

#include "core/fs/FileSystem.h"

namespace modlab {

class StorageTask {
public:
    // formatIfUnreadable: the simulator formats its own card image; the module
    // never formats a user's card.
    StorageTask(SharedState &s, fs::Volume &volume, bool formatIfUnreadable = false) :
        _s(s), _volume(volume), _formatIfUnreadable(formatIfUnreadable) {}

    // Skip loading at start-up (the simulator loading a snapshot file instead).
    void skipLoad() { _skipLoad = true; }

    // Call every ~100 ms from the storage task.
    void update(uint32_t nowMs) {
        if (!_started) {
            _started = true;
            if (!_skipLoad && load()) return;
            _policy.baseline(nowMs, patchKey(_s.channels, NumChannels, _s.tempo), stateKey(_s.channels, NumChannels));
            return;
        }
        if (_loading) {
            if (_s.loadDone.load(std::memory_order_acquire) != _s.loadRequest.load(std::memory_order_relaxed)) return;
            _loading = false;
            _policy.baseline(nowMs, patchKey(_s.channels, NumChannels, _s.tempo), stateKey(_s.channels, NumChannels));
            return;
        }
        if (_capturing) {
            if (_s.captureDone.load(std::memory_order_acquire) != _s.captureRequest.load(std::memory_order_relaxed)) return;
            _capturing = false;
            save(nowMs);
            return;
        }
        uint32_t requests = _s.saveRequests.load(std::memory_order_acquire);
        bool manual = requests != _seenRequests;
        _seenRequests = requests;
        // the live channels are read without the engine's copy: only to notice changes
        if (_policy.due(nowMs, patchKey(_s.channels, NumChannels, _s.tempo), stateKey(_s.channels, NumChannels), manual)) {
            _manual = manual;
            _capturing = true;
            _s.captureRequest.fetch_add(1, std::memory_order_release);
        }
    }

private:
    bool mount() {
        if (_mounted) return true;
        if (!_volume.available()) return false;
        _mounted = _volume.mount() == fs::OK;
        if (!_mounted && _formatIfUnreadable && _volume.format() == fs::OK) _mounted = _volume.mount() == fs::OK;
        return _mounted;
    }

    bool readFile(const char *path) {
        if (!fs::exists(path)) return false;
        fs::File file(path, fs::File::Read);
        if (file.error() != fs::OK) return false;
        size_t len = 0;
        if (file.read(_json, sizeof(_json) - 1, &len) != fs::OK || len == 0 || len >= sizeof(_json) - 1) return false;
        _json[len] = '\0';
        _snap = ModuleSnapshot();
        return readSnapshotJson(_json, _snap);
    }

    // At start-up: the saved file, or the temp file if a save was cut short.
    bool load() {
        if (!mount()) {
            notify(StorageNoCard);
            return false;
        }
        if (!readFile(SaveFile) && !readFile(SaveTempFile)) return false;
        _s.loadFrom = _snap.channels;
        _s.loadTempo = _snap.tempo;
        _s.loadedUi = _snap.ui;
        _s.uiLoads.fetch_add(1, std::memory_order_release);
        _s.loadRequest.fetch_add(1, std::memory_order_release);
        _loading = true;
        notify(StorageLoaded);
        return true;
    }

    void save(uint32_t nowMs) {
        _snap = ModuleSnapshot();
        for (int i = 0; i < NumChannels; ++i) _snap.channels[i] = _s.saveCopy[i];
        _snap.tempo = _s.saveTempo;
        _snap.ui.channel = _s.uiChannel;
        _snap.ui.param = _s.uiParam;
        for (int i = 0; i < NumChannels; ++i) _snap.ui.channelParams[i] = _s.uiChannelParams[i];
        int len = writeSnapshotJson(_snap, _json, sizeof(_json), false);
        bool ok = len < int(sizeof(_json)) && mount() && writeFile(len);
        if (ok) {
            _policy.saved(nowMs, patchKey(_s.saveCopy, NumChannels, _s.saveTempo), stateKey(_s.saveCopy, NumChannels));
            if (_manual) notify(StorageSaved);
        } else {
            _mounted = false;                   // card pulled? mount again next time
            _policy.failed(nowMs);
            if (_manual) notify(_volume.available() ? StorageFailed : StorageNoCard);
        }
    }

    // Write the temp file in full, then replace the saved file with it.
    bool writeFile(int len) {
        {
            fs::File file(SaveTempFile, fs::File::Write);
            if (file.error() != fs::OK) return false;
            if (file.writeAll(_json, size_t(len)) != fs::OK) return false;
            if (file.close() != fs::OK) return false;
        }
        if (fs::exists(SaveFile) && fs::remove(SaveFile) != fs::OK) return false;
        return fs::rename(SaveTempFile, SaveFile) == fs::OK;
    }

    void notify(StorageEvent event) {
        _s.storageEvent = event;
        _s.storageEvents.fetch_add(1, std::memory_order_release);
    }

    SharedState &_s;
    fs::Volume &_volume;
    bool _formatIfUnreadable;
    bool _skipLoad = false;
    bool _started = false;
    bool _mounted = false;
    bool _loading = false;
    bool _capturing = false;
    bool _manual = false;
    uint32_t _seenRequests = 0;
    SavePolicy _policy;
    ModuleSnapshot _snap;
    char _json[20 * 1024];          // 8 channels x 16 full 303 patterns fit (~17 KB)
};

} // namespace modlab
