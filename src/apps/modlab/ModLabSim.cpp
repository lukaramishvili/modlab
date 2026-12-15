// ModLab: simulator entry point (desktop and browser/WebAssembly builds).
// The simulator steps in 1 ms ticks; the engine runs every tick, the UI every 20.
//
// Snapshots (doc/modlab/features/state-snapshot.md): SHIFT + PAGE (Left Shift + Left Alt) writes the
// whole module state to modlab-state-<n>.json and prints it; MODLAB_STATE=<file>
// loads one at start.

#include "ModLabCore.h"
#include "ModLabStorage.h"
#include "SnapshotJson.h"
#include "MidiSchedule.h"

#include "sim/Simulator.h"
#include "sim/frontend/Frontend.h"

#include <cstdio>
#include <cstdlib>
#include <memory>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

using namespace modlab;


static char jsonBuffer[SnapshotJsonMaxSize];

// Lives as long as the simulator (ModLabApp is recreated on restart, and the
// simulator cannot unregister observers).
// SHIFT + PAGE saves the state (PAGE alone switches an engine's parameter pages).
struct PageKeyObserver : sim::TargetInputHandler {
    bool pressed = false;
    bool shift = false;
    void writeButton(int index, bool down) override {
        if (index == KeyShift) shift = down;
        if (index == KeyPage && down && shift) pressed = true;
    }
};
static PageKeyObserver pageKey;

#ifdef __EMSCRIPTEN__
// Browser: MIDI out through Web MIDI (web/webmidi.js). The simulator runs in
// frame-sized bursts of 1 ms ticks; MidiSchedule turns each message's tick
// back into an evenly spaced send time.
EM_JS(void, modlabWebMidiSend, (double at, int b0, int b1, int b2, int length), {
    if (Module['modlabMidiSend']) Module['modlabMidiSend'](at, b0, b1, b2, length);
});

struct WebMidiOutput : sim::TargetOutputHandler, sim::TargetTickHandler {
    MidiSchedule schedule;
    void setTick(uint32_t tick) override {
        schedule.observe(tick, emscripten_get_now());
    }
    void writeMidiOutput(sim::MidiEvent event) override {
        if (event.kind != sim::MidiEvent::Message || event.port != 0) return;
        const auto &m = event.message;
        uint8_t d0 = m.length() > 1 ? m.raw()[1] : 0;
        uint8_t d1 = m.length() > 2 ? m.raw()[2] : 0;
        uint32_t tick = uint32_t(sim::Simulator::instance().ticks());
        double at = schedule.at(tick, emscripten_get_now(), MidiSchedule::isRelease(m.status(), d0, d1));
        if (at >= 0.0) modlabWebMidiSend(at, m.status(), d0, d1, m.length());
    }
};
static WebMidiOutput webMidi;   // lives as long as the simulator, like pageKey
#endif

struct ModLabApp {
    ButtonLedMatrix blm;
    Encoder encoder;
    Lcd lcd;
    Adc adc;                     // CV1..CV4 IN: the knobs under the panel
    Dac dac;
    Dio dio;
    GateOutput gateOutput;
    Midi midi;                   // sent to the front-end: "ModLab" virtual port if no other
    Settings settings;           // default calibration in the simulator
    SdCard sdCard;               // the image file sdcard.iso in the working directory
    fs::Volume volume;

    SharedState state;
    EngineTask engine;
    UiTask ui;
    StorageTask storage;
    int uiDivider = 0;
    int storageDivider = 0;
    uint32_t ms = 0;

    ModLabApp() :
        volume(sdCard),
        engine(state, adc, dac, gateOutput, midi, settings),
        ui(state, blm, encoder, lcd),
        storage(state, volume, true)
    {
        state.init(dio);
        if (const char *path = std::getenv("MODLAB_STATE")) {
            loadState(path);
            storage.skipLoad();
        }
    }

    void update() {
        engine.update();
        if (++uiDivider >= UiIntervalMs) {
            uiDivider = 0;
            ui.update();
        }
        ++ms;
        if (++storageDivider >= 100) {
            storageDivider = 0;
            storage.update(ms);
        }
        if (pageKey.pressed) {
            pageKey.pressed = false;
            saveState();
        }
    }

    void saveState() {
        std::unique_ptr<ModuleSnapshot> snap(new ModuleSnapshot());
        captureModule(state, ui, *snap);
        int len = writeSnapshotJson(*snap, jsonBuffer, sizeof(jsonBuffer));
        if (len >= int(sizeof(jsonBuffer))) {
            std::fprintf(stderr, "modlab: snapshot too large (%d bytes)\n", len);
            return;
        }
        char path[64];
        for (int n = 1; ; ++n) {
            std::snprintf(path, sizeof(path), "modlab-state-%d.json", n);
            FILE *existing = std::fopen(path, "r");
            if (!existing) break;
            std::fclose(existing);
        }
        if (FILE *f = std::fopen(path, "w")) {
            std::fwrite(jsonBuffer, 1, size_t(len), f);
            std::fclose(f);
        }
        // the browser build has no real files: the console is where it can be copied from
        std::printf("modlab: state saved to %s\n%s", path, jsonBuffer);
        std::fflush(stdout);
    }

    void loadState(const char *path) {
        FILE *f = std::fopen(path, "r");
        if (!f) { std::fprintf(stderr, "modlab: cannot open %s\n", path); return; }
        size_t len = std::fread(jsonBuffer, 1, sizeof(jsonBuffer) - 1, f);
        std::fclose(f);
        jsonBuffer[len] = '\0';
        std::unique_ptr<ModuleSnapshot> snap(new ModuleSnapshot());
        const char *error = nullptr;
        int offset = 0;
        if (!readSnapshotJson(jsonBuffer, *snap, &error, &offset)) {
            std::fprintf(stderr, "modlab: %s: %s at character %d\n", path, error, offset);
            return;
        }
        if (snap->run > 0.f) runSnapshot(*snap, int(std::lround(snap->run * 1000.f)));
        restoreModule(*snap, state, engine, ui);
        ui.redraw();
        std::printf("modlab: state loaded from %s\n", path);
        std::fflush(stdout);
    }
};

static int runSimulator(int argc, char *argv[]) {
    std::unique_ptr<ModLabApp> app;

    sim::Simulator sim({
        .create = [&] () { app.reset(new ModLabApp()); },
        .destroy = [&] () { app.reset(); },
        .update = [&] () { app->update(); }
    });

    sim.registerTargetInputObserver(&pageKey);
#ifdef __EMSCRIPTEN__
    sim.registerTargetOutputObserver(&webMidi);
    sim.registerTargetTickObserver(&webMidi);
#endif

    sim::Frontend frontend(sim);

    return frontend.main(argc, argv);
}

#ifdef __EMSCRIPTEN__
// The browser passes no command line. Using main() without arguments also
// avoids a main-export bug in some packaged Emscripten/clang combinations.
int main() {
    char name[] = "modlab";
    char *argv[] = { name, nullptr };
    return runSimulator(1, argv);
}
#else
int main(int argc, char *argv[]) {
    return runSimulator(argc, argv);
}
#endif
