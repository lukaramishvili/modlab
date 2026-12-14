#pragma once

// What a channel did this tick, as MidiOut sees it. Kept apart from both
// Engines.h and MidiOut.h so neither depends on the other.

#include "Engines.h"
#include "MidiOut.h"

namespace modlab {

inline MidiSource midiSourceOf(const Channel &ch) {
    MidiSource src;
    src.engine = uint8_t(ch.type);
    if (ch.type == EngineType::Off) src.mode = MidiSource::None;
    else if (ch.desc().flags & MidiNotes) src.mode = MidiSource::Notes;
    else src.mode = MidiSource::Cc;
    // notes take the engine's pitch (a glide must not bend a new note); CCs follow the glided output
    src.cv = src.mode == MidiSource::Notes ? ch.rawCv : ch.cv;
    src.stepped = ch.stepped;
    src.fired = ch.fired;
    return src;
}

} // namespace modlab
