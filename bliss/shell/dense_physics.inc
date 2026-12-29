// ---- A DENSE SCENE: 40 REGIONS x 1,000 BODIES (bliss_smoke --dense-physics; ctest dense_physics; 2026-11-28) -----
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). A scene's regions at 1,000+ bodies each, 30-40k
// rigid bodies in the scene: the advanced model's pass now gathers a QUERY world of every live
// collider and steps a SOLVER world of only what can change (physics_gather ▸ THE QUERY WORLD AND
// THE SOLVER'S), with THE POSE CACHE posing what rests. What this proves, on REGIONS x BODIES
// (BLISS_DENSE_REGIONS / _BODIES, default 40 x 1000: 40,000 rigid bodies and their colliders):
//   1. SAME BITS: one scripted session — a body pulled out by the hold and thrown, a rack woken
//      by impulses, a kinematic cart driven through a row of bodies (a body woken at once, and the
//      ring round it), a drawer on a slider joint with bodies on it pulled out, a body nested in
//      another, a body of two parts, bodies thrown into a trigger, the player walking into the next
//      region (a region waking), a snapshot taken mid-run — is run with the solver gathering
//      everything (bliss_set_physics_full_gather: the pass as it was) and with it stepping only
//      what can change. Every tick the state hash and every physics query's answer (rays, sweeps,
//      an overlap, each a collider, a body, a time and a normal) must be bit-identical.
//   2. THE CACHE: a third run recomputes every pose-cache hit (bliss_set_physics_pose_check) and
//      must find no difference, and must give the same bits.
//   3. THE BUDGET: a fourth run with the solver sized for what moves (physics_bodies 2048,
//      physics_pairs 16384) gives the same bits again, in a fraction of the heap.
//   4. THE SNAPSHOT: in each run, the snapshot restored resumes on the same hashes.
//   5. THE COST: an awake region of BODIES sleeping bodies steps only its jointed and nested furniture at rest; the
//      tick and the physics zone are printed for each run (not asserted: a loaded machine is not a
//      failure).
// Its own process: the caps are fixed at boot, so the budgeted run is its own process too
// (BLISS_DENSE_BUDGET=1, run by the lane as a child: the parent compares its printed digests).

static int dense_physics_run(int mode, u64* hashes_out, u64* queries_out, int ticks, double* ms_out,
                             double* phys_out, u32* solver_max, u32* live_bodies, int* rest_solver) {
    using namespace game;
    auto envi = [](const char* k, int d) { const char* v = std::getenv(k); return v ? std::atoi(v) : d; };
    const int REGIONS = envi("BLISS_DENSE_REGIONS", 40), BODIES = envi("BLISS_DENSE_BODIES", 1000);
    const int PER_RACK = 50, RACK_COLS = 5, TIERS = 4;
    const double dt = 1000.0 / 30.0;
    static i32 regions[256];
    char nm[64];
    std::vector<i32> bodies;
    i32 player = -1, cart = -1, drawer = -1, tray = -1, rider = -1, pair_body = -1, trigger = -1;
    i32 lift_a = -1, lamp = -1, lift_b = -1;
    // mode: 0 full gather, 1 the solver as built, 2 + the pose check (3, the budgeted process, is 1 with small caps)
    bliss_set_physics_full_gather(mode == 0 ? 1 : 0);
    bliss_set_full_walks(mode == 0 ? 1 : 0);              // ...and the query world rebuilt every gather
    bliss_set_physics_pose_check(mode == 2 ? 1 : 0);
    auto build = [&]() {                                  // the scene as built (again for the save check)
    bodies.clear();
    scene_new("Scene at scale");
    auto box = [&](i32 parent, int x, int y, int z, int hx, int hy, int hz) {
        const i32 e = g_entities.create(parent);
        g_entities.set_name_idx(e, g_table.add_str(nm));
        g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
        g_comps.attach(u32(T_COLLIDER), e);
        g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
        g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
        g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
        return e;
    };
    auto body = [&](i32 e, int mass_g, bool asleep) {
        g_comps.attach(u32(T_RIGIDBODY), e);
        g_comps.set_field(u32(T_RIGIDBODY), e, 0, mass_g);
        g_comps.set_field(u32(T_RIGIDBODY), e, 9, asleep ? 1000 : 0);
    };
    for (int r = 0; r < REGIONS; ++r) {
        regions[r] = g_entities.create(EntityPool::ROOT);
        std::snprintf(nm, sizeof(nm), "Region %02d", r);
        g_entities.set_name_idx(regions[r], g_table.add_str(nm));
        g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), regions[r]);
        g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
        g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
        std::snprintf(nm, sizeof(nm), "Region %02d floor", r);
        box(regions[r], 0, -50, 0, 25000, 50, 25000);
        for (int b = 0, s = 0; b < BODIES; ++s) {
            const int col = s % RACK_COLS, tier = (s / RACK_COLS) % TIERS, row = s / (RACK_COLS * TIERS);
            const int sx = col * 2200 - 4400, sy = 300 + tier * 400, sz = row * 1500 - 6000;
            std::snprintf(nm, sizeof(nm), "Region %02d rack %02d", r, s);
            box(regions[r], sx, sy, sz, 900, 10, 120);
            for (int k = 0; k < PER_RACK && b < BODIES; ++k, ++b) {
                std::snprintf(nm, sizeof(nm), "Region %02d rack %02d body %02d", r, s, k);
                const i32 e = box(regions[r], sx - 850 + k * 34, sy + 10 + 110 + 1, sz, 15, 110, 80);
                body(e, 450, true);
                bodies.push_back(e);
            }
        }
        if (r != 0) continue;
        // REGION 0's furniture: a kinematic cart that will be driven through the bodies of the lowest
        // rack of column 2; a drawer on a slider with three bodies on it; a tray carrying a body
        // (nested); a body of two parts; a trigger on the floor in front of the racks
        std::snprintf(nm, sizeof(nm), "Cart");
        cart = box(regions[0], -3000, 200, -5700, 150, 150, 150);
        body(cart, 1000, false);
        g_comps.set_field(u32(T_RIGIDBODY), cart, 1, 1000);                 // kinematic
        std::snprintf(nm, sizeof(nm), "Drawer");
        drawer = box(regions[0], 6000, 400, 3000, 300, 60, 250);
        body(drawer, 2000, true);
        g_comps.set_field(u32(T_RIGIDBODY), drawer, 6, 0);                  // rides runners
        g_comps.attach(u32(T_JOINT), drawer);
        g_comps.set_field(u32(T_JOINT), drawer, 0, 1000);                   // slider along local X
        g_comps.set_field(u32(T_JOINT), drawer, 3, 1000);
        g_comps.set_field(u32(T_JOINT), drawer, 4, 0);
        g_comps.set_field(u32(T_JOINT), drawer, 5, 350);
        for (int k = 0; k < 3; ++k) {
            std::snprintf(nm, sizeof(nm), "Drawer body %d", k);
            const i32 e = box(regions[0], 5800 + k * 120, 400 + 60 + 15 + 1, 3000, 50, 15, 80);
            body(e, 400, true);
        }
        std::snprintf(nm, sizeof(nm), "Tray");
        tray = box(regions[0], 6000, 25, -3000, 300, 25, 200);
        body(tray, 3000, true);
        std::snprintf(nm, sizeof(nm), "Rider");
        rider = box(tray, 0, 25 + 60 + 1, 0, 60, 60, 60);                    // a body under a body
        body(rider, 500, true);
        std::snprintf(nm, sizeof(nm), "Pair");
        pair_body = g_entities.create(regions[0]);
        g_entities.set_name_idx(pair_body, g_table.add_str(nm));
        g_entities.local(pair_body).pos = { fp::from_int(7), fp::from_ratio(81, 1000), fp::from_int(-2) };
        body(pair_body, 800, true);
        std::snprintf(nm, sizeof(nm), "Pair a");
        box(pair_body, -100, 0, 0, 80, 80, 80);
        std::snprintf(nm, sizeof(nm), "Pair b");
        box(pair_body, 120, -40, 0, 40, 40, 40);
        std::snprintf(nm, sizeof(nm), "Trigger");
        trigger = box(regions[0], 0, 300, -3000, 3000, 300, 1200);
        g_comps.set_field(u32(T_COLLIDER), trigger, 1, 1000);               // allow_overlap: a trigger
        // two static lifts under rays 14 and 15, made either side of a lamp (the change log has one
        // of them before it, whatever its order): the lamp goes out while both rise
        std::snprintf(nm, sizeof(nm), "Lift a");
        lift_a = box(regions[0], 0, 500, -1500, 200, 50, 200);
        std::snprintf(nm, sizeof(nm), "Lamp");
        lamp = box(regions[0], -2000, 500, -1500, 100, 100, 100);
        std::snprintf(nm, sizeof(nm), "Lift b");
        lift_b = box(regions[0], 2200, 500, -1500, 200, 50, 200);
    }
    player = g_entities.create(EntityPool::ROOT);
    g_entities.local(player).pos = { fp_zero, fp_one, fp::from_int(2) };
    world_region_set_occupant(player, true);
    scene_finish();
    g_engine.reset_sim();
    };
    build();
    *live_bodies = 0;
    // THE SCRIPT, by tick
    const i32 pulled = bodies[usize(10)];
    const Vec3fp grab = g_entities.world(pulled).pos + Vec3fp{ fp_zero, fp_zero, fp::from_ratio(80, 1000) };
    auto tick_once = [&]() { const u64 t0 = g_engine.current_tick(); for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) bliss_frame(dt); };
    auto script = [&](int t) {
        const int region = t < 90 ? 0 : 1;
        g_entities.local(player).pos = { fp::from_int(region * 80), fp_one, fp::from_int(2) };
        if (t == 5) world_rb_hold(pulled, grab, grab, nullptr, WorldHold{});
        if (t > 5 && t < 20)
            world_rb_hold_move(pulled, grab + Vec3fp{ fp_zero, fp::from_ratio(10 * (t - 5), 1000), fp::from_ratio(60 * (t - 5), 1000) }, nullptr);
        if (t == 20) world_rb_throw(pulled, { fp::from_int(1), fp::from_int(1), fp::from_int(2) });
        if (t == 25)
            for (int k = 0; k < 30; ++k)                                     // a rack woken by a tremor
                world_rb_add_impulse(bodies[usize(PER_RACK + k)], { fp::from_ratio(((k * 7) % 11) - 5, 1000), fp::from_ratio(20, 1000), fp::from_ratio(-((k * 3) % 7), 1000) });
        if (t >= 30 && t < 70 && cart >= 0)                                  // the cart through the row
            g_entities.local(cart).pos.x = fp::from_ratio(-3000 + (t - 30) * 60, 1000);
        if (t >= 40 && t < 60 && drawer >= 0) world_rb_add_force(drawer, { fp::from_int(30), fp_zero, fp_zero });
        if (t == 45 && tray >= 0) world_rb_add_impulse(tray, { fp_zero, fp::from_int(4), fp::from_int(1) });
        if (t == 50 && pair_body >= 0) world_rb_add_impulse(pair_body, { fp::from_ratio(-6, 10), fp::from_ratio(8, 10), fp_zero });
        if (t == 55)
            for (int k = 0; k < 8; ++k) {                                    // bodies thrown into the trigger
                const i32 e = bodies[usize(3 * PER_RACK + k)];
                world_rb_add_impulse(e, { fp::from_ratio(k * 30 - 100, 1000), fp::from_ratio(300, 1000), fp::from_ratio(900, 1000) });
            }
        // A WAKE, THEN A QUERY, THEN THE PASS (2026-11-30): a ray cast between them used to take the
        // pass's list of what was written, and the bodies it woke were never stepped
        if (t == 72 && BODIES > 2 * PER_RACK + 6) {
            for (int k = 0; k < 6; ++k)
                world_rb_add_impulse(bodies[usize(2 * PER_RACK + k)], { fp::from_ratio(k * 20 - 50, 1000), fp::from_ratio(150, 1000), fp::from_ratio(400, 1000) });
            WorldPhysHit w;
            g_phys_fresh = false;                                            // as game code's ray in the tick, before the pass
            world_phys_raycast({ fp_zero, fp::from_int(3), fp_zero }, { fp_zero, -fp_one, fp_zero }, fp::from_int(5), ~0u, &w);
        }
        // A LAMP OUT WHILE THE LIFTS RISE (2026-11-30): the query world's update gives up for the lamp
        // and rebuilds; what it had marked before giving up used to stay marked, and a marked lift was
        // never posed again as it rose
        if (t >= 74 && t < 86 && lift_a >= 0) {
            g_entities.local(lift_a).pos.y = fp::from_ratio(500 + (t - 73) * 15, 1000);
            g_entities.local(lift_b).pos.y = fp::from_ratio(500 + (t - 73) * 15, 1000);
            if (t == 75) g_entities.set_active(lamp, false);
        }
        if (t == 95 && BODIES > PER_RACK && REGIONS > 1)
            for (int k = 0; k < 20; ++k)
                world_rb_add_impulse(bodies[usize(BODIES + k)], { fp_zero, fp::from_ratio(30, 1000), fp::from_ratio(-20, 1000) });
    };
    // every query a game asks, its answers folded into a digest
    auto queries = [&](int t) {
        u64 h = HASH_SEED;
        auto fold = [&](i64 v) { h = (h ^ u64(v)) * 1099511628211ULL; };
        auto hit = [&](bool ok, const WorldPhysHit& w) {
            fold(ok ? 1 : 0);
            if (!ok) return;
            fold(w.collider); fold(w.body); fold(w.t.raw); fold(w.normal.x.raw); fold(w.normal.y.raw); fold(w.normal.z.raw);
        };
        const int region = t < 90 ? 0 : 1;
        const fp ox = fp::from_int(region * 80);
        for (int i = 0; i < 16; ++i) {
            WorldPhysHit w;
            const Vec3fp o = { ox + fp::from_ratio((i % 4) * 2200 - 4400 + (t % 7) * 13, 1000), fp::from_int(3),
                               fp::from_ratio((i / 4) * 1500 - 6000, 1000) };
            hit(world_phys_raycast(o, { fp_zero, -fp_one, fp_zero }, fp::from_int(5), ~0u, &w), w);
        }
        {
            WorldPhysHit w;
            const Vec3fp a = { ox - fp::from_int(5), fp::from_ratio(450, 1000), fp::from_ratio(-5600, 1000) };
            hit(world_phys_sweep_sphere(a, a + Vec3fp{ fp::from_int(10), fp_zero, fp_zero }, fp::from_ratio(100, 1000), ~0u, &w), w);
        }
        {
            WorldPhysHit w;
            const Vec3fp a = { ox + fp::from_int(1), fp::from_ratio(1100, 1000), fp::from_int(1) };
            hit(world_phys_sweep_capsule(a, Quatfp::identity(), fp::from_ratio(300, 1000), fp::from_ratio(500, 1000),
                                         a + Vec3fp{ fp_zero, fp_zero, fp::from_int(-8) }, ~0u, &w, player, true), w);
        }
        {
            int out[64];
            const int n = world_phys_overlap_box({ ox - fp::from_ratio(2200, 1000), fp::from_ratio(820, 1000), fp::from_ratio(-6000, 1000) },
                                                 Quatfp::identity(), { fp::from_int(1), fp::from_ratio(150, 1000), fp::from_ratio(200, 1000) },
                                                 ~0u, out, 64, -1, true);
            fold(n);
            for (int i = 0; i < n && i < 64; ++i) fold(out[i]);
        }
        if (pulled >= 0) {
            const Vec3fp c = rb_com_world(pulled);
            fold(c.x.raw); fold(c.y.raw); fold(c.z.raw);
        }
        if (pair_body >= 0) {
            const Vec3fp c = rb_com_world(pair_body);
            fold(c.x.raw); fold(c.y.raw); fold(c.z.raw);
        }
        return h;
    };
    std::vector<u8> snap;
    const int SNAP_AT = ticks * 3 / 4;
    double ms = 0, phys = 0;
    *solver_max = 0;
    *rest_solver = -1;
    bliss_set_profiling(1);
    for (int t = 0; t < ticks; ++t) {
        if (t == SNAP_AT) { const int n = bliss_snapshot_write(); snap.assign(g_bsav, g_bsav + (n > 0 ? n : 0)); }
        script(t);
        const double a = bliss_now_ms();
        tick_once();
        ms += bliss_now_ms() - a;
        static ProfZoneStat zs[Profiler::MAX_ZONES];
        const u32 nz = Profiler::instance().snapshot(zs, Profiler::MAX_ZONES);
        for (u32 i = 0; i < nz; ++i) if (!std::strcmp(zs[i].name, "sim.physics")) phys += zs[i].total_ms;
        hashes_out[t] = g_state_hash;
        queries_out[t] = queries(t);
        if (u32(bliss_physics_stat(15)) > *solver_max) *solver_max = u32(bliss_physics_stat(15));
        if (u32(bliss_physics_stat(0)) > *live_bodies) *live_bodies = u32(bliss_physics_stat(0));
        if (t == 4) *rest_solver = bliss_physics_stat(15);           // the awake region, before anything moves
    }
    bliss_set_profiling(0);
    *ms_out = ms / ticks; *phys_out = phys / ticks;
    // NOTHING ENDS BELOW THE FLOOR (2026-12-03, the soak's fall-throughs): after the pull, the throw, the
    // tremor, the cart through a row, the bodies thrown into the trigger and the woken second region, every
    // body's centre is above its region's floor top (y 0 here)
    for (i32 b : bodies) {
        const fp y = g_entities.world(b).pos.y;
        if (y < -fp::from_ratio(10, 1000)) {
            std::fprintf(stderr, "dense physics: mode %d: %s ended below the floor (y %.3f)\n", mode,
                         g_table.get_str(g_entities.name_idx(b)), double(y.raw) / 4294967296.0);
            return 8;
        }
    }
    // the snapshot resumes on the same hashes (and answers)
    if (snap.empty()) return 1;
    std::memcpy(g_bsav, snap.data(), snap.size());
    if (!bliss_snapshot_restore(int(snap.size()))) return 2;
    for (int t = SNAP_AT; t < ticks; ++t) {
        script(t);
        tick_once();
        if (g_state_hash != hashes_out[t]) { std::fprintf(stderr, "dense physics: mode %d: the snapshot resumed off the run at tick %d\n", mode, t); return 3; }
        if (queries(t) != queries_out[t]) { std::fprintf(stderr, "dense physics: mode %d: a query answered off the run after the snapshot, tick %d\n", mode, t); return 4; }
    }
    // A SAVE LOADS AS IF NEVER SAVED (2026-12-03: the co-op soak's quick load moved bodies). What a game
    // keeps (world_serialize), taken with a body held on the spring (tick 12) and with bodies in flight,
    // the cart moving and the drawer pushed (tick 57), laid over the scene built afresh: from there,
    // every hashed component byte and every object's transform must follow the run that never saved.
    // (A save does not carry the tick counter, so the tick hash itself is not compared.)
    auto digest = [&]() {
        u64 h = g_comps.hash(HASH_SEED);
        for (u32 e = 1; e < g_entities.high_index(); ++e) {
            if (!g_entities.is_object(i32(e))) continue;
            const Transform& t = g_entities.local(i32(e));
            const i64 raw[7] = { t.pos.x.raw, t.pos.y.raw, t.pos.z.raw, t.rot.x.raw, t.rot.y.raw, t.rot.z.raw, t.rot.w.raw };
            for (i64 v : raw) h = (h ^ u64(v)) * 1099511628211ULL;
        }
        return h;
    };
    for (int save_at : { 12, 57 }) {
        if (save_at >= ticks) continue;
        build();
        for (int t = 0; t < save_at; ++t) { script(t); tick_once(); }
        const int sl = serialize_world();
        if (sl <= 0) { std::fprintf(stderr, "dense physics: mode %d: world_serialize failed at tick %d\n", mode, save_at); return 5; }
        const std::vector<u8> save(g_ser.begin(), g_ser.begin() + sl);
        std::vector<u64> kept;
        for (int t = save_at; t < ticks; ++t) { script(t); tick_once(); kept.push_back(digest()); }
        build();
        if (!bliss_deserialize_now(save.data(), sl)) { std::fprintf(stderr, "dense physics: mode %d: the save from tick %d did not load: %s\n", mode, save_at, g_ser_error); return 6; }
        for (int t = save_at; t < ticks; ++t) {
            script(t);
            tick_once();
            if (digest() != kept[usize(t - save_at)]) {
                std::fprintf(stderr, "dense physics: mode %d: a save from tick %d loaded and ran off the run that never saved, at tick %d\n", mode, save_at, t);
                return 7;
            }
        }
    }
    return 0;
}

// COLLIDER OFFSET (2026-11-28): a body's origin is its base, so its box was authored on a child object
// half its height up; a ColliderOffset on the body itself puts the same box there with one object
// fewer. Dropped tilted onto a floor side by side, the two bodies must come to rest alike, and a ray
// down must meet each at the same height.
static const char* collider_offset_check() {
    using namespace game;
    const i32 HY = 110;                                      // the body's half height, mm
    scene_new("Collider offset");
    const i32 floor_e = g_entities.create(EntityPool::ROOT);
    g_comps.attach(u32(T_COLLIDER), floor_e);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 3, 10000); g_comps.set_field(u32(T_COLLIDER), floor_e, 4, 50);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 5, 10000);
    g_entities.local(floor_e).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
    auto body = [&](int x_mm, bool offset) {
        const i32 b = g_entities.create(EntityPool::ROOT);
        g_entities.local(b).pos = { fp::from_ratio(x_mm, 1000), fp::from_ratio(1000, 1000), fp_zero };
        g_entities.local(b).rot = q_normalize(Quatfp{ fp::from_ratio(20, 100), fp_zero, fp::from_ratio(10, 100), fp_one });
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 450);
        i32 ce = b;
        if (offset) {
            g_comps.attach(u32(T_COLLIDEROFFSET), b);
            g_comps.set_field(u32(T_COLLIDEROFFSET), b, 1, HY);
        } else {
            ce = g_entities.create(b);
            g_entities.local(ce).pos = { fp_zero, fp::from_ratio(HY, 1000), fp_zero };
        }
        g_comps.attach(u32(T_COLLIDER), ce);
        g_comps.set_field(u32(T_COLLIDER), ce, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), ce, 3, 15); g_comps.set_field(u32(T_COLLIDER), ce, 4, HY);
        g_comps.set_field(u32(T_COLLIDER), ce, 5, 80);
        return b;
    };
    const i32 child_body = body(-1000, false), offset_body = body(1000, true);
    scene_finish();
    g_engine.reset_sim();
    for (int t = 0; t < 90; ++t) bliss_frame(1000.0 / 30.0);
    const Transform a = g_entities.world(child_body), b = g_entities.world(offset_body);
    const fp dx = (b.pos.x - a.pos.x) - fp::from_int(2), dy = b.pos.y - a.pos.y, dz = b.pos.z - a.pos.z;
    const fp mm = fp_length(Vec3fp{ dx, dy, dz });
    const fp dq = fp_abs(a.rot.x * b.rot.x + a.rot.y * b.rot.y + a.rot.z * b.rot.z + a.rot.w * b.rot.w);
    if (mm > fp::from_ratio(1, 1000) || dq < fp::from_ratio(99999, 100000)) return "the body with a ColliderOffset did not come to rest as the one with a child collider";
    WorldPhysHit ha, hb;
    const Vec3fp up_hy = { fp_zero, fp::from_ratio(HY, 1000), fp_zero };   // over each box's centre
    const Vec3fp ca = a.pos + q_rotate(a.rot, up_hy), cb = b.pos + q_rotate(b.rot, up_hy);
    const bool ra = world_phys_raycast(ca + Vec3fp{ fp_zero, fp::from_int(2), fp_zero }, { fp_zero, -fp_one, fp_zero }, fp::from_int(5), ~0u, &ha);
    const bool rb = world_phys_raycast(cb + Vec3fp{ fp_zero, fp::from_int(2), fp_zero }, { fp_zero, -fp_one, fp_zero }, fp::from_int(5), ~0u, &hb);
    if (!ra || !rb || ha.body != child_body || hb.body != offset_body || hb.collider != offset_body) return "a ray down did not meet each body (and the offset one on itself)";
    if (fp_abs(ha.t - hb.t) > fp::from_ratio(5, 10000)) return "a ray down met the two bodies at different heights";
    return nullptr;
}

// A STORED REGION (2026-11-30, physics' side of per-region residency): residency takes a dormant region's
// components out of the pools and its objects out of the region's tree, keeps their ids and PARKS them
// (bliss_entity_park; left unparked, the dormant region no longer covers them), and puts them back
// with their saved state. Two boxes rest side by side across two Regions, a slider from A to B. With
// B's region dormant and B stored: A must not move (a joint whose end went missing would bind to the
// world and pull), A's contact with B must stay listed (suspended, not ended), and B reads frozen. Put
// back and woken, then A shoved into B: a world restored from a snapshot taken as B came back (what a
// joiner builds) must run to the same hash, and both boxes must end exactly where a run that never
// stored B has them.
static const char* parked_check() {
    using namespace game;
    struct Ends { Transform a, b; };
    auto run = [&](bool store, const char** why) -> Ends {
        scene_new("Parked");
        const i32 floor_e = g_entities.create(EntityPool::ROOT);
        g_comps.attach(u32(T_COLLIDER), floor_e);
        g_comps.set_field(u32(T_COLLIDER), floor_e, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), floor_e, 3, 10000); g_comps.set_field(u32(T_COLLIDER), floor_e, 4, 50);
        g_comps.set_field(u32(T_COLLIDER), floor_e, 5, 10000);
        g_entities.local(floor_e).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
        auto region = [&](int x_mm) {
            const i32 r = g_entities.create(EntityPool::ROOT);
            g_entities.local(r).pos = { fp::from_ratio(x_mm, 1000), fp_zero, fp_zero };
            g_comps.attach(u32(T_REGION), r);
            g_comps.set_field(u32(T_REGION), r, 0, 1000);                     // held awake
            g_comps.set_field(u32(T_REGION), r, 4, 1000); g_comps.set_field(u32(T_REGION), r, 6, 1000);
            return r;
        };
        const i32 r1 = region(-1000), r2 = region(1000);
        auto box = [&](i32 parent) {
            const i32 b = g_entities.create(parent);
            g_entities.local(b).pos = { fp::from_ratio(parent == r1 ? 900 : -900, 1000), fp::from_ratio(101, 1000), fp_zero };
            g_comps.attach(u32(T_RIGIDBODY), b);
            g_comps.set_field(u32(T_RIGIDBODY), b, 0, 1000);
            g_comps.attach(u32(T_COLLIDER), b);
            g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
            g_comps.set_field(u32(T_COLLIDER), b, 3, 100); g_comps.set_field(u32(T_COLLIDER), b, 4, 100);
            g_comps.set_field(u32(T_COLLIDER), b, 5, 100);
            return b;
        };
        const i32 a = box(r1), b = box(r2);                                      // 0.2 m boxes, faces touching at x 0
        g_comps.attach(u32(T_JOINT), a);
        g_comps.set_field(u32(T_JOINT), a, 0, 1000);                          // a slider along X, limited
        g_comps.set_field(u32(T_JOINT), a, 1, b);
        g_comps.set_field(u32(T_JOINT), a, 3, 1000);
        g_comps.set_field(u32(T_JOINT), a, 4, 0); g_comps.set_field(u32(T_JOINT), a, 5, 50);
        scene_finish();
        g_engine.reset_sim();
        auto ticks = [](int n) { for (int t = 0; t < n; ++t) bliss_frame(1000.0 / 30.0); };
        ticks(60);
        g_comps.set_field(u32(T_REGION), r2, 0, 2000);                        // B's region held dormant
        ticks(3);
        const u32 TR = u32(T_RIGIDBODY), TC = u32(T_COLLIDER);
        std::vector<u8> rb_bytes, col_bytes;
        if (store) {
            const Transform a0 = g_entities.world(a);
            const auto* ca = static_cast<const ColliderState*>(g_comps.state_c(TC, a));
            bool listed = false;
            for (i32 k = 0; ca && k < ca->contact_count; ++k) listed |= ca->contacts[k] == b;
            if (!listed) { *why = "the boxes were not in contact before B's region was stored (the check's set-up)"; return {}; }
            const u8* rs = static_cast<const u8*>(g_comps.state_c(TR, b));
            const u8* cs = static_cast<const u8*>(g_comps.state_c(TC, b));
            rb_bytes.assign(rs, rs + g_comps.type(TR).state_size);
            col_bytes.assign(cs, cs + g_comps.type(TC).state_size);
            g_comps.detach(TC, b);                                            // stored: out of the pools
            g_comps.detach(TR, b);
            g_entities.reparent(b, EntityPool::ROOT);                         // and out of its region's tree,
            bliss_entity_park(b, 1);                                          // its id kept, parked
            ticks(30);
            if (!world_region_frozen(b)) { *why = "a parked object did not read frozen"; return {}; }
            if (!t_same(g_entities.world(a), a0)) { *why = "A moved while its joint's other end was stored (bound to the world?)"; return {}; }
            ca = static_cast<const ColliderState*>(g_comps.state_c(TC, a));
            listed = false;
            for (i32 k = 0; ca && k < ca->contact_count; ++k) listed |= ca->contacts[k] == b;
            if (!listed) { *why = "A's contact with the stored B was ended, not suspended"; return {}; }
            g_entities.reparent(b, r2);                                       // put back, with its state
            g_comps.attach(TR, b);
            g_comps.attach(TC, b);
            std::memcpy(g_comps.state(TR, b), rb_bytes.data(), rb_bytes.size());
            std::memcpy(g_comps.state(TC, b), col_bytes.data(), col_bytes.size());
            bliss_entity_park(b, 0);
            if (bliss_parked_count() != 0) { *why = "unparking left a parked count"; return {}; }
        } else {
            ticks(30);
        }
        g_comps.set_field(u32(T_REGION), r2, 0, 1000);                        // awake again
        if (store) {
            // A REGION PUT BACK IS WHAT A JOINER BUILDS (late-join's point 1): from the tick it was put back,
            // this world and one restored from its snapshot (a fresh build of every pool and of the query
            // world) must run on to the same hash
            const int n = bliss_snapshot_write();
            std::vector<u8> snap(g_bsav, g_bsav + (n > 0 ? n : 0));
            const Vec3fp shove = { fp::from_ratio(1500, 1000), fp::from_ratio(300, 1000), fp::from_ratio(200, 1000) };
            world_rb_add_impulse(a, shove);                                   // A shoved into the box put back
            ticks(30);
            const Ends live = { g_entities.world(a), g_entities.world(b) };
            const u64 h_live = g_state_hash, t_live = g_engine.current_tick();
            if (snap.empty()) { *why = "no snapshot of the world the region was put back into"; return {}; }
            std::memcpy(g_bsav, snap.data(), snap.size());
            if (!bliss_snapshot_restore(int(snap.size()))) { *why = "the snapshot after the region was put back did not restore"; return {}; }
            world_rb_add_impulse(a, shove);
            ticks(30);
            if (g_state_hash != h_live || g_engine.current_tick() != t_live)
                { *why = "a world restored from a snapshot taken as the region came back ran off the one that put it back"; return {}; }
            return live;
        }
        // ANOTHER TYPE'S CHURN (2026-12-03): a held body's Attach comes and goes every pickup since
        // world_detach frees it; the query world is keyed on its own types' layout, so none of it
        // rebuilds it whole
        if (T_ATTACH >= 0 && !g_full_walks && !g_rb_full_gather) {
            ticks(2);
            const int rebuilt0 = bliss_physics_stat(20);
            for (int k = 0; k < 100; ++k) {
                world_attach(a, b, "");
                ticks(k % 10 == 0 ? 1 : 0);
                world_detach(a);
            }
            ticks(2);
            if (bliss_physics_stat(20) != rebuilt0) { *why = "attaching and detaching another type rebuilt the physics query world"; return {}; }
        }
        world_rb_add_impulse(a, { fp::from_ratio(1500, 1000), fp::from_ratio(300, 1000), fp::from_ratio(200, 1000) });
        ticks(30);
        return { g_entities.world(a), g_entities.world(b) };
    };
    const char* why = nullptr;
    const Ends kept = run(false, &why);
    if (why) return why;
    const Ends stored = run(true, &why);
    if (why) return why;
    if (!t_same(kept.a, stored.a) || !t_same(kept.b, stored.b)) return "after its region was stored and put back, the boxes did not rest where a run that kept it has them";
    return nullptr;
}

// A DROP MID-YANK (2026-12-03, late-join's drop probe: a body let go ten frames after it was grabbed off a
// heap flew 33 m and under the floor). A 250 g body resting on the floor is held at a point 1.3 m above it
// with the game's spring; two ticks into the pull (when the spring has it moving fast) it is let go. It must
// leave with no more than the hand's speed and a metre a second, and land within half a metre of where it
// was let go, above the floor.
static const char* drop_check() {
    using namespace game;
    scene_new("Drop");
    const i32 floor_e = g_entities.create(EntityPool::ROOT);
    g_comps.attach(u32(T_COLLIDER), floor_e);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 3, 10000); g_comps.set_field(u32(T_COLLIDER), floor_e, 4, 50);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 5, 10000);
    g_entities.local(floor_e).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
    const i32 b = g_entities.create(EntityPool::ROOT);
    g_entities.local(b).pos = { fp_zero, fp::from_ratio(16, 1000), fp_zero };
    g_comps.attach(u32(T_RIGIDBODY), b);
    g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
    g_comps.attach(u32(T_COLLIDER), b);
    g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
    g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
    scene_finish();
    g_engine.reset_sim();
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) bliss_frame(1000.0 / 30.0); };
    for (int k = 0; k < 20; ++k) tick();
    const Vec3fp at = g_entities.world(b).pos;
    const Vec3fp hand = at + Vec3fp{ fp_zero, fp::from_ratio(1300, 1000), fp_zero };
    if (!world_rb_hold(b, at, hand, nullptr, WorldHold{})) return "the body could not be held";
    tick(); tick();
    const Vec3fp v0 = world_rb_velocity(b);
    if (fp_length(v0) < fp::from_int(3)) return "the check's set-up: the spring did not have the body moving fast two ticks in";
    const Vec3fp let_go = g_entities.world(b).pos;
    world_rb_release(b);
    if (fp_length(world_rb_velocity(b)) > fp::from_ratio(11, 10)) return "a body let go mid-pull kept the spring's speed";
    for (int k = 0; k < 60; ++k) tick();
    const Vec3fp end = g_entities.world(b).pos;
    const fp dx = end.x - let_go.x, dz = end.z - let_go.z;
    if (fp_length(Vec3fp{ dx, fp_zero, dz }) > fp::from_ratio(1, 2)) return "a body let go mid-pull landed more than half a metre away";
    if (end.y < -fp::from_ratio(10, 1000)) return "a body let go mid-pull ended below the floor";
    return nullptr;
}

// A BODY AS BUILT IS ITS OWN LAST POSE (rb_stamp_built, 2026-12-04): built asleep at rest, a dynamic body has
// has_last set and its last pose its pose (so a save can predict it), a kinematic one is left alone; a body at
// rest is not written back when the region is looked at; and a sleeper never stepped, moved by a direct write to
// its transform (no verb), is woken and falls (before, it read unmoved and hung where it was put).
static const char* built_stamp_check() {
    using namespace game;
    scene_new("Built");
    const i32 floor_e = g_entities.create(EntityPool::ROOT);
    g_comps.attach(u32(T_COLLIDER), floor_e);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 3, 10000); g_comps.set_field(u32(T_COLLIDER), floor_e, 4, 50);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 5, 10000);
    g_entities.local(floor_e).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
    auto body = [](int x_mm, bool kin) {
        const i32 b = g_entities.create(EntityPool::ROOT);
        g_entities.local(b).pos = { fp::from_ratio(x_mm, 1000), fp::from_ratio(15, 1000), fp_zero };
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
        if (kin) g_comps.set_field(u32(T_RIGIDBODY), b, 1, 1000);
        g_comps.set_field(u32(T_RIGIDBODY), b, 9, 1000);              // start_asleep
        g_comps.attach(u32(T_COLLIDER), b);
        g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
        return b;
    };
    const i32 a = body(-1000, false), b = body(1000, false), k = body(0, true);
    scene_finish();
    g_engine.reset_sim();
    auto stamped = [](i32 e) {
        const RigidBodyState* r = rigidbody_c(e);
        const Transform& lt = g_entities.local(e);
        return r && r->has_last && r->lpx == lt.pos.x.raw && r->lpy == lt.pos.y.raw && r->lpz == lt.pos.z.raw &&
               r->lqx == lt.rot.x.raw && r->lqy == lt.rot.y.raw && r->lqz == lt.rot.z.raw && r->lqw == lt.rot.w.raw;
    };
    if (!stamped(a) || !stamped(b)) return "a dynamic body as built does not have its pose as its last pose";
    if (rigidbody_c(k)->has_last) return "a kinematic body as built was stamped";
    std::vector<u8> before(sizeof(RigidBodyState));
    std::memcpy(before.data(), rigidbody_c(a), sizeof(RigidBodyState));
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    tick(); tick();
    if (std::memcmp(before.data(), rigidbody_c(a), sizeof(RigidBodyState)) != 0) return "a body built at rest was written back by the pass";
    if (!world_rb_asleep(a)) return "a body built at rest woke";
    // a direct write to a never-stepped sleeper's transform (no verb): it is woken and falls to the floor
    g_entities.local(b).pos.y = fp::from_ratio(315, 1000);
    g_entities.update_world();
    for (int n = 0; n < 30; ++n) tick();
    if (g_entities.world(b).pos.y > fp::from_ratio(30, 1000)) return "a sleeper never stepped, lifted 30 cm by a direct write, hung in the air";
    if (g_entities.world(b).pos.y < fp::from_ratio(5, 1000)) return "a sleeper dropped by a direct write ended in the floor";
    return nullptr;
}

// ANY OLD OVERLAP, NO FASTER THAN 1 M/S (RbConfig::depen_max, 2026-12-04, late-join's set-down trace: a letter
// set down into a neighbour flung both 19 m into the next region). Three pairs, each a body put 25 mm into another
// that lies on the floor: one set down onto it from above, both awake (never asleep: no RB_OVERLAP_SLOW); one
// teleported down into a sleeper (world_teleport: awake, no RB_OVERLAP_SLOW); one put 30 mm into it from the side,
// both awake. With no limit the one from above leaves at 25 mm / h, over 5 m/s, and flies more than a metre.
// Now no body passes the cap (1 m/s, a little more for gravity) or hops more than 8 cm above where it comes to rest (7 cm now; 32 cm, at 2.2 m/s, with
// no limit), and each pair ends on the
// floor at rest, within 20 cm of where it was put.
static const char* depen_cap_check() {
    using namespace game;
    scene_new("Depen");
    const i32 floor_e = g_entities.create(EntityPool::ROOT);
    g_comps.attach(u32(T_COLLIDER), floor_e);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 3, 10000); g_comps.set_field(u32(T_COLLIDER), floor_e, 4, 50);
    g_comps.set_field(u32(T_COLLIDER), floor_e, 5, 10000);
    g_entities.local(floor_e).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
    auto body = [](int x_mm, int y_mm, int z_mm, bool asleep) {
        const i32 b = g_entities.create(EntityPool::ROOT);
        g_entities.local(b).pos = { fp::from_ratio(x_mm, 1000), fp::from_ratio(y_mm, 1000), fp::from_ratio(z_mm, 1000) };
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
        if (asleep) g_comps.set_field(u32(T_RIGIDBODY), b, 9, 1000);
        g_comps.attach(u32(T_COLLIDER), b);
        g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
        return b;
    };
    // (a body 30 mm thick lies with its centre 15 mm up; one at 20 mm over it is 25 mm into it)
    const i32 a = body(0, 15, 0, false), b = body(20, 20, 10, false);                 // set down from above, awake
    const i32 s = body(0, 15, 2000, true), t = body(0, 15, 4000, true);                // t teleported into s below
    const i32 u = body(0, 15, -2000, false), v = body(190, 15, -2000, false);          // from the side, awake
    scene_finish();
    g_engine.reset_sim();
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    world_teleport(t, -1, Vec3fp{ fp::from_ratio(20, 1000), fp::from_ratio(20, 1000), fp::from_ratio(2010, 1000) },
                   Quatfp{ fp_zero, fp_zero, fp_zero, fp_one }, false);
    const i32 all[6] = { a, b, s, t, u, v };
    Vec3fp put[6];
    fp top[6];
    for (int k = 0; k < 6; ++k) { put[k] = g_entities.world(all[k]).pos; top[k] = put[k].y; }
    fp fastest = fp_zero;
    for (int n = 0; n < 60; ++n) {
        tick();
        for (int k = 0; k < 6; ++k) {
            const fp sp = fp_length(world_rb_velocity(all[k]));
            if (sp > fastest) fastest = sp;
            if (g_entities.world(all[k]).pos.y > top[k]) top[k] = g_entities.world(all[k]).pos.y;
        }
    }
    static char why[200];
    if (fastest > fp::from_ratio(12, 10)) {
        std::snprintf(why, sizeof why, "a body pushed out of 25-30 mm of overlap reached %.2f m/s (cap 1)", fastest.to_float_presentation_only());
        return why;
    }
    for (int k = 0; k < 6; ++k) {
        const Vec3fp p = g_entities.world(all[k]).pos;
        // (how high it went above where it came to rest: its hop, not the way out of the overlap)
        if (top[k] - p.y > fp::from_ratio(8, 100)) {
            std::snprintf(why, sizeof why, "a body pushed out of an overlap hopped %.3f m above where it came to rest", (top[k] - p.y).to_float_presentation_only());
            return why;
        }
        if (p.y < fp::from_ratio(5, 1000) || p.y > fp::from_ratio(60, 1000)) return "a body pushed out of an overlap did not end on the floor or the body under it";
        if (fp_length(Vec3fp{ p.x - put[k].x, fp_zero, p.z - put[k].z }) > fp::from_ratio(2, 10)) return "a body pushed out of an overlap ended more than 20 cm from where it was put";
        if (fp_length(world_rb_velocity(all[k])) > fp::from_ratio(5, 100)) return "a body pushed out of an overlap was still moving 2 s on";
    }
    return nullptr;
}

// A HELD BODY CARRIED THROUGH A DOOR, THEN LET GO (2026-12-04: after the drop the body snapped
// back to its pre-door hand pose in the old region). Two regions 80 m apart, residency on. The player holds a body in
// region 0 and walks to region 1; the body is teleported after it (lag ticks later: 0, the same tick, or long enough
// for region 0 to be stored with the body still in it), held a few ticks there, then let go. It must fall where it
// was let go, in region 1, never go back to region 0.
// A PUSHED BODY MOVES (round 41: a body in a resident, awake region given 3.35 m/s, then 6.63 by
// hand, moved 0.00 m in 15 ticks and never slept). Two regions, residency on, a row of bodies asleep in region 1;
// `cycles` times the player leaves region 1 until it is stored and comes back until it is loaded again; then,
// `after` ticks later, the middle body is pushed as the game pushes (velocity plus the push, and a wake).
// It must move.
static const char* push_check_one(int cycles, int after, bool restore, bool verbose) {
    using namespace game;
    const int GRACE = 8;
    world_residency_set(true, GRACE);
    scene_new("Push");
    i32 regions[2];
    for (int r = 0; r < 2; ++r) {
        regions[r] = g_entities.create(EntityPool::ROOT);
        g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), regions[r]);
        g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
        g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
        const i32 f = g_entities.create(regions[r]);
        g_entities.local(f).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
        g_comps.attach(u32(T_COLLIDER), f);
        g_comps.set_field(u32(T_COLLIDER), f, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), f, 3, 25000); g_comps.set_field(u32(T_COLLIDER), f, 4, 50);
        g_comps.set_field(u32(T_COLLIDER), f, 5, 25000);
    }
    i32 bodies[5];
    for (int k = 0; k < 5; ++k) {
        const i32 b = g_entities.create(regions[1]);
        g_entities.local(b).pos = { fp::from_ratio(k * 200 - 400, 1000), fp::from_ratio(15, 1000), fp::from_int(1) };
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
        g_comps.set_field(u32(T_RIGIDBODY), b, 9, 1000);
        g_comps.attach(u32(T_COLLIDER), b);
        g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
        bodies[k] = b;
    }
    const i32 body = bodies[2];
    const i32 pl = g_entities.create(EntityPool::ROOT);
    g_entities.local(pl).pos = { fp::from_int(80), fp_one, fp_zero };
    world_region_set_occupant(pl, true);
    scene_finish();
    g_engine.reset_sim();
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    auto say = [&](const char* when) {
        if (!verbose) return;
        const Vec3fp p = g_entities.world(body).pos;
        RigidBodyState r{};
        const bool live = rigidbody_c(body) != nullptr;
        if (live) r = *rigidbody_c(body);
        std::printf("PUSH cycles %d after %d %s: body %.3f %.3f %.3f, v %.2f, live %d, awake %d, wake %d, kin %d, region1 resident %d\n", cycles, after, when,
                    p.x.to_float_presentation_only(), p.y.to_float_presentation_only(), p.z.to_float_presentation_only(),
                    fp_length(v3raw(r.vx, r.vy, r.vz)).to_float_presentation_only(), live ? 1 : 0, int(r.awake), int(r.wake), int(r.kinematic),
                    world_region_resident(regions[1]) ? 1 : 0);
    };
    for (int n = 0; n < 60; ++n) tick();                    // asleep where they lie
    for (int c = 0; c < cycles; ++c) {
        g_entities.local(pl).pos = { fp_zero, fp_one, fp_zero };
        for (int n = 0; n < GRACE + 4; ++n) tick();
        if (world_region_resident(regions[1])) return "set-up: region 1 should be stored with the player away";
        g_entities.local(pl).pos = { fp::from_int(80), fp_one, fp_zero };
        tick();
        if (!world_region_resident(regions[1])) return "set-up: region 1 should be loaded with the player back";
    }
    if (restore) {                                          // the slice's inside-statics check: a snapshot, ticks, back
        const int sn = bliss_snapshot_write();
        if (sn <= 0) return "set-up: the snapshot was not written";
        std::vector<u8> snap(bliss_snapshot_buffer(), bliss_snapshot_buffer() + sn);
        for (int n = 0; n < 5; ++n) tick();
        std::memcpy(bliss_snapshot_buffer(), snap.data(), snap.size());
        if (!bliss_snapshot_restore(sn)) return "set-up: the snapshot was not restored";
        tick();
        if (verbose) std::printf("PUSH after the restore: awake %d, deferred %d, stepped %d, budgets hit %d\n",
                                 bliss_physics_stat(1), bliss_physics_stat(14), bliss_physics_stat(15), bliss_physics_stat(10));
    }
    for (int n = 0; n < after; ++n) tick();
    say("before the push");
    const Vec3fp p0 = g_entities.world(body).pos;
    world_rb_set_velocity(body, world_rb_velocity(body) + Vec3fp{ fp::from_int(3), fp::from_ratio(15, 10), fp_zero });
    world_rb_wake(body);
    say("pushed");
    for (int n = 0; n < 15; ++n) { tick(); if (n < 3 || n == 14) say("after the push"); }
    const Vec3fp p1 = g_entities.world(body).pos;
    if (fp_length(Vec3fp{ p1.x - p0.x, fp_zero, p1.z - p0.z }) < fp::from_ratio(2, 10)) return "a body pushed at 3 m/s did not move";
    return nullptr;
}
// SLOTTED BODIES STAY FROZEN (2026-12-06, round 41: a toppled rack's six bodies came up mode SLOTTED but not frozen
// and slid 0.3 m down the tilted rack). Two regions, residency on; in region 1 four bodies frozen 0.3 m above a board
// tilted 25 degrees (thawed, any one falls). `how`: 0 frozen live, the region then stored and loaded; 1 frozen while
// the region is stored (into its record), then loaded; 2 frozen live, a snapshot written, the region stored, the snapshot
// restored; 3 frozen while stored, a snapshot written and restored, then loaded. On the first tick the region is back
// every body must read frozen, and 30 ticks on stand where it was frozen. 4 and 5: the scene BOOTED from its .bsb
// (each region's physics built by the loader into its record, every region stored), the bodies frozen into those records
// before the first tick (4) or after it (5), then the region loaded.
static const char* freeze_check_one(int how, bool verbose) {
    using namespace game;
    const int GRACE = 8;
    world_residency_set(true, GRACE);
    scene_new("Freeze");
    i32 regions[2];
    for (int r = 0; r < 2; ++r) {
        regions[r] = g_entities.create(EntityPool::ROOT);
        g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), regions[r]);
        g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
        g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
        const i32 f = g_entities.create(regions[r]);
        g_entities.local(f).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
        g_comps.attach(u32(T_COLLIDER), f);
        g_comps.set_field(u32(T_COLLIDER), f, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), f, 3, 25000); g_comps.set_field(u32(T_COLLIDER), f, 4, 50);
        g_comps.set_field(u32(T_COLLIDER), f, 5, 25000);
    }
    const Quatfp tilt = q_from_axis_angle(Vec3fp{ fp_zero, fp_zero, fp_one }, bam32(298261617u));   // 25 degrees
    const i32 board = g_entities.create(regions[1]);
    g_entities.local(board).pos = { fp_zero, fp::from_ratio(5, 10), fp::from_int(1) };
    g_entities.local(board).rot = tilt;
    g_comps.attach(u32(T_COLLIDER), board);
    g_comps.set_field(u32(T_COLLIDER), board, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), board, 3, 1000); g_comps.set_field(u32(T_COLLIDER), board, 4, 20);
    g_comps.set_field(u32(T_COLLIDER), board, 5, 400);
    i32 bodies[4];
    for (int k = 0; k < 4; ++k) {
        const i32 b = g_entities.create(regions[1]);
        g_entities.local(b).pos = { fp::from_ratio(k * 200 - 300, 1000), fp::from_ratio(15, 1000), fp::from_int(1) };
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
        g_comps.attach(u32(T_COLLIDER), b);
        g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
        bodies[k] = b;
        char nm[16]; std::snprintf(nm, sizeof nm, "fbody %d", k);
        g_entities.set_name_idx(b, g_table.add_str(nm));
    }
    i32 pl = g_entities.create(EntityPool::ROOT);
    g_entities.set_name_idx(pl, g_table.add_str("fplayer"));
    const bool away = how != 0 && how != 2;
    g_entities.local(pl).pos = { fp::from_int(away ? 0 : 80), fp_one, fp_zero };
    world_region_set_occupant(pl, true);
    scene_finish();
    if (how >= 4) {                                         // booted from the .bsb: every region stored by the loader
        const int n = bliss_bsb_write();
        if (n <= 0) return "set-up: the .bsb was not written";
        std::vector<u8> bsb(g_bsb, g_bsb + n);
        std::memcpy(g_bsb, bsb.data(), bsb.size());
        if (!bliss_bsb_load(n)) return "set-up: the .bsb did not load";
        for (u32 i = 0, m = g_comps.instance_count(u32(T_REGION)); i < m && i < 2; ++i) regions[i] = g_comps.instance_entity(u32(T_REGION), i);
        std::vector<i32> st;
        for (i32 c = g_entities.first_child(EntityPool::ROOT); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st.push_back(c);
        int found = 0;
        while (!st.empty()) {
            const i32 e = st.back(); st.pop_back();
            const char* nm = g_table.get_str(u32(g_entities.name_idx(e)));
            if (!std::strcmp(nm, "fplayer")) { pl = e; ++found; }
            if (!std::strncmp(nm, "fbody ", 6)) { bodies[nm[6] - '0'] = e; ++found; }
            for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st.push_back(c);
        }
        if (found != 5) return "set-up: the scene came back wrong from its .bsb";
        if (bliss_physics_stored_regions() != 2) return "set-up: the boot did not store both regions";
    }
    g_engine.reset_sim();
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    if (how != 4) for (int n = 0; n < GRACE + 4; ++n) tick();
    if (away == world_region_resident(regions[1])) return "set-up: region 1 is not stored/resident as the case needs";
    Vec3fp at[4];
    for (int k = 0; k < 4; ++k) {                           // 0.3 m over the tilted board, turned with it
        at[k] = Vec3fp{ fp::from_int(80) + fp::from_ratio(k * 150 - 225, 1000), fp::from_ratio(8, 10), fp::from_int(1) };
        world_rb_freeze(bodies[k], at[k], tilt);
    }
    auto frozen_all = [&]() { for (int k = 0; k < 4; ++k) if (!world_rb_frozen(bodies[k])) return k; return -1; };
    if (frozen_all() >= 0) return "a body just frozen does not read frozen";
    std::vector<u8> snap;
    auto write = [&]() {
        const int sn = bliss_snapshot_write();
        if (sn > 0) snap.assign(bliss_snapshot_buffer(), bliss_snapshot_buffer() + sn);
        return sn > 0;
    };
    auto restore = [&]() {
        std::memcpy(bliss_snapshot_buffer(), snap.data(), snap.size());
        return bliss_snapshot_restore(int(snap.size()));
    };
    if (how == 2 && !write()) return "set-up: the snapshot was not written";
    if (how == 3) { tick(); if (!write()) return "set-up: the snapshot was not written"; for (int n = 0; n < 3; ++n) tick(); if (!restore()) return "set-up: the snapshot was not restored"; }
    if (!away) {                                            // the player leaves: region 1 stored
        g_entities.local(pl).pos = { fp_zero, fp_one, fp_zero };
        for (int n = 0; n < GRACE + 4; ++n) tick();
        if (world_region_resident(regions[1])) return "set-up: region 1 should be stored with the player away";
        if (frozen_all() >= 0) return "a frozen body in a stored region does not read frozen";
        if (how == 2 && !restore()) return "set-up: the snapshot was not restored";
    }
    g_entities.local(pl).pos = { fp::from_int(80), fp_one, fp_zero };
    tick();
    if (!world_region_resident(regions[1])) return "set-up: region 1 should be loaded with the player there";
    static char why[200];
    if (const int k = frozen_all(); k >= 0) {
        std::snprintf(why, sizeof why, "body %d was not frozen on the first tick its region was back", k);
        return why;
    }
    for (int n = 0; n < 30; ++n) tick();
    for (int k = 0; k < 4; ++k) {
        const fp d = fp_length(g_entities.world(bodies[k]).pos - at[k]);
        if (verbose) std::printf("FREEZE how %d: body %d frozen %d, %.3f m from where it was frozen\n", how, k, world_rb_frozen(bodies[k]) ? 1 : 0, d.to_float_presentation_only());
        if (!world_rb_frozen(bodies[k]) || d > fp::from_ratio(5, 1000)) {
            std::snprintf(why, sizeof why, "body %d, frozen 0.3 m over a tilted board, is %s and %.3f m from where it was frozen", k,
                          world_rb_frozen(bodies[k]) ? "frozen" : "thawed", d.to_float_presentation_only());
            return why;
        }
    }
    return nullptr;
}
static const char* freeze_check() {
    const bool verbose = std::getenv("BLISS_PUSH_VERBOSE") != nullptr;
    static char why[260];
    static const char* name[6] = { "frozen live, stored, loaded", "frozen while stored, loaded", "frozen live, a snapshot, stored, restored",
                                   "frozen while stored, a snapshot restored, loaded", "booted from the .bsb, frozen before the first tick, loaded",
                                   "booted from the .bsb, frozen after a few ticks, loaded" };
    for (int how = 0; how < 6; ++how)
        if (const char* w = freeze_check_one(how, verbose)) {
            std::snprintf(why, sizeof why, "%s (%s)", w, name[how]);
            game::world_residency_set(false, 8);
            return why;
        }
    game::world_residency_set(false, 8);
    return nullptr;
}
// A STORED READ IS A LIVE READ (2026-12-07: world_rb_* on a stored region's body unpacked the whole region
// every call; now once, kept until its bytes change). Four bodies in region 1: two frozen, two asleep on the floor.
// Their world_rb_frozen / _kinematic / _asleep / _velocity / _angular_velocity, read live, must read the same
// once the region is stored, from the kept unpack and the old unpack-every-call way alike; verbs on the stored
// bodies (a thaw, a freeze) must show at once (the kept bytes refreshed, never stale); the region loaded must
// read live as it read stored; and stored again, the same again. offload: the records out of the heap, as on
// the web (the unpack path); else in it (no unpack at all). 16 stored reads cost at most one unpack.
static const char* stored_read_check_one(bool offload, bool verbose) {
    using namespace game;
    const int GRACE = 8;
    bliss_residency_offload_test(offload ? 1 : 0);
    world_residency_set(true, GRACE);
    scene_new("StoredRead");
    i32 regions[2];
    for (int r = 0; r < 2; ++r) {
        regions[r] = g_entities.create(EntityPool::ROOT);
        g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), regions[r]);
        g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
        g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
        const i32 f = g_entities.create(regions[r]);
        g_entities.local(f).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
        g_comps.attach(u32(T_COLLIDER), f);
        g_comps.set_field(u32(T_COLLIDER), f, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), f, 3, 25000); g_comps.set_field(u32(T_COLLIDER), f, 4, 50);
        g_comps.set_field(u32(T_COLLIDER), f, 5, 25000);
    }
    i32 bodies[4];
    for (int k = 0; k < 4; ++k) {                           // 0.6 m apart: none touches another
        const i32 b = g_entities.create(regions[1]);
        g_entities.local(b).pos = { fp::from_ratio(k * 600 - 900, 1000), fp::from_ratio(15, 1000), fp::from_int(1) };
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
        g_comps.attach(u32(T_COLLIDER), b);
        g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
        bodies[k] = b;
    }
    const i32 pl = g_entities.create(EntityPool::ROOT);
    g_entities.local(pl).pos = { fp::from_int(80), fp_one, fp_zero };
    world_region_set_occupant(pl, true);
    scene_finish();
    g_engine.reset_sim();
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    static char why[220];
    struct Look { bool frozen, kin, asleep; Vec3fp v, w; };
    auto look = [&](int k) { const i32 b = bodies[k]; return Look{ world_rb_frozen(b), world_rb_kinematic(b), world_rb_asleep(b), world_rb_velocity(b), world_rb_angular_velocity(b) }; };
    auto same = [](const Look& a, const Look& b) { return a.frozen == b.frozen && a.kin == b.kin && a.asleep == b.asleep && a.v == b.v && a.w == b.w; };
    auto say = [&](const char* when, int k, const Look& a, const Look& b) {
        std::snprintf(why, sizeof why, "%s: body %d reads frozen %d kinematic %d asleep %d v %.4f, where it read frozen %d kinematic %d asleep %d v %.4f",
                      when, k, a.frozen, a.kin, a.asleep, fp_length(a.v).to_float_presentation_only(), b.frozen, b.kin, b.asleep,
                      fp_length(b.v).to_float_presentation_only());
        return why;
    };
    auto unpacks = []() { return bliss_residency_unpacks(2 * 6 + 1); };     // all of them, every caller
    auto leave = [&]() -> const char* {
        g_entities.local(pl).pos = { fp_zero, fp_one, fp_zero };
        for (int n = 0; n < GRACE + 4; ++n) tick();
        return world_region_resident(regions[1]) ? "set-up: region 1 should be stored with the player away" : nullptr;
    };
    auto come_back = [&]() -> const char* {
        g_entities.local(pl).pos = { fp::from_int(80), fp_one, fp_zero };
        tick();
        return world_region_resident(regions[1]) ? nullptr : "set-up: region 1 should be loaded with the player there";
    };
    // stored: every body reads as `want`, from the kept unpack and the old way alike, 20 reads at most one unpack
    auto stored_reads = [&](const char* when, const Look* want) -> const char* {
        const double u0 = unpacks();
        Look got[4];
        for (int k = 0; k < 4; ++k) got[k] = look(k);
        const double used = unpacks() - u0;
        if (used > (offload ? 1.0 : 0.0)) {
            std::snprintf(why, sizeof why, "%s: 20 stored reads unpacked the region %.0f times (at most %d)", when, used, offload ? 1 : 0);
            return why;
        }
        bliss_residency_peek_nocache(1);
        Look old[4];
        for (int k = 0; k < 4; ++k) old[k] = look(k);
        bliss_residency_peek_nocache(0);
        for (int k = 0; k < 4; ++k) {
            if (!same(got[k], old[k])) return say(when, k, got[k], old[k]);
            if (want && !same(got[k], want[k])) return say(when, k, got[k], want[k]);
        }
        if (verbose) std::printf("STORED READ %s (offload %d): 20 reads, %.0f unpacks\n", when, offload ? 1 : 0, used);
        return nullptr;
    };
    for (int n = 0; n < 60; ++n) tick();                    // the bodies settle and sleep
    world_rb_freeze(bodies[0], g_entities.world(bodies[0]).pos, g_entities.world(bodies[0]).rot);
    world_rb_freeze(bodies[2], g_entities.world(bodies[2]).pos, g_entities.world(bodies[2]).rot);
    tick();
    Look live[4];
    for (int k = 0; k < 4; ++k) live[k] = look(k);
    if (!live[0].frozen || !live[2].frozen || live[1].frozen || !live[1].asleep || !live[3].asleep) return "set-up: the bodies are not two frozen and two asleep";
    if (const char* w = leave()) return w;
    if (const char* w = stored_reads("stored", live)) return w;
    // verbs on the stored bodies: the record rewritten and sent out again, the kept unpack must not answer
    world_rb_unfreeze(bodies[2]);
    world_rb_freeze(bodies[3], g_entities.world(bodies[3]).pos, g_entities.world(bodies[3]).rot);
    if (world_rb_frozen(bodies[2])) return "stored: a body thawed in its stored region still reads frozen (the old bytes kept)";
    if (!world_rb_frozen(bodies[3])) return "stored: a body frozen in its stored region does not read frozen (the old bytes kept)";
    Look edited[4];
    for (int k = 0; k < 4; ++k) edited[k] = look(k);
    if (const char* w = stored_reads("stored, a thaw and a freeze after", edited)) return w;
    if (const char* w = come_back()) return w;
    for (int k = 0; k < 4; ++k) {                           // loaded: the frozen ones as they read stored
        const Look l = look(k);
        if (l.frozen != edited[k].frozen || l.kin != edited[k].kin) return say("loaded", k, l, edited[k]);
    }
    for (int n = 0; n < 60; ++n) tick();                    // the thawed one sleeps again
    Look live2[4];
    for (int k = 0; k < 4; ++k) live2[k] = look(k);
    if (const char* w = leave()) return w;                  // stored again: a new send-out, the kept unpack refreshed
    if (const char* w = stored_reads("stored again", live2)) return w;
    if (bliss_residency_unpacks(2 * 6 + 4) != 0) return "an entry was found by walking its region: the keys' offsets were stale";
    return nullptr;
}
static const char* stored_read_check() {
    const bool verbose = std::getenv("BLISS_PUSH_VERBOSE") != nullptr;
    static char why[260];
    for (int offload : { 1, 0 })
        if (const char* w = stored_read_check_one(offload != 0, verbose)) {
            std::snprintf(why, sizeof why, "%s (records %s the heap)", w, offload ? "out of" : "in");
            bliss_residency_offload_test(0);
            bliss_residency_peek_nocache(0);
            game::world_residency_set(false, 8);
            return why;
        }
    bliss_residency_offload_test(0);
    game::world_residency_set(false, 8);
    return nullptr;
}
static const char* push_check() {
    const bool verbose = std::getenv("BLISS_PUSH_VERBOSE") != nullptr;
    static char why[160];
    for (int restore : { 0, 1 })
        for (int cycles : { 0, 1, 2 })
            for (int after : { 0, 1, 3, 40 })
                if (const char* w = push_check_one(cycles, after, restore != 0, verbose)) {
                    std::snprintf(why, sizeof why, "%s (region stored and loaded %d times, pushed %d ticks after%s)", w, cycles, after,
                                  restore ? ", after a snapshot restore" : "");
                    return why;
                }
    game::world_residency_set(false, 8);
    return nullptr;
}
// AN ISLAND BIGGER THAN THE SETTLE BUDGET takes turns inside (round 41): a tower of ten bodies,
// all awake, the budget 3; the top (last-index) one is pushed at 3 m/s and must move (a deferred body keeps
// its velocity and stands still: deferred for good, it would look exactly like the stuck pushed body).
// HELD: a body held 2 m off as well, its own island first every tick (a held body's wait is the highest);
// the tower behind it must still be split into what is left of the budget (2026-12-06: it was split only
// when it came first, so behind the player's held body the pile never moved).
static const char* island_turns_one(bool held, bool verbose) {
    using namespace game;
    world_residency_set(false, 8);
    scene_new("Island");
    const i32 f = g_entities.create(EntityPool::ROOT);
    g_entities.local(f).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
    g_comps.attach(u32(T_COLLIDER), f);
    g_comps.set_field(u32(T_COLLIDER), f, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), f, 3, 25000); g_comps.set_field(u32(T_COLLIDER), f, 4, 50);
    g_comps.set_field(u32(T_COLLIDER), f, 5, 25000);
    const int N = 10;
    i32 bodies[N];
    for (int k = 0; k < N; ++k) {
        const i32 b = g_entities.create(EntityPool::ROOT);
        g_entities.local(b).pos = { fp_zero, fp::from_ratio(15 + k * 30, 1000), fp_zero };   // a tower
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
        g_comps.set_field(u32(T_RIGIDBODY), b, 9, 1000);
        g_comps.attach(u32(T_COLLIDER), b);
        g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
        bodies[k] = b;
    }
    i32 hb = -1;
    if (held) {
        hb = g_entities.create(EntityPool::ROOT);
        g_entities.local(hb).pos = { fp::from_int(2), fp::from_ratio(15, 1000), fp_zero };
        g_comps.attach(u32(T_RIGIDBODY), hb);
        g_comps.set_field(u32(T_RIGIDBODY), hb, 0, 250);
        g_comps.set_field(u32(T_RIGIDBODY), hb, 9, 1000);
        g_comps.attach(u32(T_COLLIDER), hb);
        g_comps.set_field(u32(T_COLLIDER), hb, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), hb, 3, 110); g_comps.set_field(u32(T_COLLIDER), hb, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), hb, 5, 80);
    }
    scene_finish();
    g_engine.reset_sim();
    const u32 was = g_physics_awake_budget;
    g_physics_awake_budget = 3;
    if (held) {
        const Vec3fp at = g_entities.world(hb).pos + Vec3fp{ fp_zero, fp::from_ratio(5, 10), fp_zero };
        if (!world_rb_hold(hb, g_entities.world(hb).pos, at, nullptr, WorldHold{})) { g_physics_awake_budget = was; return "set-up: the held body could not be held"; }
    }
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    tick();
    for (int k = 0; k < N; ++k) {                           // all awake, shuffling against each other
        world_rb_set_velocity(bodies[k], Vec3fp{ fp::from_ratio(k % 2 ? 1 : -1, 10), fp_zero, fp_zero });
        world_rb_wake(bodies[k]);
    }
    tick();
    const i32 body = bodies[N - 1];
    const Vec3fp p0 = g_entities.world(body).pos;
    world_rb_set_velocity(body, world_rb_velocity(body) + Vec3fp{ fp::from_int(3), fp::from_ratio(15, 10), fp_zero });
    world_rb_wake(body);
    int most_deferred = 0;
    for (int n = 0; n < 15; ++n) { tick(); if (bliss_physics_stat(14) > most_deferred) most_deferred = bliss_physics_stat(14); }
    const Vec3fp p1 = g_entities.world(body).pos;
    const fp moved = fp_length(Vec3fp{ p1.x - p0.x, fp_zero, p1.z - p0.z });
    if (verbose) std::printf("ISLAND%s: the pushed body moved %.3f m in 15 ticks; at most %d deferred in a tick\n",
                             held ? " (one held)" : "", moved.to_float_presentation_only(), most_deferred);
    if (held) world_rb_release(hb);
    g_physics_awake_budget = was;
    if (most_deferred == 0) return "set-up: the settle budget deferred nothing (the row is not one island over the budget)";
    if (moved < fp::from_ratio(2, 10)) return "a body pushed at 3 m/s in an island bigger than the settle budget did not move";
    return nullptr;
}
static const char* island_turns_check(bool verbose) {
    static char why[256];
    for (int held : { 0, 1 })
        if (const char* w = island_turns_one(held != 0, verbose)) {
            std::snprintf(why, sizeof why, "%s%s", w, held ? " (with a body held elsewhere)" : "");
            return why;
        }
    return nullptr;
}
// MORE BODIES TO STEP THAN physics_bodies (round 41 suspect): ten bodies apart on the floor, all
// awake, the solver's body budget lowered to 4; the last one is pushed at 3 m/s. It must move.
static const char* body_cap_check(bool verbose) {
    using namespace game;
    world_residency_set(false, 8);
    scene_new("Cap");
    const i32 f = g_entities.create(EntityPool::ROOT);
    g_entities.local(f).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
    g_comps.attach(u32(T_COLLIDER), f);
    g_comps.set_field(u32(T_COLLIDER), f, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), f, 3, 25000); g_comps.set_field(u32(T_COLLIDER), f, 4, 50);
    g_comps.set_field(u32(T_COLLIDER), f, 5, 25000);
    const int N = 10;
    i32 bodies[N];
    for (int k = 0; k < N; ++k) {
        const i32 b = g_entities.create(EntityPool::ROOT);
        g_entities.local(b).pos = { fp::from_int(k), fp::from_ratio(15, 1000), fp_zero };
        g_comps.attach(u32(T_RIGIDBODY), b);
        g_comps.set_field(u32(T_RIGIDBODY), b, 0, 250);
        g_comps.set_field(u32(T_RIGIDBODY), b, 9, 1000);
        g_comps.attach(u32(T_COLLIDER), b);
        g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), b, 3, 110); g_comps.set_field(u32(T_COLLIDER), b, 4, 15);
        g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
        bodies[k] = b;
    }
    scene_finish();
    g_engine.reset_sim();
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    tick();
    const u32 was = g_rb_body_cap;
    g_rb_body_cap = 4;
    for (int k = 0; k < N; ++k) {                           // all awake, sliding slowly
        world_rb_set_velocity(bodies[k], Vec3fp{ fp_zero, fp_zero, fp::from_ratio(5, 100) });
        world_rb_wake(bodies[k]);
    }
    tick();
    const i32 body = bodies[N - 1];
    const Vec3fp p0 = g_entities.world(body).pos;
    world_rb_set_velocity(body, world_rb_velocity(body) + Vec3fp{ fp::from_int(3), fp::from_ratio(15, 10), fp_zero });
    world_rb_wake(body);
    int hit = 0;
    for (int n = 0; n < 15; ++n) { tick(); hit |= bliss_physics_stat(10); }
    const Vec3fp p1 = g_entities.world(body).pos;
    const fp moved = fp_length(Vec3fp{ p1.x - p0.x, fp_zero, p1.z - p0.z });
    if (verbose) std::printf("CAP: the pushed body moved %.3f m in 15 ticks, v %.2f; budgets hit %d\n", moved.to_float_presentation_only(),
                             fp_length(world_rb_velocity(body)).to_float_presentation_only(), hit);
    g_rb_body_cap = was;
    if (!(hit & 1)) return "set-up: the body budget was not hit";
    if (moved < fp::from_ratio(2, 10)) return "a body pushed at 3 m/s with more bodies to step than physics_bodies did not move";
    return nullptr;
}
static const char* carry_check_one(int lag, int drop, bool verbose) {
    using namespace game;
    const int GRACE = 8;
    world_residency_set(true, GRACE);
    scene_new("Carry");
    i32 regions[2];
    for (int r = 0; r < 2; ++r) {
        regions[r] = g_entities.create(EntityPool::ROOT);
        g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), regions[r]);
        g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
        g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
        const i32 f = g_entities.create(regions[r]);
        g_entities.local(f).pos = { fp_zero, fp::from_ratio(-50, 1000), fp_zero };
        g_comps.attach(u32(T_COLLIDER), f);
        g_comps.set_field(u32(T_COLLIDER), f, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), f, 3, 25000); g_comps.set_field(u32(T_COLLIDER), f, 4, 50);
        g_comps.set_field(u32(T_COLLIDER), f, 5, 25000);
    }
    const i32 body = g_entities.create(regions[0]);
    g_entities.local(body).pos = { fp_zero, fp::from_ratio(15, 1000), fp::from_int(1) };
    g_comps.attach(u32(T_RIGIDBODY), body);
    g_comps.set_field(u32(T_RIGIDBODY), body, 0, 250);
    g_comps.set_field(u32(T_RIGIDBODY), body, 9, 1000);
    g_comps.attach(u32(T_COLLIDER), body);
    g_comps.set_field(u32(T_COLLIDER), body, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), body, 3, 110); g_comps.set_field(u32(T_COLLIDER), body, 4, 15);
    g_comps.set_field(u32(T_COLLIDER), body, 5, 80);
    const i32 pl = g_entities.create(EntityPool::ROOT);
    g_entities.local(pl).pos = { fp_zero, fp_one, fp_zero };
    world_region_set_occupant(pl, true);
    scene_finish();
    g_engine.reset_sim();
    auto tick = []() { const u64 t0 = g_engine.current_tick(); for (int n = 0; n < 8 && g_engine.current_tick() == t0; ++n) bliss_frame(1000.0 / 30.0); };
    auto say = [&](const char* when) {
        if (!verbose) return;
        const Vec3fp p = g_entities.world(body).pos;
        RigidBodyState r{};
        const bool live = rigidbody_c(body) != nullptr;
        if (live) r = *rigidbody_c(body);
        std::printf("CARRY drop %d lag %d %s: body %.2f %.2f %.2f, in region %d, live %d, hold %d, region0 resident %d region1 resident %d\n", drop, lag, when,
                    p.x.to_float_presentation_only(), p.y.to_float_presentation_only(), p.z.to_float_presentation_only(),
                    region_of(body) == regions[0] ? 0 : region_of(body) == regions[1] ? 1 : -1, live ? 1 : 0, live ? int(r.hold_on) : -1,
                    world_region_resident(regions[0]) ? 1 : 0, world_region_resident(regions[1]) ? 1 : 0);
    };
    for (int n = 0; n < GRACE + 4; ++n) tick();
    if (!world_region_resident(regions[0]) || world_region_resident(regions[1])) return "set-up: region 0 should be resident and region 1 stored";
    const Vec3fp hand0{ fp_zero, fp::from_ratio(12, 10), fp::from_ratio(6, 10) };
    if (!world_rb_hold(body, g_entities.world(body).pos, hand0, nullptr, WorldHold{})) return "set-up: the body could not be held";
    for (int n = 0; n < 20; ++n) tick();
    say("held in region 0");
    // through the door: the player to region 1 now, the body `lag` ticks later (held at the old hand meanwhile)
    g_entities.local(pl).pos = { fp::from_int(80), fp_one, fp_zero };
    const Vec3fp hand1{ fp::from_int(80), fp::from_ratio(12, 10), fp::from_ratio(6, 10) };
    for (int n = 0; n < lag; ++n) { world_rb_hold_move(body, hand0, nullptr); tick(); }
    say("before the body's teleport");
    world_teleport(body, regions[1], hand1, g_entities.world(body).rot, drop == 0);
    for (int n = 0; n < 6; ++n) { world_rb_hold_move(body, hand1, nullptr); tick(); }
    say("held in region 1");
    world_rb_release(body);
    if (drop > 0) world_rb_wake(body);                  // the game's let-go (hold_end): release, then wake
    if (drop == 1) {                                    // set down where it is: stilled
        world_rb_set_velocity(body, Vec3fp{});
        world_rb_set_angular_velocity(body, Vec3fp{});
    } else if (drop == 2) {                             // set down by the game's teleport: freeze there, thaw, still
        const Transform w = g_entities.world(body);
        world_reparent_keep_world(body, regions[1]);
        world_rb_freeze(body, w.pos, w.rot);
        world_rb_unfreeze(body);
        world_rb_set_velocity(body, Vec3fp{});
        world_rb_set_angular_velocity(body, Vec3fp{});
        world_rb_wake(body);
    }
    for (int n = 0; n < 4; ++n) { tick(); if (n < 3) say("after the drop"); }
    for (int n = 0; n < 56; ++n) tick();
    say("60 ticks after the drop");
    const Vec3fp p = g_entities.world(body).pos;
    if (region_of(body) != regions[1]) return "a held body carried into region 1 and let go is not in region 1";
    if (fp_length(Vec3fp{ p.x - hand1.x, fp_zero, p.z - hand1.z }) > fp::from_ratio(15, 10))
        return "a held body carried through a door and let go did not fall where it was let go";
    if (p.y < fp::from_ratio(5, 1000) || p.y > fp::from_ratio(60, 1000)) return "a held body carried through a door and let go did not land on the floor";
    return nullptr;
}
static const char* carry_check() {
    const bool verbose = std::getenv("BLISS_CARRY_VERBOSE") != nullptr;
    static char why[160];
    for (int drop : { 0, 1, 2 })
        for (int lag : { 0, 1, 20 }) {
            if (const char* w = carry_check_one(lag, drop, verbose)) {
                std::snprintf(why, sizeof why, "%s (the body teleported %d ticks after the player, let go %s)", w, lag,
                              drop == 0 ? "with the hand" : drop == 1 ? "and stilled" : "and set down by a freeze");
                return why;
            }
        }
    game::world_residency_set(false, 8);
    return nullptr;
}

static int dense_physics() {
    using namespace game;
    auto envi = [](const char* k, int d) { const char* v = std::getenv(k); return v ? std::atoi(v) : d; };
    const int REGIONS = envi("BLISS_DENSE_REGIONS", 40), BODIES = envi("BLISS_DENSE_BODIES", 1000);
    const int TICKS = envi("BLISS_DENSE_TICKS", 120);
    const bool budget = envi("BLISS_DENSE_BUDGET", 0) != 0;
    const int objects = REGIONS * (BODIES + BODIES / 50 + 4) + 64;
    auto pow2 = [](int v) { int p = 1024; while (p < v) p <<= 1; return p; };
    bliss_set_cap("entities", pow2(objects + objects / 4));
    bliss_set_cap("colliders", pow2(objects));
    bliss_set_cap("collider_pairs", 16384);
    bliss_set_cap("scene_kb", 65536);
    bliss_set_cap("save_kb", 65536);
    bliss_set_cap("component:RigidBody", pow2(REGIONS * BODIES + 64));
    if (budget) {
        // the solver for what moves; the query world for what is live (two awake regions' colliders)
        bliss_set_cap("physics_bodies", 2048);
        bliss_set_cap("physics_colliders", pow2(4 * (BODIES + BODIES / 50 + 16)));
        bliss_set_cap("physics_pairs", 16384);
    }
    const int sim_mb = envi("BLISS_DENSE_SIM_MB", 768);
    if (!bliss_init_config(16, sim_mb, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "dense physics: init failed\n"); return 1; }
    bliss_set_physics_model(1);
    bliss_set_sim_hz(30);
    if (!budget) {
        if (const char* why = collider_offset_check()) { std::fprintf(stderr, "dense physics: %s\n", why); return 1; }
        if (const char* why = parked_check()) { std::fprintf(stderr, "dense physics: parked: %s\n", why); return 1; }
        if (const char* why = drop_check()) { std::fprintf(stderr, "dense physics: drop: %s\n", why); return 1; }
        if (const char* why = built_stamp_check()) { std::fprintf(stderr, "dense physics: built: %s\n", why); return 1; }
        if (const char* why = depen_cap_check()) { std::fprintf(stderr, "dense physics: depen: %s\n", why); return 1; }
        if (const char* why = carry_check()) { std::fprintf(stderr, "dense physics: carry: %s\n", why); return 1; }
        if (const char* why = push_check()) { std::fprintf(stderr, "dense physics: push: %s\n", why); return 1; }
        if (const char* why = freeze_check()) { std::fprintf(stderr, "dense physics: freeze: %s\n", why); return 1; }
        if (const char* why = stored_read_check()) { std::fprintf(stderr, "dense physics: stored read: %s\n", why); return 1; }
        if (const char* why = island_turns_check(std::getenv("BLISS_PUSH_VERBOSE") != nullptr)) { std::fprintf(stderr, "dense physics: island: %s\n", why); return 1; }
        if (const char* why = body_cap_check(std::getenv("BLISS_PUSH_VERBOSE") != nullptr)) { std::fprintf(stderr, "dense physics: body cap: %s\n", why); return 1; }
    }
    std::vector<u64> h[3], q[3];
    double ms[3] = {}, phys[3] = {};
    u32 smax[3] = {}, live[3] = {};
    int rest[3] = {};
    const int modes = budget ? 1 : 3;
    for (int m = 0; m < modes; ++m) {
        const int mode = budget ? 1 : m;
        h[m].assign(usize(TICKS), 0); q[m].assign(usize(TICKS), 0);
        const int rc = dense_physics_run(mode, h[m].data(), q[m].data(), TICKS, &ms[m], &phys[m], &smax[m], &live[m], &rest[m]);
        if (rc) { std::fprintf(stderr, "dense physics: run %d failed (%d)\n", mode, rc); return 1; }
    }
    u64 dh = HASH_SEED, dq = HASH_SEED;
    for (int t = 0; t < TICKS; ++t) { dh = (dh ^ h[0][usize(t)]) * 1099511628211ULL; dq = (dq ^ q[0][usize(t)]) * 1099511628211ULL; }
    const double heap = bliss_physics_heap_bytes() / double(MB);
    const double used = double(usize(sim_mb) * MB - g_engine.heaps().sim().remaining()) / double(MB);
    if (budget) {
        // the child: its digests, for the parent to compare
        std::printf("SCENE-BUDGET %016llx %016llx solver<=%u live %u rest %d %.3f ms/tick physics %.3f heap %.1f used %.1f\n",
                    (unsigned long long)dh, (unsigned long long)dq, smax[0], live[0], rest[0], ms[0], phys[0], heap, used);
        return 0;
    }
    for (int m = 1; m < 3; ++m)
        for (int t = 0; t < TICKS; ++t) {
            if (h[m][usize(t)] != h[0][usize(t)]) { std::fprintf(stderr, "dense physics: mode %d's hash left the full gather's at tick %d\n", m, t); return 1; }
            if (q[m][usize(t)] != q[0][usize(t)]) { std::fprintf(stderr, "dense physics: mode %d's queries left the full gather's at tick %d\n", m, t); return 1; }
        }
    if (bliss_physics_stat(18) != 0) { std::fprintf(stderr, "dense physics: %d pose-cache hits differed from a fresh pose\n", bliss_physics_stat(18)); return 1; }
    // at rest, only the furniture the solver always steps: the drawer (jointed) and what lies on it, the tray
    // and its rider (nested)
    if (rest[1] < 0 || rest[1] > 8) { std::fprintf(stderr, "dense physics: an awake region at rest stepped %d bodies\n", rest[1]); return 1; }
    // THE BUDGETED PROCESS: the same session, the solver sized for what moves
    char cmd[1024];
    std::snprintf(cmd, sizeof(cmd), "\"%s\" --dense-physics", g_argv0);
#if defined(_WIN32)
    _putenv_s("BLISS_DENSE_BUDGET", "1");
    FILE* child = _popen(cmd, "r");
#else
    setenv("BLISS_DENSE_BUDGET", "1", 1);
    FILE* child = popen(cmd, "r");
#endif
    char line[512];
    unsigned long long bh = 0, bq = 0;
    unsigned bsmax = 0, blive = 0;
    int brest = -1;
    double bms = 0, bphys = 0, bheap = 0, bused = 0;
    bool got = false;
    while (child && std::fgets(line, sizeof(line), child))
        if (std::sscanf(line, "SCENE-BUDGET %llx %llx solver<=%u live %u rest %d %lf ms/tick physics %lf heap %lf used %lf",
                        &bh, &bq, &bsmax, &blive, &brest, &bms, &bphys, &bheap, &bused) == 9) got = true;
#if defined(_WIN32)
    if (child) _pclose(child);
#else
    if (child) pclose(child);
#endif
    if (!got) { std::fprintf(stderr, "dense physics: the budgeted run printed no digests\n"); return 1; }
    if (bh != dh || bq != dq) { std::fprintf(stderr, "dense physics: the budgeted run's bits differ (%016llx %016llx vs %016llx %016llx)\n", bh, bq, (unsigned long long)dh, (unsigned long long)dq); return 1; }
    std::printf("dense physics OK: %d regions x %d bodies (%u live bodies in the awake regions at most); %d ticks at 30 Hz, the same "
                "hash and the same answers to every query, tick for tick, with the solver gathering everything and "
                "stepping only what can change, with every pose-cache hit recomputed (%d hits, 0 different), and with the "
                "solver sized for what moves; each snapshot resumed exact; an awake region of %d bodies at rest stepped %d bodies (its jointed and nested furniture), %u at most "
                "were stepped; full gather %.3f ms/tick (physics %.3f), stepping what changes %.3f (physics %.3f); physics "
                "buffers %.1f MB of %.1f used, budgeted %.1f of %.1f; digest %016llx %016llx\n",
                REGIONS, BODIES, live[1], TICKS, bliss_physics_stat(19), BODIES, rest[1], smax[1], ms[0], phys[0], ms[1], phys[1], heap, used, bheap,
                bused, (unsigned long long)dh, (unsigned long long)dq);
    return 0;
}
