// Bliss Engine — engine facade: owns the heaps and the two event buses,
// runs the frame lifecycle, and exports stats for the debug overlay.
#pragma once

#include "heap.h"
#include "../events/event_bus.h"
#include "../input/input.h"

namespace bliss {

struct EngineStats {
    HeapStats heaps[Heaps::HEAP_COUNT];
    usize arena_total;
    u64 frame_number;
    u64 sim_tick;
    u64 sim_events_published;
    u64 app_events_published;
    double last_frame_ms;       // wall dt between frames (vsync cadence)
    double frame_cost_ms;       // EMA of actual engine work per frame — the
                                // real perf number; 1000/this = uncapped fps
    double last_cost_ms;        // THIS frame's cost, unsmoothed — the EMA
                                // cannot show a spike, and a spike is the
                                // thing you are usually hunting
    u32 captured_frames;        // frames sitting in the profiler's ring
};

class Engine {
public:
    bool init(const HeapConfig& config);
    void shutdown();

    // Frame lifecycle. The loop guarantees drain-before-swap so frame-heap
    // event payloads are always live when delivered.
    //   begin_frame() → [game/systems publish + do work] → end_frame()
    void begin_frame(double dt_ms);
    void end_frame();

    // Fixed-rate sim tick, driven by the accumulator in begin_frame. The RATE
    // is a project setting (set_sim_hz), 10 Hz by default: a slow strategic game
    // is happy at 10, a character walking through doorways wants 30.
    // Game systems hook in via set_tick_hook (runs before the sim-bus drain).
    void sim_tick();
    using TickHook = void (*)(u64 tick);
    void set_tick_hook(TickHook h) { tick_hook_ = h; }

    // Lockstep gate: when set, tick T runs only if the gate approves it
    // (i.e. every peer's commands for T have arrived). A stalled tick clamps
    // the accumulator so the catch-up is smooth, not a burst.
    using TickGate = bool (*)(u64 next_tick);
    void set_tick_gate(TickGate g) { tick_gate_ = g; }

    // Rewind the fixed-tick clock to 0 (lockstep session start: all peers
    // load the same scene, then count ticks from the same origin).
    void reset_sim() { sim_tick_ = 0; sim_accumulator_ms_ = 0.0; }
    u64 current_tick() const { return sim_tick_; }
    u64 frame_number() const { return frame_number_; }

    // Restore the fixed-tick clock to a saved value (save-game resume: the
    // whole sim state — including the tick counter every timer and replay
    // is anchored to — must come back exactly as it was written).
    void set_sim_tick(u64 t) { sim_tick_ = t; sim_accumulator_ms_ = 0.0; }

    // Presentation interpolation factor: how far we are between the last two
    // sim ticks (0..1). Float consumers only — never feeds back into the sim.
    double interp_alpha() const { return sim_accumulator_ms_ / sim_dt_ms_; }

    // THE TICK RATE IS A PROJECT SETTING. project.json carries `sim_hz`; the
    // shells apply it here when a project opens or a built game boots. Clamped
    // to [1, 240]. Changing it mid-run does not touch the tick counter, only how
    // much wall time the next tick costs — so a loaded save keeps its tick
    // numbers and a scene keeps its object ids.
    void set_sim_hz(int hz) {
        if (hz < 1) hz = 1;
        if (hz > 240) hz = 240;
        sim_hz_ = hz;
        sim_dt_ms_ = 1000.0 / double(hz);
        if (sim_accumulator_ms_ > sim_dt_ms_) sim_accumulator_ms_ = 0.0;
    }
    int    sim_hz() const { return sim_hz_; }
    double sim_dt_ms() const { return sim_dt_ms_; }

    Heaps&       heaps()   { return heaps_; }
    EventBus&    sim_bus() { return sim_bus_; }
    EventBus&    app_bus() { return app_bus_; }
    InputSystem& input()   { return input_; }

    void get_stats(EngineStats& out) const;

    // The default (§4.1). Kept as a constant so code that reasons about the
    // DEFAULT rate has a name for it; live code reads sim_dt_ms().
    static constexpr int    SIM_HZ_DEFAULT = 10;
    static constexpr double SIM_DT_MS = 100.0;

private:
    int    sim_hz_ = SIM_HZ_DEFAULT;
    double sim_dt_ms_ = SIM_DT_MS;
    Heaps heaps_;
    EventBus sim_bus_, app_bus_;
    InputSystem input_;
    u64 frame_number_ = 0;
    u64 sim_tick_ = 0;
    double sim_accumulator_ms_ = 0.0;
    double last_frame_ms_ = 0.0;
    double frame_start_ms_ = 0.0;
    double frame_cost_ema_ms_ = 0.0;
    double last_frame_cost_ms_ = 0.0;
    TickHook tick_hook_ = nullptr;
    TickGate tick_gate_ = nullptr;
};

} // namespace bliss
