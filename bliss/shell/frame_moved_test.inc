// ---- WHAT A FRAME HOOK MOVES IS DRAWN WHERE IT WAS PUT (bliss_smoke --frame-moved) ------------------------
// Included by shell/main.cpp before main(). A frame hook carries a mesh along at walking pace while it turns, as a
// game does with what hangs at the first-person eye, at uneven display frames over a 30 Hz sim. Every frame the mesh
// (and its child) must be drawn where the hook put it THIS frame; a mesh the sim moves must still be drawn blended
// between its ticks; and when the hook stops moving its mesh, the mesh must stay: no slide back to an older tick's place.
static i32 g_fmt_e = -1, g_fmt_walker = -1, g_fmt_mm = 0;
static double g_fmt_x = 0, g_fmt_turn = 0;       // metres, radians
static bool g_fmt_move = false;
static bool frame_moved_hook(double, float dt) {
    if (g_fmt_e < 0 || !g_fmt_move) return false;
    g_fmt_x += 2.3 * double(dt); g_fmt_turn += 1.6 * double(dt);
    const float at[3] = { float(g_fmt_x), 0, 0 }, rot[4] = { 0, float(std::sin(g_fmt_turn / 2)), 0, float(std::cos(g_fmt_turn / 2)) };
    game::world_set_world_pose_frame(g_fmt_e, at, rot);
    return false;
}
static int frame_moved_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "frame-moved: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "frame-moved: FAILED: %s\n", w.c_str()); return 1; };
    player_register_frame_hook(&frame_moved_hook);
    ComponentTypeDef d{};            // its on_frame: each frame is composed; its on_tick: the sim's own mover, 80 mm a tick
    d.name = "FrameMovedTest"; d.state_size = sizeof(i32); d.capacity = 1;
    d.on_frame = [](i32, void*, float) {};
    d.on_tick = [](i32, void*, u64) { g_fmt_mm += 80; g_entities.local(g_fmt_walker).pos = { fp::from_ratio(g_fmt_mm, 1000), fp_zero, fp::from_int(3) }; };
    const int presents = g_comps.register_type(d);
    if (presents < 0) return fail("no room for the test's component");
    scene_new("Frame moved");
    const i32 rider = g_entities.create(EntityPool::ROOT), child = g_entities.create(rider), walker = g_entities.create(EntityPool::ROOT),
              hook = g_entities.create(EntityPool::ROOT);
    for (const i32 e : { rider, child, walker }) g_comps.attach(u32(T_MESH), e);
    g_comps.attach(u32(presents), hook);
    g_entities.local(child).pos = { fp_zero, fp_zero, fp::from_ratio(1, 2) };
    scene_finish();
    bliss_set_sim_hz(30);
    g_engine.reset_sim();
    bliss_set_viewport(1280, 720, 1);
    g_fmt_e = rider; g_fmt_walker = walker;
    static const double DT[] = { 6.06, 6.06, 12.12, 6.06, 18.18, 6.06, 24.24, 6.06, 36.36, 12.12 };
    auto drawn = [](i32 e, double* o) { const float* p = bliss_render_drawn_pose(e); for (int k = 0; k < 7; ++k) o[k] = double(p[k]); };
    double worst = 0, worst_turn = 0, worst_child = 0, sum = 0; int n = 0, blended = 0;
    g_fmt_move = true;
    for (int f = 0; f < 400; ++f) {
        bliss_frame(DT[f % 10]);
        bliss_render_instances();
        if (f < 20) continue;
        double p[7]; drawn(rider, p);
        const double off = std::fabs(p[0] - g_fmt_x), turn = std::fabs(2 * std::atan2(p[4], p[6]) - std::remainder(g_fmt_turn, 4 * 3.14159265358979));
        const double tw = std::fabs(std::remainder(turn, 2 * 3.14159265358979));
        worst = std::max(worst, off); worst_turn = std::max(worst_turn, tw); sum += off; ++n;
        double c[7]; drawn(child, c);
        worst_child = std::max(worst_child, std::hypot(c[0] - (g_fmt_x + 0.5 * std::sin(g_fmt_turn)), c[2] - 0.5 * std::cos(g_fmt_turn)));
        double w[7]; drawn(walker, w);
        const double in_step = std::fabs(w[0] / 0.08 - std::round(w[0] / 0.08));
        if (in_step > 0.05) ++blended;
    }
    std::printf("frame-moved: drawn off its place by %.1f mm on average, %.1f at most; %.2f degrees at most; its child %.1f mm; the sim's mover between two ticks on %d of %d frames\n",
                1000 * sum / n, 1000 * worst, worst_turn * 57.29578, 1000 * worst_child, blended, n);
    if (worst > 0.0005) return fail("the mesh is not drawn where the frame put it");
    if (worst_turn > 0.0005) return fail("the mesh is not drawn turned as the frame turned it");
    if (worst_child > 0.001) return fail("its child is not drawn with it");
    if (blended < n / 2) return fail("a mesh the sim moves is no longer blended between its ticks");
    g_fmt_move = false;                                                 // it stands: not a hair of movement from here on
    for (int f = 0; f < 40; ++f) {
        bliss_frame(DT[f % 10]); bliss_render_instances();
        double p[7]; drawn(rider, p);
        if (std::fabs(p[0] - g_fmt_x) > 0.0005) return fail("it slid " + std::to_string(1000 * std::fabs(p[0] - g_fmt_x)) + " mm after it stopped");
    }
    g_fmt_e = -1;
    std::printf("frame-moved OK\n");
    return 0;
}
