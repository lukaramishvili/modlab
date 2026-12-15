#pragma once

// What a channel did this tick, as MidiOut sees it. Kept apart from both
// Engines.h and MidiOut.h so neither depends on the other.

#include "Engines.h"
#include "MidiOut.h"
#include "MidiPage.h"

namespace modlab {

// sources: every source's value now, for a velocity source (MidiPage.h
// noteVelocity); nullptr = VEL as set.
inline MidiSource midiSourceOf(const Channel &ch, const ModSources *sources = nullptr) {
    MidiSource src;
    src.engine = uint8_t(ch.type);
    // the channel's MIDI page: NOTE only where the engine plays notes
    if (ch.type == EngineType::Off || ch.midiMode == MidiMode::Off) src.mode = MidiSource::None;
    else if (ch.midiMode == MidiMode::Note && (ch.desc().flags & MidiNotes)) src.mode = MidiSource::Notes;
    else src.mode = MidiSource::Cc;
    src.channel = int8_t(ch.midiChannel & 0x0f);
    src.cc = ch.midiCc;
    src.velocity = uint8_t(noteVelocity(ch, sources));
    // notes take the engine's pitch (a glide must not bend a new note); CCs follow the glided output
    src.cv = src.mode == MidiSource::Notes ? ch.rawCv : ch.cv;
    src.stepped = ch.stepped;
    src.fired = ch.fired;
    return src;
}

} // namespace modlab
