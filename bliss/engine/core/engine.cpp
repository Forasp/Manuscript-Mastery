#include "engine.h"
#include "prof.h"

namespace bliss {

bool Engine::init(const HeapConfig& config) {
    if (!heaps_.init(config)) return false;
    sim_bus_.init("sim", heaps_.persistent(), 256 * KB);
    app_bus_.init("app", heaps_.persistent(), 256 * KB);
    return true;
}

void Engine::shutdown() { heaps_.shutdown(); }

void Engine::begin_frame(double dt_ms) {
    frame_start_ms_ = prof_now_ms();
    ++frame_number_;
    last_frame_ms_ = dt_ms;
    // Raw input fed since last frame becomes this frame's action-event list.
    input_.swap_frame(frame_start_ms_);   // the clock the nav layer repeats on
    // Clamp: after a tab-hidden stall, don't spiral into a tick backlog.
    if (dt_ms > 250.0) dt_ms = 250.0;
    // …and never take time BACK. A shell computes dt as this frame's rAF timestamp
    // minus the last one it saw, and its first "last" is performance.now() taken when
    // the loop was set up. A browser hands the first callback the time its frame
    // BEGAN, which on a starved main thread is earlier than that by as long as the
    // thread was busy: measured -5 to -37 ms on every boot under load, and seconds
    // under more. Added here, that debt held the sim at tick 0 until wall time paid
    // it off. The game's first command (a new game's start) waited the whole
    // time, and the title came up with no tick run. A negative (or NaN) dt is no
    // time at all.
    if (!(dt_ms > 0.0)) dt_ms = 0.0;
    sim_accumulator_ms_ += dt_ms;
    while (sim_accumulator_ms_ >= sim_dt_ms_) {
        if (tick_gate_ && !tick_gate_(sim_tick_ + 1)) {
            // Lockstep stall: waiting on a peer. Cap the backlog to two
            // ticks so recovery is a gentle catch-up, not a burst.
            if (sim_accumulator_ms_ > 2 * sim_dt_ms_)
                sim_accumulator_ms_ = 2 * sim_dt_ms_;
            break;
        }
        sim_accumulator_ms_ -= sim_dt_ms_;
        sim_tick();
    }
}

void Engine::sim_tick() {
    BLISS_PROF_SCOPE("engine.sim_tick");
    ++sim_tick_;
    if (tick_hook_) tick_hook_(sim_tick_);   // game systems (deterministic)
    sim_bus_.drain();
}

void Engine::end_frame() {
    {
        BLISS_PROF_SCOPE("engine.app_bus_drain");
        app_bus_.drain();    // deliver UI/audio events…
    }
    heaps_.end_frame();      // …then swap the frame heap (drain-before-swap)

    // Frame cost: what the engine actually spent, independent of vsync.
    double cost = prof_now_ms() - frame_start_ms_;
    frame_cost_ema_ms_ = frame_cost_ema_ms_ == 0.0
        ? cost : frame_cost_ema_ms_ * 0.95 + cost * 0.05;
    last_frame_cost_ms_ = cost;
    // The EMA is the engine's speed; THIS frame's cost is what a stutter is
    // made of, so the ring gets the raw number.
    ProfFrame f;
    f.frame = frame_number_;
    f.tick = sim_tick_;
    f.dt_ms = float(last_frame_ms_);
    f.cost_ms = float(cost);
    f.start_ms = frame_start_ms_;
    Profiler::instance().frame_flip(f);
}

void Engine::get_stats(EngineStats& out) const {
    heaps_.get_stats(out.heaps);
    out.arena_total = heaps_.arena_total();
    out.frame_number = frame_number_;
    out.sim_tick = sim_tick_;
    out.sim_events_published = sim_bus_.published_total();
    out.app_events_published = app_bus_.published_total();
    out.last_frame_ms = last_frame_ms_;
    out.frame_cost_ms = frame_cost_ema_ms_;
    out.last_cost_ms = last_frame_cost_ms_;
    out.captured_frames = Profiler::instance().captured_frames();
}

} // namespace bliss
