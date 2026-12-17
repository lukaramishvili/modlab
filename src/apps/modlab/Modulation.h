#pragma once

// Cross-modulation: any parameter driven by a source (another channel's
// output, gate, an engine tap, a parameter, or a CV input). Pure logic, like
// Engines.h. Plan and UI: doc/modlab/features/cross-modulation.md.
//
// Each parameter has one ModSlot { source, amount } (Channel::mod). Every
// tick the engine task collects all source values from the previous tick
// (ModSources, so tick order doesn't matter and feedback loops are safe) and
// computes the parameters each channel runs with (modulatedParams). The base
// values in Channel::params are never changed.

#include "Engines.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace modlab {

// ---------------------------------------------------------------------------
// Source ids (one byte, ModSlot::source)
//
//   0                      none
//   1..4                   CV IN 1..4                          tag "I1".."I4"
//   16 + ch * 16 + kind    channel ch (0..7):
//                          kind 0 CV out (after GLIDE)         tag "1C"
//                          kind 1 GATE                         tag "1G"
//                          kind 2..5 the engine's taps         tag "1" + TapInfo::tag ("1P")
//                          kind 6..15 parameter 0..9 (a link)  tag "1.1".."1.10" (page 1 F1..F5, page 2 F1..F5)
// ---------------------------------------------------------------------------

enum SourceKind { SrcCv = 0, SrcGate = 1, SrcTap0 = 2, SrcParam0 = 6, SrcKindCount = 16 };
static_assert(SrcParam0 + MaxParams <= SrcKindCount, "every parameter can be a source");

static constexpr uint8_t SourceNone = 0;
static constexpr int SourceChannelBase = 16;

inline uint8_t cvInSource(int input) { return uint8_t(1 + input); }
inline uint8_t channelSource(int channel, int kind) { return uint8_t(SourceChannelBase + channel * 16 + kind); }
inline bool isCvInSource(uint8_t id) { return id >= 1 && id <= NumCvInputs; }
inline bool isChannelSource(uint8_t id) {
    return id >= SourceChannelBase && id < SourceChannelBase + NumChannels * 16 && (id - SourceChannelBase) % 16 < SrcKindCount;
}
inline int sourceChannel(uint8_t id) { return (id - SourceChannelBase) / 16; }
inline int sourceKind(uint8_t id) { return (id - SourceChannelBase) % 16; }

// The tag shown in a parameter's column ("1C", "2P", "1.3", "I2"); "" for none.
// channels: to name taps after the source channel's engine.
inline void sourceTag(uint8_t id, const Channel *channels, char *buf, int len) {
    if (isCvInSource(id)) { stbsp_snprintf(buf, len, "I%d", id); return; }
    if (!isChannelSource(id)) { stbsp_snprintf(buf, len, "%s", ""); return; }
    int ch = sourceChannel(id), kind = sourceKind(id);
    if (kind == SrcCv) stbsp_snprintf(buf, len, "%dC", ch + 1);
    else if (kind == SrcGate) stbsp_snprintf(buf, len, "%dG", ch + 1);
    else if (kind >= SrcParam0) stbsp_snprintf(buf, len, "%d.%d", ch + 1, kind - SrcParam0 + 1);
    else {
        const EngineDesc &d = channels[ch].desc();
        int tap = kind - SrcTap0;
        if (tap < d.tapCount) stbsp_snprintf(buf, len, "%d%c", ch + 1, d.taps[tap].tag);
        else stbsp_snprintf(buf, len, "%dT%d", ch + 1, tap + 1);
    }
}

// The reverse of sourceTag (for snapshot files). Returns false if unknown.
inline bool parseSourceTag(const char *tag, const Channel *channels, uint8_t &id) {
    if (!tag[0]) { id = SourceNone; return true; }
    if (tag[0] == 'I' && tag[1] >= '1' && tag[1] < '1' + NumCvInputs && !tag[2]) { id = cvInSource(tag[1] - '1'); return true; }
    if (tag[0] < '1' || tag[0] >= '1' + NumChannels) return false;
    int ch = tag[0] - '1';
    const char *rest = tag + 1;
    if (rest[0] == '.') {
        int n = std::atoi(rest + 1);
        if (n < 1 || n > channels[ch].paramCount()) return false;   // a parameter that channel has
        id = channelSource(ch, SrcParam0 + n - 1);
        return true;
    }
    if (!rest[0] || rest[1]) {
        if (rest[0] == 'T' && rest[1] >= '1' && rest[1] < '1' + MaxTaps && !rest[2]) { id = channelSource(ch, SrcTap0 + rest[1] - '1'); return true; }
        return false;
    }
    if (rest[0] == 'C') { id = channelSource(ch, SrcCv); return true; }
    if (rest[0] == 'G') { id = channelSource(ch, SrcGate); return true; }
    const EngineDesc &d = channels[ch].desc();
    for (int t = 0; t < d.tapCount; ++t) {
        if (d.taps[t].tag == rest[0]) { id = channelSource(ch, SrcTap0 + t); return true; }
    }
    return false;
}

// ---------------------------------------------------------------------------
// Source values
// ---------------------------------------------------------------------------

// Every source's value, collected once per tick from the previous tick.
struct ModSources {
    float cvIn[NumCvInputs];
    struct Ch {
        float cv;                   // volts
        float gate;                 // 0 or 1
        float taps[MaxTaps];
        float param[MaxParams];     // the params it ran with, 0..1 over their range
        uint8_t tapCount;
        bool tapBipolar[MaxTaps];
    } ch[NumChannels];
};

inline float paramUnit(const ParamInfo &info, int value) {
    return info.max > info.min ? float(value - info.min) / float(info.max - info.min) : 0.f;
}

inline void collectSources(const Channel *channels, const float *cvIn, ModSources &s) {
    for (int i = 0; i < NumCvInputs; ++i) s.cvIn[i] = cvIn ? cvIn[i] : 0.f;
    for (int c = 0; c < NumChannels; ++c) {
        const Channel &ch = channels[c];
        const EngineDesc &d = ch.desc();
        auto &o = s.ch[c];
        o.cv = ch.cv;
        o.gate = ch.gate ? 1.f : 0.f;
        o.tapCount = uint8_t(d.tapCount);
        for (int t = 0; t < MaxTaps; ++t) {
            o.taps[t] = ch.taps[t];
            o.tapBipolar[t] = t < d.tapCount && d.taps[t].bipolar;
        }
        for (int p = 0; p < MaxParams; ++p) o.param[p] = p < d.paramCount ? paramUnit(d.params[p], ch.lastParams[p]) : 0.f;
    }
}

// A source's value: v in -1..1 (bipolar) or 0..1. False if the source doesn't
// exist (none, or a tap the source channel's engine doesn't have).
inline bool sourceValue(uint8_t id, const ModSources &s, float &v, bool &bipolar) {
    if (isCvInSource(id)) {
        v = clampf(s.cvIn[id - 1] * 0.2f, -1.f, 1.f);
        bipolar = true;
        return true;
    }
    if (!isChannelSource(id)) return false;
    const auto &c = s.ch[sourceChannel(id)];
    int kind = sourceKind(id);
    if (kind == SrcCv) { v = clampf(c.cv * 0.2f, -1.f, 1.f); bipolar = true; return true; }
    if (kind == SrcGate) { v = c.gate; bipolar = false; return true; }
    if (kind >= SrcParam0) { v = c.param[kind - SrcParam0]; bipolar = false; return true; }
    int tap = kind - SrcTap0;
    if (tap >= c.tapCount) return false;
    v = c.taps[tap];
    bipolar = c.tapBipolar[tap];
    return true;
}

// ---------------------------------------------------------------------------
// The amount dial: two zones
// ---------------------------------------------------------------------------

// amount -100..+100 %. Centre = the base. Clockwise adds the source, counter-
// clockwise subtracts it: the inner half grows that from nothing to the full
// add/subtract (the source's full swing = half the parameter's range); the
// outer half blends from there to the source alone (inverted at the CCW end),
// so at +-100 % the base no longer matters.
inline int modulate(int base, const ParamInfo &info, float v, bool bipolar, int amount) {
    if (amount == 0 || info.max <= info.min) return base;
    float lo = float(info.min), hi = float(info.max);
    float half = (hi - lo) * 0.5f;
    float m = std::fabs(float(amount)) * 0.01f;
    float sign = amount > 0 ? 1.f : -1.f;
    float e;
    if (m <= 0.5f) {
        e = base + sign * (2.f * m) * v * half;
    } else {
        float v01 = bipolar ? (v + 1.f) * 0.5f : v;
        float offset = base + sign * v * half;
        float alone = sign > 0.f ? lo + v01 * (hi - lo) : hi - v01 * (hi - lo);
        e = offset + (2.f * m - 1.f) * (alone - offset);
    }
    return clampi(int(std::lround(e)), info.min, info.max);
}

// The params channel `ch` runs with this tick: MaxParams values.
inline void modulatedParams(const Channel &ch, const ModSources &s, int *out) {
    const EngineDesc &d = ch.desc();
    for (int i = 0; i < MaxParams; ++i) {
        out[i] = ch.params[i];
        if (i >= d.paramCount) continue;
        const ModSlot &slot = ch.mod[i];
        float v;
        bool bipolar;
        if (slot.source != SourceNone && slot.amount != 0 && sourceValue(slot.source, s, v, bipolar)) {
            out[i] = modulate(ch.params[i], d.params[i], v, bipolar, slot.amount);
        }
    }
}

inline bool hasModulation(const Channel &ch) {
    for (const auto &slot : ch.mod) if (slot.source != SourceNone) return true;
    return false;
}

// The amount a newly assigned source starts with: the full add zone.
static constexpr int DefaultModAmount = 50;

} // namespace modlab
