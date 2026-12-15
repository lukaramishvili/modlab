#pragma once

// What a channel did this tick, as MidiOut sees it. Kept apart from both
// Engines.h and MidiOut.h so neither depends on the other.

#include "Engines.h"
#include "MidiOut.h"
#include "MidiPage.h"

namespace modlab {

// sources: every source's value now, for a velocity source (MidiPage.h
// noteVelocity); nullptr = VEL as set.
// next: the channel after, already ticked this tick: a 303 VEL linked to this
// channel sets its notes' velocity (0..5 V -> 1..127). Without one, a note on
// the accent line plays at 127.
inline MidiSource midiSourceOf(const Channel &ch, const ModSources *sources = nullptr, const Channel *next = nullptr) {
    MidiSource src;
    src.engine = uint8_t(ch.type);
    // the channel's MIDI page
    if (ch.type == EngineType::Off || ch.midiMode == MidiMode::Off) src.mode = MidiSource::None;
    else if (ch.midiMode == MidiMode::Note) src.mode = MidiSource::Notes;
    else src.mode = MidiSource::Cc;
    src.channel = int8_t(ch.midiChannel & 0x0f);
    src.cc = ch.midiCc;
    src.velocity = uint8_t(noteVelocity(ch, sources));
    if (next && next->linkedTo(&ch)) {
        src.velocity = uint8_t(midiClamp(int(std::lround(next->rawCv / 5.f * 127.f)), 1, 127));
    } else if ((ch.events & EvAccent) && ch.midiVelocityMod.source == SourceNone) {
        src.velocity = 127;
    }
    src.legato = ch.events & EvLegato;
    // notes take the engine's pitch (a glide must not bend a new note); CCs follow the glided output
    src.cv = src.mode == MidiSource::Notes ? ch.notePitch : ch.cv;
    // notes start and end as Channel::updateNotes says (THRESH or the engine's
    // gate; a 303's notes also end as its gate falls)
    src.stepped = ch.noteStart || ch.noteEnd;
    src.fired = ch.noteStart;
    return src;
}

} // namespace modlab
