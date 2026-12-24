#pragma once

// ModuleSnapshot <-> JSON. No heap: the writer fills a caller's buffer, the
// reader parses in place. Used by the simulator and the doc screenshot
// generator; not needed in the firmware.
//
// The format is described in doc/modlab/features/state-snapshot.md. Reading
// is forgiving where that helps hand-written states for the docs: unknown
// keys are skipped, and missing ones keep sensible defaults (see readSnapshotJson).

#include "MidiPage.h"
#include "Modulation.h"
#include "Picker.h"
#include "Snapshot.h"

#include <cstdarg>
#include <cstdlib>
#include <cstring>

namespace modlab {

// Big enough for any snapshot (a full one is about 15 KB).
static constexpr int SnapshotJsonMaxSize = 64 * 1024;

namespace snapshotjson {

struct Writer {
    char *buf;
    int len;
    int pos;

    // Appends; pos counts every character, also those that didn't fit, so the
    // caller sees how much room the whole snapshot needs.
    void put(const char *fmt, ...) {
        char piece[512];                    // the longest put (the "ui" line) is ~300
        va_list args;
        va_start(args, fmt);
        int n = stbsp_vsnprintf(piece, int(sizeof(piece)), fmt, args);   // stbsp: see EngineCommon.h
        va_end(args);
        if (n >= int(sizeof(piece)) - 1) { pos += 1 << 20; return; }    // maybe cut off: report no room
        for (int i = 0; i < n; ++i) {
            if (pos + i < len) buf[pos + i] = piece[i];
        }
        pos += n;
    }

    // shortest form that reads back as the same float
    void putFloat(float v) {
        if (!std::isfinite(v)) v = 0.f;     // JSON has no NaN / inf
        put("%.9g", double(v));
    }
};

struct Reader {
    const char *p;
    const char *start;
    const char *error = nullptr;
    int errorOffset = 0;

    bool fail(const char *message) {
        if (!error) { error = message; errorOffset = int(p - start); }
        return false;
    }
    bool ok() const { return !error; }

    void ws() { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') ++p; }
    bool peek(char c) { ws(); return *p == c; }
    bool expect(char c) {
        ws();
        if (*p != c) return fail("unexpected character");
        ++p;
        return true;
    }

    // A string without escapes beyond \" and \\ (none are needed by the format).
    bool string(char *out, int outLen) {
        if (!expect('"')) return false;
        int n = 0;
        while (*p && *p != '"') {
            char c = *p++;
            if (c == '\\' && *p) c = *p++;
            if (n < outLen - 1) out[n++] = c;
        }
        if (*p != '"') return fail("unterminated string");
        ++p;
        out[n] = '\0';
        return true;
    }

    bool number(double &out) {
        ws();
        char *end;
        out = std::strtod(p, &end);
        if (end == p) return fail("expected a number");
        p = end;
        return true;
    }

    bool integer(int &out, int lo, int hi) {
        double v;
        if (!number(v)) return false;
        if (v < lo || v > hi || v != double(long(v))) return fail("integer out of range");
        out = int(v);
        return true;
    }

    bool real(float &out) {
        double v;
        if (!number(v)) return false;
        out = float(v);
        return true;
    }

    bool boolean(bool &out) {
        ws();
        if (std::strncmp(p, "true", 4) == 0) { out = true; p += 4; return true; }
        if (std::strncmp(p, "false", 5) == 0) { out = false; p += 5; return true; }
        return fail("expected true or false");
    }

    // Objects: bool first = true; beginObject(); while (key(first, name)) { read the value }.
    // Arrays:  bool first = true; beginArray(); while (item(first)) { read the value }.
    bool beginObject() { return expect('{'); }
    bool beginArray() { return expect('['); }
    bool key(bool &first, char *name, int nameLen) {
        if (!ok()) return false;
        if (peek('}')) { ++p; return false; }
        if (!first && !expect(',')) return false;
        first = false;
        return string(name, nameLen) && expect(':');
    }
    bool item(bool &first) {
        if (!ok()) return false;
        if (peek(']')) { ++p; return false; }
        if (!first && !expect(',')) return false;
        first = false;
        return true;
    }

    // Skips any value (for unknown keys).
    bool skip() {
        ws();
        bool first = true;
        if (*p == '{') {
            beginObject();
            char name[32];
            while (key(first, name, sizeof(name))) { if (!skip()) return false; }
            return ok();
        }
        if (*p == '[') {
            beginArray();
            while (item(first)) { if (!skip()) return false; }
            return ok();
        }
        if (*p == '"') { char s[64]; return string(s, sizeof(s)); }
        if (*p == 't' || *p == 'f') { bool b; return boolean(b); }
        if (std::strncmp(p, "null", 4) == 0) { p += 4; return true; }
        double d;
        return number(d);
    }
};

} // namespace snapshotjson

namespace snapshotjson {

// Patterns (Channel::patterns), written when any is used: the playing,
// queued and edited slot, and each non-empty slot as two strings in the 303's
// terms (engines/Acid.h): "time" one letter per step (N note, T tie, R rest),
// "pitch" one token per pitch list entry: a note C..B or C' (the high C),
// then + (UP) or - (DOWN), then > (accent) and / (slide). Example:
//   { "slot": 0, "time": "NNTRNNRN...", "pitch": "C C+> D#/ A- ..." }
// "roots", only when it has more than one: the others, as signed semitones from
// the first (the ROOT parameter): "+7-5+0".
// A CHAIN slot instead has "chain", one item per run without spaces: how often
// it repeats (2..8, left out for 1), the waveform (H L S R, U D ramps, T V
// triangles), the length (a..e = 1/2..1/32, A..E the same with SLOW, - the channel's
// LENGTH), then t (triplet) or . (dotted), ~ (smooth), ! (bipolar): "2UbDc.".
static const char chainWaveLetters[] = "HLSRUDTV";

inline void writeChain(Writer &w, const StepPattern &pat) {
    for (int k = 0; k < MaxSteps && (pat.time[k] & ChainMark); ++k) {
        uint8_t b = pat.pitch[k];
        int code = pat.time[k] & 0x1f;
        if (b >> 5) w.put("%d", (b >> 5) + 1);
        w.put("%c", chainWaveLetters[b & ChainWaveMask]);
        if (code >= ChainLengthCount) {
            w.put("-");
        } else {
            w.put("%c", (chainLengthSlow(code) ? 'A' : 'a') + chainLengthButton(code));
            if (chainLengthMod(code) == ModTriplet) w.put("t");
            if (chainLengthMod(code) == ModDot) w.put(".");
        }
        if (b & ChainSmoothBit) w.put("~");
        if (b & ChainBipolarBit) w.put("!");
    }
}

inline bool readChain(Reader &r, StepPattern &pat) {
    char s[MaxSteps * 6 + 1];
    if (!r.string(s, sizeof(s))) return false;
    std::memset(&pat, 0, sizeof(pat));
    int k = 0, segments = 0;
    for (const char *q = s; *q; ++k) {
        if (k >= MaxSteps) return r.fail("chain: at most 16 runs");
        int repeats = 1;
        if (*q >= '2' && *q <= '8') repeats = *q++ - '0';
        const char *wave = *q ? std::strchr(chainWaveLetters, *q) : nullptr;
        if (!wave) return r.fail("chain: a waveform is one of H L S R U D T V");
        ++q;
        int code;
        if (*q == '-') code = ChainLengthChannel;
        else if (*q >= 'a' && *q <= 'e') code = chainLengthCode(4 - (*q - 'a'), ModPlain);
        else if (*q >= 'A' && *q <= 'E') code = chainLengthCode(5 + (*q - 'A'), ModPlain);
        else return r.fail("chain: a length is a..e, A..E or -");
        ++q;
        if (code < ChainLengthCount && *q == 't') { code = chainToggleMod(code, ModTriplet); ++q; }
        else if (code < ChainLengthCount && *q == '.') { code = chainToggleMod(code, ModDot); ++q; }
        bool smooth = *q == '~';
        if (smooth) ++q;
        bool bipolar = *q == '!';
        if (bipolar) ++q;
        segments += repeats;
        if (segments > ChainMaxSegments) return r.fail("chain: at most 32 waveforms");
        pat.time[k] = uint8_t(ChainMark | code);
        pat.pitch[k] = uint8_t(chainWaveByte(int(wave - chainWaveLetters), smooth, bipolar) | ((repeats - 1) << 5));
    }
    return true;
}

// Whether a slot holds anything to save: steps, or roots alone.
inline bool slotUsed(const StepPattern &pat) { return !patternEmpty(pat) || pat.extraRoots; }

inline void writePatterns(Writer &w, const Channel &ch) {
    bool any = ch.pattern != 0 || ch.queuedPattern >= 0 || ch.editPattern != 0;
    for (const auto &pat : ch.patterns) if (slotUsed(pat)) any = true;
    if (!any) return;
    if (ch.editRoot) w.put("      \"editRoot\": %d,\n", ch.editRoot);
    w.put("      \"pattern\": %d, \"queuedPattern\": %d, \"editPattern\": %d,\n      \"patterns\": [",
          ch.pattern, ch.queuedPattern, ch.editPattern);
    bool first = true;
    for (int s = 0; s < NumPatterns; ++s) {
        const StepPattern &pat = ch.patterns[s];
        if (!slotUsed(pat)) continue;
        w.put(first ? "\n        { \"slot\": %d, " : ",\n        { \"slot\": %d, ", s);
        first = false;
        if (patternIsChain(pat)) {
            w.put("\"chain\": \"");
            writeChain(w, pat);
            w.put("\" }");
            continue;
        }
        w.put("\"time\": \"");
        for (int k = 0; k < MaxSteps; ++k) w.put("%c", pat.time[k] == AcidNote ? 'N' : (pat.time[k] == AcidTie ? 'T' : 'R'));
        w.put("\", \"pitch\": \"");
        for (int k = 0; k < MaxSteps; ++k) {
            char name[8];
            acidPitchName(pat.pitch[k], name, sizeof(name));
            w.put(k ? " %s%s%s" : "%s%s%s", name, (pat.pitch[k] & AcidAccent) ? ">" : "", (pat.pitch[k] & AcidSlideBit) ? "/" : "");
        }
        w.put("\"");
        if (pat.extraRoots) {
            w.put(", \"roots\": \"");
            for (int k = 1; k < patternRootCount(pat); ++k) w.put("%+d", patternRootOffset(pat, k));
            w.put("\"");
        }
        w.put(" }");
    }
    w.put(first ? "],\n" : "\n      ],\n");
}

// One pitch token (see writePatterns). Returns false if malformed.
inline bool parsePitchToken(const char *&s, uint8_t &out) {
    static const char letters[] = "CDEFGAB";
    static const int semis[] = { 0, 2, 4, 5, 7, 9, 11 };
    const char *l = std::strchr(letters, *s);
    if (!*s || !l) return false;
    int note = semis[l - letters];
    ++s;
    if (*s == '#') { if (note == 4 || note == 11) return false; ++note; ++s; }
    if (*s == '\'') { if (note != 0) return false; note = 12; ++s; }
    int oct = 0;
    if (*s == '+') { oct = 1; ++s; } else if (*s == '-') { oct = -1; ++s; }
    bool accent = false, slide = false;
    while (*s == '>' || *s == '/') { if (*s == '>') accent = true; else slide = true; ++s; }
    if (*s && *s != ' ') return false;
    out = acidMakePitch(note, oct, accent, slide);
    return true;
}

inline bool readPattern(Reader &r, Channel &ch) {
    bool first = true;
    char name[16];
    int slot = -1;
    StepPattern pat;
    std::memset(&pat, 0, sizeof(pat));
    if (!r.beginObject()) return false;
    while (r.key(first, name, sizeof(name))) {
        if (std::strcmp(name, "slot") == 0) {
            if (!r.integer(slot, 0, NumPatterns - 1)) return false;
        } else if (std::strcmp(name, "time") == 0) {
            char s[MaxSteps + 1];
            if (!r.string(s, sizeof(s))) return false;
            for (int k = 0; s[k]; ++k) {
                if (s[k] == 'N') pat.time[k] = AcidNote;
                else if (s[k] == 'T') pat.time[k] = AcidTie;
                else if (s[k] == 'R') pat.time[k] = AcidRest;
                else return r.fail("pattern time: N, T or R per step");
            }
        } else if (std::strcmp(name, "chain") == 0) {
            if (!readChain(r, pat)) return false;
        } else if (std::strcmp(name, "roots") == 0) {
            char s[(MaxRoots - 1) * 3 + 1];
            if (!r.string(s, sizeof(s))) return false;
            int n = 0;
            for (char *q = s; *q; ++n) {
                char *end = nullptr;
                long v = std::strtol(q, &end, 10);
                if (n >= MaxRoots - 1 || (*q != '+' && *q != '-') || end == q || v < -MaxRootOffset || v > MaxRootOffset) {
                    return r.fail("pattern roots: up to 15 offsets like +7-5, each -12..+12");
                }
                pat.roots[n] = int8_t(v);
                q = end;
            }
            pat.extraRoots = uint8_t(n);
        } else if (std::strcmp(name, "pitch") == 0) {
            char s[MaxSteps * 8];
            if (!r.string(s, sizeof(s))) return false;
            const char *q = s;
            for (int k = 0; *q; ++k) {
                while (*q == ' ') ++q;
                if (!*q) break;
                if (k >= MaxSteps) return r.fail("pattern pitch: at most 16 entries");
                if (!parsePitchToken(q, pat.pitch[k])) return r.fail("pattern pitch: a note C..B or C', then + or -, > and /");
            }
        } else if (!r.skip()) {
            return false;
        }
    }
    if (!r.ok()) return false;
    if (slot < 0) return r.fail("pattern without \"slot\"");
    ch.patterns[slot] = pat;
    return true;
}

} // namespace snapshotjson

// Writes the snapshot as JSON into buf (always 0-terminated if len > 0).
// Returns the length the JSON needs, like snprintf: if it is >= len, the
// output was cut off.
// withHistory = false leaves out the scope history (what the SD card saves).
inline int writeSnapshotJson(const ModuleSnapshot &snap, char *buf, int len, bool withHistory = true) {
    snapshotjson::Writer w = { buf, len, 0 };
    w.put("{\n  \"format\": \"modlab-state\",\n  \"version\": %d,\n", SnapshotVersion);
    w.put("  \"rng\": %u,\n", unsigned(snap.rng));
    w.put("  \"tempo\": %d.%d,\n", snap.tempo / 10, snap.tempo % 10);
    w.put("  \"cvIn\": [");
    for (int i = 0; i < NumCvInputs; ++i) {
        if (i) w.put(", ");
        w.putFloat(snap.cvIn[i]);
    }
    w.put("],\n");
    w.put("  \"clock\": { \"period\": ");
    w.putFloat(snap.clock.period);
    w.put(", \"sinceLast\": ");
    w.putFloat(snap.clock.sinceLast);
    w.put(" },\n");
    const UiSnapshot &ui = snap.ui;
    w.put("  \"ui\": { \"channel\": %d, \"param\": %d, \"heldStep\": %d, \"heldTrack\": %d, \"encoderHeld\": %s, \"shiftHeld\": %s, \"midiPage\": %s, \"midiField\": %d, "
          "\"picker\": %d, \"pickerChannel\": %d, \"pickerHover\": %d, \"heldParam\": %d, \"paused\": %s, \"tempoHeld\": %s, \"stripField\": %d, \"stepField\": %d, "
          "\"patternPage\": %s, \"latchHeld\": %s, \"genPage\": %s, \"genField\": %d",
          ui.channel, ui.param, ui.heldStep, ui.heldTrack, ui.encoderHeld ? "true" : "false", ui.shiftHeld ? "true" : "false",
          ui.midiPage ? "true" : "false", ui.midiField, ui.picker, ui.pickerChannel, ui.pickerHover, ui.heldParam, ui.paused ? "true" : "false",
          ui.tempoHeld ? "true" : "false", ui.stripField, ui.stepField, ui.patternPage ? "true" : "false", ui.latchHeld ? "true" : "false", ui.genPage ? "true" : "false", ui.genField);
    bool known = false;
    for (int i = 0; i < NumChannels; ++i) known = known || ui.channelParams[i] >= 0;
    if (known) {
        // each channel's own page and column (PAGE): page x 5 + column
        w.put(", \"channelParams\": [");
        for (int i = 0; i < NumChannels; ++i) w.put(i ? ", %d" : "%d", ui.channelParams[i] < 0 ? 0 : ui.channelParams[i]);
        w.put("]");
    }
    if (ui.chainBuild) {
        // a chain being built: the draft, and the next waveform's length as a one-item chain
        StepPattern next = {};
        chainAppend(next, chainWaveByte(WaveHigh, ui.chainSmooth, ui.chainBipolar), ui.chainLength);
        w.put(", \"chainDraft\": \"");
        snapshotjson::writeChain(w, ui.chainDraft);
        w.put("\", \"chainNext\": \"");
        snapshotjson::writeChain(w, next);
        w.put("\"");
    }
    w.put(" },\n");
    w.put("  \"channels\": [\n");
    for (int i = 0; i < NumChannels; ++i) {
        const Channel &ch = snap.channels[i];
        const EngineDesc &desc = ch.desc();
        w.put("    {\n      \"type\": \"%s\",\n      \"params\": [", desc.name);
        for (int k = 0; k < desc.paramCount; ++k) w.put(k ? ", %d" : "%d", ch.params[k]);
        w.put("],\n      \"steps\": [");
        for (int k = 0; k < MaxSteps; ++k) w.put(k ? ", %d" : "%d", ch.stepLevel[k]);
        w.put("],\n      \"stepGate\": [");
        static const char *const gateNames[StepGateLast] = { "\"\"", "\"ON\"", "\"OFF\"" };
        for (int k = 0; k < MaxSteps; ++k) w.put(k ? ", %s" : "%s", gateNames[ch.stepGate[k] % StepGateLast]);
        w.put("],\n      \"stepNote\": [");
        for (int k = 0; k < MaxSteps; ++k) {
            char name[8] = "";
            if (ch.stepNote[k] != StepNoteNone) midiNoteName(60 + ch.stepNote[k], name, sizeof(name));
            w.put(k ? ", \"%s\"" : "\"%s\"", name);
        }
        w.put("],\n      \"glide\": %d,\n", ch.glide);
        w.put("      \"polar\": \"%s\",\n      \"level\": %d,\n", ch.polar == PolarUni ? "UNI" : "BI", ch.level);
        {
            char velTag[8];
            sourceTag(ch.midiVelocityMod.source, snap.channels, velTag, sizeof(velTag));
            char threshold[16];
            if (ch.midiThreshold <= MidiThresholdGate) stbsp_snprintf(threshold, sizeof(threshold), "\"GATE\"");
            else stbsp_snprintf(threshold, sizeof(threshold), "%s%d.%d", ch.midiThreshold < 0 ? "-" : "",
                               std::abs(ch.midiThreshold) / 10, std::abs(ch.midiThreshold) % 10);
            w.put("      \"midi\": { \"mode\": \"%s\", \"channel\": %d, \"cc\": %d, \"velocity\": %d, "
                  "\"velocityMod\": [\"%s\", %d], \"threshold\": %s },\n",
                  midiModeName(ch.midiMode), ch.midiChannel + 1, ch.midiCc, ch.midiVelocity,
                  velTag, int(ch.midiVelocityMod.amount), threshold);
        }
        // cross-modulation: [source tag, amount] per parameter, "" = none
        w.put("      \"mods\": [");
        for (int k = 0; k < desc.paramCount; ++k) {
            char tag[8];
            sourceTag(ch.mod[k].source, snap.channels, tag, sizeof(tag));
            w.put(k ? ", [\"%s\", %d]" : "[\"%s\", %d]", tag, int(ch.mod[k].amount));
        }
        w.put("],\n");
        if ((desc.flags & EditsNotes) && !genIsDefault(ch.gen)) {
            // GEN: its settings (GenField order), TIME and LENGTH from before TRIPLT, the seed
            w.put("      \"gen\": [");
            for (int k = 0; k < GenStoredCount; ++k) w.put("%d, ", ch.gen.v[k]);
            w.put("%d, %d, %d],\n", ch.gen.oldTime, ch.gen.oldLength, int(ch.gen.seed & 0x7fffffff));
        }
        snapshotjson::writePatterns(w, ch);
        w.put("      \"cv\": ");
        w.putFloat(ch.cv);
        w.put(",\n      \"rawCv\": ");
        w.putFloat(ch.rawCv);
        w.put(",\n      \"gate\": %s,\n      \"state\": {", ch.gate ? "true" : "false");
        for (int f = 0; f < desc.stateFieldCount; ++f) {
            const StateField &field = desc.stateFields[f];
            const void *v = stateFieldPtr(ch.state, field);
            w.put(f ? ", \"%s\": " : " \"%s\": ", field.name);
            switch (field.kind) {
            case StateField::Float: { float x; std::memcpy(&x, v, sizeof(x)); w.putFloat(x); break; }
            case StateField::Int:   { int x; std::memcpy(&x, v, sizeof(x)); w.put("%d", x); break; }
            case StateField::U16:   { uint16_t x; std::memcpy(&x, v, sizeof(x)); w.put("%u", unsigned(x)); break; }
            case StateField::Bool:  { bool x; std::memcpy(&x, v, sizeof(x)); w.put(x ? "true" : "false"); break; }
            }
        }
        w.put(desc.stateFieldCount ? " }" : "}");
        if (withHistory) {
            w.put(",\n      \"history\": [");
            for (int k = 0; k < ScopeHistoryLen; ++k) {
                if (k) w.put(", ");
                w.putFloat(snap.history[i][k]);
            }
            w.put("]");
        }
        w.put("\n    }%s\n", i < NumChannels - 1 ? "," : "");
    }
    w.put("  ]\n}\n");
    if (len > 0) buf[w.pos < len ? w.pos : len - 1] = '\0';
    return w.pos;
}

namespace snapshotjson {

// A note name ("C4", "F#3", "Bb2", "C-1") as semitones from C4 (0 V).
inline bool parseNoteName(const char *name, int &semis) {
    static const int letters[7] = { 9, 11, 0, 2, 4, 5, 7 };   // A B C D E F G
    char l = name[0];
    if (l >= 'a' && l <= 'g') l = char(l - 32);
    if (l < 'A' || l > 'G') return false;
    int pc = letters[l - 'A'];
    const char *p = name + 1;
    if (*p == '#') { ++pc; ++p; } else if (*p == 'b') { --pc; ++p; }
    char *end = nullptr;
    long octave = std::strtol(p, &end, 10);
    if (end == p || *end != 0 || octave < -1 || octave > 9) return false;
    semis = int(octave - 4) * 12 + pc;
    return true;
}

inline bool readStateField(Reader &r, EngineState &state, const StateField &field) {
    void *v = stateFieldPtr(state, field);
    switch (field.kind) {
    case StateField::Float: { float x; if (!r.real(x)) return false; std::memcpy(v, &x, sizeof(x)); return true; }
    case StateField::Int:   { int x; if (!r.integer(x, -2147483647, 2147483647)) return false; std::memcpy(v, &x, sizeof(x)); return true; }
    case StateField::U16:   { int x; if (!r.integer(x, 0, 0xffff)) return false; uint16_t u = uint16_t(x); std::memcpy(v, &u, sizeof(u)); return true; }
    case StateField::Bool:  { bool x; if (!r.boolean(x)) return false; std::memcpy(v, &x, sizeof(x)); return true; }
    }
    return false;
}

// Mod source tags as read: resolved once every channel's engine is known
// (a tap's tag depends on the source channel's engine).
struct PendingMods {
    char tag[NumChannels][MaxParams][8] = {};
    char velocityTag[NumChannels][8] = {};      // midi.velocityMod
};

inline bool readChannel(Reader &r, int index, Channel &ch, float *history, PendingMods &mods) {
    char name[32];
    // read "type" wherever it appears: params and state depend on it, so the
    // rest of the object is read in a second pass
    const char *objectStart = r.p;
    bool hasType = false;
    bool first = true;
    if (!r.beginObject()) return false;
    while (r.key(first, name, sizeof(name))) {
        if (std::strcmp(name, "type") == 0) {
            char type[16];
            if (!r.string(type, sizeof(type))) return false;
            int t = 0;
            while (t < int(EngineType::Last) && std::strcmp(engineTable[t].name, type) != 0) ++t;
            if (t == int(EngineType::Last)) return r.fail("unknown engine type");
            // defaults for anything the file leaves out: default params, a fresh
            // engine with a fixed seed, full step levels
            Rng seed;
            seed.s ^= uint32_t(index + 1) * 0x85ebca6bu;
            ch = Channel();
            ch.midiChannel = uint8_t(index);        // CH n -> MIDI channel n, as on the module
            ch.setType(EngineType(t), seed);
            hasType = true;
        } else if (!r.skip()) {
            return false;
        }
    }
    if (!r.ok()) return false;
    if (!hasType) return r.fail("channel without \"type\"");
    const char *objectEnd = r.p;

    r.p = objectStart;
    bool hasHistory = false;
    bool hasRawCv = false;
    const EngineDesc &desc = ch.desc();
    first = true;
    r.beginObject();
    while (r.key(first, name, sizeof(name))) {
        bool f1 = true;
        if (std::strcmp(name, "params") == 0) {
            if (!r.beginArray()) return false;
            int k = 0;
            while (r.item(f1)) {
                if (k >= desc.paramCount) return r.fail("too many params");
                const ParamInfo &info = desc.params[k];
                if (!r.integer(ch.params[k], info.min, info.max)) return false;
                ++k;
            }
        } else if (std::strcmp(name, "steps") == 0) {
            if (!r.beginArray()) return false;
            int k = 0;
            while (r.item(f1)) {
                if (k >= MaxSteps) return r.fail("too many steps");
                int level;
                if (!r.integer(level, 0, 100)) return false;
                ch.stepLevel[k++] = uint8_t(level);
            }
        } else if (std::strcmp(name, "stepGate") == 0) {
            // the step edits: "" the machine's gate, "ON" / "OFF" forced
            if (!r.beginArray()) return false;
            int k = 0;
            while (r.item(f1)) {
                if (k >= MaxSteps) return r.fail("too many stepGate entries");
                char gate[8];
                if (!r.string(gate, sizeof(gate))) return false;
                if (gate[0] == 0) ch.stepGate[k] = StepGateMachine;
                else if (std::strcmp(gate, "ON") == 0) ch.stepGate[k] = StepGateOn;
                else if (std::strcmp(gate, "OFF") == 0) ch.stepGate[k] = StepGateOff;
                else return r.fail("stepGate entries are \"\", \"ON\" or \"OFF\"");
                ++k;
            }
        } else if (std::strcmp(name, "stepNote") == 0) {
            if (!r.beginArray()) return false;
            int k = 0;
            while (r.item(f1)) {
                if (k >= MaxSteps) return r.fail("too many stepNote entries");
                // "" the machine's note, else a name: "C4", "F#3" (0 V = C4)
                char name[8];
                if (!r.string(name, sizeof(name))) return false;
                int note = StepNoteNone;
                if (name[0] && !parseNoteName(name, note)) return r.fail("stepNote entries are \"\" or a note like \"C4\", \"F#3\"");
                if (note != StepNoteNone && (note < MinStepNote || note > MaxStepNote)) return r.fail("stepNote is C-1 .. C9 (+-5 V)");
                ch.stepNote[k++] = int8_t(note);
            }
        } else if (std::strcmp(name, "glide") == 0) {
            if (!r.integer(ch.glide, -100, 100)) return false;
        } else if (std::strcmp(name, "polar") == 0) {
            char polar[8];
            if (!r.string(polar, sizeof(polar))) return false;
            if (std::strcmp(polar, "BI") == 0) ch.polar = PolarBi;
            else if (std::strcmp(polar, "UNI") == 0) ch.polar = PolarUni;
            else return r.fail("polar must be \"BI\" or \"UNI\"");
        } else if (std::strcmp(name, "level") == 0) {
            if (!r.integer(ch.level, -100, 100)) return false;
        } else if (std::strcmp(name, "mods") == 0) {
            if (!r.beginArray()) return false;
            int k = 0;
            while (r.item(f1)) {
                if (k >= desc.paramCount) return r.fail("too many mods");
                bool f2 = true;
                int amount = 0;
                if (!r.beginArray()) return false;
                if (!r.item(f2) || !r.string(mods.tag[index][k], sizeof(mods.tag[index][k]))) return r.fail("mod: [\"source tag\", amount]");
                if (!r.item(f2) || !r.integer(amount, -100, 100)) return r.fail("mod amount must be -100..100");
                if (r.item(f2)) return r.fail("mod: [\"source tag\", amount]");
                ch.mod[k].amount = int8_t(amount);
                ++k;
            }
        } else if (std::strcmp(name, "midi") == 0) {
            if (!r.beginObject()) return false;
            while (r.key(f1, name, sizeof(name))) {
                int v;
                if (std::strcmp(name, "mode") == 0) {
                    char mode[8];
                    if (!r.string(mode, sizeof(mode))) return false;
                    int m = 0;
                    while (m < int(MidiMode::Last) && std::strcmp(midiModeName(MidiMode(m)), mode) != 0) ++m;
                    if (m == int(MidiMode::Last)) return r.fail("midi mode must be OFF, NOTE or CC");
                    ch.midiMode = MidiMode(m);
                } else if (std::strcmp(name, "channel") == 0) {
                    if (!r.integer(v, 1, 16)) return false;
                    ch.midiChannel = uint8_t(v - 1);
                } else if (std::strcmp(name, "cc") == 0) {
                    if (!r.integer(v, midiFields[MfCc].min, midiFields[MfCc].max)) return false;
                    ch.midiCc = uint8_t(v);
                } else if (std::strcmp(name, "velocity") == 0) {
                    if (!r.integer(v, 1, 127)) return false;
                    ch.midiVelocity = uint8_t(v);
                } else if (std::strcmp(name, "threshold") == 0) {
                    // "GATE" (engines with their own note gates) or volts -5..5, to a tenth
                    r.ws();
                    if (*r.p == '"') {
                        char t[8];
                        if (!r.string(t, sizeof(t))) return false;
                        if (std::strcmp(t, "GATE") != 0) return r.fail("threshold is \"GATE\" or volts -5..5");
                        if (!(ch.desc().flags & NoteGates)) return r.fail("threshold GATE: this mode has no note gates");
                        ch.midiThreshold = MidiThresholdGate;
                    } else {
                        double v;
                        if (!r.number(v)) return false;
                        if (!(v >= -5.0 && v <= 5.0)) return r.fail("threshold is \"GATE\" or volts -5..5");
                        ch.midiThreshold = int(std::lround(v * 10.0));
                    }
                } else if (std::strcmp(name, "velocityMod") == 0) {
                    // ["source tag", amount], like a parameter's mod
                    bool f2 = true;
                    int amount = 0;
                    if (!r.beginArray()) return false;
                    if (!r.item(f2) || !r.string(mods.velocityTag[index], sizeof(mods.velocityTag[index]))) return r.fail("velocityMod: [\"source tag\", amount]");
                    if (!r.item(f2) || !r.integer(amount, -100, 100)) return r.fail("velocityMod amount must be -100..100");
                    if (r.item(f2)) return r.fail("velocityMod: [\"source tag\", amount]");
                    ch.midiVelocityMod.amount = int8_t(amount);
                } else if (!r.skip()) {
                    return false;
                }
            }
        } else if (std::strcmp(name, "pattern") == 0 || std::strcmp(name, "editPattern") == 0) {
            int v;
            if (!r.integer(v, 0, NumPatterns - 1)) return false;
            if (name[0] == 'p') ch.pattern = uint8_t(v);
            else ch.editPattern = uint8_t(v);
        } else if (std::strcmp(name, "gen") == 0) {
            int k = 0;
            if (!r.beginArray()) return false;
            while (r.item(f1)) {
                int v;
                if (k >= GenStoredCount + 3) return r.fail("gen: 11 numbers");
                bool ok = k < GenStoredCount ? r.integer(v, genFields[k].min, genFields[k].max)
                        : k == GenStoredCount ? r.integer(v, 0, 1)
                        : k == GenStoredCount + 1 ? r.integer(v, 1, MaxSteps) : r.integer(v, 0, 0x7fffffff);
                if (!ok) return false;
                if (k < GenStoredCount) ch.gen.v[k] = uint8_t(v);
                else if (k == GenStoredCount) ch.gen.oldTime = uint8_t(v);
                else if (k == GenStoredCount + 1) ch.gen.oldLength = uint8_t(v);
                else ch.gen.seed = uint32_t(v);
                ++k;
            }
        } else if (std::strcmp(name, "editRoot") == 0) {
            int v;
            if (!r.integer(v, 0, MaxRoots - 1)) return false;
            ch.editRoot = uint8_t(v);
        } else if (std::strcmp(name, "queuedPattern") == 0) {
            int v;
            if (!r.integer(v, -1, NumPatterns - 1)) return false;
            ch.queuedPattern = int8_t(v);
        } else if (std::strcmp(name, "patterns") == 0) {
            // listed: exactly these
            std::memset(ch.patterns, 0, sizeof(ch.patterns));
            if (!r.beginArray()) return false;
            while (r.item(f1)) {
                if (!readPattern(r, ch)) return false;
            }
        } else if (std::strcmp(name, "cv") == 0) {
            if (!r.real(ch.cv)) return false;
            if (!hasRawCv) ch.rawCv = ch.cv;
        } else if (std::strcmp(name, "rawCv") == 0) {
            if (!r.real(ch.rawCv)) return false;
            hasRawCv = true;
        } else if (std::strcmp(name, "gate") == 0) {
            if (!r.boolean(ch.gate)) return false;
        } else if (std::strcmp(name, "state") == 0) {
            if (!r.beginObject()) return false;
            while (r.key(f1, name, sizeof(name))) {
                int f = 0;
                while (f < desc.stateFieldCount && std::strcmp(desc.stateFields[f].name, name) != 0) ++f;
                if (f < desc.stateFieldCount) {
                    if (!readStateField(r, ch.state, desc.stateFields[f])) return false;
                } else if (!r.skip()) {
                    return false;
                }
                    }
        } else if (std::strcmp(name, "history") == 0) {
            if (!r.beginArray()) return false;
            int k = 0;
            while (r.item(f1)) {
                if (k >= ScopeHistoryLen) return r.fail("too many history samples");
                if (!r.real(history[k++])) return false;
            }
            if (r.ok() && k != ScopeHistoryLen) return r.fail("history needs ScopeHistoryLen (129) samples");
            hasHistory = true;
        } else if (!r.skip()) {
            return false;
        }
    }
    if (!r.ok()) return false;
    ch.showRoot(ch.editRoot);       // one the pattern has
    // no history: the trace was flat at the current output
    if (!hasHistory) for (int k = 0; k < ScopeHistoryLen; ++k) history[k] = ch.cv;
    r.p = objectEnd;
    return true;
}

inline int findName(const char *const *names, int count, const char *name) {
    for (int i = 0; i < count; ++i) if (std::strcmp(names[i], name) == 0) return i;
    return -1;
}

// "panel": { "press": ["T2", "ENCODER"], "turn": "cw", "patch": ["CLK IN", "CV1"] }
inline bool readPanel(Reader &r, PanelMarks &panel) {
    char name[32];
    bool first = true;
    if (!r.beginObject()) return false;
    while (r.key(first, name, sizeof(name))) {
        bool f1 = true;
        char item[16];
        if (std::strcmp(name, "press") == 0) {
            if (!r.beginArray()) return false;
            while (r.item(f1)) {
                if (!r.string(item, sizeof(item))) return false;
                int b = findName(buttonNames, NumButtons, item);
                if (b >= 0) panel.pressed[b] = true;
                else if (std::strcmp(item, "ENCODER") == 0) panel.encoderPressed = true;
                else return r.fail("unknown button (S1..S16, T1..T8, F1..F5, PLAY, TEMPO, PATT, PERF, PREV, NEXT, SHIFT, PAGE, ENCODER)");
            }
        } else if (std::strcmp(name, "turn") == 0) {
            if (!r.string(item, sizeof(item))) return false;
            if (std::strcmp(item, "cw") == 0) panel.turn = 1;
            else if (std::strcmp(item, "ccw") == 0) panel.turn = -1;
            else return r.fail("turn must be \"cw\" or \"ccw\"");
        } else if (std::strcmp(name, "patch") == 0) {
            if (!r.beginArray()) return false;
            int n = 0;
            while (r.item(f1)) {
                if (!r.string(item, sizeof(item))) return false;
                int j = findName(jackNames, NumJacks, item);
                if (j < 0) return r.fail("unknown jack (MIDI IN, CLK IN, CV1 IN, GATE1, CV1, ...)");
                panel.cable[j] = ++n;
            }
        } else if (!r.skip()) {
            return false;
        }
    }
    return r.ok();
}

} // namespace snapshotjson

// Reads a snapshot from JSON. On failure returns false and, if given, sets
// *error to a message and *errorOffset to the character where it happened.
// Missing keys keep defaults: channels not listed are OFF, a channel's params
// are its engine's defaults, step levels 100 %, history flat at its cv, engine
// state freshly initialised (with a fixed seed), GLIDE off, rawCv = cv.
// "type" is required per channel.
inline bool readSnapshotJson(const char *json, ModuleSnapshot &snap, const char **error = nullptr, int *errorOffset = nullptr) {
    snapshotjson::PendingMods pendingMods;
    using namespace snapshotjson;
    resetSnapshot(snap);
    Reader r;
    r.p = r.start = json;
    char name[32];
    int version = -1;
    bool first = true;
    if (r.beginObject()) {
        while (r.key(first, name, sizeof(name))) {
            bool f1 = true;
            if (std::strcmp(name, "format") == 0) {
                char format[32];
                if (r.string(format, sizeof(format)) && std::strcmp(format, "modlab-state") != 0) r.fail("not a modlab-state file");
            } else if (std::strcmp(name, "version") == 0) {
                if (r.integer(version, 0, 1000000) && version > SnapshotVersion) r.fail("snapshot is from a newer version");
            } else if (std::strcmp(name, "cvIn") == 0) {
                if (r.beginArray()) {
                    int i = 0;
                    while (r.item(f1)) {
                        if (i >= NumCvInputs) { r.fail("cvIn has 4 values (CV1..CV4 IN)"); break; }
                        if (r.real(snap.cvIn[i]) && !(snap.cvIn[i] >= -5.f && snap.cvIn[i] <= 5.f)) r.fail("cvIn values are -5..5 V");
                        ++i;
                    }
                }
            } else if (std::strcmp(name, "tempo") == 0) {
                // BPM, to a tenth
                double bpm;
                if (r.number(bpm)) {
                    if (!(bpm >= MinTempo / 10.0 && bpm <= MaxTempo / 10.0)) r.fail("tempo must be 1..1000 BPM");
                    else snap.tempo = int(std::lround(bpm * 10.0));
                }
            } else if (std::strcmp(name, "rng") == 0) {
                double v;
                if (r.number(v)) {
                    if (v < 1 || v > 4294967295.0 || v != double(uint32_t(v))) r.fail("rng must be 1..4294967295");
                    else snap.rng = uint32_t(v);
                }
            } else if (std::strcmp(name, "run") == 0) {
                if (r.real(snap.run) && !(snap.run >= 0.f && snap.run <= 60.f)) r.fail("run must be 0..60 seconds");
            } else if (std::strcmp(name, "panel") == 0) {
                readPanel(r, snap.panel);
            } else if (std::strcmp(name, "clock") == 0) {
                if (r.beginObject()) {
                    while (r.key(f1, name, sizeof(name))) {
                        if (std::strcmp(name, "period") == 0) r.real(snap.clock.period);
                        else if (std::strcmp(name, "sinceLast") == 0) r.real(snap.clock.sinceLast);
                        else r.skip();
                                    }
                }
            } else if (std::strcmp(name, "ui") == 0) {
                UiSnapshot &ui = snap.ui;
                if (r.beginObject()) {
                    while (r.key(f1, name, sizeof(name))) {
                        if (std::strcmp(name, "channel") == 0) r.integer(ui.channel, 0, NumChannels - 1);
                        else if (std::strcmp(name, "param") == 0) r.integer(ui.param, 0, MaxParams - 1);
                        else if (std::strcmp(name, "heldStep") == 0) r.integer(ui.heldStep, -1, MaxSteps - 1);
                        else if (std::strcmp(name, "heldTrack") == 0) r.integer(ui.heldTrack, -1, NumChannels - 1);
                        else if (std::strcmp(name, "encoderHeld") == 0) r.boolean(ui.encoderHeld);
                        else if (std::strcmp(name, "shiftHeld") == 0) r.boolean(ui.shiftHeld);
                        else if (std::strcmp(name, "midiPage") == 0) r.boolean(ui.midiPage);
                        else if (std::strcmp(name, "midiField") == 0) r.integer(ui.midiField, 0, MidiFieldCount - 1);
                        else if (std::strcmp(name, "picker") == 0) r.integer(ui.picker, 0, PickDestination);
                        else if (std::strcmp(name, "pickerChannel") == 0) r.integer(ui.pickerChannel, 0, NumChannels - 1);
                        else if (std::strcmp(name, "pickerHover") == 0) r.integer(ui.pickerHover, 0, MaxPickerItems - 1);
                        else if (std::strcmp(name, "paused") == 0) r.boolean(ui.paused);
                        else if (std::strcmp(name, "heldParam") == 0) r.integer(ui.heldParam, -1, MaxParams - 1);
                        else if (std::strcmp(name, "patternPage") == 0) r.boolean(ui.patternPage);
                        else if (std::strcmp(name, "latchHeld") == 0) r.boolean(ui.latchHeld);
                        else if (std::strcmp(name, "genPage") == 0) r.boolean(ui.genPage);
                        else if (std::strcmp(name, "genField") == 0) r.integer(ui.genField, 0, GenFieldCount - 1);
                        else if (std::strcmp(name, "tempoHeld") == 0) r.boolean(ui.tempoHeld);
                        else if (std::strcmp(name, "stripField") == 0) r.integer(ui.stripField, 0, StripFieldCount - 1);
                        else if (std::strcmp(name, "stepField") == 0) r.integer(ui.stepField, 0, StepFieldCount - 1);
                        else if (std::strcmp(name, "chainDraft") == 0) { ui.chainBuild = readChain(r, ui.chainDraft); }
                        else if (std::strcmp(name, "chainNext") == 0) {
                            StepPattern next;
                            if (readChain(r, next) && patternIsChain(next)) {
                                ui.chainLength = next.time[0] & 0x1f;
                                ui.chainSmooth = next.pitch[0] & ChainSmoothBit;
                                ui.chainBipolar = next.pitch[0] & ChainBipolarBit;
                            }
                        }
                        else if (std::strcmp(name, "channelParams") == 0) {
                            if (!r.beginArray()) return false;
                            int k = 0;
                            bool fa = true;
                            while (r.item(fa)) {
                                if (k >= NumChannels) return r.fail("too many channelParams");
                                if (!r.integer(ui.channelParams[k], 0, MaxParams - 1)) return false;
                                ++k;
                            }
                        }
                        else r.skip();
                                    }
                }
            } else if (std::strcmp(name, "channels") == 0) {
                if (r.beginArray()) {
                    int i = 0;
                    while (r.item(f1)) {
                        if (i >= NumChannels) { r.fail("more than 8 channels"); break; }
                        if (!readChannel(r, i, snap.channels[i], snap.history[i], pendingMods)) break;
                        ++i;
                                    }
                }
            } else {
                r.skip();
            }
            }
    }
    if (r.ok()) {
        r.ws();
        if (*r.p) r.fail("text after the end of the snapshot");
    }
    for (int c = 0; c < NumChannels && r.ok(); ++c) {
        for (int k = 0; k < MaxParams; ++k) {
            uint8_t id;
            if (!parseSourceTag(pendingMods.tag[c][k], snap.channels, id)) { r.fail("unknown mod source tag"); break; }
            snap.channels[c].mod[k].source = id;
            if (id == SourceNone) snap.channels[c].mod[k].amount = 0;
        }
        uint8_t id;
        if (!r.ok()) break;
        if (!parseSourceTag(pendingMods.velocityTag[c], snap.channels, id)) { r.fail("unknown velocity source tag"); break; }
        snap.channels[c].midiVelocityMod.source = id;
        if (id == SourceNone) snap.channels[c].midiVelocityMod.amount = 0;
    }
    if (r.ok() && version < 0) r.fail("missing \"version\"");
    if (r.ok() && snap.clock.period < 0.f) r.fail("clock period must be >= 0");
    if (r.ok() && snap.clock.period > 0.f && (snap.clock.sinceLast < 0.f || snap.clock.sinceLast >= snap.clock.period)) {
        r.fail("clock sinceLast must be in [0, period)");
    }
    if (!r.ok()) {
        if (error) *error = r.error;
        if (errorOffset) *errorOffset = r.errorOffset;
        return false;
    }
    return true;
}

} // namespace modlab
