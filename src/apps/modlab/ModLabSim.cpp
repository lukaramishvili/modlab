// ModLab: simulator entry point (desktop and browser/WebAssembly builds).
// The simulator steps in 1 ms ticks; the engine runs every tick, the UI every 20.

#include "ModLabCore.h"

#include "sim/Simulator.h"
#include "sim/frontend/Frontend.h"

#include <memory>

using namespace modlab;

struct ModLabApp {
    ButtonLedMatrix blm;
    Encoder encoder;
    Lcd lcd;
    Dac dac;
    Dio dio;
    GateOutput gateOutput;
    Midi midi;                   // sent to the front-end: "ModLab" virtual port if no other
    Settings settings;           // default calibration in the simulator

    SharedState state;
    EngineTask engine;
    UiTask ui;
    int uiDivider = 0;

    ModLabApp() :
        engine(state, dac, gateOutput, midi, settings),
        ui(state, blm, encoder, lcd)
    {
        state.init(dio);
    }

    void update() {
        engine.update();
        if (++uiDivider >= UiIntervalMs) {
            uiDivider = 0;
            ui.update();
        }
    }
};

static int runSimulator(int argc, char *argv[]) {
    std::unique_ptr<ModLabApp> app;

    sim::Simulator sim({
        .create = [&] () { app.reset(new ModLabApp()); },
        .destroy = [&] () { app.reset(); },
        .update = [&] () { app->update(); }
    });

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
