// ---- OUTLINES, PROVED (bliss_smoke --outline; 2026-12-14) ------------------------------------------------
// Included by shell/main.cpp before main(). Through the world API a game calls (render_outline.inc):
// nothing set is nothing listed; an object and its child share one id; a hidden mesh is not listed; a
// destroyed object, a reused slot and a new world lose theirs; width, colour and the cap hold; the pulse
// moves, and reduced motion stills it; the sim hash never moves.
static int outline_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "outline: init failed\n"); return 1; }
    auto fail = [](const char* w) { std::fprintf(stderr, "outline: FAILED: %s\n", w); return 1; };
    auto build = [](int* a, int* b, int* c) {
        scene_new("Outline");
        auto obj = [](int parent) {
            const int e = bliss_object_new(parent);
            g_comps.attach(u32(T_MESH), e);
            static_cast<MeshRendererState*>(g_comps.state(u32(T_MESH), e))->shown = 1000;
            return e;
        };
        *a = obj(EntityPool::ROOT); *b = obj(*a); *c = obj(EntityPool::ROOT);
        scene_finish();
        g_engine.reset_sim();
        bliss_set_viewport(1280, 720, 1);
        bliss_frame(16.0);
    };
    auto list = [](double now) { bliss_render_instances(); return bliss_render_outlines(now); };
    int a, b, c;
    build(&a, &b, &c);
    list(0);
    if (bliss_render_outline_count() != 0) return fail("records with nothing outlined");
    world_outline_set(a, 1.f, 0.8f, 0.2f, 1.f, 3.f, 0);
    const float* r = list(0);
    if (bliss_render_outline_count() != 2) return fail("an object and its child are not two records");
    if (r[1] != r[OUTLINE_FLOATS + 1]) return fail("a child has another id than its object");
    if (r[0] == r[OUTLINE_FLOATS]) return fail("two meshes share an instance slot");
    if (r[2] != 1.f || r[3] != 0.8f || r[5] != 1.f || r[6] != 3.f || r[7] != 0.f) return fail("the colour, width or flags");
    world_outline_set(c, 5.f, -1.f, 0.f, 1.f, 99.f, OUTLINE_THROUGH);
    r = list(0);
    if (bliss_render_outline_count() != 3 || r[2 * OUTLINE_FLOATS + 1] == r[1]) return fail("a second object, its own id");
    if (r[2 * OUTLINE_FLOATS + 2] != 1.f || r[2 * OUTLINE_FLOATS + 3] != 0.f || r[2 * OUTLINE_FLOATS + 6] != OUTLINE_WIDTH_MAX)
        return fail("colour or width not clamped");
    world_mesh_shown(b, false);
    list(0);
    if (bliss_render_outline_count() != 2) return fail("a hidden mesh is listed");
    world_mesh_shown(b, true);
    // the pulse
    world_outline_clear_all();
    if (world_outlined(a) || world_outlined(c)) return fail("clear_all left one");
    world_outline_set(c, 1.f, 1.f, 1.f, 1.f, 2.f, OUTLINE_PULSE);
    const float hi = list(OUTLINE_PULSE_MS * 0.25)[5], lo = list(OUTLINE_PULSE_MS * 0.75)[5];
    if (!(hi > 0.99f && lo > 0.4f && lo < 0.5f)) return fail("the pulse");
    const bool rm = world_reduced_motion();
    world_set_reduced_motion(true);
    const float still = list(OUTLINE_PULSE_MS * 0.75)[5];
    world_set_reduced_motion(rm);
    if (still != 1.f) return fail("reduced motion does not hold the pulse still");
    // an object that goes
    bliss_object_destroy(c);
    list(0);
    if (bliss_render_outline_count() != 0 || bliss_render_outline_set_count() != 0) return fail("a destroyed object keeps its outline");
    // a new world
    world_outline_set(a, 1.f, 1.f, 1.f, 1.f, 2.f, 0);
    build(&a, &b, &c);
    list(0);
    if (bliss_render_outline_set_count() != 0) return fail("a new world keeps the old one's outlines");
    world_outline_set(a, 1.f, 1.f, 1.f, 1.f, 2.f, 0);
    world_outline_set(a, 1.f, 1.f, 1.f, 0.f, 2.f, 0);      // no colour: none
    if (world_outlined(a)) return fail("alpha 0 does not clear");
    // the same ticks with and without outlines: the same sim hash
    u64 h[2] = { 0, 0 };
    for (int pass = 0; pass < 2; ++pass) {
        build(&a, &b, &c);
        if (pass) { world_outline_set(a, 1.f, 0.f, 0.f, 1.f, 4.f, OUTLINE_PULSE); world_outline_set(c, 0.f, 1.f, 0.f, 1.f, 2.f, OUTLINE_THROUGH); }
        for (int f = 0; f < 10; ++f) { bliss_frame(100.0); list(f * 100.0); }
        h[pass] = g_state_hash;
    }
    if (!h[0] || h[0] != h[1]) return fail("outlines moved the sim hash");
    std::printf("outline OK\n");
    return 0;
}
