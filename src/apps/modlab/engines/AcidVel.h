#pragma once

// 303 VEL: the velocity of the 303 channel before it (EngineDesc::linkPrev).
// A small model of the 303's accent sweep circuit, from the 303 channel's
// events, so consecutive accents build up as on the 303.
// Research and design: doc/modlab/features/303-plan.md §1.4, §4.
//
//   meg    the envelope: 1 on a new note (not a slid-into note, not a tie),
//          then decays (the 303's short accent decay)
//   accent path: meg while the accent line is high, else 0
//   cap    the sweep capacitor: charges towards the accent path through a
//          diode (tau_charge, set by SWEEP, like the 303's Resonance pot),
//          discharges with DECAY
//   sweep  (1 - SWEEP) x path + SWEEP x cap: a run of accents starts lower
//          and climbs, because cap is still charged from the accent before.
//          Scaled by 1 / (1 - SWEEP / 2), so a long run of accents reaches
//          ~full ACCENT at any SWEEP: the first of a run is about half
//
// CV out: MODE STEP (default) = the note's velocity, held for the note:
// NORM for plain notes, NORM x (1 + ACCENT x peak) for accented ones (a full
// accent is up to 2x NORM, the 303's "about twice as loud"). MODE ENV = the
// sweep itself, NORM x (1 + ACCENT x sweep): the voltage the 303 feeds its
// filter. Gate out = the accent line (on/off: the gate outputs have one level).
//
// Linked only while the channel before runs 303. Otherwise it outputs 0 V,
// gate low, and keeps its settings until that channel is a 303 again.

#include "../EngineCommon.h"

namespace modlab {

enum AcidVelParam { AvAccent, AvNorm, AvSweep, AvDecay, AvMode };
enum AcidVelMode { AcidVelStep, AcidVelEnv };

static const ParamInfo acidVelParams[NumParams] = {
    { "ACCENT", 0, 100, 60 },   // % : how much louder an accent is (100 % = up to 2x NORM)
    { "NORM",   0, 100, 50 },   // % of 5 V: plain notes
    { "SWEEP",  0, 100, 70 },   // % : how much an accent carries into the next (build-up)
    { "DECAY",  0, 2, 1 },      // FAST, NORM, SLOW: how fast the stored charge fades
    { "MODE",   0, 1, AcidVelStep },
};

static constexpr float AcidVelMegTau = 0.07f;          // envelope: ~200 ms to silence, the 303's accent decay
static const float acidVelDecayTau[3] = { 0.15f, 0.4f, 1.0f };
static constexpr float AcidVelFullScale = 5.f;         // volts at 100 % NORM

struct AcidVelState {
    float meg;          // envelope, 0..1
    float cap;          // sweep capacitor, 0..1
    float vel;          // STEP: the note's velocity, volts
    bool linked;        // the channel before is a 303 (last tick)
};

static const StateField acidVelStateFields[] = {
    { "meg",    StateField::Float, offsetof(AcidVelState, meg) },
    { "cap",    StateField::Float, offsetof(AcidVelState, cap) },
    { "vel",    StateField::Float, offsetof(AcidVelState, vel) },
    { "linked", StateField::Bool,  offsetof(AcidVelState, linked) },
};

enum AcidVelTap { AcidVelTapVel };
static const TapInfo acidVelTaps[] = {
    { "VEL", 'V', false },      // the CV out / 5 V
};

inline void acidVelInit(AcidVelState &, uint32_t) {}
inline void acidVelReset(AcidVelState &) {}     // a capacitor: RST doesn't empty it

inline float acidVelChargeTau(const int *p) { return 0.047f + 0.001f * clampi(p[AvSweep], 0, 100); }

// The model's per-tick factors for a time step dt (computed once, not per step).
struct AcidVelRates {
    float charge, discharge, meg;   // the share that moves in dt
    float mix, scale;               // sweep = scale x ((1 - mix) x path + mix x cap)
    AcidVelRates(float dt, const int *p) {
        charge = 1.f - std::exp(-dt / acidVelChargeTau(p));
        discharge = 1.f - std::exp(-dt / acidVelDecayTau[clampi(p[AvDecay], 0, 2)]);
        meg = std::exp(-dt / AcidVelMegTau);
        mix = clampi(p[AvSweep], 0, 100) * 0.01f;
        scale = 1.f / (1.f - 0.5f * mix);
    }
};

// One step of the circuit model.
inline void acidVelModel(float &meg, float &cap, bool accent, const AcidVelRates &r) {
    float path = accent ? meg : 0.f;
    if (path > cap) cap += (path - cap) * r.charge;
    else cap -= cap * r.discharge;
    meg *= r.meg;
}

// The sweep, 0..1 (1 = a fully built-up accent).
inline float acidVelSweep(float meg, float cap, bool accent, const AcidVelRates &r) {
    return clampf(r.scale * ((1.f - r.mix) * (accent ? meg : 0.f) + r.mix * cap), 0.f, 1.f);
}

inline float acidVelVolts(const int *p, float amount) {
    float norm = clampi(p[AvNorm], 0, 100) * 0.01f * AcidVelFullScale;
    return clampf(norm * (1.f + clampi(p[AvAccent], 0, 100) * 0.01f * amount), 0.f, AcidVelFullScale);
}

// The highest sweep over the coming step: a copy of the model run ahead.
inline float acidVelPeak(float meg, float cap, bool accent, float seconds, const int *p) {
    AcidVelRates r(0.001f, p);
    float peak = acidVelSweep(meg, cap, accent, r);
    int n = clampi(int(seconds * 1000.f), 1, 2000);
    for (int i = 0; i < n; ++i) {
        acidVelModel(meg, cap, accent, r);
        float v = acidVelSweep(meg, cap, accent, r);
        if (v > peak) peak = v;
    }
    return peak;
}

inline void acidVelTick(AcidVelState &s, const TickIn &in, TickOut &out) {
    const int *p = in.params;
    s.linked = in.link != nullptr;
    if (!s.linked) {
        out.cv = 0.f;
        out.gate = false;
        return;
    }
    uint8_t ev = in.link->events;
    bool accent = ev & EvAccent;
    if (ev & EvAttack) s.meg = 1.f;
    if ((ev & EvStep) && (ev & EvNote)) {
        // a note: its velocity, right at its start (before the 303's gate rises)
        s.vel = accent ? acidVelVolts(p, acidVelPeak(s.meg, s.cap, true, in.link->stepSeconds, p)) : acidVelVolts(p, 0.f);
    }
    AcidVelRates r(in.dt, p);
    acidVelModel(s.meg, s.cap, accent, r);
    out.cv = p[AvMode] == AcidVelEnv ? acidVelVolts(p, acidVelSweep(s.meg, s.cap, accent, r)) : s.vel;
    out.gate = accent;
    out.taps[AcidVelTapVel] = out.cv / AcidVelFullScale;
}

inline void acidVelFormat(int index, int v, char *buf, int len) {
    static const char *const decays[3] = { "FAST", "NORM", "SLOW" };
    switch (index) {
    case AvAccent:
    case AvNorm:
    case AvSweep: stbsp_snprintf(buf, len, "%d%%", v); return;
    case AvDecay: stbsp_snprintf(buf, len, "%s", decays[clampi(v, 0, 2)]); return;
    case AvMode:  stbsp_snprintf(buf, len, "%s", v == AcidVelEnv ? "ENV" : "STEP"); return;
    }
    stbsp_snprintf(buf, len, "-");
}

} // namespace modlab
