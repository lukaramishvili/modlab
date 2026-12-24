#pragma once

// The ModLab screen, drawn from state alone: the selected channel, the UI
// selection, the scope history and the clock timing. No drivers, no OS, no
// clock reads, so the same pixels come out on the module, in the simulator
// and in the doc screenshot renderer (doc_screens.cpp).

#include "core/gfx/Canvas.h"
#include "core/utils/StringBuilder.h"

#include "Engines.h"
#include "MidiOut.h"
#include "MidiPage.h"
#include "Picker.h"
#include "Snapshot.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace modlab {

// button indices (see apps/sequencer/ui/MatrixMap.h and ARCHITECTURE.md §3)
static constexpr int KeyTrack0 = 16;
static constexpr int KeyF0 = 32;
static constexpr int KeySteps = 8;                  // PAGE + S1, "STEPS" on the panel: back to the main view
static constexpr int KeyPlay = 24;                  // PLAY: pause / continue; SHIFT + PLAY: restart
static constexpr int KeyTempo = 25;                 // hold TEMPO + turn: the internal clock's tempo
static constexpr int KeyShift = 30;
static constexpr int KeyPage = 31;                  // tap: the engine's next page of parameters; PAGE + S / T: printed pages
static constexpr int KeyPatt = 26;                  // PATT held: the pattern page
static constexpr int KeyPerf = 27;                  // PERF: CHAIN's TRIPLET, the 303's GEN
static constexpr int KeyPrev = 28;                  // PREV / NEXT: the 303's roots (SHIFT: one less / more)
static constexpr int KeyNext = 29;
static constexpr int KeyMidiPage = KeyTrack0 + 3;   // PAGE + T4, "MIDI OUTPUT" on the panel
static constexpr int KeySave = KeyTrack0;           // PAGE + T1, "PROJECT" on the panel: save to SD
static constexpr int KeyRouting = KeyTrack0 + 2;    // PAGE + T3, "ROUTING" on the panel: send to (cross-mod)
static constexpr int NumLeds = 32;          // buttons 0..31 have an LED; F1..F5 (32..36) don't
inline int stepToKey(int step) { return step < 8 ? 8 + step : step - 8; }
inline int keyToStep(int key) { return key < 8 ? key + 8 : key - 8; }

// The LEDs, by button index, as a pure function of the state.
struct PanelLeds {
    bool red[NumLeds];
    bool green[NumLeds];
};

// T1..T8: red = that channel's gate, green = selected. S1..S16, for an engine
// with steps: red = current step, green = steps in the loop with a level above 0
// (a pattern engine: steps that play, of the edit pattern; the playhead only
// while it edits the playing pattern). A linked 303 VEL: green = accented
// steps of the playing pattern, ties included.
// PERF on a 303: green while GEN is open.
// PREV / NEXT on a 303: green while the edit pattern has another root that way.
// running: PLAY lit green while running, red while paused.
// patternPage (PATT held): S1..S16 are the selected channel's pattern slots:
// green = playing, red = queued (or picked with LATCH: latched), else red =
// the pattern the S buttons edit when it isn't the playing one.
// CHAIN: S1..S8 green = its waveforms, red = the one playing; S9..S13 its
// LENGTH; S14 DOT, S15 SMOOTH, PATT SLOW, PERF TRIPLET lit while on; S16 green =
// a chain plays, red = building one (ui): then all show the draft.
inline void panelLeds(const Channel *channels, int selected, PanelLeds &leds, bool running = true,
                      bool patternPage = false, int latched = -1, const UiSnapshot *ui = nullptr) {
    for (int i = 0; i < NumLeds; ++i) leds.red[i] = leds.green[i] = false;
    leds.green[KeyPlay] = running;
    leds.red[KeyPlay] = !running;
    for (int i = 0; i < NumChannels; ++i) {
        leds.red[KeyTrack0 + i] = channels[i].gate;
        leds.green[KeyTrack0 + i] = i == selected;
    }
    const Channel &ch = channels[selected];
    if (patternPage) {
        leds.green[KeyPatt] = true;
        int red = latched >= 0 ? latched : (ch.queuedPattern >= 0 ? ch.queuedPattern
                                                                 : (ch.editPattern != ch.pattern ? ch.editPattern : -1));
        for (int s = 0; s < MaxSteps; ++s) {
            leds.green[stepToKey(s)] = s == ch.pattern;
            leds.red[stepToKey(s)] = s == red;
        }
        return;
    }
    if (ch.type == EngineType::Chain) {
        bool building = ui && ui->chainBuild;
        const StepPattern &pat = building ? ui->chainDraft : ch.patterns[ch.editPattern % NumPatterns];
        const int *p = ch.runParams();
        ChainRun run = {};
        if (!building || patternIsChain(pat)) {
            for (int k = 0; chainRun(&pat, p, k, run); ++k) leds.green[stepToKey(run.wave)] = true;
        }
        if (!building && ch.editPattern == ch.pattern) {
            int start;
            chainSegment(&pat, p, ch.state.chain.segment, run, start);
            leds.red[stepToKey(run.wave)] = true;
        }
        int length = building && ui->chainLength != ChainLengthChannel ? ui->chainLength : ch.params[ChLength];
        leds.green[stepToKey(8 + chainLengthButton(length))] = true;
        leds.green[stepToKey(13)] = chainLengthMod(length) == ModDot;
        leds.green[stepToKey(14)] = building ? ui->chainSmooth : bool(p[ChSmooth]);
        leds.red[stepToKey(14)] = building ? ui->chainBipolar : bool(p[ChBipolar]);
        leds.green[KeyPatt] = chainLengthSlow(length);
        leds.green[KeyPerf] = chainLengthMod(length) == ModTriplet;
        leds.red[stepToKey(15)] = building;
        leds.green[stepToKey(15)] = !building && patternIsChain(pat);
        return;
    }
    if (ch.type == EngineType::AcidVel && selected > 0 && ch.linkedTo(&channels[selected - 1])) {
        const Channel &acid = channels[selected - 1];
        const StepPattern &pat = acid.patterns[acid.pattern % NumPatterns];
        for (int s = 0; s < MaxSteps; ++s) {
            leds.red[stepToKey(s)] = s == acid.currentStep();
            leds.green[stepToKey(s)] = s < acid.stepCount() && acidAccented(pat, s);
        }
        return;
    }
    bool steps = ch.desc().flags & HasSteps;
    int len = steps ? ch.stepCount() : 0;
    int current = steps ? ch.currentStep() : -1;
    if (ch.desc().flags & EditsNotes) {
        if (ch.editPattern != ch.pattern) current = -1;
        if (!ui || !ui->midiPage) {
            leds.green[KeyPerf] = ui && ui->genPage;
            leds.green[KeyPrev] = ch.editRoot > 0;
            leds.green[KeyNext] = ch.editRoot + 1 < patternRootCount(ch.patterns[ch.editPattern % NumPatterns]);
        }
    }
    for (int s = 0; s < MaxSteps; ++s) {
        // green: the step is on (fires its gate); red: the step playing now
        leds.red[stepToKey(s)] = s == current;
        leds.green[stepToKey(s)] = s < len && ch.stepOn(s);
    }
}

static constexpr int ScreenW = 256;
static constexpr int ScreenH = 64;

class Screen {
public:
    // history: ScopeHistoryLen samples (volts) of the selected channel, a ring
    // whose oldest sample is at index historyStart (0 for a snapshot's history).
    // sources: NumSources volts the engines follow (CV inputs, channel outputs),
    // held where they are for the forecast; nullptr = 0 V.
    // channels: all channels; histories: every channel's ring, NumChannels x
    // ScopeHistoryLen, same historyStart (for source tags and the pickers' mini-scopes).
    void draw(Canvas &c, const Channel &ch, const UiSnapshot &ui,
              const float *history, int historyStart, const ClockForecast &clock,
              const float *sources, const Channel *channels, const float *histories) {
        c.setBlendMode(BlendMode::Set);
        c.setColor(Color::None);
        c.fill();
        c.setFont(Font::Tiny);

        if (ui.midiPage) {
            drawMidiPage(c, ch, ui, sources, channels);
            if (ui.picker != PickNone) drawPicker(c, ch, ui, channels, histories, historyStart);
            return;
        }
        if (ui.patternPage) {
            drawPatternPage(c, ch, ui, channels);
            return;
        }
        const Channel *prev = channels && ui.channel > 0 ? &channels[ui.channel - 1] : nullptr;
        bool patterns = ch.desc().flags & EditsNotes;
        bool chain = ch.type == EngineType::Chain;
        const StepPattern &chainPat = ui.chainBuild ? ui.chainDraft : ch.patterns[ch.editPattern % NumPatterns];
        int pages = ch.pageCount();
        int pageBase = (clampi(ui.param, 0, MaxParams - 1) / NumParams) * NumParams;
        bool gen = ui.genPage && patterns;
        if (gen) { pages = 2; pageBase = ui.genField / NumParams * NumParams; }

        // header
        c.setColor(Color::Bright);
        c.fillRect(0, 0, ScreenW, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("CH%d  %s", ui.channel + 1, gen ? "GEN" : ch.desc().name);
        if (patterns || chain) {
            // the playing pattern, and the one queued to follow it
            if (ch.queuedPattern >= 0) title("  P%d>%d", ch.pattern + 1, ch.queuedPattern + 1);
            else title("  P%d", ch.pattern + 1);
        } else if (ch.linksPrev() && ch.linkedTo(prev)) {
            title(" < CH%d", ui.channel);
        }
        c.drawText(2, 7, title);
        // a held step (TURING): its gate, and whether it is your edit
        bool stepEditView = ui.heldStep >= 0 && ui.heldStep < MaxSteps && (ch.desc().flags & HasSteps) && !patterns;
        // a storage notice for a moment, else GLIDE while set (a held T button
        // shows the whole channel strip in the parameter row), else the step edits
        if (ui.notice) {
            c.drawText(100, 7, storageEventText(ui.notice));
        } else if (ui.tempoHeld) {
            drawTempo(c, ui);
        } else if (ui.paused && ui.heldTrack < 0) {
            c.fillRect(100, 2, 2, 5);                  // a pause sign
            c.fillRect(104, 2, 2, 5);
            c.drawText(109, 7, "PAUSED");
        } else if (stepEditView) {
            FixedStringBuilder<24> step("STEP %d %s%s", ui.heldStep + 1, ch.stepOn(ui.heldStep) ? "ON" : "OFF",
                                        ch.stepGate[ui.heldStep] != StepGateMachine ? " EDIT" : "");
            c.drawText(100, 7, step);
        } else if (ch.glide != 0) {
            FixedStringBuilder<24> glide;
            if (ch.glide == 0) glide("GLIDE OFF");
            else glide("GLIDE %s %d%%", ch.glide < 0 ? "RISE" : "FALL", std::abs(ch.glide));
            c.drawText(100, 7, glide);
        } else if ((ch.desc().flags & HasSteps) && !patterns && ch.stepEditCount() > 0) {
            // edited steps on top of the machine (hold the step, F5 clears)
            FixedStringBuilder<16> edits("%d EDIT%s", ch.stepEditCount(), ch.stepEditCount() > 1 ? "S" : "");
            c.drawText(100, 7, edits);
        } else if (chain && (!ui.chainBuild || patternIsChain(chainPat))) {
            char sum[40];
            chainSumText(&chainPat, ch.runParams(), sum, sizeof(sum));
            c.drawText(84, 7, sum);
        }
        FixedStringBuilder<16> volts("%+.2fV", double(ch.cv));
        int voltsX = ScreenW - 2 - c.textWidth(volts);
        c.drawText(voltsX, 7, volts);
        int rightX = voltsX;
        if (pages > 1) {
            // which page of parameters F1..F5 show (PAGE switches)
            FixedStringBuilder<8> page("P%d/%d", pageBase / NumParams + 1, pages);
            rightX -= 8 + c.textWidth(page);
            c.drawText(rightX, 7, page);
        }
        // what MIDI out sends now ("NOTE C4", "CC1 64"), left of the volts,
        // unless the tempo or a notice needs the room
        if (!ui.tempoHeld && !ui.notice && !chain) {
            char out[24];
            midiOutReading(ch, out, sizeof(out));
            if (out[0]) c.drawText(rightX - 8 - c.textWidth(out), 7, out);
        }
        c.setBlendMode(BlendMode::Set);

        // scope / step view
        bool stepView = ui.heldStep >= 0 && (ch.desc().flags & HasSteps);
        if (chain) {
            drawChain(c, ch, chainPat, ui);
        } else if (patterns) {
            drawPatternGrid(c, ch, ch.editPattern, ch.editRoot, ui.heldStep, nullptr, gen);
        } else if (stepView) {
            // a step's level as a bar: filled if the step is on, an outline if off
            for (int s = 0; s < ch.stepCount(); ++s) {
                int h = std::max(1, ch.stepLevel[s] * 28 / 100);
                c.setColor(s == ui.heldStep ? Color::Bright : Color::Medium);
                if (ch.stepOn(s)) c.fillRect(4 + s * 15, 42 - h, 12, h);
                else c.drawRect(4 + s * 15, 42 - h, 12, h);
                // a line under an edited step (gate or note)
                if (ch.stepEdited(s)) {
                    c.setColor(Color::Bright);
                    c.hline(4 + s * 15, 44, 12);
                }
            }
        } else if (ch.linksPrev() && !ch.linkedTo(prev)) {
            // a linked engine whose partner is gone: it keeps its settings and waits
            FixedStringBuilder<40> need("RESTORE PREV CHANNEL TO %s", engineDesc(ch.desc().linkPrev).name);
            c.setColor(Color::Bright);
            c.drawTextCentered(0, 22, ScreenW, 8, need);
            FixedStringBuilder<40> why("CH%d IS %s: THIS CHANNEL OUTPUTS 0V", ui.channel, prev ? prev->desc().name : "-");
            c.setColor(Color::Medium);
            c.drawTextCentered(0, 32, ScreenW, 8, why);
        } else if (ch.type == EngineType::AcidVel) {
            // the 303's steps, as on its own screen, with this channel's velocities
            // and accents: always the pattern that plays; S1..S16 toggle its accents
            drawPatternGrid(c, *prev, prev->pattern, prev->state.acid.root, ui.heldStep, &ch);
        } else {
            drawScope(c, ch, history, historyStart, clock, sources, ui.paused, prev);
        }

        if (stepView && patterns) {
            drawStepEditRow(c, ch, ui.heldStep);
            return;
        }

        // parameter row aligned with F1..F5: the page the selected parameter
        // is on; while a T button is held, the channel strip instead (GLIDE,
        // POLAR, LEVEL on F1..F3)
        static constexpr int colW = 51;
        if (chain && ui.chainBuild) {
            drawChainBuildRow(c, ch, ui);
            return;
        }
        if (ui.heldTrack >= 0 && ui.heldStep < 0) {
            drawStrip(c, ch, ui);
            if (ui.picker != PickNone) drawPicker(c, ch, ui, channels, histories, historyStart);
            return;
        }
        if (stepEditView) {
            drawStepRow(c, ch, ui);
            return;
        }
        if (gen) {
            drawGenRow(c, ch, ui.genField, pageBase);
            return;
        }
        for (int col = 0; col < NumParams; ++col) {
            int i = pageBase + col;
            if (i >= ch.paramCount()) continue;
            int x = col * colW;
            bool sel = i == ui.param;
            if (sel) {
                c.setColor(Color::Bright);
                c.fillRect(x, 46, colW - 1, 18);
                c.setBlendMode(BlendMode::Sub);
            } else {
                c.setColor(Color::MediumBright);
            }
            const auto &info = ch.paramInfo(i);
            const ModSlot &slot = ch.mod[i];
            char value[16];
            char tag[8];
            sourceTag(slot.source, channels, tag, sizeof(tag));
            if (i == ui.heldParam && slot.source) {
                // hold F + turn: the source and its amount
                stbsp_snprintf(value, sizeof(value), "%+d%%", int(slot.amount));
                c.drawTextCentered(x, 47, colW - 1, 8, tag);
            } else {
                ch.formatParam(i, value, sizeof(value));
                if (patterns && i == AcRoot && ch.editRoot > 0) {
                    // a later root: its note and how far it is from the first
                    int offset = patternRootOffset(ch.patterns[ch.editPattern % NumPatterns], ch.editRoot);
                    stbsp_snprintf(value, sizeof(value), "%s %+d", acidRootName(ch.params[AcRoot] + offset), offset);
                }
                if (sel && slot.source) {
                    // the source tag, on the selected column only: name left, tag right
                    c.drawText(x + 3, 53, info.name);
                    c.drawText(x + colW - 3 - c.textWidth(tag), 53, tag);
                } else {
                    c.drawTextCentered(x, 47, colW - 1, 8, info.name);
                }
            }
            c.setColor(Color::Bright);
            c.drawTextCentered(x, 55, colW - 1, 8, value);
            // modulated: a line along the bottom showing where the value is now
            if (slot.source && slot.amount && info.max > info.min) {
                int w = (colW - 3) * (ch.lastParams[i] - info.min) / (info.max - info.min);
                c.setColor(sel ? Color::Bright : Color::Medium);
                c.hline(x + 1, 63, std::max(1, w));
            }
            c.setBlendMode(BlendMode::Set);
        }

        if (ui.picker != PickNone) drawPicker(c, ch, ui, channels, histories, historyStart);
    }

private:
    // ---- CHAIN: one loop of it across the screen, widths to scale ----

    // Each waveform as it plays (RANDOM: this loop's own values), the one
    // playing bright, with a playhead; a tick per step below, taller on beats
    // and bars. ui.chainBuild: the draft, without a playhead.
    void drawChain(Canvas &c, const Channel &ch, const StepPattern &pat, const UiSnapshot &ui) {
        static constexpr int X0 = 2, W = ScreenW - 4, Top = 13, Bottom = 39, Floor = 42;
        if (ui.chainBuild && !patternIsChain(pat)) {
            c.setColor(Color::Bright);
            c.drawTextCentered(0, 16, ScreenW, 8, "BUILD A CHAIN: S9-S13 LENGTH, THEN S1-S8 WAVEFORM");
            c.setColor(Color::Medium);
            c.drawTextCentered(0, 28, ScreenW, 8, "S16 PLAYS IT    PAGE LEAVES");
            return;
        }
        const int *p = ch.runParams();
        const ChainState &st = ch.state.chain;
        int count, units;
        chainMeasure(&pat, p, count, units);
        bool live = !ui.chainBuild && ch.editPattern == ch.pattern;
        int playing = live ? clampi(st.segment, 0, count - 1) : -1;
        int loopStart = live && st.number >= 0 ? st.number - st.segment : 0;     // RANDOM's numbers in this loop

        // steps (up to 64), beats, bars
        int steps = units / ChainUnits;
        int every = steps <= 64 ? 1 : (steps <= 256 ? 4 : 16);
        for (int s = 0; s <= steps; s += every) {
            bool bar = s % 16 == 0, beat = s % 4 == 0;
            c.setColor(beat ? Color::Medium : Color::Low);
            c.vline(X0 + int(int64_t(s) * ChainUnits * (W - 1) / units), Floor, bar ? 3 : (beat ? 2 : 1));
        }
        bool bipolar = false;
        ChainRun run = {};
        for (int k = 0; chainRun(&pat, p, k, run); ++k) bipolar = bipolar || run.bipolar;
        float lo = bipolar ? -5.f : 0.f, scale = (Bottom - Top) / (bipolar ? 10.f : 5.f);
        if (bipolar) {
            c.setColor(Color::Low);
            c.hline(X0, (Top + Bottom) / 2, W);
        }

        int prevY = 0, prevSegment = -1;
        for (int x = 0; x < W; ++x) {
            int pos = int(int64_t(x) * units / W);
            int index, start;
            chainFind(&pat, p, pos, run, index, start);
            float phase = clampf((float(x) * units / W - start) / run.units, 0.f, 1.f);
            int y = Bottom - int(std::lround((chainVolts(run, phase, st.seed, loopStart + index) - lo) * scale));
            bool edge = index != prevSegment;
            if (edge && x > 0) {
                c.setColor(Color::Low);
                c.vline(X0 + x, Top, Bottom - Top + 1);
            }
            c.setColor(index == playing ? Color::Bright : (live ? Color::Medium : Color::MediumBright));
            if (x == 0) prevY = y;
            c.vline(X0 + x, std::min(y, prevY), std::abs(y - prevY) + 1);
            prevY = y;
            prevSegment = index;
        }
        if (live) {
            c.setColor(Color::Bright);
            c.vline(X0 + clampi(int(st.pos * (W - 1) / units), 0, W - 1), Top - 2, Floor - Top + 2);
        }
    }

    // While building, the row shows what the next waveform gets, and the count.
    void drawChainBuildRow(Canvas &c, const Channel &ch, const UiSnapshot &ui) {
        static constexpr int colW = 51;
        int code = ui.chainLength == ChainLengthChannel ? ch.runParams()[ChLength] : ui.chainLength;
        char length[12], steps[12], waves[16];
        chainLengthName(code, length, sizeof(length));
        chainStepsText(chainLengthUnits(code), steps, sizeof(steps));
        int count = 0, units = 0;
        if (patternIsChain(ui.chainDraft)) chainMeasure(&ui.chainDraft, ch.runParams(), count, units);
        stbsp_snprintf(waves, sizeof(waves), "%d/%d", count, ChainMaxSegments);
        const char *names[NumParams] = { "NEXT", "STEPS", "SMOOTH", "BIPOL", "WAVES" };
        const char *values[NumParams] = { length, steps, ui.chainSmooth ? "ON" : "OFF", ui.chainBipolar ? "ON" : "OFF", waves };
        for (int i = 0; i < NumParams; ++i) {
            c.setColor(i < 4 ? Color::MediumBright : Color::Medium);
            c.drawTextCentered(i * colW, 47, colW - 1, 8, names[i]);
            c.setColor(Color::Bright);
            c.drawTextCentered(i * colW, 55, colW - 1, 8, values[i]);
        }
        c.setColor(Color::Medium);
        c.hline(0, 45, ScreenW);
    }

    // ---- patterns (engines with EditsNotes: the 303) ----

    static constexpr int RootTileW = 44;

    // The root shown, left of the grid: its note large, how far it is from the
    // first (ROOT for the first), its place in the list, and a dot per root:
    // bright = playing, underlined = shown.
    void drawRootTile(Canvas &c, const Channel &ch, int pattern, int root) {
        const StepPattern &pat = ch.patterns[pattern % NumPatterns];
        int count = patternRootCount(pat);
        root = clampi(root, 0, count - 1);
        int offset = patternRootOffset(pat, root);
        const char *name = acidRootName(ch.runParams()[AcRoot] + offset);
        static const uint8_t letters[7][7] = {          // A..G, 5 x 7, bit 4 = left; drawn double size
            { 14, 17, 17, 31, 17, 17, 17 }, { 30, 17, 17, 30, 17, 17, 30 }, { 14, 17, 16, 16, 16, 17, 14 },
            { 30, 17, 17, 17, 17, 17, 30 }, { 31, 16, 16, 30, 16, 16, 31 }, { 31, 16, 16, 30, 16, 16, 16 },
            { 14, 17, 16, 23, 17, 17, 14 },
        };
        c.setColor(Color::Bright);
        for (int j = 0; j < 7; ++j) {
            for (int i = 0; i < 5; ++i) if (letters[name[0] - 'A'][j] & (16 >> i)) c.fillRect(2 + i * 2, 13 + j * 2, 2, 2);
        }
        if (name[1]) c.drawText(14, 18, "#");
        FixedStringBuilder<8> from, place("%d/%d", root + 1, count);
        if (root > 0) from("%+d", offset);
        else from("ROOT");
        c.setColor(Color::MediumBright);
        c.drawText(RootTileW - 2 - c.textWidth(from), 18, from);
        c.drawText(RootTileW - 2 - c.textWidth(place), 27, place);
        int playing = pattern == ch.pattern ? std::max(0, ch.state.acid.root) : -1;
        for (int i = 0; i < count; ++i) {
            int x = 2 + (i % 8) * 5, y = 31 + (i / 8) * 7;
            c.setColor(i == playing ? Color::Bright : Color::Medium);
            if (i == playing) c.fillRect(x, y, 3, 3);
            else c.drawRect(x, y, 3, 3);
            if (i == root) { c.setColor(Color::Bright); c.hline(x, y + 4, 3); }
        }
    }

    // A 303 channel's pattern as a step sequencer shows it: LENGTH columns fixed across
    // the screen, right of the root tile (fewer steps, wider columns), time running left to right. A
    // note is a bar at its pitch, as long as its gate is up: half the column
    // (3/4 time: 62.5 %), on through ties, and into a slid note with a line to
    // its pitch. A dot over an accent, a dot on the floor for a rest. Pitches
    // fit the pattern's own range. The playhead moves through the playing
    // column (only while the pattern shown is the playing one); the held step
    // is framed. Beat ticks under every 4th step.
    // vel: the 303 VEL channel linked to it, or nullptr. Then a dotted
    // background rises from the floor to each note's velocity (0..5 V; MODE
    // ENV: the sweep as it moves), and an accented note has a 2 px bar along
    // the top instead of the dot.
    void drawPatternGrid(Canvas &c, const Channel &ch, int pattern, int root, int held, const Channel *vel,
                         bool gen = false) {
        static constexpr int X0 = RootTileW + 2, W = 208, Top = 17, Bottom = 40, Floor = 43;
        const StepPattern &pat = ch.patterns[pattern % NumPatterns];
        const int *p = ch.runParams();
        drawRootTile(c, ch, pattern, root);
        if (patternEmpty(pat) && held < 0) {
            c.setColor(Color::MediumBright);
            c.drawTextCentered(X0, 18, W, 8, "EMPTY PATTERN");
            c.setColor(Color::Medium);
            c.drawTextCentered(X0, 29, W, 8, gen ? "TURN OR PRESS THE ENCODER" : (vel ? "" : "TAP S1-S16, OR PERF TO GENERATE"));
            return;
        }
        int len = clampi(ch.stepCount(), 1, MaxSteps);
        auto colX = [len] (int s) { return X0 + s * W / len; };
        // each step's pitch (semitones from C) and whether it sounds
        int semis[MaxSteps];
        bool sounds[MaxSteps];
        uint8_t pitchOf[MaxSteps];
        int lo = 99, hi = -99, n = 0, last = 0;
        bool on = false;
        for (int s = 0; s < len; ++s) {
            int t = pat.time[s];
            if (t == AcidNote) {
                pitchOf[s] = pat.pitch[n < MaxSteps ? n : MaxSteps - 1];
                ++n;
                last = acidNote(pitchOf[s]) + 12 * acidOct(pitchOf[s]);
                on = true;
            } else if (t != AcidTie) {
                on = false;
            }
            sounds[s] = on;
            semis[s] = last;
            if (t == AcidTie && s > 0) pitchOf[s] = pitchOf[s - 1];
            if (on) { lo = std::min(lo, last); hi = std::max(hi, last); }
        }
        if (lo > hi) { lo = 0; hi = 12; }
        if (hi - lo < 12) { int pad = 12 - (hi - lo); lo -= pad / 2; hi += pad - pad / 2; }
        auto yOf = [lo, hi] (int st) { return Bottom - (st - lo) * (Bottom - Top) / (hi - lo); };
        float gateFrac = p[AcTime] ? 0.625f : 0.5f;

        // beat ticks, the held step's frame
        for (int s = 0; s < len; ++s) {
            c.setColor(s % 4 == 0 ? Color::Medium : Color::Low);
            c.vline(colX(s), Floor, s % 4 == 0 ? 3 : 1);
        }
        if (held >= 0 && held < len) {
            c.setColor(Color::Bright);
            c.drawRect(colX(held), 10, colX(held + 1) - colX(held), Floor - 10 + 1);
        }
        // the playhead: under the notes, moving through the step
        int cur = pattern == ch.pattern ? ch.currentStep() : -1;
        if (cur >= 0 && cur < len) {
            const AcidState &st = ch.state.acid;
            float f = st.step >= 0 && st.stepSec > 0.f ? clampf(st.sinceStep / st.stepSec, 0.f, 1.f) : 0.f;
            int x0 = colX(cur), x1 = colX(cur + 1);
            c.setColor(Color::Low);
            c.fillRect(x0, Top - 2, x1 - x0, Floor - Top + 2);
            if (vel) drawVelocities(c, *vel, pat, len, ch.state.acid.stepSec, sounds, colX, Top - 2, Floor);
            c.setColor(Color::Bright);
            c.vline(x0 + int(f * (x1 - x0)), Top - 2, Floor - Top + 2);
        } else if (vel) {
            drawVelocities(c, *vel, pat, len, ch.state.acid.stepSec, sounds, colX, Top - 2, Floor);
        }
        // notes
        for (int s = 0; s < len; ++s) {
            int x0 = colX(s), x1 = colX(s + 1), w = x1 - x0;
            bool bright = s == held || s == cur;
            if (!sounds[s]) {
                c.setColor(Color::Medium);
                c.point(x0 + w / 2, Floor - 2);
                continue;
            }
            int y = yOf(semis[s]);
            bool slide = pitchOf[s] & AcidSlideBit;
            bool next = s + 1 < len;
            bool holds = next && (pat.time[s + 1] == AcidTie || (slide && pat.time[s + 1] == AcidNote));
            int end = holds ? x1 : x0 + std::max(2, int(w * gateFrac));
            c.setColor(bright ? Color::Bright : Color::MediumBright);
            c.fillRect(x0 + (pat.time[s] == AcidNote ? 1 : 0), y - 1, end - x0 - (pat.time[s] == AcidNote ? 1 : 0), 3);
            if (pitchOf[s] & AcidAccent) {
                // over the whole note, ties included; a gap between notes
                if (vel) c.fillRect(x0 + (pat.time[s] == AcidNote ? 1 : 0), 11, w - (pat.time[s] == AcidNote ? 1 : 0), 2);
                else if (pat.time[s] == AcidNote) c.fillRect(x0 + 1, y - 5, 2, 2);
            }
            if (holds && pat.time[s + 1] == AcidNote) c.line(x1 - 1, y, x1 + 1, yOf(semis[s + 1]));   // the slide
        }
    }

    // GEN's settings, in place of the parameters.
    void drawGenRow(Canvas &c, const Channel &ch, int field, int base) {
        static constexpr int colW = 51;
        for (int col = 0; col < NumParams && base + col < GenFieldCount; ++col) {
            int i = base + col, x = col * colW;
            char value[12];
            genFormat(i, ch.gen, ch.params, value, sizeof(value));
            if (i == field) {
                c.setColor(Color::Bright);
                c.fillRect(x, 46, colW - 1, 18);
                c.setBlendMode(BlendMode::Sub);
            } else {
                c.setColor(Color::MediumBright);
            }
            c.drawTextCentered(x, 47, colW - 1, 8, genFields[i].name);
            c.setColor(Color::Bright);
            c.drawTextCentered(x, 55, colW - 1, 8, value);
            c.setBlendMode(BlendMode::Set);
        }
    }

    // The dotted velocity background of a 303 VEL channel, under the notes:
    // 0 V at `floor`, 5 V at `top`, LEVEL included. MODE STEP: under sounding
    // steps only (a rest has no velocity); ENV: everywhere, the sweep goes on.
    template<typename ColX>
    void drawVelocities(Canvas &c, const Channel &vel, const StepPattern &pat, int len, float stepSec,
                        const bool *sounds, ColX colX, int top, int floor) {
        const int *p = vel.runParams();
        bool env = p[AvMode] == AcidVelEnv;
        float px = (floor - top) / AcidVelFullScale * std::abs(clampi(vel.level, -100, 100)) * 0.01f;
        c.setColor(Color::Medium);
        acidVelPattern(pat, len, stepSec, p, [&] (int s) { return colX(s + 1) - colX(s); }, [&] (int s, int k, float volts) {
            if (!env && !sounds[s]) return;
            int x = colX(s) + k;
            if (k == 0 || x % 2) return;                // a gap between steps
            int h = int(std::lround(volts * px));
            for (int y = floor - 1; y >= floor - h; y -= 2) c.point(x, y);
            if (h > 0) c.point(x, floor - h);           // the exact height
        });
    }

    // While a step is held, F1..F4 edit it: the row shows what they set.
    void drawStepEditRow(Canvas &c, const Channel &ch, int held) {
        const StepPattern &pat = ch.patterns[ch.editPattern % NumPatterns];
        int time = pat.time[held];
        bool note = time == AcidNote;
        uint8_t pitch = pat.pitch[acidPitchIndex(pat, held)];
        char pitchName[8];
        // the note as heard on the root shown
        const int *p = ch.runParams();
        midiNoteName(60 + acidNote(pitch) + p[AcRoot] + patternRootOffset(pat, ch.editRoot) + 12 * (acidOct(pitch) + p[AcOct]),
                     pitchName, sizeof(pitchName));
        const char *values[NumParams] = {
            time == AcidNote ? "NOTE" : (time == AcidTie ? "TIE" : "REST"),
            note ? ((pitch & AcidAccent) ? "ON" : "OFF") : "-",
            note ? ((pitch & AcidSlideBit) ? "ON" : "OFF") : "-",
            note ? (acidOct(pitch) > 0 ? "UP" : (acidOct(pitch) < 0 ? "DOWN" : "0")) : "-",
            note ? pitchName : "-",
        };
        FixedStringBuilder<12> step("STEP %d", held + 1);
        const char *names[NumParams] = { "TIME", "ACCENT", "SLIDE", "OCT", step };
        static constexpr int colW = 51;
        for (int i = 0; i < NumParams; ++i) {
            int x = i * colW;
            bool turn = i == NumParams - 1;            // the encoder's: the pitch
            if (turn) {
                c.setColor(Color::Bright);
                c.fillRect(x, 46, colW - 1, 18);
                c.setBlendMode(BlendMode::Sub);
            } else {
                c.setColor(Color::MediumBright);
            }
            c.drawTextCentered(x, 47, colW - 1, 8, names[i]);
            c.setColor(Color::Bright);
            c.drawTextCentered(x, 55, colW - 1, 8, values[i]);
            c.setBlendMode(BlendMode::Set);
        }
    }

    // PATT held: the selected channel's 16 pattern slots, every 303's playing
    // pattern, and what F1..F5 do (as on the stock PER|FORMER's pattern page).
    void drawPatternPage(Canvas &c, const Channel &ch, const UiSnapshot &ui, const Channel *channels) {
        c.setColor(Color::Bright);
        c.fillRect(0, 0, ScreenW, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("PATTERN  CH%d %s", ui.channel + 1, ch.desc().name);
        c.drawText(2, 7, title);
        FixedStringBuilder<40> info;
        if (ui.notice) info("%s", storageEventText(ui.notice));
        else if (ch.queuedPattern >= 0) info("PLAYS P%d, THEN P%d", ch.pattern + 1, ch.queuedPattern + 1);
        else info("PLAYS P%d  EDITS P%d", ch.pattern + 1, ch.editPattern + 1);
        c.drawText(ScreenW - 2 - c.textWidth(info), 7, info);
        c.setBlendMode(BlendMode::Set);

        for (int s = 0; s < NumPatterns; ++s) {
            int x = 1 + s * 16, y = 13;
            bool empty = patternEmpty(ch.patterns[s]);
            FixedStringBuilder<4> n("%d", s + 1);
            if (s == ch.pattern) {
                c.setColor(Color::Bright);
                c.fillRect(x, y, 14, 14);
                c.setBlendMode(BlendMode::Sub);
                c.drawTextCentered(x, y + 3, 14, 8, n);
                c.setBlendMode(BlendMode::Set);
            } else {
                c.setColor(s == ch.queuedPattern ? Color::Bright : (empty ? Color::Low : Color::Medium));
                c.drawRect(x, y, 14, 14);
                if (s == ch.queuedPattern) c.drawRect(x + 1, y + 1, 12, 12);
                c.setColor(empty ? Color::Medium : Color::Bright);
                c.drawTextCentered(x, y + 3, 14, 8, n);
            }
            if (s == ch.editPattern) {
                c.setColor(Color::Bright);
                c.hline(x, y + 16, 14);
            }
        }

        // every channel that plays patterns: what it plays (PATT + S switches them all)
        FixedStringBuilder<64> all;
        for (int i = 0; channels && i < NumChannels; ++i) {
            const Channel &o = channels[i];
            if (!(o.desc().flags & UsesPatterns)) continue;
            if (o.queuedPattern >= 0) all("CH%d P%d>%d  ", i + 1, o.pattern + 1, o.queuedPattern + 1);
            else all("CH%d P%d  ", i + 1, o.pattern + 1);
        }
        c.setColor(Color::MediumBright);
        c.drawText(2, 40, all[0] ? (const char *)all : "NO 303 CHANNEL");
        c.setColor(Color::Medium);
        const char *hint = (ch.desc().flags & EditsNotes) ? "PRESS: GENERATE" : "PRESS: RANDOM";
        c.drawText(ScreenW - 2 - c.textWidth(hint), 40, hint);

        bool queued = false;
        for (int i = 0; channels && i < NumChannels; ++i) if (channels[i].queuedPattern >= 0) queued = true;
        FixedStringBuilder<8> edit("P%d", ch.editPattern + 1);
        const char *names[NumParams] = { "LATCH", "NOW", ui.shiftHeld ? "INIT" : "COPY", "PASTE", "CANCEL" };
        const char *values[NumParams] = { ui.latchHeld ? "HELD" : "", "", edit, edit, queued || ui.latchHeld ? "ALL" : "" };
        static constexpr int colW = 51;
        for (int i = 0; i < NumParams; ++i) {
            int x = i * colW;
            bool lit = i == 0 && ui.latchHeld;
            if (lit) {
                c.setColor(Color::Bright);
                c.fillRect(x, 46, colW - 1, 18);
                c.setBlendMode(BlendMode::Sub);
            } else {
                c.setColor(Color::MediumBright);
            }
            c.drawTextCentered(x, 47, colW - 1, 8, names[i]);
            c.setColor(Color::Bright);
            c.drawTextCentered(x, 55, colW - 1, 8, values[i]);
            c.setBlendMode(BlendMode::Set);
        }
    }

    // ---- cross-modulation pickers (Picker.h): a panel of tiles, icon above title ----

    void drawGateIcon(Canvas &c, int x, int y, bool high) {
        c.setColor(high ? Color::Bright : Color::Medium);
        c.hline(x, y + 11, 4);
        c.vline(x + 4, y + 3, 9);
        c.hline(x + 4, y + 3, 7);
        c.vline(x + 10, y + 3, 9);
        c.hline(x + 10, y + 11, 5);
        if (high) { c.setColor(Color::MediumLow); c.fillRect(x + 5, y + 4, 5, 7); }
    }

    // a tap's icon, by its tag: P sawtooth with a dot at the phase, Q two
    // curves a quarter apart, R a random walk, B four register bits
    void drawTapIcon(Canvas &c, int x, int y, char tag, const Channel &src) {
        switch (tag) {
        case 'P': {
            c.setColor(Color::MediumBright);
            c.line(x, y + 13, x + 13, y + 1);
            c.vline(x + 14, y + 1, 13);
            int px = int(clampf(src.taps[0], 0.f, 1.f) * 13.f);
            c.setColor(Color::Bright);
            c.fillRect(x + px - 1, y + 12 - px * 12 / 13, 3, 3);
            break;
        }
        case 'Q': {
            float phase = src.taps[0];
            for (int k = 0; k < 2; ++k) {
                c.setColor(k ? Color::Bright : Color::Medium);
                int prev = 0;
                for (int i = 0; i < 15; ++i) {
                    float a = 6.2831853f * (i / 14.f + phase + (k ? 0.f : 0.25f));
                    int yy = y + 7 - int(std::lround(5.f * std::sin(a)));
                    if (i) c.line(x + i - 1, prev, x + i, yy);
                    prev = yy;
                }
            }
            break;
        }
        case 'R': {
            static const int pts[8][2] = { { 0, 9 }, { 2, 6 }, { 4, 8 }, { 6, 3 }, { 8, 5 }, { 10, 11 }, { 12, 7 }, { 14, 4 } };
            c.setColor(Color::Bright);
            for (int i = 1; i < 8; ++i) c.line(x + pts[i - 1][0], y + pts[i - 1][1], x + pts[i][0], y + pts[i][1]);
            break;
        }
        case 'B': {
            const TuringState &t = src.state.turing;
            for (int b = 0; b < 4; ++b) {
                bool on = (t.reg >> (3 - b)) & 1;
                c.setColor(on ? Color::Bright : Color::Medium);
                if (on) c.fillRect(x + b * 4, y + 6, 3, 3);
                else c.drawRect(x + b * 4, y + 6, 3, 3);
            }
            break;
        }
        default:
            drawJack(c, x, y, false);
            break;
        }
    }

    // the last 1.2 s of a channel's history (every other sample), in a 32 x 15 box
    void drawMiniScope(Canvas &c, int x, int y, const float *ring, int start, bool off) {
        c.setColor(Color::MediumLow);
        c.drawRect(x, y, 32, 15);
        int prev = 0;
        for (int i = 0; i < 30; ++i) {
            int k = (start + ScopeHistoryLen - 60 + i * 2 + 1) % ScopeHistoryLen;
            float v = ring ? ring[k] : 0.f;
            int yy = y + 7 - int(std::lround(clampf(v, -5.f, 5.f) * 1.3f));
            c.setColor(off ? Color::Medium : Color::Bright);
            if (i) c.line(x + i, prev, x + 1 + i, yy);
            prev = yy;
        }
    }

    // The channel strip in the parameter row: settings every channel has.
    static void drawStrip(Canvas &c, const Channel &ch, const UiSnapshot &ui) {
        static constexpr int colW = 51;
        int field = clampi(ui.stripField, 0, StripFieldCount - 1);
        for (int i = 0; i < NumParams; ++i) {
            int x = i * colW;
            bool sel = i == field;
            if (sel) {
                c.setColor(Color::Bright);
                c.fillRect(x, 46, colW - 1, 18);
                c.setBlendMode(BlendMode::Sub);
            } else {
                c.setColor(i < StripFieldCount ? Color::MediumBright : Color::Medium);
            }
            char value[16] = "-";
            if (i < StripFieldCount) formatStrip(ch, i, value, sizeof(value));
            c.drawTextCentered(x, 47, colW - 1, 8, i < StripFieldCount ? stripNames[i] : "-");
            if (!sel) c.setColor(i < StripFieldCount ? Color::Bright : Color::Medium);
            c.drawTextCentered(x, 55, colW - 1, 8, value);
            c.setBlendMode(BlendMode::Set);
        }
        // a frame over the row: this is the channel's strip, not its mode's parameters
        c.setColor(Color::Medium);
        c.hline(0, 45, ScreenW);
    }

    // A held step's row (TURING): F2 LEVEL, F4 NOTE (yours, or "-": the
    // machine's), F5 CLEAR; the encoder edits the chosen one.
    static void drawStepRow(Canvas &c, const Channel &ch, const UiSnapshot &ui) {
        static constexpr int colW = 51;
        int step = ui.heldStep;
        bool edited = ch.stepEdited(step);
        char note[8] = "-", level[8];
        if (ch.stepNote[step] != StepNoteNone) midiNoteName(60 + ch.stepNote[step], note, sizeof(note));
        stbsp_snprintf(level, sizeof(level), "%d%%", ch.stepLevel[step]);
        const char *names[NumParams] = { "-", "LEVEL", "-", "NOTE", "CLEAR" };
        const char *values[NumParams] = { "", level, "", note, edited ? "EDITED" : "-" };
        int field = ui.stepField == StepFieldLevel ? 1 : ui.stepField == StepFieldNote ? 3 : -1;
        for (int i = 0; i < NumParams; ++i) {
            int x = i * colW;
            bool sel = i == field;
            bool live = i == 1 || i == 3 || (i == 4 && edited);
            if (sel) {
                c.setColor(Color::Bright);
                c.fillRect(x, 46, colW - 1, 18);
                c.setBlendMode(BlendMode::Sub);
            } else {
                c.setColor(live ? Color::MediumBright : Color::Medium);
            }
            c.drawTextCentered(x, 47, colW - 1, 8, names[i]);
            if (!sel) c.setColor(live ? Color::Bright : Color::Medium);
            c.drawTextCentered(x, 55, colW - 1, 8, values[i]);
            c.setBlendMode(BlendMode::Set);
        }
        c.setColor(Color::Medium);
        c.hline(0, 45, ScreenW);
    }

    // hold TEMPO: the internal clock's tempo; a clock on CLK IN overrides it
    static void drawTempo(Canvas &c, const UiSnapshot &ui) {
        FixedStringBuilder<32> tempo("TEMPO %d.%d BPM", ui.tempo / 10, ui.tempo % 10);
        c.drawText(100, 7, tempo);
        if (ui.externalClock) c.drawText(104 + c.textWidth(tempo), 7, "CLK IN");
    }

    void drawPicker(Canvas &c, const Channel &ch, const UiSnapshot &ui,
                    const Channel *channels, const float *histories, int historyStart) {
        PickerItem items[MaxPickerItems];
        int n = pickerItems(ui.picker, ui.pickerChannel, channels, items);
        int hover = clampi(ui.pickerHover, 0, n > 0 ? n - 1 : 0);
        int first = pickerFirst(hover, 0, n);
        const Channel &dest = channels[clampi(ui.pickerChannel, 0, NumChannels - 1)];
        // the MIDI page's picker is the velocity's (SHIFT + F4)
        const ParamInfo &param = ui.midiPage ? midiFields[MfVelocity] : ch.paramInfo(ui.param);
        uint8_t current = ui.midiPage ? ch.midiVelocityMod.source : ch.mod[ui.param].source;

        // panel: the screen minus 5 px, black, with a rounded border
        c.setColor(Color::None);
        c.fillRect(5, 5, 246, 54);
        c.setColor(Color::Medium);
        c.hline(7, 5, 242); c.hline(7, 58, 242);
        c.vline(5, 7, 50); c.vline(250, 7, 50);
        c.point(6, 6); c.point(249, 6); c.point(6, 57); c.point(249, 57);

        FixedStringBuilder<40> head;
        if (ui.picker == PickSourceChannels) head("SOURCE FOR CH%d %s", ui.channel + 1, param.name);
        else if (ui.picker == PickSources) head("SOURCE FOR CH%d %s > CH%d", ui.channel + 1, param.name, ui.pickerChannel + 1);
        else head("SEND CH%d TO CH%d", ui.channel + 1, ui.pickerChannel + 1);
        c.setColor(Color::MediumBright);
        c.drawText(10, 12, head);
        if (n == 0) {
            c.setColor(Color::Medium);
            c.drawTextCentered(5, 28, 246, 8, "NOTHING TO MODULATE");
            return;
        }
        FixedStringBuilder<8> count("%d/%d", hover + 1, n);
        c.setColor(Color::Medium);
        c.drawText(246 - c.textWidth(count), 12, count);

        for (int i = first; i < n && i < first + PickerVisible; ++i) {
            const PickerItem &it = items[i];
            int tx = 9 + (i - first) * 48, ty = 15;
            bool hov = i == hover;
            if (hov) { c.setColor(Color::Low); roundFill(c, tx, ty, 44, 42); }
            int ix = tx + 15, iy = ty + 4;
            char name[12] = "", sub[12] = "";
            bool mark = false;
            if (it.kind == PickerItem::None) {
                drawJack(c, ix, iy, true);
                stbsp_snprintf(name, sizeof(name), "NONE");
                mark = current == SourceNone;
            } else if (it.kind == PickerItem::Channel) {
                const Channel &src = channels[it.index];
                drawMiniScope(c, tx + 6, iy, histories ? histories + it.index * ScopeHistoryLen : nullptr, historyStart,
                              src.type == EngineType::Off);
                stbsp_snprintf(name, sizeof(name), "CH%d", it.index + 1);
                stbsp_snprintf(sub, sizeof(sub), "%s", src.desc().name);
                mark = isChannelSource(current) && sourceChannel(current) == it.index;
            } else if (it.kind == PickerItem::Source) {
                mark = current == it.source;
                if (isCvInSource(it.source)) {
                    drawJack(c, ix, iy, false);
                    stbsp_snprintf(name, sizeof(name), "CV IN");
                    stbsp_snprintf(sub, sizeof(sub), "%d", it.source);
                } else {
                    const Channel &src = channels[sourceChannel(it.source)];
                    int kind = sourceKind(it.source);
                    if (kind == SrcCv) {
                        drawJack(c, ix, iy, false);
                        stbsp_snprintf(name, sizeof(name), "CV");
                        stbsp_snprintf(sub, sizeof(sub), "OUT");
                    } else if (kind == SrcGate) {
                        drawGateIcon(c, ix, iy, src.gate);
                        stbsp_snprintf(name, sizeof(name), "GATE");
                        stbsp_snprintf(sub, sizeof(sub), "OUT");
                    } else if (kind >= SrcParam0) {
                        int p = kind - SrcParam0;
                        const ParamInfo &info = src.paramInfo(p);
                        drawKnob(c, ix, iy, paramUnit(info, src.lastParams[p]));
                        stbsp_snprintf(name, sizeof(name), "%s", info.name);
                        src.formatParam(p, sub, sizeof(sub));
                    } else {
                        const TapInfo &tap = src.desc().taps[kind - SrcTap0];
                        drawTapIcon(c, ix, iy, tap.tag, src);
                        stbsp_snprintf(name, sizeof(name), "%s", tap.name);
                        stbsp_snprintf(sub, sizeof(sub), "TAP");
                    }
                }
            } else {
                const ParamInfo &info = dest.paramInfo(it.index);
                drawKnob(c, ix, iy, paramUnit(info, dest.lastParams[it.index]));
                stbsp_snprintf(name, sizeof(name), "%s", info.name);
                dest.formatParam(it.index, sub, sizeof(sub));
                // the parameter's current source, in the corner
                char tag[8];
                sourceTag(dest.mod[it.index].source, channels, tag, sizeof(tag));
                if (tag[0]) {
                    c.setColor(Color::MediumBright);
                    c.drawText(tx + 42 - c.textWidth(tag), ty + 7, tag);
                }
            }
            if (mark) { c.setColor(Color::Bright); c.fillRect(tx + 39, ty + 2, 3, 3); }
            c.setColor(hov ? Color::Bright : Color::Medium);
            c.drawTextCentered(tx, ty + 22, 44, 8, name);
            if (sub[0]) {
                c.setColor(hov ? Color::MediumBright : Color::MediumLow);
                c.drawTextCentered(tx, ty + 30, 44, 8, sub);
            }
        }
        // position dots
        int w = n * 3 - 1, x0 = 128 - w / 2;
        for (int i = 0; i < n; ++i) {
            c.setColor(i == hover ? Color::Bright : Color::Medium);
            c.point(x0 + i * 3, 57);
        }
    }

    // ---- MIDI page (PAGE + T4): one tile per setting, icon above title + value ----

    // 15 x 15 pixel icons: '#' = paint (MediumBright), 'o' = line (Bright),
    // '.' = black, ' ' = leave the background
    static void drawIcon(Canvas &c, int x, int y, const char *const *rows) {
        for (int j = 0; j < 15; ++j) {
            for (int i = 0; i < 15 && rows[j][i]; ++i) {
                char p = rows[j][i];
                if (p == ' ') continue;
                c.setColor(p == '#' ? Color::MediumBright : p == 'o' ? Color::Bright : Color::None);
                c.point(x + i, y + j);
            }
        }
    }

    // a jack: hollow circle in a painted rounded square; unplugged = a slash through it
    static void drawJack(Canvas &c, int x, int y, bool unplugged) {
        static const char *const jack[15] = {
            " ############# ", "###############", "#####ooooo#####", "####o.....o####",
            "###o.......o###", "##o.........o##", "##o.........o##", "##o.........o##",
            "##o.........o##", "##o.........o##", "###o.......o###", "####o.....o####",
            "#####ooooo#####", "###############", " ############# ",
        };
        drawIcon(c, x, y, jack);
        if (unplugged) {
            c.setColor(Color::None);
            c.line(x + 2, y + 14, x + 14, y + 2);
            c.setColor(Color::Bright);
            c.line(x + 1, y + 13, x + 13, y + 1);
        }
    }

    static void drawNoteIcon(Canvas &c, int x, int y) {
        static const char *const note[15] = {
            "       oo      ", "       ooo     ", "       o ooo   ", "       o   oo  ",
            "       o    o  ", "       o    o  ", "       o   o   ", "       o       ",
            "       o       ", "       o       ", "   ooooo       ", "  oooooo       ",
            "  ooooo        ", "   ooo         ", "               ",
        };
        drawIcon(c, x, y, note);
    }

    // a knob: dark disc, bright rim, pointer from -135 deg (0) to +135 deg (1)
    static void drawKnob(Canvas &c, int x, int y, float v) {
        for (int j = 0; j < 15; ++j) {
            for (int i = 0; i < 15; ++i) {
                float d = std::sqrt(float((i - 7) * (i - 7) + (j - 7) * (j - 7)));
                if (d > 7.3f) continue;
                c.setColor(d > 6.3f ? Color::MediumBright : Color::MediumLow);
                c.point(x + i, y + j);
            }
        }
        float a = (-135.f + 270.f * clampf(v, 0.f, 1.f)) * 3.14159265f / 180.f;
        c.setColor(Color::Bright);
        for (float r = 0.f; r <= 5.5f; r += 0.5f) {
            c.point(x + 7 + int(std::lround(std::sin(a) * r)), y + 7 - int(std::lround(std::cos(a) * r)));
        }
    }

    // MIDI's 5-pin DIN socket: a ring, five pins on the upper arc, the key notch below
    static void drawDinIcon(Canvas &c, int x, int y) {
        for (int j = 0; j < 15; ++j) {
            for (int i = 0; i < 15; ++i) {
                float d = std::sqrt(float((i - 7) * (i - 7) + (j - 7) * (j - 7)));
                if (d > 7.3f) continue;
                c.setColor(d > 5.8f ? Color::MediumBright : Color::None);
                c.point(x + i, y + j);
            }
        }
        static const int pins[5][2] = { { 3, 7 }, { 4, 4 }, { 7, 3 }, { 10, 4 }, { 11, 7 } };
        c.setColor(Color::Bright);
        for (const auto &p : pins) c.point(x + p[0], y + p[1]);
        c.fillRect(x + 6, y + 12, 3, 2);
    }

    // velocity: five rising bars, lit up to the velocity
    static void drawVelocityIcon(Canvas &c, int x, int y, int velocity) {
        for (int b = 0; b < 5; ++b) {
            int h = 3 + b * 3;
            bool lit = velocity * 5 > b * 127;
            c.setColor(lit ? Color::Bright : Color::MediumLow);
            c.fillRect(x + b * 3, y + 15 - h, 2, h);
        }
    }

    static void roundFill(Canvas &c, int x, int y, int w, int h) {
        c.fillRect(x + 2, y, w - 4, 1);
        c.fillRect(x + 1, y + 1, w - 2, 1);
        c.fillRect(x, y + 2, w, h - 4);
        c.fillRect(x + 1, y + h - 2, w - 2, 1);
        c.fillRect(x + 2, y + h - 1, w - 4, 1);
    }

    // THRESH: a wave crossing a dashed line (a voltage), or a gate pulse (GATE)
    static void drawThresholdIcon(Canvas &c, int x, int y, bool gate) {
        if (gate) {
            c.setColor(Color::Bright);
            c.hline(x, y + 13, 4); c.vline(x + 4, y + 3, 11); c.hline(x + 4, y + 3, 7);
            c.vline(x + 11, y + 3, 11); c.hline(x + 11, y + 13, 4);
            return;
        }
        c.setColor(Color::Medium);
        for (int i = 0; i < 15; i += 2) c.point(x + i, y + 7);
        static const int wave[15] = { 13, 11, 8, 5, 3, 2, 2, 3, 5, 8, 11, 13, 14, 14, 13 };
        for (int i = 0; i < 15; ++i) {
            c.setColor(wave[i] < 7 ? Color::Bright : Color::MediumBright);
            c.point(x + i, y + wave[i]);
            c.point(x + i, y + wave[i] - 1);
        }
    }

    // What MIDI out sends now: the note sounding ("C4", "-" between notes) or the CC value.
    static void midiOutReading(const Channel &ch, char *buf, int len) {
        if (ch.type == EngineType::Off || ch.midiMode == MidiMode::Off) { stbsp_snprintf(buf, len, "%s", ""); return; }
        if (ch.midiMode == MidiMode::Note) {
            if (!ch.noteOn) { stbsp_snprintf(buf, len, "NOTE -"); return; }
            char name[8];
            midiNoteName(voltsToNote(ch.noteCv), name, sizeof(name));
            stbsp_snprintf(buf, len, "NOTE %s", name);
            return;
        }
        stbsp_snprintf(buf, len, "CC%d %d", ch.midiCc, voltsToCc(ch.cv));
    }

    void drawMidiPage(Canvas &c, const Channel &ch, const UiSnapshot &ui, const float *sources, const Channel *channels) {
        bool engineOff = ch.type == EngineType::Off;
        // the velocity a note would get now (its source's value now, else VEL)
        const ModSlot &velMod = ch.midiVelocityMod;
        int velocity = ch.midiVelocity;
        char velTag[8] = "";
        if (velMod.source != SourceNone && channels) {
            ModSources now;
            collectSources(channels, sources, now);
            velocity = noteVelocity(ch, &now);
            sourceTag(velMod.source, channels, velTag, sizeof(velTag));
        }
        bool velHeld = ui.heldParam == MfVelocity && velTag[0];
        bool notes = ch.midiMode == MidiMode::Note && midiCanNote(ch);
        bool gateNotes = notes && ch.midiThreshold <= MidiThresholdGate;
        int field = clampi(ui.midiField, 0, MidiFieldCount - 1);

        // header: page and channel on the left; on the right what MIDI out sends
        // now (a notice, or the tempo while TEMPO is held)
        c.setColor(Color::Bright);
        c.fillRect(0, 0, ScreenW, 10);
        c.setBlendMode(BlendMode::Sub);
        FixedStringBuilder<32> title("MIDI OUT  CH%d %s", ui.channel + 1, ch.desc().name);
        c.drawText(2, 7, title);
        FixedStringBuilder<32> right;
        char out[24];
        midiOutReading(ch, out, sizeof(out));
        if (ui.notice) right("%s", storageEventText(ui.notice));
        else if (ui.tempoHeld) right("TEMPO %d.%d BPM%s", ui.tempo / 10, ui.tempo % 10, ui.externalClock ? " CLK IN" : "");
        else right("%s", out);
        c.drawText(ScreenW - 2 - c.textWidth(right), 7, right);
        c.setBlendMode(BlendMode::Set);

        // the line under the tiles: what the selected setting means
        char ccName[32];
        midiCcName(ch.midiCc, ccName, sizeof(ccName));
        FixedStringBuilder<64> info;
        if (engineOff) info("CHANNEL IS OFF");
        else if (field == MfMode) {
            if (ch.midiMode == MidiMode::Off) info("SENDS NOTHING");
            else if (notes) info(gateNotes ? "A NOTE PER GATE" : "A NOTE WHILE THE CV IS ABOVE THRESH");
            else info("CV -5..+5V = 0..127");
        } else if (field == MfChannel) info("MIDI CHANNEL %d", ch.midiChannel + 1);
        else if (field == MfCc) info("CC %d %s", ch.midiCc, ccName);
        else if (field == MfVelocity) {
            if (!notes) info("NOTE MODE ONLY");
            else if (velHeld) info("VELOCITY FROM %s %+d%%", velTag, int(velMod.amount));
            else if (velTag[0]) info("VELOCITY FROM %s, NOW %d", velTag, velocity);
            else info("NOTE VELOCITY %d   SHIFT+F4: A SOURCE", ch.midiVelocity);
        } else {
            if (!notes) info("NOTE MODE ONLY");
            else if (gateNotes) info("NOTES FROM THE %s GATE", ch.desc().name);
            else info("A NOTE WHILE CV > %+.1fV", ch.midiThreshold * 0.1);
        }
        if (ui.picker == PickNone) {                   // a picker covers the page
            c.setColor(Color::Medium);
            c.drawTextCentered(0, 55, ScreenW, 8, info);
        }

        // tiles, one per F button
        static constexpr int colW = 51;
        for (int i = 0; i < MidiFieldCount; ++i) {
            int x = i * colW;
            bool sel = i == field;
            bool active = !engineOff && midiFieldActive(ch, i);
            if (sel) {
                c.setColor(Color::Low);
                roundFill(c, x + 1, 12, colW - 2, 42);
            }
            int ix = x + (colW - 15) / 2, iy = 14;
            char value[16] = "-";
            if (active) {
                switch (i) {
                case MfMode:
                    if (ch.midiMode == MidiMode::Off) drawJack(c, ix, iy, true);
                    else if (notes) drawNoteIcon(c, ix, iy);
                    else drawKnob(c, ix, iy, voltsToCc(ch.cv) / 127.f);
                    break;
                case MfChannel: drawDinIcon(c, ix, iy); break;
                case MfCc: drawKnob(c, ix, iy, voltsToCc(ch.cv) / 127.f); break;
                case MfVelocity: drawVelocityIcon(c, ix, iy, velocity); break;
                case MfThreshold: drawThresholdIcon(c, ix, iy, gateNotes); break;
                default: break;
                }
                formatMidiField(ch, i, value, sizeof(value));
            } else if (i == MfMode) {
                drawJack(c, ix, iy, true);
                stbsp_snprintf(value, sizeof(value), "%s", engineOff ? "-" : "OFF");
            }
            if (i == MfVelocity && active && velHeld) {
                // hold F4 + turn: the source and its amount
                stbsp_snprintf(value, sizeof(value), "%+d%%", int(velMod.amount));
            }
            c.setColor(sel ? Color::Bright : (active ? Color::MediumBright : Color::Medium));
            if (i == MfVelocity && active && velTag[0]) {
                // a velocity source: its tag next to the name ("VEL 1C"), alone while held
                FixedStringBuilder<16> name;
                if (velHeld) name("%s", velTag);
                else name("VEL %s", velTag);
                c.drawTextCentered(x, 34, colW - 1, 8, name);
            } else {
                c.drawTextCentered(x, 34, colW - 1, 8, midiFields[i].name);
            }
            c.setColor(active || i == MfMode ? Color::Bright : Color::Medium);
            c.drawTextCentered(x, 44, colW - 1, 8, value);
        }
    }

    static constexpr int ScopeW = ScreenW;
    static constexpr int ScopeTop = 11;
    static constexpr int ScopeH = 34;
    static constexpr int ScopeMid = 28;
    static constexpr int NowX = ScopeW / 2;
    static constexpr int NowStripeHalf = 6;       // stripe = 6 px, the now line, 6 px
    static_assert(NowX + 1 == ScopeHistoryLen, "the history spans x = 0 to now");

    // Past on the left, now in the middle, the forecast on the right.
    void drawScope(Canvas &c, const Channel &ch, const float *history, int historyStart, const ClockForecast &clock,
                   const float *sources, bool paused, const Channel *prev = nullptr) {
        // past: oldest at x = 0, the newest sample (now) at x = NowX
        for (int x = 0; x <= NowX; ++x) {
            _scope[x] = history[(historyStart + x) % ScopeHistoryLen];
        }

        // future: one column per UI frame ahead; paused, the output holds
        if (paused) for (int x = NowX + 1; x < ScopeW; ++x) _scope[x] = ch.cv;
        else forecast(ch, clock, UiIntervalMs * 0.001f, &_scope[NowX + 1], ScopeW - NowX - 1, sources, prev);

        // now marker: a dim checkerboard stripe with a solid line through its middle
        c.setColor(Color::Low);
        int stripeX = NowX - NowStripeHalf;
        for (int y = 0; y < ScopeH; ++y) {
            for (int x = y % 2; x < 2 * NowStripeHalf + 1; x += 2) {
                c.point(stripeX + x, ScopeTop + y);
            }
        }
        c.hline(0, ScopeMid, ScopeW);
        c.setColor(Color::Medium);
        c.vline(NowX, ScopeTop, ScopeH);

        // trace, joined with vertical segments so steps stay visible.
        // The past is solid; the forecast is dotted: every other pixel along the path.
        auto yOf = [] (float v) { return ScopeMid - int(std::lround(v * 2.8f)); };  // +-5V -> +-14 px
        int prevY = yOf(_scope[0]);
        int dot = 0;
        for (int x = 0; x < ScopeW; ++x) {
            int y = yOf(_scope[x]);
            if (x <= NowX) {
                int y0 = std::min(y, prevY), y1 = std::max(y, prevY);
                c.setColor(Color::Bright);
                c.vline(x, y0, y1 - y0 + 1);
            } else {
                c.setColor(Color::MediumBright);
                int dir = y > prevY ? 1 : -1;
                for (int py = prevY + (y != prevY ? dir : 0); ; py += dir) {
                    if (dot++ % 2 == 0) c.point(x, py);
                    if (py == y) break;
                }
            }
            prevY = y;
        }
    }

    float _scope[ScopeW] = {};                     // the trace being drawn
};

} // namespace modlab
