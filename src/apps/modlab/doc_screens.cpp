// Doc screenshots: renders each doc/modlab/screens/<name>.json (a module
// snapshot, see doc/modlab/features/state-snapshot.md) to two PNGs next to it:
//   <name>.png          the whole front panel: screen, LEDs, pressed buttons,
//                       encoder arrow and cables (ModulePanel.h)
//   <name>-screen.png   the screen alone, 3x
// with the module's own drawing code (Screen.h). Runs on the desktop, no SDL.
//
//   doc_screens --panel <frontpanel.png> <dir>           write the PNGs that changed, delete orphans
//   doc_screens --panel <frontpanel.png> --check <dir>   write nothing; fail if any PNG is out of date
//
// Both fail if an engine type has no screen showing it. Built and run by
// ./doc-screens.sh at the repository root.

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#include "Screen.h"
#include "SnapshotJson.h"
#include "ModulePanel.h"

#include "core/gfx/FrameBuffer.h"

#include "libs/stb/stb_image_write.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
#include <string>
#include <vector>

using namespace modlab;
namespace fs = std::filesystem;

static constexpr int Scale = 3;                 // 256 x 64 -> 768 x 192

static bool readFile(const fs::path &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return true;
}

static void appendBytes(void *context, void *data, int size) {
    auto &out = *static_cast<std::vector<uint8_t> *>(context);
    out.insert(out.end(), static_cast<uint8_t *>(data), static_cast<uint8_t *>(data) + size);
}

// The screen of a snapshot: 256 x 64 levels 0..15.
static void renderScreen(const ModuleSnapshot &snap, uint8_t *pixels) {
    static Screen screen;
    FrameBuffer8bit frameBuffer(ScreenW, ScreenH, pixels);
    float brightness = 1.f;
    Canvas canvas(frameBuffer, brightness);
    UiSnapshot ui = snap.ui;
    ui.tempo = snap.tempo;                  // drawn with the module's TEMPO
    float sources[NumSources];
    snapshotSources(snap, sources);
    screen.draw(canvas, snap.channels[ui.channel], ui, snap.history[ui.channel], 0, snap.clock, sources,
                snap.channels, &snap.history[0][0]);
}

// The screen alone, as a scaled-up greyscale PNG.
static std::vector<uint8_t> renderScreenPng(const uint8_t *pixels) {
    // 16 grey levels, as the simulator's screenshot maps them
    std::vector<uint8_t> image(ScreenW * Scale * ScreenH * Scale);
    for (int y = 0; y < ScreenH * Scale; ++y) {
        for (int x = 0; x < ScreenW * Scale; ++x) {
            int level = std::min(15, int(pixels[(y / Scale) * ScreenW + x / Scale]));
            image[y * ScreenW * Scale + x] = uint8_t(level * 255 / 15);
        }
    }
    std::vector<uint8_t> png;
    stbi_write_png_to_func(appendBytes, &png, ScreenW * Scale, ScreenH * Scale, 1, image.data(), ScreenW * Scale);
    return png;
}

// Writes (or in check mode, compares) one PNG. Returns false on a problem.
static bool emit(const fs::path &image, const std::vector<uint8_t> &png, bool check, int &written, int &unchanged) {
    std::string existing;
    bool same = readFile(image, existing) && existing.size() == png.size() &&
                std::memcmp(existing.data(), png.data(), png.size()) == 0;
    if (same) {
        ++unchanged;
        return true;
    }
    if (check) {
        std::fprintf(stderr, "%s: out of date (run ./doc-screens.sh)\n", image.c_str());
        return false;
    }
    std::ofstream out(image, std::ios::binary);
    out.write(reinterpret_cast<const char *>(png.data()), std::streamsize(png.size()));
    if (!out) {
        std::fprintf(stderr, "%s: cannot write\n", image.c_str());
        return false;
    }
    std::printf("wrote %s\n", image.c_str());
    ++written;
    return true;
}

int main(int argc, char *argv[]) {
    bool check = false;
    const char *dirArg = nullptr;
    const char *panelArg = nullptr;
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], "--check") == 0) check = true;
        else if (std::strcmp(argv[i], "--panel") == 0 && i + 1 < argc) panelArg = argv[++i];
        else dirArg = argv[i];
    }
    if (!dirArg || !panelArg) {
        std::fprintf(stderr, "usage: doc_screens --panel <frontpanel.png> [--check] <screens dir>\n");
        return 2;
    }
    ModulePanel panel;
    if (!panel.loadArtwork(panelArg)) {
        std::fprintf(stderr, "%s: cannot load the front panel artwork\n", panelArg);
        return 2;
    }
    fs::path dir(dirArg);

    std::vector<fs::path> states, images;
    for (const auto &entry : fs::directory_iterator(dir)) {
        if (entry.path().extension() == ".json") states.push_back(entry.path());
        if (entry.path().extension() == ".png") images.push_back(entry.path());
    }
    std::sort(states.begin(), states.end());

    int failures = 0, written = 0, unchanged = 0;
    std::set<int> shown;                         // engine types on some screen
    std::set<fs::path> expected;
    static ModuleSnapshot snap;

    for (const auto &state : states) {
        std::string json;
        if (!readFile(state, json)) {
            std::fprintf(stderr, "%s: cannot read\n", state.c_str());
            ++failures;
            continue;
        }
        const char *error = nullptr;
        int offset = 0;
        if (!readSnapshotJson(json.c_str(), snap, &error, &offset)) {
            std::fprintf(stderr, "%s: %s at character %d\n", state.c_str(), error, offset);
            ++failures;
            continue;
        }
        if (snap.run > 0.f) runSnapshot(snap, int(std::lround(snap.run * 1000.f)));
        shown.insert(int(snap.channels[snap.ui.channel].type));

        static uint8_t pixels[ScreenW * ScreenH];
        renderScreen(snap, pixels);

        fs::path base = state;
        base.replace_extension();
        fs::path moduleImage = base.string() + ".png";
        fs::path screenImage = base.string() + "-screen.png";
        expected.insert(moduleImage);
        expected.insert(screenImage);
        if (!emit(moduleImage, panel.renderPng(snap, pixels), check, written, unchanged)) ++failures;
        if (!emit(screenImage, renderScreenPng(pixels), check, written, unchanged)) ++failures;
    }

    // PNGs whose state file is gone
    for (const auto &image : images) {
        if (expected.count(image)) continue;
        if (check) {
            std::fprintf(stderr, "%s: no %s next to it\n", image.c_str(), image.stem().string().append(".json").c_str());
            ++failures;
        } else {
            fs::remove(image);
            std::printf("removed %s\n", image.c_str());
        }
    }

    // every engine is shown on at least one screen
    for (int t = 0; t < int(EngineType::Last); ++t) {
        if (EngineType(t) == EngineType::Off || shown.count(t)) continue;
        std::fprintf(stderr, "no screen shows %s: add a state for it to %s\n", engineTable[t].name, dir.c_str());
        ++failures;
    }

    std::printf("doc screens: %d unchanged, %d written, %d problem%s\n",
                unchanged, written, failures, failures == 1 ? "" : "s");
    return failures ? 1 : 0;
}
