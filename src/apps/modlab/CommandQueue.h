#pragma once

// UI -> engine commands: changes the engine task must apply between ticks,
// because they touch more than one value (for example an engine type change
// rewrites the params and the engine state union). Single plain int stores,
// like a parameter edit, don't need this: they are atomic on Cortex-M4.
//
// Single producer (UI task), single consumer (engine task). No locks, no heap.

#include <atomic>
#include <cstdint>

namespace modlab {

struct Command {
    enum Kind : uint8_t {
        StepEngineType,     // value = +-1: next/previous engine type, clamped
        SetModSource,       // value = param << 8 | source id: a parameter's modulation source
                            // (Modulation.h); the amount starts at DefaultModAmount, or 0 for none
        ToggleStep,         // value = step 0..15: write its gate into the machine (SHIFT + tap S1..S16)
        TapStep,            // value = step 0..15: flip the gate you hear, as an edit on top (tap S1..S16)
        // patterns (engines with UsesPatterns, the PATT page)
        PatternSelect,      // value = slot | PatternNow: play that slot at the loop's end, or now
        PatternCancel,      // drop the queued switch
        PatternSetEdit,     // value = slot: the one the S buttons edit
        PatternCopy,        // value = slot: to the clipboard
        PatternPaste,       // value = slot: from the clipboard
        PatternInit,        // value = slot: empty it (all rests)
        PatternFill,        // value = slot: CHAIN: random fill; 303: GEN with its settings and a new seed (can be undone)
        PatternUndo,        // the channel's last fill, back as it was
        EditStep,           // value = op << 12 | step << 8 | uint8_t(arg): a step of the edit
                            // pattern (engines/Acid.h AcidEditOp)
        ToggleAccent,       // value = step 0..15, on a 303 VEL channel: the accent of the note
                            // there, in the playing pattern of the 303 it is linked to
        RootShow,           // value = +-1: show the edit pattern's next / previous root (NEXT / PREV)
        RootAdd,            // one more root at the end, shown (SHIFT + NEXT)
        RootRemove,         // the last root goes (SHIFT + PREV)
        RootMove,           // value = semitones: the shown root (2 and up), F1 + turn
        GenEdit,            // value = field << 8 | uint8_t(delta) (| GenKeep): a setting of GEN, and
                            // the edit pattern written anew
        GenRoll,            // value = 0 or GenKeep: the same with a new seed
        ChainApply,         // CHAIN: SharedState::chainDraft becomes the edit pattern
        ChainSingle,        // value = waveform: the channel loops just that one, its chain goes
    };
    static constexpr int PatternNow = 0x100;
    static constexpr int GenKeep = 0x1000;      // keep the pattern as it is now for PatternUndo
    Kind kind;
    uint8_t channel;
    int16_t value;
};

template<int Size>
class CommandQueue {
public:
    // UI side. Returns false if the queue is full (the command is dropped).
    bool push(const Command &command) {
        uint32_t head = _head.load(std::memory_order_relaxed);
        if (head - _tail.load(std::memory_order_acquire) >= uint32_t(Size)) return false;
        _items[head % Size] = command;
        _head.store(head + 1, std::memory_order_release);
        return true;
    }

    // Engine side.
    bool pop(Command &command) {
        uint32_t tail = _tail.load(std::memory_order_relaxed);
        if (tail == _head.load(std::memory_order_acquire)) return false;
        command = _items[tail % Size];
        _tail.store(tail + 1, std::memory_order_release);
        return true;
    }

private:
    Command _items[Size];
    std::atomic<uint32_t> _head{0};
    std::atomic<uint32_t> _tail{0};
};

} // namespace modlab
