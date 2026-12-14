# Engine refactor: one descriptor per engine, data passed in

Status: **implemented** (steps 1–6 below), December 2026. Differences from
the plan: the table is `engineTable` with `engineDesc(type)`; descriptors point
at the engines' `ParamInfo` arrays; `init` takes a seed (`rng.next()`, drawn
by `Channel::setType`); the queue command is `StepEngineType` with a ±1 delta.
Step 7 (a first new engine) and the per-channel RNG are still open.

## 1. Goals

- **Add an engine in one place.** Today a new engine touches `EngineType`,
  `engineName()`, `paramInfo()`, `formatParam()`, the `tick()` switch and the
  `type == EngineType::Turing` checks in the UI (`ModLabCore.h`, step LEDs and step view).
- **Each engine owns only its own state.** `Channel` today carries every engine's
  fields (`phase`, `sampleHold`, `reg`, `step`, `divCounter`, `gateTimer`).
- **Engines read what they're given, not `Channel` fields.** Cross-modulation
  passes *effective* params that are never written back (§9 item 4), slew needs
  an input value, and the forecast needs "no randomness". All of these become
  inputs to one tick function.
- **No class hierarchy.** Plain structs and a table of functions. No heap, no
  virtuals, no `std::variant`. Same behaviour, bit for bit.

Non-goals: new engines, new UI, saving. Those come after, on top of this.

## 2. Shape of the code

```cpp
// --- what the engine is given each tick --------------------------------
struct TickIn {
    float dt;                     // seconds
    int clocks;                   // raw clock pulses since the last tick; each engine applies its own divider
    const int *params;            // NumParams effective values (base + modulation, clamped)
    const uint8_t *stepLevel;     // MaxSteps, 0..100 %
    float input;                  // a source value, for processors like slew (0 when unused)
    Rng *rng;                     // nullptr = forecast: random events don't happen
};

struct TickOut {
    float cv;                     // volts
    bool gate;
};

// --- each engine's own state ----------------------------------------------
struct LfoState    { float phase; float sampleHold; };
struct TuringState { uint16_t reg; int step; int divCounter; int gateTimer; float cv; };

union EngineState {               // all members trivially copyable
    LfoState lfo;
    TuringState turing;
};

// --- the descriptor: everything about one engine -----------------------------
enum EngineFlags : uint8_t { HasSteps = 1 << 0, UsesClock = 1 << 1, UsesInput = 1 << 2 };

struct EngineDesc {
    const char *name;                                  // "LFO"
    ParamInfo params[NumParams];                       // names <= 6 chars, min, max, def
    uint8_t flags;
    void (*init)(EngineState &, Rng &);                // fresh state for a new type
    void (*reset)(EngineState &);                      // RST IN
    void (*tick)(EngineState &, const TickIn &, TickOut &);
    void (*format)(int param, int value, char *buf, int len);
    int  (*currentStep)(const EngineState &);          // for step LEDs; -1 if none
    int  (*stepCount)(const int *params);              // loop length for step LEDs/view
};

extern const EngineDesc engines[int(EngineType::Last)]; // index = EngineType

// --- the channel: patch data + state + outputs ---------------------------
struct Channel {
    EngineType type;
    int params[NumParams];        // base values, edited by the UI, saved later
    uint8_t stepLevel[MaxSteps];  // stays here: UI and saving don't care about the engine
    EngineState state;            // engine-owned
    float cv; bool gate;          // last outputs
};
```

- Each engine lives in its own header (`engines/Lfo.h`, `engines/Turing.h`)
  with free functions and its `EngineDesc`. `Engines.h` gathers the table.
- The UI only asks the table: `engines[t].params[i].name`, `.format`, `flags & HasSteps`,
  `currentStep`, `stepCount`. No `type == X` anywhere outside the engine's own file.
- `forecast()` becomes: copy `state`, tick with `rng = nullptr`. The `predict`
  flag added for the scope goes away.

## 3. UI → engine changes: a command queue

Single `int` param edits stay direct stores (atomic on Cortex-M4). Anything
that changes the **union** goes through a queue, because the engine would
otherwise tick one engine's code over another engine's half-initialised state:

```cpp
struct Command { uint8_t kind; uint8_t channel; int16_t value; };   // SetType, ResetChannel, …
// single producer (UI task) / single consumer (engine task) ring, 16 entries,
// head/tail as volatile uint32_t; the engine drains it at the start of update()
```

`setType` then means: the engine task sets `type`, loads default params, calls
`init`, all inside one tick. Later, presets and cross-mod slot changes use the same queue.

## 4. Effective params (the hook for cross-modulation)

`EngineTask::update()` builds `int effective[NumParams]` per channel before
ticking it. For now it is a copy of `params` (identity). Cross-modulation later
adds `amount × source` (sources = previous tick's outputs) and clamps to
`ParamInfo` min/max, without touching `params[]`, so the UI keeps showing base values.

## 5. Steps (one commit each; every step builds stm32 + sim and passes tests)

1. **Golden test first.** Add a test that runs the default patch plus a
   Turing/LFO variety (every shape, scales, DIV, step levels, a reset) for 60 s
   at 1 ms with a fixed seed and a clock every 125 ms, and stores a checksum of
   every `cv`/`gate`. Commit it against the current code.
2. **Descriptors + state union + `TickIn`/`TickOut`.** Move LFO and Turing into
   `engines/`. Keep the RNG call order identical, so the golden checksum stays
   the same. Adapt the existing tests to the new API (same assertions).
3. **UI reads the table.** Replace `paramInfo`/`formatParam`/`engineName` and
   the `EngineType::Turing` checks with descriptor lookups and `HasSteps`.
4. **Command queue** for engine type changes and channel resets.
5. **Effective params** in `EngineTask` (identity for now).
6. **Docs:** ARCHITECTURE.md §4 (engines, concurrency) and §8 conventions
   ("a new engine = one header + one table row + tests"), CLAUDE.md.
7. **Proof:** the first new engine (envelope or slew) in a separate commit,
   touching only its own header, the table and the tests.

Verification for each step: engine tests incl. golden checksum, desktop
simulator run, firmware build (`UPDATE.DAT` size and `.bss` noted), and the
headless screenshot check of CH1/CH2.

## 6. Decisions to make

- **Per-channel RNG.** Today all channels share one `Rng`, so one channel's
  randomness depends on the others. Look-ahead slew wants per-channel,
  pre-rolled randomness ([lookahead-slew.md](lookahead-slew.md) §3).
  Recommendation: **not in this refactor** (it changes outputs and would break
  the golden test). Do it as its own commit right after, with a new golden checksum.
- **Step levels for other engines.** `stepLevel` stays in `Channel`; engines
  opt in with `HasSteps`. Fine for a step sequencer-lite later.
- **Engine-specific clock dividers.** DIV stays an engine param (only Turing uses
  the clock today). If most clocked engines end up with a divider, move it into
  `EngineTask` as a shared feature later.
- **More than 5 params.** Not needed yet. When it is, add pages
  (`params[NumPages][NumParams]`) rather than columns, per ARCHITECTURE.md §8.
