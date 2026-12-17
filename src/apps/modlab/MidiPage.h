#pragma once

// The MIDI page of a channel (PAGE button): what the channel sends on MIDI
// OUT. Pure logic, like Engines.h: the settings as F1..F4 fields, their
// editing and formatting, note names and the standard MIDI CC names.
//
//   F1 MODE   OFF / NOTE / CC   (any mode; NOTE is TURING's natural one)
//   F2 CHAN   MIDI channel 1..16
//   F3 CC     controller 0..119, shown with its standard name (CC mode)
//   F4 VEL    note velocity 1..127 (NOTE mode). SHIFT + F4 chooses a source
//             for it (the cross-modulation picker), hold F4 + turn its amount:
//             each note takes the source's value as it plays (noteVelocity).
//   F5 THRESH NOTE mode: a note sounds while the CV is above -5.0..+5.0 V, or
//             GATE: the mode's own gate plays them (TURING, LFO; their default)

#include "Engines.h"
#include "Modulation.h"

#include <cstdio>

namespace modlab {

enum MidiField { MfMode, MfChannel, MfCc, MfVelocity, MfThreshold, MidiFieldCount };

static const ParamInfo midiFields[MidiFieldCount] = {
    { "MODE", 0, int(MidiMode::Last) - 1, int(MidiMode::Cc) },
    { "CHAN", 1, 16, 1 },
    { "CC",   0, 119, 1 },
    { "VEL",  1, 127, 100 },
    { "THRESH", MidiThresholdGate, MidiThresholdMax, 0 },
};

inline bool midiCanNote(const Channel &ch) { return ch.type != EngineType::Off; }

// THRESH's lowest setting: GATE for engines with their own note gates.
inline int midiThresholdMin(const Channel &ch) {
    return (ch.desc().flags & NoteGates) ? MidiThresholdGate : MidiThresholdMin;
}

// The velocity's slot in Command::SetModSource (after the parameters).
static constexpr int MidiVelocitySlot = MaxParams;

// A new velocity source starts at +100 %: the velocity follows the source
// alone over 1..127 (VEL no longer matters). Below 100 % it blends with VEL,
// exactly like a parameter's amount (Modulation.h modulate()).
static constexpr int DefaultVelocityModAmount = 100;

// The velocity of a note played now. sources = every source's value now;
// nullptr (or no source) = VEL.
inline int noteVelocity(const Channel &ch, const ModSources *sources) {
    const ModSlot &slot = ch.midiVelocityMod;
    float v;
    bool bipolar;
    if (sources && slot.source != SourceNone && slot.amount != 0 && sourceValue(slot.source, *sources, v, bipolar)) {
        return modulate(ch.midiVelocity, midiFields[MfVelocity], v, bipolar, slot.amount);
    }
    return ch.midiVelocity;
}

inline const char *midiModeName(MidiMode m) {
    switch (m) {
    case MidiMode::Off:  return "OFF";
    case MidiMode::Note: return "NOTE";
    case MidiMode::Cc:   return "CC";
    default:             return "?";
    }
}

// Whether a field means anything in the channel's current mode.
inline bool midiFieldActive(const Channel &ch, int field) {
    if (field == MfMode) return true;
    if (ch.midiMode == MidiMode::Off) return false;
    if (field == MfCc) return ch.midiMode == MidiMode::Cc;
    if (field == MfVelocity || field == MfThreshold) return ch.midiMode == MidiMode::Note;
    return true;
}

// One encoder step on a field. MODE steps through the modes the engine
// allows (OFF, NOTE, CC, or OFF, CC) and stops at the ends, like a parameter.
inline void editMidiField(Channel &ch, int field, int delta) {
    switch (field) {
    case MfMode: {
        MidiMode modes[3];
        int n = 0, cur = 0;
        modes[n++] = MidiMode::Off;
        if (midiCanNote(ch)) modes[n++] = MidiMode::Note;
        modes[n++] = MidiMode::Cc;
        for (int i = 0; i < n; ++i) if (modes[i] == ch.midiMode) cur = i;
        ch.midiMode = modes[clampi(cur + delta, 0, n - 1)];
        break;
    }
    case MfChannel:
        ch.midiChannel = uint8_t(clampi(ch.midiChannel + delta, 0, 15));
        break;
    case MfCc:
        ch.midiCc = uint8_t(clampi(ch.midiCc + delta, midiFields[MfCc].min, midiFields[MfCc].max));
        break;
    case MfVelocity:
        ch.midiVelocity = uint8_t(clampi(ch.midiVelocity + delta, midiFields[MfVelocity].min, midiFields[MfVelocity].max));
        break;
    case MfThreshold:
        ch.midiThreshold = clampi(ch.midiThreshold + delta, midiThresholdMin(ch), MidiThresholdMax);
        break;
    }
}

inline void formatMidiField(const Channel &ch, int field, char *buf, int len) {
    if (!midiFieldActive(ch, field)) { stbsp_snprintf(buf, len, "-"); return; }
    switch (field) {
    case MfMode:     stbsp_snprintf(buf, len, "%s", midiModeName(ch.midiMode)); break;
    case MfChannel:  stbsp_snprintf(buf, len, "%d", ch.midiChannel + 1); break;
    case MfCc:       stbsp_snprintf(buf, len, "%d", ch.midiCc); break;
    case MfVelocity: stbsp_snprintf(buf, len, "%d", ch.midiVelocity); break;
    case MfThreshold:
        if (ch.midiThreshold <= MidiThresholdGate) stbsp_snprintf(buf, len, "GATE");
        else stbsp_snprintf(buf, len, "%+.1fV", ch.midiThreshold * 0.1);
        break;
    default:         stbsp_snprintf(buf, len, "?"); break;
    }
}

// MIDI note number as a name, 60 = C4 (as voltsToNote: 0 V = C4).
inline void midiNoteName(int note, char *buf, int len) {
    static const char *const names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    if (note < 0 || note > 127) { stbsp_snprintf(buf, len, "-"); return; }
    stbsp_snprintf(buf, len, "%s%d", names[note % 12], note / 12 - 1);
}

// The standard name of a controller number (MIDI 1.0 control change
// assignments), "UNDEFINED" for numbers without one. 32..63 are the LSBs of
// 0..31. 120..127 are channel mode messages, never sent continuously.
inline void midiCcName(int cc, char *buf, int len) {
    const char *name = nullptr;
    switch (cc) {
    case 0:   name = "BANK SELECT"; break;
    case 1:   name = "MOD WHEEL"; break;
    case 2:   name = "BREATH"; break;
    case 4:   name = "FOOT PEDAL"; break;
    case 5:   name = "PORTAMENTO TIME"; break;
    case 6:   name = "DATA ENTRY"; break;
    case 7:   name = "VOLUME"; break;
    case 8:   name = "BALANCE"; break;
    case 10:  name = "PAN"; break;
    case 11:  name = "EXPRESSION"; break;
    case 12:  name = "EFFECT CONTROL 1"; break;
    case 13:  name = "EFFECT CONTROL 2"; break;
    case 16: case 17: case 18: case 19:
        stbsp_snprintf(buf, len, "GENERAL PURPOSE %d", cc - 15);
        return;
    case 64:  name = "SUSTAIN PEDAL"; break;
    case 65:  name = "PORTAMENTO ON/OFF"; break;
    case 66:  name = "SOSTENUTO"; break;
    case 67:  name = "SOFT PEDAL"; break;
    case 68:  name = "LEGATO FOOTSWITCH"; break;
    case 69:  name = "HOLD 2"; break;
    case 70:  name = "SOUND VARIATION"; break;
    case 71:  name = "RESONANCE (TIMBRE)"; break;
    case 72:  name = "RELEASE TIME"; break;
    case 73:  name = "ATTACK TIME"; break;
    case 74:  name = "CUTOFF (BRIGHTNESS)"; break;
    case 75:  name = "DECAY TIME"; break;
    case 76:  name = "VIBRATO RATE"; break;
    case 77:  name = "VIBRATO DEPTH"; break;
    case 78:  name = "VIBRATO DELAY"; break;
    case 79:  name = "SOUND CONTROLLER 10"; break;
    case 80: case 81: case 82: case 83:
        stbsp_snprintf(buf, len, "GENERAL PURPOSE %d", cc - 75);
        return;
    case 84:  name = "PORTAMENTO CONTROL"; break;
    case 88:  name = "HIGH RES VELOCITY"; break;
    case 91:  name = "REVERB SEND"; break;
    case 92:  name = "TREMOLO DEPTH"; break;
    case 93:  name = "CHORUS SEND"; break;
    case 94:  name = "DETUNE (CELESTE)"; break;
    case 95:  name = "PHASER DEPTH"; break;
    case 96:  name = "DATA INCREMENT"; break;
    case 97:  name = "DATA DECREMENT"; break;
    case 98:  name = "NRPN LSB"; break;
    case 99:  name = "NRPN MSB"; break;
    case 100: name = "RPN LSB"; break;
    case 101: name = "RPN MSB"; break;
    case 120: name = "ALL SOUND OFF"; break;
    case 121: name = "RESET CONTROLLERS"; break;
    case 122: name = "LOCAL CONTROL"; break;
    case 123: name = "ALL NOTES OFF"; break;
    case 124: name = "OMNI OFF"; break;
    case 125: name = "OMNI ON"; break;
    case 126: name = "MONO ON"; break;
    case 127: name = "POLY ON"; break;
    default:
        if (cc >= 32 && cc <= 63) {
            stbsp_snprintf(buf, len, "LSB OF CC %d", cc - 32);
            return;
        }
        name = "UNDEFINED";
        break;
    }
    stbsp_snprintf(buf, len, "%s", name);
}

} // namespace modlab
