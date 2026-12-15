// ---- A LEAP IS A SPEED, PROVED (bliss_smoke --leap) ------------------------------------------------------
// Included by shell/main.cpp before main(). At 30 and at 60 ticks a second, through world_render_pos: an object
// going a little under the leap speed is drawn blended between its last two ticks (right after a tick, still where
// it came from); one going a little over it is drawn where it landed. For an object that draws nothing (tracked)
// and for a sprite; and a tracked object nobody asks about keeps its place for the same 4 seconds at both rates.
static int leap_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "leap: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "leap: FAILED: %s\n", w.c_str()); return 1; };
    for (const int hz : { 30, 60 }) {
        const double dt = 1000.0 / hz;
        const std::string at = " at " + std::to_string(hz) + " Hz";
        scene_new("Leap");
        const i32 body = g_entities.create(EntityPool::ROOT), sprite = g_entities.create(EntityPool::ROOT);
        g_comps.attach(u32(T_SPRITE), sprite);
        scene_finish();
        bliss_set_sim_hz(hz);
        g_engine.reset_sim();
        bliss_set_viewport(1280, 720, 1);
        i64 mm[2] = { 0, 0 };                                        // where each is, in millimetres along x
        const i32 ent[2] = { body, sprite };
        auto tick = [&]() {
            const u64 t = g_engine.current_tick();
            for (int guard = 0; g_engine.current_tick() == t && guard < 8; ++guard) bliss_frame(dt);
        };
        // one tick at `mps`: was it drawn blended (still at the old place), or where it landed?
        auto blended = [&](int k, double mps) {
            world_render_pos(ent[k]); tick(); world_render_pos(ent[k]); tick(); world_render_pos(ent[k]);   // settled
            const i64 from = mm[k];
            mm[k] += i64(mps / hz * 1000.0);
            g_entities.local(ent[k]).pos = { fp::from_ratio(mm[k], 1000), fp_zero, fp_zero };
            tick();
            const double x = double(world_render_pos(ent[k])[0]), span = double(mm[k] - from) / 1000.0;
            return x < double(from) / 1000.0 + span * 0.9;
        };
        const double limit[2] = { double(LEAP_TRACKED_MPS), double(LEAP_SPRITE_MPS) };
        const char* what[2] = { "a tracked object", "a sprite" };
        for (int k = 0; k < 2; ++k) {
            if (!blended(k, limit[k] * 0.9)) return fail(std::string(what[k]) + " under the leap speed is not blended" + at);
            if (blended(k, limit[k] * 1.1)) return fail(std::string(what[k]) + " over the leap speed is blended" + at);
        }
        // its place kept for 4 s unasked: still blended after 3 s, and given up after 5
        for (const int s : { 3, 5 }) {
            world_render_pos(body); tick(); world_render_pos(body);
            for (int n = 0; n < s * hz; ++n) { tick(); world_render_pos(sprite); }    // (the cache rolls; the body is not asked about)
            bool there = false;
            for (u32 i = 0; i < g_trk_n; ++i) there |= g_trk_e[i] == body;
            if (there != (s == 3)) return fail("a tracked object " + std::string(there ? "kept" : "lost") + " its place after " + std::to_string(s) + " s unasked" + at);
        }
    }
    std::printf("leap OK\n");
    return 0;
}
