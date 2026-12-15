#pragma once

// The cross-modulation pickers' tiles: which tiles a picker shows, in order.
// Pure, shared by the screen (drawing) and the UI task (what a click does).
// Plan: doc/modlab/features/cross-modulation.md §5-§7.
//
//   PickSourceChannels  SHIFT + Fx: NONE, CH1..CH8 (live mini-scopes), CV IN 1..4
//   PickSources         a channel's sources: CV, GATE, its taps, its parameters
//   PickDestination     SHIFT + T3: a channel's parameters, to send the selected channel's CV to

#include "Modulation.h"

namespace modlab {

enum Picker { PickNone, PickSourceChannels, PickSources, PickDestination };

struct PickerItem {
    enum Kind : uint8_t { None, Channel, Source, Param };
    Kind kind;
    uint8_t index;      // Channel: the channel; Param: the parameter
    uint8_t source;     // Source: the source id
};

static constexpr int MaxPickerItems = 2 + MaxTaps + MaxParams;          // the longest list (a channel's sources)
static_assert(MaxPickerItems >= 1 + NumChannels + NumCvInputs, "room for every list");

// Parameters that can be modulated (OFF's "-" can't).
inline bool paramModulatable(const ParamInfo &info) { return info.max > info.min; }

// Fills items; returns how many. channel: PickSources' source channel, or
// PickDestination's destination channel.
inline int pickerItems(int picker, int channel, const Channel *channels, PickerItem *items) {
    int n = 0;
    auto add = [&] (PickerItem::Kind kind, int index, uint8_t source) {
        items[n].kind = kind;
        items[n].index = uint8_t(index);
        items[n].source = source;
        ++n;
    };
    channel = clampi(channel, 0, NumChannels - 1);
    const Channel &ch = channels[channel];
    switch (picker) {
    case PickSourceChannels:
        add(PickerItem::None, 0, SourceNone);
        for (int c = 0; c < NumChannels; ++c) add(PickerItem::Channel, c, SourceNone);
        for (int i = 0; i < NumCvInputs; ++i) add(PickerItem::Source, i, cvInSource(i));
        break;
    case PickSources:
        add(PickerItem::Source, 0, channelSource(channel, SrcCv));
        add(PickerItem::Source, 0, channelSource(channel, SrcGate));
        for (int t = 0; t < ch.desc().tapCount; ++t) add(PickerItem::Source, 0, channelSource(channel, SrcTap0 + t));
        for (int p = 0; p < ch.paramCount(); ++p) {
            if (paramModulatable(ch.paramInfo(p))) add(PickerItem::Source, 0, channelSource(channel, SrcParam0 + p));
        }
        break;
    case PickDestination:
        for (int p = 0; p < ch.paramCount(); ++p) {
            if (paramModulatable(ch.paramInfo(p))) add(PickerItem::Param, p, SourceNone);
        }
        break;
    default:
        break;
    }
    return n;
}

// The first tile to show so that `hover` is visible (5 whole tiles fit).
static constexpr int PickerVisible = 5;
inline int pickerFirst(int hover, int first, int count) {
    if (hover < first) first = hover;
    if (hover > first + PickerVisible - 1) first = hover - (PickerVisible - 1);
    return clampi(first, 0, count > PickerVisible ? count - PickerVisible : 0);
}

} // namespace modlab
