#include "prof.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#include <chrono>
#endif

namespace bliss {

double prof_now_ms() {
#ifdef __EMSCRIPTEN__
    return emscripten_get_now();
#else
    using clock = std::chrono::steady_clock;
    return std::chrono::duration<double, std::milli>(
        clock::now().time_since_epoch()).count();
#endif
}

Profiler& Profiler::instance() {
    static Profiler p;
    return p;
}

u32 Profiler::register_zone(const char* name) {
    BLISS_ASSERT(zone_count_ < MAX_ZONES);
    if (zone_count_ >= MAX_ZONES) return MAX_ZONES;   // overflow: zone ignored
    names_[zone_count_] = name;
    return zone_count_++;
}

void Profiler::frame_flip(const ProfFrame& header) {
    for (u32 i = 0; i < zone_count_; ++i) {
        last_[i] = acc_[i];
        acc_[i] = {};
    }
    if (!enabled) return;
    // Record the completed frame. Deliberately AFTER the flip and outside any
    // zone: the ring is observation, and observation never times itself.
    ProfFrame& slot = ring_[ring_head_];
    slot = header;
    u16* calls = ring_calls_[ring_head_];
    float* ms = ring_ms_[ring_head_];
    for (u32 i = 0; i < zone_count_; ++i) {
        calls[i] = last_[i].calls > 0xFFFFu ? u16(0xFFFFu) : u16(last_[i].calls);
        ms[i] = float(last_[i].total_ms);
    }
    for (u32 i = zone_count_; i < MAX_ZONES; ++i) { calls[i] = 0; ms[i] = 0.f; }
    ring_head_ = (ring_head_ + 1) % CAPTURE_FRAMES;
    ++ring_total_;
}

bool Profiler::capture_frame(u32 age, ProfFrame& out, u16* calls_out,
                             float* ms_out) const {
    if (age >= captured_frames()) return false;
    // head points at the NEXT slot to write, so age 0 sits one behind it.
    u32 slot = (ring_head_ + CAPTURE_FRAMES - 1 - age) % CAPTURE_FRAMES;
    out = ring_[slot];
    for (u32 i = 0; i < zone_count_; ++i) {
        if (calls_out) calls_out[i] = ring_calls_[slot][i];
        if (ms_out) ms_out[i] = ring_ms_[slot][i];
    }
    return true;
}

u32 Profiler::snapshot(ProfZoneStat* out, u32 max) const {
    u32 n = 0;
    for (u32 i = 0; i < zone_count_ && n < max; ++i) {
        if (last_[i].calls == 0) continue;
        out[n++] = { names_[i], last_[i].calls, last_[i].total_ms };
    }
    return n;
}

} // namespace bliss
