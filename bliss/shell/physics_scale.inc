// ---- PHYSICS AT SCALE (bliss_smoke --physics-scale; 2026-11-26: 200–1000 dynamic bodies a room)
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). The fixture is one room of racks whose shelves are
// packed with thin upright boxes ("books": the densest resting case we know), every one a rigid body (advanced model) or a collider (simple model), placed
// at rest. What it measures and proves:
//   * the steady state — every book asleep on its shelf — per tick, in both models;
//   * a book PULLED from between two others with the hold: what wakes, what it costs, and that
//     the neighbours stay where they stood;
//   * determinism: the pull replayed gives the same hash every tick.
// Its own process: the caps (colliders, pairs, objects) are fixed at boot.

struct PsScene {
    static constexpr int UNITS = 4, RACKS = 5, PER = 50;
    static i32 bodies[UNITS * RACKS * PER];
    static int nbodies;
    static i32 floor_e;
};
i32 PsScene::bodies[PsScene::UNITS * PsScene::RACKS * PsScene::PER];
int PsScene::nbodies = 0;
i32 PsScene::floor_e = -1;

// A box collider at a local position (milli), under `parent`.
static i32 ps_box(i32 parent, int x, int y, int z, int hx, int hy, int hz) {
    const i32 e = g_entities.create(parent);
    g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
    g_comps.attach(u32(T_COLLIDER), e);
    g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
    g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
    g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
    g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
    return e;
}

// The library: CASES bookcases 1.2 m apart, SHELVES boards each (2 m long, 0.3 m deep), PER books
// a shelf, 30 mm thick and packed face to face (`gap_um` apart), standing at rest on the board.
// `bodies`: every book a RigidBody (450 g), placed asleep.
static void ps_build(bool bodies, int gap_um) {
    scene_new("Scene at scale");
    PsScene::nbodies = 0;
    PsScene::floor_e = ps_box(EntityPool::ROOT, 0, -50, 0, 10000, 50, 10000);
    g_entities.set_name_idx(PsScene::floor_e, g_table.add_str("Floor"));
    for (int c = 0; c < PsScene::UNITS; ++c) {
        const int cz = c * 1200 - 1800;
        // each bookcase one root object, its boards and books under it (a scene registers a
        // bounded number of roots, and a save finds objects by their path of names)
        const i32 casee = g_entities.create(EntityPool::ROOT);
        char cnm[24];
        std::snprintf(cnm, sizeof(cnm), "Case %d", c);
        g_entities.set_name_idx(casee, g_table.add_str(cnm));
        for (int s = 0; s < PsScene::RACKS; ++s) {
            const int sy = 300 + s * 400;
            const i32 board = ps_box(casee, 0, sy, cz, 1000, 10, 150);   // the board
            char nm[32];                         // named: a save finds objects by their names
            std::snprintf(nm, sizeof(nm), "Board %d.%d", c, s);
            g_entities.set_name_idx(board, g_table.add_str(nm));
            const i64 pitch_um = 30000 + gap_um;
            const i64 x0_um = -i64(PsScene::PER - 1) * pitch_um / 2;
            for (int k = 0; k < PsScene::PER; ++k) {
                const i32 b = g_entities.create(casee);
                std::snprintf(nm, sizeof(nm), "Body %d.%d.%d", c, s, k);
                g_entities.set_name_idx(b, g_table.add_str(nm));
                g_entities.local(b).pos = { fp::from_ratio(x0_um + k * pitch_um, 1000000),
                                            fp::from_ratio(sy + 10 + 110, 1000), fp::from_ratio(cz, 1000) };
                g_comps.attach(u32(T_COLLIDER), b);
                g_comps.set_field(u32(T_COLLIDER), b, 2, 1000);
                g_comps.set_field(u32(T_COLLIDER), b, 3, 15);
                g_comps.set_field(u32(T_COLLIDER), b, 4, 110);
                g_comps.set_field(u32(T_COLLIDER), b, 5, 80);
                if (bodies) {
                    g_comps.attach(u32(T_RIGIDBODY), b);
                    g_comps.set_field(u32(T_RIGIDBODY), b, 0, 450);
                    g_comps.set_field(u32(T_RIGIDBODY), b, 9, 1000);                // start asleep
                }
                PsScene::bodies[PsScene::nbodies++] = b;
            }
        }
    }
    scene_finish();
    g_engine.reset_sim();
}

// The book in the middle of case 0's lowest shelf, and its two neighbours.
static int ps_mid() { return PsScene::PER / 2; }

struct PsPull {
    double ms_avg = 0, ms_max = 0;
    int awake_max = 0, moved = 0, settle_ticks = -1;
    double neigh_mm = 0, neigh_tilt_deg = 0;
    u64 digest = 0;
};

// Pull the middle book of the lowest shelf straight out of the shelf (+z, 0.5 m/s for 0.4 s) with
// the hold, keep it held out there, and run on until everything else is asleep again.
static PsPull ps_pull(int ticks_after) {
    using namespace game;
    PsPull out;
    const int mid = ps_mid();
    const i32 body = PsScene::bodies[mid];
    Vec3fp start[PsScene::PER];
    Quatfp rot0[PsScene::PER];
    for (int k = 0; k < PsScene::PER; ++k) { start[k] = g_entities.world(PsScene::bodies[k]).pos; rot0[k] = g_entities.world(PsScene::bodies[k]).rot; }
    const Vec3fp grab = g_entities.world(body).pos + Vec3fp{ fp_zero, fp_zero, fp::from_ratio(80, 1000) };
    WorldHold h;
    const bool held = world_rb_hold(body, grab, grab, nullptr, h);
    u64 d = HASH_SEED;
    int t = 0;
    for (; t < 8 + ticks_after; ++t) {
        if (held && t < 8) world_rb_hold_move(body, grab + Vec3fp{ fp_zero, fp::from_ratio(5, 1000), fp::from_ratio(50 * (t + 1), 1000) }, nullptr);
        const double a = bliss_now_ms();
        bliss_frame(100.0);
        const double ms = bliss_now_ms() - a;
        out.ms_avg += ms; if (ms > out.ms_max) out.ms_max = ms;
        int awake = 0;
        for (int i = 0; i < PsScene::nbodies; ++i) awake += world_rb_asleep(PsScene::bodies[i]) ? 0 : 1;
        if (awake > out.awake_max) out.awake_max = awake;
        if (t >= 8 && out.settle_ticks < 0 && awake <= 1) out.settle_ticks = t - 7;
        d = (d ^ g_state_hash) * 1099511628211ULL;
    }
    out.ms_avg /= t;
    out.digest = d;
    for (int k = 0; k < PsScene::PER; ++k) {
        if (k == mid) continue;
        const Vec3fp dp = g_entities.world(PsScene::bodies[k]).pos - start[k];
        const double mm = std::sqrt(double(fp_to_milli(dp.x)) * fp_to_milli(dp.x) + double(fp_to_milli(dp.y)) * fp_to_milli(dp.y) +
                                    double(fp_to_milli(dp.z)) * fp_to_milli(dp.z));
        const Quatfp q = g_entities.world(PsScene::bodies[k]).rot;
        const double dotq = std::fabs(q.x.to_float_presentation_only() * rot0[k].x.to_float_presentation_only() +
                                      q.y.to_float_presentation_only() * rot0[k].y.to_float_presentation_only() +
                                      q.z.to_float_presentation_only() * rot0[k].z.to_float_presentation_only() +
                                      q.w.to_float_presentation_only() * rot0[k].w.to_float_presentation_only());
        const double tilt = 2.0 * std::acos(dotq > 1.0 ? 1.0 : dotq) * 57.29578;
        if (mm > 0.5 || tilt > 0.2) ++out.moved;
        if (k == mid - 1 || k == mid + 1) {
            if (mm > out.neigh_mm) out.neigh_mm = mm;
            if (tilt > out.neigh_tilt_deg) out.neigh_tilt_deg = tilt;
        }
    }
    return out;
}

static double ps_steady(int ticks) {
    const double a = bliss_now_ms();
    for (int t = 0; t < ticks; ++t) bliss_frame(100.0);
    return (bliss_now_ms() - a) / ticks;
}

static void ps_prof(const char* label) {
    if (!std::getenv("BLISS_SCALE_PROF")) return;
    bliss_set_profiling(1);
    bliss_frame(100.0);
    std::printf("PROF %s %s\n", label, bliss_stats_json());
    bliss_set_profiling(0);
}

static int physics_scale() {
    using namespace game;
    bliss_set_cap("entities", 16384);
    bliss_set_cap("colliders", 4096);
    bliss_set_cap("collider_pairs", 16384);
    if (!bliss_init_config(16, 256, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "init failed\n"); return 1; }
    bliss_set_sim_hz(10);

    // ADVANCED: 1000 rigid books asleep on their shelves, packed face to face
    bliss_set_physics_model(1);
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    const double adv_steady = ps_steady(40);
    ps_prof("advanced-steady");
    const int adv_bodies = bliss_physics_stat(0), adv_pairs = bliss_physics_stat(2);
    int asleep = 0;
    for (int i = 0; i < PsScene::nbodies; ++i) asleep += world_rb_asleep(PsScene::bodies[i]) ? 1 : 0;
    const int snap_bytes = bliss_snapshot_write();
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    const PsPull p1 = ps_pull(60);
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    const PsPull p2 = ps_pull(60);
    const bool replay_ok = p1.digest == p2.digest;

    // SIMPLE: the same library, every book a collider (the simple model has no bodies)
    bliss_set_physics_model(0);
    ps_build(false, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    const double simple_steady = ps_steady(40);
    ps_prof("simple-steady");
    const int simple_pairs = int(g_contact_pairs);
    bliss_set_physics_model(1);

    std::printf("physics scale: %d bodies (%d bodies, %d asleep at rest, %d pairs made): advanced steady %.3f ms/tick, "
                "snapshot %d KB; pulling the middle body of a rack: %.3f ms/tick avg, %.3f max, %d awake at most, "
                "%d other bodies moved, neighbours %.2f mm / %.2f deg, everything else asleep %d ticks after the pull, "
                "replay %s; simple steady %.3f ms/tick (%d contact pairs)\n",
                PsScene::nbodies, adv_bodies, asleep, adv_pairs, adv_steady, snap_bytes / 1024, p1.ms_avg, p1.ms_max,
                p1.awake_max, p1.moved, p1.neigh_mm, p1.neigh_tilt_deg, p1.settle_ticks,
                replay_ok ? "identical" : "DIVERGED", simple_steady, simple_pairs);
    return replay_ok ? 0 : 1;
}

// ---- A WOKEN SHELF, A WOKEN ROOM (bliss_smoke --wake-scale; 2026-11-27) ---------------------
// A scripted event, a tremor, a co-op mishap: `count` sleeping bodies woken at once, by the game's wake
// alone or with a small random push each (deterministic). Timed per tick at 30 Hz until all of
// them sleep again; the tick budget is 33 ms.
struct PsWake { double avg = 0, p95 = 0, max = 0; int awake_max = 0, settle = -1, ticks = 0; u64 digest = 0; };
static PsWake ps_wake(int count, bool push, int max_ticks) {
    using namespace game;
    PsWake out;
    Pcg32 rng; rng.seed(7, 3);
    for (int i = 0; i < count && i < PsScene::nbodies; ++i) {
        if (!push) { world_rb_wake(PsScene::bodies[i]); continue; }
        // one draw a statement (argument order is unspecified)
        const int jx = int(rng.next_bounded(61)) - 30, jy = int(rng.next_bounded(31)), jz = int(rng.next_bounded(61)) - 30;
        world_rb_add_impulse(PsScene::bodies[i], { fp::from_ratio(jx, 1000), fp::from_ratio(jy, 1000), fp::from_ratio(jz, 1000) });
    }
    static double ms[1024];
    u64 d = HASH_SEED;
    int t = 0;
    for (; t < max_ticks; ++t) {
        const u64 t0 = g_engine.current_tick();
        const double a = bliss_now_ms();
        for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) bliss_frame(1000.0 / 30.0);
        ms[t] = bliss_now_ms() - a;
        out.avg += ms[t]; if (ms[t] > out.max) out.max = ms[t];
        int awake = 0;
        for (int i = 0; i < PsScene::nbodies; ++i) awake += world_rb_asleep(PsScene::bodies[i]) ? 0 : 1;
        if (awake > out.awake_max) out.awake_max = awake;
        d = (d ^ g_state_hash) * 1099511628211ULL;
        if (awake == 0) { out.settle = t + 1; ++t; break; }
    }
    out.ticks = t;
    out.avg /= t;
    std::sort(ms, ms + t);
    out.p95 = ms[(t * 95) / 100 < t ? (t * 95) / 100 : t - 1];
    out.digest = d;
    return out;
}

// ---- the bliss_smoke LANE (default caps: 1000 books and 21 boards fit COLLIDER_CAP 1024) ---------
static int physics_scale_lane() {
    using namespace game;
    const char* why = nullptr;
    char buf[160];
    bliss_set_physics_model(1);
    bliss_set_sim_hz(10);
    // 1. AT REST: a thousand sleeping books make no pair and change nothing, tick after tick
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    int asleep = 0;
    for (int i = 0; i < PsScene::nbodies; ++i) asleep += world_rb_asleep(PsScene::bodies[i]) ? 1 : 0;
    const u64 w0 = g_comps.hash(HASH_SEED);
    const double rest_ms = ps_steady(20);
    if (asleep != PsScene::nbodies) why = "the scene was not asleep at rest";
    else if (bliss_physics_stat(2) != 0 || bliss_physics_stat(9) != 0) why = "a sleeping scene made pairs";
    else if (g_comps.hash(HASH_SEED) != w0) why = "a sleeping scene changed";
    const int snap_rest = bliss_snapshot_write();
    // 2. A BOOK PULLED FROM BETWEEN TWO OTHERS: the two it touches wake, nothing else; they stay
    //    where they stood; everything sleeps again; the same pull replays to the same hashes
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    static Vec3fp before[PsScene::UNITS * PsScene::RACKS * PsScene::PER];
    static Quatfp rbefore[PsScene::UNITS * PsScene::RACKS * PsScene::PER];
    for (int i = 0; i < PsScene::nbodies; ++i) { before[i] = g_entities.local(PsScene::bodies[i]).pos; rbefore[i] = g_entities.local(PsScene::bodies[i]).rot; }
    const PsPull p1 = ps_pull(30);
    int disturbed = 0;
    for (int i = 0; i < PsScene::nbodies; ++i) {
        if (i >= ps_mid() - 1 && i <= ps_mid() + 1) continue;
        const Transform& l = g_entities.local(PsScene::bodies[i]);
        if (!(l.pos == before[i]) || l.rot.x != rbefore[i].x || l.rot.y != rbefore[i].y || l.rot.z != rbefore[i].z || l.rot.w != rbefore[i].w) ++disturbed;
    }
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    const PsPull p2 = ps_pull(30);
    if (!why) {
        if (p1.awake_max > 3) why = "pulling one body woke more than the two beside it";
        else if (disturbed) why = "a body not beside the pulled one moved";
        else if (p1.neigh_mm > 2.0 || p1.neigh_tilt_deg > 1.0) why = "the bodies beside the pulled one did not stay where they stood";
        else if (p1.settle_ticks < 0 || p1.settle_ticks > 10) why = "the rack did not go back to sleep";
        else if (p1.digest != p2.digest) why = "the pull did not replay";
    }
    // 3. A SNAPSHOT AND A SAVE MID-PULL resume exact
    auto start_pull = [&]() {
        ps_build(true, 0);
        for (int t = 0; t < 3; ++t) bliss_frame(100.0);
        const i32 body = PsScene::bodies[ps_mid()];
        const Vec3fp grab = g_entities.world(body).pos + Vec3fp{ fp_zero, fp_zero, fp::from_ratio(80, 1000) };
        world_rb_hold(body, grab, grab, nullptr, WorldHold{});
        return grab;
    };
    auto move = [&](const Vec3fp& grab, int t) {
        if (t < 8) world_rb_hold_move(PsScene::bodies[ps_mid()], grab + Vec3fp{ fp_zero, fp::from_ratio(5, 1000), fp::from_ratio(50 * (t + 1), 1000) }, nullptr);
    };
    auto digest = [&]() {
        u64 h = g_comps.hash(HASH_SEED);
        for (int i = 0; i < PsScene::nbodies; ++i) {
            const Transform& t = g_entities.local(PsScene::bodies[i]);
            const i64 raw[7] = { t.pos.x.raw, t.pos.y.raw, t.pos.z.raw, t.rot.x.raw, t.rot.y.raw, t.rot.z.raw, t.rot.w.raw };
            for (i64 v : raw) h = (h ^ u64(v)) * 1099511628211ULL;
        }
        return h;
    };
    static u64 run_hash[24], run_digest[24];
    Vec3fp grab = start_pull();
    for (int t = 0; t < 4; ++t) { move(grab, t); bliss_frame(100.0); }
    const int sl = bliss_snapshot_write();
    static std::vector<u8> snap;
    snap.assign(g_bsav, g_bsav + (sl > 0 ? sl : 0));
    const int vl = serialize_world();
    static std::vector<u8> save;
    save.assign(g_ser.begin(), g_ser.end());
    for (int t = 4; t < 24; ++t) { move(grab, t); bliss_frame(100.0); run_hash[t] = g_state_hash; run_digest[t] = digest(); }
    if (!why && (sl <= 0 || vl <= 0)) why = "the snapshot or the save mid-pull failed";
    if (!why) {
        std::memcpy(g_bsav, snap.data(), snap.size());
        if (!bliss_snapshot_restore(int(snap.size()))) why = "the snapshot mid-pull did not restore";
        for (int t = 4; t < 24 && !why; ++t) {
            move(grab, t); bliss_frame(100.0);
            if (g_state_hash != run_hash[t]) { std::snprintf(buf, sizeof(buf), "the snapshot mid-pull resumed off the run at tick %d", t); why = buf; }
        }
    }
    if (!why) {
        grab = start_pull();
        if (!bliss_deserialize_now(save.data(), vl)) why = "the save mid-pull did not load";
        for (int t = 4; t < 24 && !why; ++t) {
            move(grab, t); bliss_frame(100.0);
            if (digest() != run_digest[t]) { std::snprintf(buf, sizeof(buf), "the save mid-pull resumed off the run at tick %d", t); why = buf; }
        }
    }
    // 3b. A WOKEN ROOM (2026-11-27), at 30 Hz under the default settle budget. Woken by the game with
    //     nothing pushing: every book sleeps again within a few ticks, where it stood. Pushed by a
    //     tremor: the room settles in turns, every book upright on its shelf; a snapshot taken
    //     mid-settle resumes exact (the queue is state), and the settle replays.
    bliss_set_sim_hz(30);
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(1000.0 / 30.0);
    static Vec3fp rest_pos[PsScene::UNITS * PsScene::RACKS * PsScene::PER];
    for (int i = 0; i < PsScene::nbodies; ++i) rest_pos[i] = g_entities.world(PsScene::bodies[i]).pos;
    const PsWake woken = ps_wake(PsScene::nbodies, false, 120);
    double woken_moved = 0;
    for (int i = 0; i < PsScene::nbodies; ++i) {
        const Vec3fp dp = g_entities.world(PsScene::bodies[i]).pos - rest_pos[i];
        const double mm = std::sqrt(double(fp_to_milli(dp.x)) * fp_to_milli(dp.x) + double(fp_to_milli(dp.y)) * fp_to_milli(dp.y) + double(fp_to_milli(dp.z)) * fp_to_milli(dp.z));
        if (mm > woken_moved) woken_moved = mm;
    }
    if (!why && (woken.settle < 0 || woken.settle > 12)) why = "a region woken at rest did not go back to sleep within 12 ticks";
    if (!why && woken_moved > 2.0) why = "a region woken at rest moved";
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(1000.0 / 30.0);
    const PsWake pushed = ps_wake(PsScene::nbodies, true, 600);
    int off = 0;
    for (int i = 0; i < PsScene::nbodies; ++i) {
        const Transform& wt = g_entities.world(PsScene::bodies[i]);
        if (q_rotate(wt.rot, { fp_zero, fp_one, fp_zero }).y < fp::from_ratio(995, 1000) ||
            std::abs(fp_to_milli(wt.pos.y - rest_pos[i].y)) > 20) ++off;
    }
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(1000.0 / 30.0);
    const PsWake pushed2 = ps_wake(PsScene::nbodies, true, 600);
    if (!why && (pushed.settle < 0 || off)) why = "a pushed region did not settle with every body upright on its rack";
    if (!why && pushed.digest != pushed2.digest) why = "a pushed region's settle did not replay";
    if (!why && pushed.awake_max > 0 && bliss_physics_awake_budget() == 0) why = "the settle budget is off";
    // the snapshot mid-settle
    ps_build(true, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(1000.0 / 30.0);
    {
        Pcg32 rng; rng.seed(7, 3);
        for (int i = 0; i < PsScene::nbodies; ++i) {
            const int jx = int(rng.next_bounded(61)) - 30, jy = int(rng.next_bounded(31)), jz = int(rng.next_bounded(61)) - 30;
            world_rb_add_impulse(PsScene::bodies[i], { fp::from_ratio(jx, 1000), fp::from_ratio(jy, 1000), fp::from_ratio(jz, 1000) });
        }
    }
    auto tick30 = [&]() { const u64 t0 = g_engine.current_tick(); for (int k = 0; k < 8 && g_engine.current_tick() == t0; ++k) bliss_frame(1000.0 / 30.0); };
    for (int t = 0; t < 6; ++t) tick30();
    int waiting = 0;
    for (int i = 0; i < PsScene::nbodies; ++i) waiting += rigidbody_of(PsScene::bodies[i])->settle_wait > 0 ? 1 : 0;
    const int wsl = bliss_snapshot_write();
    static std::vector<u8> wsnap;
    wsnap.assign(g_bsav, g_bsav + (wsl > 0 ? wsl : 0));
    static u64 wrun[30];
    for (int t = 0; t < 30; ++t) { tick30(); wrun[t] = g_state_hash; }
    if (!why && (wsl <= 0 || waiting == 0)) why = "no snapshot mid-settle, or nobody was waiting in it";
    if (!why) {
        std::memcpy(g_bsav, wsnap.data(), wsnap.size());
        if (!bliss_snapshot_restore(int(wsnap.size()))) why = "the snapshot mid-settle did not restore";
        for (int t = 0; t < 30 && !why; ++t) { tick30(); if (g_state_hash != wrun[t]) why = "the snapshot mid-settle resumed off the run"; }
    }
    bliss_set_sim_hz(10);

    // 4. THE SIMPLE MODEL: the same library of colliders, at rest, makes no contact pair
    bliss_set_physics_model(0);
    ps_build(false, 0);
    for (int t = 0; t < 3; ++t) bliss_frame(100.0);
    const double simple_ms = ps_steady(20);
    if (!why && g_contact_pairs != 0) why = "the simple model's resting scene made contact pairs";
    bliss_set_physics_model(0);
    if (why) { std::fprintf(stderr, "scene at scale: %s\n", why); return 1; }
    std::printf("scene at scale OK: %d bodies asleep on 20 racks make no pair (%.3f ms/tick advanced, %.3f simple; "
                "snapshot %d KB); a body pulled from between two others woke %d bodies (%.3f ms/tick), its "
                "neighbours moved %.2f mm / %.2f deg and every other body not a bit, all asleep %d ticks after; "
                "replay identical; a snapshot (%d KB) and a save (%d KB) taken mid-pull resumed exact; "
                "a region woken at rest slept again after %d ticks (%.1f mm moved), a pushed region settled in %d ticks "
                "under the settle budget (%d), worst tick %.2f ms, every body upright on its rack, a snapshot "
                "mid-settle (%d bodies waiting their turn) resumed exact, replay identical\n",
                PsScene::nbodies, rest_ms, simple_ms, snap_rest / 1024, p1.awake_max, p1.ms_avg, p1.neigh_mm,
                p1.neigh_tilt_deg, p1.settle_ticks, sl / 1024, vl / 1024, woken.settle, woken_moved, pushed.settle,
                bliss_physics_awake_budget(), pushed.max, waiting);
    return 0;
}

static int wake_scale() {
    using namespace game;
    bliss_set_cap("entities", 16384);
    bliss_set_cap("colliders", 4096);
    bliss_set_cap("collider_pairs", 16384);
    if (!bliss_init_config(16, 256, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "init failed\n"); return 1; }
    bliss_set_physics_model(1);
    bliss_set_sim_hz(30);
    struct Case { const char* name; int count; bool push; };
    const Case cases[] = { { "a rack (100) woken", 100, false }, { "a rack (100) pushed", 100, true },
                           { "a region (1000) woken", 1000, false }, { "a region (1000) pushed", 1000, true } };
    int rc = 0;
    // where a pushed room ends up, with the settle budget and without
    for (int budget : { 0, 120 }) {
        bliss_set_physics_awake_budget(budget);
        ps_build(true, 0);
        for (int t = 0; t < 3; ++t) bliss_frame(1000.0 / 30.0);
        static Vec3fp p0[PsScene::UNITS * PsScene::RACKS * PsScene::PER];
        for (int i = 0; i < PsScene::nbodies; ++i) p0[i] = g_entities.world(PsScene::bodies[i]).pos;
        const PsWake w = ps_wake(1000, true, 600);
        double dmax = 0, tilt = 0; int off = 0;
        for (int i = 0; i < PsScene::nbodies; ++i) {
            const Transform& wt = g_entities.world(PsScene::bodies[i]);
            const Vec3fp dp = wt.pos - p0[i];
            const double dm = std::sqrt(double(fp_to_milli(dp.x)) * fp_to_milli(dp.x) + double(fp_to_milli(dp.y)) * fp_to_milli(dp.y) + double(fp_to_milli(dp.z)) * fp_to_milli(dp.z));
            if (dm > dmax) dmax = dm;
            const double upy = q_rotate(wt.rot, { fp_zero, fp_one, fp_zero }).y.to_float_presentation_only();
            const double deg = std::acos(upy > 1 ? 1 : upy) * 57.29578;
            if (deg > tilt) tilt = deg;
            if (std::abs(fp_to_milli(dp.y)) > 20) ++off;
        }
        std::printf("wake scale: pushed region, budget %d: settled in %d ticks, max %.2f ms; bodies moved %.1f mm at most, "
                    "tilted %.2f deg at most, %d off their rack\n", budget, w.settle, w.max, dmax, tilt, off);
    }
    bliss_set_physics_awake_budget(120);
    for (const Case& c : cases) {
        ps_build(true, 0);
        for (int t = 0; t < 3; ++t) bliss_frame(1000.0 / 30.0);
            const PsWake w = ps_wake(c.count, c.push, 600);
        ps_build(true, 0);
        for (int t = 0; t < 3; ++t) bliss_frame(1000.0 / 30.0);
        const PsWake w2 = ps_wake(c.count, c.push, 600);
        const bool same = w.digest == w2.digest;
        if (!same) rc = 1;
        std::printf("wake scale: %-22s %.2f ms/tick avg, %.2f p95, %.2f max over %d ticks; %d awake at most; "
                    "asleep again after %d ticks; replay %s\n",
                    c.name, w.avg, w.p95, w.max, w.ticks, w.awake_max, w.settle, same ? "identical" : "DIVERGED");
    }
    return rc;
}
