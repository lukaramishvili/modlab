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
        ToggleStep,         // value = step 0..15: turn it on / off (S1..S16)
    };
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
