// ---- WEB PERFORMANCE AT A DENSE SCENE'S SCALE (bliss_smoke --web-perf; 2026-11-28) -------------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). A real game's scene (2026-11-28) is ~41k objects in 32
// regions, one awake at a time; profiled in Edge, a furnished room's frame was 20-35 ms, and most
// of it was walks over every object to find the few that changed:
//   * world_render_pos / world_render_quat scanned every MeshRenderer for the one asked about
//     (game code asks per sound, per marker, per held thing) — now the entity's instance index;
//   * region_gate() signed the dormant set on every call, and game code asks it per object
//     (in_world -> world_region_frozen) — now a memo, dirtied by whatever can write `awake`;
//   * the entity view and the render floats walked every object / mesh to find changed stamps,
//     and the tick's roll copied every row — now the EntityPool's CHANGE LOG and a moved-row list;
//   * the render list walked every MeshRenderer to skip the dormant ones — now the awake list.
// What this proves, on a scene of REGIONS x BODIES (default 32 x 1250 bodies, that scene's scale):
//   1. SAME BYTES: one scripted session (the player walking room to room, bodies and a rack
//      moving, a mesh detached and attached, an object made and one destroyed, a snapshot
//      restored, four rooms moved at once to overrun the log) is run with the shortcuts and
//      again with g_full_walks (the walks they replaced). Every frame the tick hash, the entity
//      view, the render floats (prev and curr rows) and the render list must be bit-identical.
//   2. SAME ANSWERS: every frame, the gate's memo against a fresh signature, and the indexed
//      render pose against a scan of every MeshRenderer.
//   3. THE COST: both runs timed (the full-walk run is the "before") and printed — no timing is
//      asserted (a loaded machine is not a failure); the counters say which path ran.
// Its own process: the caps (objects, meshes) are fixed at boot.

static u64 wp_fnv(u64 h, const void* p, usize n) {
    const u8* b = static_cast<const u8*>(p);
    for (usize i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ULL;
    return h;
}

static int web_perf() {
    using namespace game;
    auto envi = [](const char* k, int d) { const char* v = std::getenv(k); return v ? std::atoi(v) : d; };
    const int REGIONS = envi("BLISS_WEBPERF_REGIONS", 32), BODIES = envi("BLISS_WEBPERF_BODIES", 1250);
    const int FRAMES = envi("BLISS_WEBPERF_FRAMES", 240), HZ = 30;
    const int PER_RACK = 50;
    const int racks_per_region = (BODIES + PER_RACK - 1) / PER_RACK;
    const int objects = REGIONS * (BODIES + racks_per_region + 1) + 64;
    auto pow2 = [](int v) { int p = 1024; while (p < v) p <<= 1; return p; };
    bliss_set_cap("entities", pow2(objects + objects / 4));
    bliss_set_cap("renders", pow2(REGIONS * BODIES + 256));
    bliss_set_cap("component:MeshRenderer", pow2(REGIONS * BODIES + 64));
    bliss_set_cap("scene_kb", 65536);
    bliss_set_cap("save_kb", 65536);
    if (!bliss_init_config(16, 512, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "web perf: init failed\n"); return 1; }
    bliss_set_sim_hz(HZ);
    const double dt = 1000.0 / HZ;
    auto fail = [](const char* w) { std::fprintf(stderr, "web perf: FAILED: %s\n", w); return 1; };

    static i32 regions[256];
    static std::vector<i32> bodies, racks;
    i32 player = -1;
    char nm[64];
    // the scene: ROOMS regions 80 m apart, each a Region with its racks and its bodies (a mesh each,
    // two meshes and four covers between them, so the render list has several buckets)
    auto build = [&]() {
        scene_new("Web perf scene");
        bodies.clear(); racks.clear();
        const i32 mesh_a = i32(g_table.add_str("SM_Slab_S")), mesh_b = i32(g_table.add_str("SM_Slab_L"));
        for (int r = 0; r < REGIONS; ++r) {
            regions[r] = g_entities.create(EntityPool::ROOT);
            std::snprintf(nm, sizeof(nm), "Region %02d", r);
            g_entities.set_name_idx(regions[r], g_table.add_str(nm));
            g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
            g_comps.attach(u32(T_REGION), regions[r]);
            g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
            g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
            for (int b = 0, s = 0; b < BODIES; ++s) {
                const i32 sh = g_entities.create(regions[r]);
                std::snprintf(nm, sizeof(nm), "Region %02d rack %02d", r, s);
                g_entities.set_name_idx(sh, g_table.add_str(nm));
                g_entities.local(sh).pos = { fp::from_ratio((s % 5) * 2200 - 4400, 1000), fp::from_ratio(300 + (s / 5 % 4) * 400, 1000),
                                             fp::from_ratio((s / 20) * 1500 - 6000, 1000) };
                racks.push_back(sh);
                for (int k = 0; k < PER_RACK && b < BODIES; ++k, ++b) {
                    const i32 e = g_entities.create(sh);
                    g_entities.local(e).pos = { fp::from_ratio(-850 + k * 34, 1000), fp::from_ratio(121, 1000), fp_zero };
                    g_comps.attach(u32(T_MESH), e);
                    g_comps.set_field(u32(T_MESH), e, 0, (b % 3) ? mesh_a : mesh_b);
                    g_comps.set_field(u32(T_MESH), e, 8, ((b * 7) % 4) * 1000);   // its cover
                    bodies.push_back(e);
                }
            }
        }
        player = g_entities.create(EntityPool::ROOT);
        g_entities.local(player).pos = { fp_zero, fp_one, fp::from_int(2) };
        world_region_set_occupant(player, true);
        scene_finish();
        g_engine.reset_sim();
    };
    auto body = [&](int region, int k) { return bodies[usize(region) * usize(BODIES) + usize(k % BODIES)]; };
    // the indexed render pose against the scan it replaced
    auto scan_pose = [&](i32 e, float* p) {
        const u32 n = g_comps.instance_count(u32(T_MESH));
        float alpha = float(g_engine.interp_alpha()); if (alpha > 1.f) alpha = 1.f;
        for (u32 i = 0; i < n; ++i) {
            if (g_comps.instance_entity(u32(T_MESH), i) != e) continue;
            for (int k = 0; k < 3; ++k) p[k] = g_world_prev[i][k] + (g_world_curr[i][k] - g_world_prev[i][k]) * alpha;
            return true;
        }
        return false;
    };
    struct Frame { u64 hash, view, rows, list; };
    struct Cost { double frame, view, list, poses, gates; u64 view_logged, view_walks, cw_logged, cw_walks, gate_hits, gate_walks; };
    std::vector<u8> snap;
    // ONE SESSION, scripted by frame number; `full` = the walks the shortcuts replaced
    auto session = [&](bool full, std::vector<Frame>& out, Cost& cost, std::string& err) {
        g_full_walks = full;
        build();
        cost = Cost{};
        const u64 vl0 = g_view_logged, vw0 = g_view_walks, cl0 = g_cw_logged, cw0 = g_cw_walks, gh0 = g_gate_hits, gw0 = g_gate_walks;
        i32 made = -1;
        for (int f = 0; f < FRAMES && err.empty(); ++f) {
            // ---- the script ----
            const int region = f < 40 ? 0 : f < 170 ? 5 : f < 200 ? REGIONS - 1 : 0;
            g_entities.local(player).pos = { fp::from_int(region * 80), fp_one, fp::from_int(2 + (f % 7)) };
            for (int k = 0; k < 50; ++k) {                              // bodies in the player's room move
                const i32 e = body(region, k * 23 + f);
                if (!g_entities.alive(e)) continue;                      // the one destroyed at frame 100
                Transform& t = g_entities.local(e);
                t.pos.y = fp::from_ratio(121 + ((f * 13 + k) % 40), 1000);
            }
            {                                                            // ...and a rack (its bodies follow)
                Transform& t = g_entities.local(racks[usize(region) * usize(racks_per_region)]);
                t.pos.x = fp::from_ratio(-4400 + (f % 9) * 10, 1000);
            }
            if (f == 80) {                                               // a mesh off one body, onto a new object
                g_comps.detach(u32(T_MESH), body(5, 7));
                made = g_entities.create(regions[5]);
                g_comps.attach(u32(T_MESH), made);
                g_comps.set_field(u32(T_MESH), made, 0, g_comps.get_field(u32(T_MESH), body(5, 8), 0));
            }
            if (f == 100) bliss_object_destroy(body(5, 9));               // a body destroyed
            if (f == 120) { const int n = bliss_snapshot_write(); snap.assign(g_bsav, g_bsav + n); }
            if (f == 150) {                                              // ...and the world put back as it was
                std::memcpy(g_bsav, snap.data(), snap.size());
                if (!bliss_snapshot_restore(int(snap.size()))) { err = "snapshot restore refused"; break; }
            }
            if (f == 185)                                                // four rooms at once: past the change log
                for (int r = REGIONS - 4; r < REGIONS; ++r) g_entities.local(regions[r]).pos.y = fp::from_ratio(f, 1000);
            // ---- the frame, as the page runs it ----
            const double a = bliss_now_ms();
            bliss_frame(dt);
            const double b = bliss_now_ms();
            const float* view = bliss_entity_view();
            const double c = bliss_now_ms();
            const float* inst = bliss_render_instances();
            const double d = bliss_now_ms();
            cost.frame += b - a; cost.view += c - b; cost.list += d - c;
            // ---- what it left ----
            Frame fr{};
            fr.hash = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
            fr.view = wp_fnv(0xcbf29ce484222325ull, view, sizeof(float) * 10 * g_entities.high_index());
            const u32 nm_ = g_comps.instance_count(u32(T_MESH));
            fr.rows = wp_fnv(wp_fnv(0xcbf29ce484222325ull, g_world_prev, sizeof(float) * 7 * nm_), g_world_curr, sizeof(float) * 7 * nm_);
            const int* dl = bliss_render_draw_list();
            fr.list = wp_fnv(wp_fnv(0xcbf29ce484222325ull, inst, sizeof(float) * INSTANCE_FLOATS * usize(bliss_rendered_instances())),
                             dl, sizeof(int) * usize(1 + 3 * dl[0]));
            out.push_back(fr);
            // ---- the same answers: the indexed pose, the gate's memo ----
            const double e0 = bliss_now_ms();
            for (int k = 0; k < 400; ++k) (void)world_render_pos(body(region, k * 3));
            const double e1 = bliss_now_ms();
            int frozen = 0;
            for (int k = 0; k < 8000; ++k) frozen += world_region_frozen(bodies[usize(k * 5) % bodies.size()]) ? 1 : 0;
            const double e2 = bliss_now_ms();
            cost.poses += e1 - e0; cost.gates += e2 - e1;
            if (!full) {
                for (int k = 0; k < 40 && err.empty(); ++k) {
                    const i32 e = body(region, k * 31);
                    if (!g_entities.alive(e)) continue;
                    float p[3], q[7];
                    const bool s = scan_pose(e, p), m = mesh_render_pose(e, q, q + 3);
                    if (s != m || (s && std::memcmp(p, q, sizeof(p)) != 0)) err = "the indexed render pose differs from the scan";
                }
                const bool memo = region_gate();
                const u64 gen = g_frozen_gen;
                const bool walked = region_gate_walk();
                if (memo != walked || gen != g_frozen_gen) err = "the gate's memo differs from a fresh signature";
            }
            (void)frozen;
        }
        cost.view_logged = g_view_logged - vl0; cost.view_walks = g_view_walks - vw0;
        cost.cw_logged = g_cw_logged - cl0; cost.cw_walks = g_cw_walks - cw0;
        cost.gate_hits = g_gate_hits - gh0; cost.gate_walks = g_gate_walks - gw0;
        g_full_walks = false;
    };
    std::vector<Frame> fast, slow;
    Cost cf{}, cs{};
    std::string err;
    session(false, fast, cf, err);
    if (!err.empty()) return fail(err.c_str());
    session(true, slow, cs, err);
    if (!err.empty()) return fail(err.c_str());
    if (fast.size() != slow.size()) return fail("the two runs ran a different number of frames");
    for (usize f = 0; f < fast.size(); ++f) {
        const char* what = fast[f].hash != slow[f].hash ? "the tick hash" : fast[f].view != slow[f].view ? "the entity view" :
                           fast[f].rows != slow[f].rows ? "the render floats (prev / curr rows)" :
                           fast[f].list != slow[f].list ? "the render list" : nullptr;
        if (what) {
            char m[160];
            std::snprintf(m, sizeof(m), "frame %d: %s differs from the full walks'", int(f), what);
            return fail(m);
        }
    }
    // the shortcuts ran (the log was trusted most frames, the memo answered most calls) and the
    // full walks still happen where they must (a restore, an overrun log)
    if (cf.view_logged < u64(FRAMES) / 2 || cf.view_walks < 2) return fail("the entity view did not follow the change log");
    if (cf.cw_logged < u64(FRAMES) / 2 || cf.cw_walks < 2) return fail("the render floats did not follow the change log");
    if (cf.gate_hits < u64(FRAMES) * 4000) return fail("the gate's memo answered too few calls");
    const int nobj = int(g_entities.object_count());
    auto per = [&](double v) { return v / double(FRAMES); };
    std::printf("web perf: %d regions x %d bodies (%d objects, %u meshes), %d frames at %d Hz, one region awake:\n",
                REGIONS, BODIES, nobj, g_comps.instance_count(u32(T_MESH)), FRAMES, HZ);
    std::printf("  %-28s %9s %9s\n", "per frame (ms)", "before", "after");
    std::printf("  %-28s %9.3f %9.3f\n", "bliss_frame (tick + compose)", per(cs.frame), per(cf.frame));
    std::printf("  %-28s %9.3f %9.3f\n", "entity view", per(cs.view), per(cf.view));
    std::printf("  %-28s %9.3f %9.3f\n", "render list", per(cs.list), per(cf.list));
    std::printf("  %-28s %9.3f %9.3f\n", "400 world_render_pos", per(cs.poses), per(cf.poses));
    std::printf("  %-28s %9.3f %9.3f\n", "8000 world_region_frozen", per(cs.gates), per(cf.gates));
    std::printf("  paths: view %llu logged / %llu walks, render floats %llu logged / %llu walks, gate %llu memo / %llu signed\n",
                (unsigned long long)cf.view_logged, (unsigned long long)cf.view_walks, (unsigned long long)cf.cw_logged,
                (unsigned long long)cf.cw_walks, (unsigned long long)cf.gate_hits, (unsigned long long)cf.gate_walks);
    std::printf("web perf OK: %d frames bit-identical to the full walks (tick hash %016llx)\n", FRAMES,
                (unsigned long long)fast.back().hash);
    return 0;
}
