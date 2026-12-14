// ---- ONE MATERIAL AHEAD, PROVED (bliss_smoke --material-prefetch; 2026-12-13, FP-12) ----------------------------
// Included by shell/main.cpp before main(). Through the world API a game calls (render_stream.inc):
//   1. a shell that does not stream (native): every material is ready and published;
//   2. world_material_prefetch puts a material nothing draws into both wants lists, near and now (priority 0);
//   3. a streaming shell: ready only once the shell says its maps are in; published only for the index's names;
//   4. a scene load renumbers the scene's strings: the prefetched name is still the one listed;
//   5. a prefetch runs out: the name leaves the wants lists.

static int material_prefetch_test() {
    using namespace game;
    if (!bliss_init()) { std::fprintf(stderr, "material-prefetch: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "material-prefetch: FAILED: %s\n", w.c_str()); return 1; };
    scene_new("Prefetch");
    scene_finish();
    g_engine.reset_sim();
    bliss_set_viewport(1280, 720, 1);
    bliss_frame(16.0);
    // the material wants [count, name, prio, ...] / the asset wants [count, name, prio, kind, ...]: is `name` there?
    auto in_mat = [](const char* name, int* prio) {
        const int* w = bliss_render_material_wants();
        for (int k = 0; k < w[0]; ++k)
            if (std::strcmp(g_table.get_str(u32(w[1 + 2 * k])), name) == 0) { if (prio) *prio = w[2 + 2 * k]; return true; }
        return false;
    };
    auto in_asset = [](const char* name) {
        const int* w = bliss_render_asset_wants();
        for (int k = 0; k < w[0]; ++k)
            if (w[3 + 3 * k] == 0 && std::strcmp(g_table.get_str(u32(w[1 + 3 * k])), name) == 0) return true;
        return false;
    };
    // 1. native
    if (!world_material_ready("cover_x_held") || !world_material_published("cover_x_held"))
        return fail("a shell that does not stream: not ready / not published");
    // 2. the wants
    if (in_mat("cover_x_held", nullptr) || in_asset("cover_x_held")) return fail("wanted before it was asked for");
    world_material_prefetch("cover_x_held");
    int pr = -9;
    if (!in_mat("cover_x_held", &pr) || pr != 0) return fail("prefetched: not in the material wants at priority 0 (" + std::to_string(pr) + ")");
    if (!in_asset("cover_x_held")) return fail("prefetched: its .bmat is not in the asset wants");
    // 3. a streaming shell
    bliss_material_streaming(1);
    bliss_material_published("", 1);
    bliss_material_published("cover_x_held", 0);
    if (!world_material_published("cover_x_held") || world_material_published("cover_y_held")) return fail("published: the index's names only");
    if (world_material_ready("cover_x_held")) return fail("streaming: ready before the shell said so");
    const std::string asked = bliss_material_asked();
    if (bliss_material_asked_count() < 1 || asked.find("cover_x_held\n") == std::string::npos) return fail("asked: the name is not listed (" + asked + ")");
    int at = -1, k = 0;
    for (usize p = 0, q; (q = asked.find('\n', p)) != std::string::npos; p = q + 1, ++k) if (asked.compare(p, q - p, "cover_x_held") == 0) at = k;
    bliss_material_ready_set(at, 1);
    if (!world_material_ready("cover_x_held")) return fail("streaming: the shell said its maps are in, still not ready");
    // 4. a scene load
    scene_new("Prefetch2");
    world_ui_set_text(world_ui_add(-1, UI_TEXT), "a string or two to take the old indices");
    scene_finish();
    bliss_frame(16.0);
    if (!in_mat("cover_x_held", nullptr)) return fail("after a scene load the prefetched name is not listed by its name");
    // 5. it ends (the aim moved off), and it runs out
    world_material_prefetch_end("cover_x_held");
    if (in_mat("cover_x_held", nullptr) || in_asset("cover_x_held")) return fail("a prefetch that was ended is still wanted");
    world_material_prefetch("cover_x_held");
    if (!in_mat("cover_x_held", nullptr)) return fail("prefetched again: not wanted");
    for (MatAsk& a : g_mat_ask) a.until = 0;
    if (in_mat("cover_x_held", nullptr) || in_asset("cover_x_held")) return fail("a prefetch that ran out is still wanted");
    bliss_material_streaming(0);
    std::printf("material-prefetch OK: native ready and published, a prefetch in both wants lists at priority 0, streaming "
                "ready only when the shell says, published only the index's names, kept by name across a scene load, "
                "gone when ended or run out\n");
    return 0;
}
