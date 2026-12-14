// Bliss Engine — instrumentation v1: toggleable scoped CPU zones.
//
// Design contract (docs/instrumentation-plan.md):
//   * ZERO cost when compiled out (BLISS_NO_PROFILE), near-zero when disabled
//     at runtime (one branch per zone entry).
//   * Observation only — the profiler must NEVER affect sim state. Timing
//     values never cross into sim logic; determinism is untouchable.
//   * Zones are COARSE (system-level: sim_tick, bus_drain, draw_build) —
//     never per-entity. Overhead is two clock reads per zone.
//
// Usage:
//   void MySystem::update() {
//       BLISS_PROF_SCOPE("my_system.update");
//       ...
//   }
// Toggle at runtime: Profiler::instance().enabled = true/false (exported to
// JS as bliss_set_profiling). Per-frame results flip in Engine::end_frame().
#pragma once

#include "bliss.h"

namespace bliss {

double prof_now_ms();   // monotonic; emscripten_get_now() in WASM builds

struct ProfZoneStat {
    const char* name;
    u32 calls;          // calls last frame
    double total_ms;    // inclusive time last frame
};

// One recorded frame in the capture ring. Averages hide spikes; a stutter is
// ONE frame in sixty, and it is invisible in an EMA. The ring keeps the last
// CAPTURE_FRAMES frames individually so "it hitched just now" can be read
// back after the fact instead of reproduced on demand.
struct ProfFrame {
    u64 frame;          // engine frame number
    u64 tick;           // sim tick at end of frame
    float dt_ms;        // wall dt handed to begin_frame (vsync cadence)
    float cost_ms;      // engine work this frame (not the EMA — this frame)
    // Timeline origin. A double, not a float: this is a clock reading, not a
    // duration, and emscripten_get_now() is already in the millions of ms
    // after an hour — where float steps in quarter-milliseconds.
    double start_ms;
};

class Profiler {
public:
    static constexpr u32 MAX_ZONES = 64 + 2 * BLISS_MAX_COMPONENT_TYPES;    // engine zones plus one per component type
    // 240 frames ≈ 4 s at 60 Hz — long enough to hold a stutter and its
    // run-up. Cost is fixed and static: 240 × 64 × 6 B ≈ 92 KB of zone data.
    static constexpr u32 CAPTURE_FRAMES = 240;

    static Profiler& instance();

    bool enabled = false;

    // Called once per zone via function-local static; boot-order deterministic
    // per build, and irrelevant to sim state either way.
    u32 register_zone(const char* name);

    void zone_add(u32 id, double ms) {
        if (id < zone_count_) { acc_[id].calls++; acc_[id].total_ms += ms; }
    }

    // Engine::end_frame(): publish this frame's accumulation, clear for next.
    // The header carries this frame's identity and cost so the ring records a
    // complete frame, not just its zones.
    void frame_flip(const ProfFrame& header = {});

    // Copy last completed frame's non-empty zones; returns count written.
    u32 snapshot(ProfZoneStat* out, u32 max) const;

    // ---- capture ring -------------------------------------------------------
    // Recording rides on `enabled`: one profiled frame costs a ~400-byte
    // store, so there is no third switch to forget. Reads are by age —
    // age 0 is the most recently completed frame.
    u32 zone_count() const { return zone_count_; }
    const char* zone_name(u32 i) const { return i < zone_count_ ? names_[i] : ""; }
    u32 captured_frames() const {
        return ring_total_ < CAPTURE_FRAMES ? u32(ring_total_) : CAPTURE_FRAMES;
    }
    u64 captured_total() const { return ring_total_; }   // lifetime, for gap detection
    void capture_clear() { ring_total_ = 0; ring_head_ = 0; }

    // Frame `age` back from the newest. Returns false when age is out of
    // range. `calls_out`/`ms_out` must hold zone_count() entries.
    bool capture_frame(u32 age, ProfFrame& out, u16* calls_out, float* ms_out) const;

private:
    struct Acc { u32 calls; double total_ms; };
    const char* names_[MAX_ZONES] = {};
    Acc acc_[MAX_ZONES] = {};
    Acc last_[MAX_ZONES] = {};
    u32 zone_count_ = 0;

    // Ring of completed frames. Zone slices are stored parallel to the ring
    // so a frame record is one contiguous write per array.
    ProfFrame ring_[CAPTURE_FRAMES] = {};
    u16 ring_calls_[CAPTURE_FRAMES][MAX_ZONES] = {};
    float ring_ms_[CAPTURE_FRAMES][MAX_ZONES] = {};
    u64 ring_total_ = 0;     // frames ever recorded (ring wraps below this)
    u32 ring_head_ = 0;      // next slot to write
};

#ifndef BLISS_NO_PROFILE

struct ProfScope {
    // t0 IS INITIALISED even though the constructor only writes it when the
    // profiler is on. GCC cannot see that `on` gates both the write and the
    // read, so every BLISS_PROF_SCOPE in a translation unit it decides to
    // inline aggressively produced a -Wmaybe-uninitialized. That made the
    // warning count a function of the optimiser's mood rather than of the
    // code: three of these sat in the baseline, and moving unrelated lines
    // around in shell/main.cpp — nowhere near a profiler scope — was enough to
    // make a fourth appear. A warning that arrives and leaves on its own is
    // one nobody can be asked to keep at zero. The store is dead on the
    // profiler-off path and the compiler removes it there.
    u32 id; double t0 = 0; bool on;
    explicit ProfScope(u32 zone_id) : id(zone_id) {
        on = Profiler::instance().enabled;
        if (on) t0 = prof_now_ms();
    }
    ~ProfScope() {
        if (on) Profiler::instance().zone_add(id, prof_now_ms() - t0);
    }
};

#define BLISS_PROF_CONCAT2(a, b) a##b
#define BLISS_PROF_CONCAT(a, b) BLISS_PROF_CONCAT2(a, b)
#define BLISS_PROF_SCOPE(name_literal) \
    static const bliss::u32 BLISS_PROF_CONCAT(_prof_zone_, __LINE__) = \
        bliss::Profiler::instance().register_zone(name_literal); \
    bliss::ProfScope BLISS_PROF_CONCAT(_prof_scope_, __LINE__)( \
        BLISS_PROF_CONCAT(_prof_zone_, __LINE__))

#else
#define BLISS_PROF_SCOPE(name_literal) ((void)0)
#endif

} // namespace bliss
