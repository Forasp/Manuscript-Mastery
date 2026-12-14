// Bliss Engine — tests for the ADVANCED physics model (engine/sim/rigid.h). Included by
// test_main.cpp, which owns CHECK / TEST. The solver is driven here on its own, with no scene:
// the stacking proof, the determinism and mid-settle restore, the joints and the hold.
#pragma once

#include "../engine/sim/rigid.h"
#include <chrono>

namespace rigid_test {

using namespace bliss;

inline fp M(i64 milli) { return fp::from_ratio(milli, 1000); }
inline Vec3fp V(i64 x, i64 y, i64 z) { return { M(x), M(y), M(z) }; }   // milli
inline double D(fp v) { return double(v.raw) / 4294967296.0; }

// A world with flat storage the tests own. Static-heavy scenes stay well inside these.
struct World {
    static constexpr u32 NB = 512, NC = 1024, NJ = 16, NP = 8192, NCT = 16384;
    RbBody bodies[NB];
    RbCollider cols[NC];
    RbJoint joints[NJ];
    u64 keys[NC], keys2[NC];
    RbScratch::Pair pairs[NP];
    u64 order[NP], order2[NP];
    RbScratch::Contact contacts[NCT];
    i32 uf[NB * 2];
    u32 aux[NC * 3 + 1];
    i32 blist[NB];
    u64 bkeys[2 * (NB + 1)];
    RbTouch touches[NP];
    RbWorld w;
    RbConfig cfg;
    World() { reset(); }
    // In place: a World is megabytes, far too big for a temporary on a 1 MB stack.
    void reset() {
        w = RbWorld{}; cfg = RbConfig{};
        w.bodies = bodies; w.cols = cols; w.joints = joints;
        w.scratch.keys = keys; w.scratch.keys2 = keys2;
        w.scratch.pairs = pairs; w.scratch.pair_cap = NP;
        w.scratch.order = order; w.scratch.order2 = order2;
        w.scratch.contacts = contacts; w.scratch.contact_cap = NCT;
        w.scratch.uf = uf;
        w.scratch.aux = aux; w.scratch.blist = blist; w.scratch.bkeys = bkeys;
        w.touches = touches; w.touch_cap = NP;
    }
    u32 add_static_box(Vec3fp c, Vec3fp half, Quatfp q = Quatfp::identity()) {
        RbCollider& k = cols[w.ncols];
        k = RbCollider{};
        k.shape.kind = RB_BOX; k.shape.half = half;
        k.body = -1; k.local.p = c; k.local.q = q;
        return w.ncols++;
    }
    // A dynamic body of one shape centred on its COM.
    u32 add_body(const RbShape& s, Vec3fp at, Quatfp q, fp mass) {
        RbBody& b = bodies[w.nbodies];
        b = RbBody{};
        RbPart part; part.shape = s;
        const RbMass m = rb_mass_properties(mass, &part, 1);
        b.x = at; b.q = q; b.inv_mass = m.inv_mass; b.inv_inertia = m.inv_inertia;
        b.lin_damping = M(20); b.ang_damping = M(50);
        RbCollider& k = cols[w.ncols++];
        k = RbCollider{};
        k.shape = s; k.body = i32(w.nbodies);
        return w.nbodies++;
    }
    u64 hash() const {
        u64 h = 1469598103934665603ULL;
        auto mix = [&h](i64 v) { h = (h ^ u64(v)) * 1099511628211ULL; };
        for (u32 i = 0; i < w.nbodies; ++i) {
            const RbBody& b = bodies[i];
            mix(b.x.x.raw); mix(b.x.y.raw); mix(b.x.z.raw);
            mix(b.q.x.raw); mix(b.q.y.raw); mix(b.q.z.raw); mix(b.q.w.raw);
            mix(b.v.x.raw); mix(b.v.y.raw); mix(b.v.z.raw);
            mix(b.w.x.raw); mix(b.w.y.raw); mix(b.w.z.raw);
            mix(b.awake); mix(b.sleep_ticks);
        }
        return h;
    }
    u32 awake() const { u32 n = 0; for (u32 i = 0; i < w.nbodies; ++i) n += bodies[i].awake; return n; }
    void step() { rb_step(w, cfg); }
};

inline RbShape box(i64 hx, i64 hy, i64 hz) { RbShape s; s.kind = RB_BOX; s.half = V(hx, hy, hz); return s; }
inline RbShape sphere(i64 r) { RbShape s; s.kind = RB_SPHERE; s.radius = M(r); return s; }
inline RbShape capsule(i64 r, i64 hl) { RbShape s; s.kind = RB_CAPSULE; s.radius = M(r); s.half = V(0, hl, 0); return s; }
inline Quatfp yaw_milli_deg(i64 mdeg) {
    return q_from_axis_angle({ fp_zero, fp_one, fp_zero }, fp_rad_to_bam(fp::from_ratio(mdeg, 1000) * FP_PI / fp::from_int(180)));
}

// THE BOOKCASE: a floor, a two-shelf case, and twenty books — on each shelf five standing
// upright side by side and a pile of five lying flat. Each book is dropped 2 mm above where it
// rests, with a seeded few millimetres of jitter and a few degrees of yaw, so nothing starts
// perfectly aligned. Returns the shelf top heights (milli) through `tops`.
struct BookInfo { u32 body; bool standing; i64 rest_y; i64 x, z; };
inline u32 build_bookcase(World& W, BookInfo* books, u64 seed) {
    Pcg32 rng; rng.seed(seed, 7);
    // Every draw is its own statement: arguments of one call are evaluated in an UNSPECIFIED
    // order (right to left on the MSVC ABI, left to right in WebAssembly), so two draws inside
    // one argument list make a different scene on each compiler.
    auto jit = [&](i64 span) { return i64(rng.next_bounded(u32(span * 2 + 1))) - span; };
    W.add_static_box(V(0, -50, 0), V(2000, 50, 2000));                // floor, top at 0
    const i64 tops[2] = { 310, 810 };
    W.add_static_box(V(0, 300, 0), V(500, 10, 150));                  // shelf boards
    W.add_static_box(V(0, 800, 0), V(500, 10, 150));
    W.add_static_box(V(-510, 500, 0), V(10, 500, 150));               // sides
    W.add_static_box(V(510, 500, 0), V(10, 500, 150));
    W.add_static_box(V(0, 500, -160), V(520, 500, 10));               // back
    u32 n = 0;
    for (int s = 0; s < 2; ++s) {
        for (int k = 0; k < 5; ++k) {                                  // standing: 30 x 220 x 160 mm
            const i64 x = -420 + k * 34 + jit(2), z = jit(3), y = tops[s] + 110 + 2;
            const i64 yaw = jit(3000), mass = 400 + jit(150);
            const u32 b = W.add_body(box(15, 110, 80), V(x, y, z), yaw_milli_deg(yaw), M(mass));
            books[n++] = { b, true, tops[s] + 110, x, z };
        }
        for (int k = 0; k < 5; ++k) {                                  // lying: 150 x 30 x 210 mm
            const i64 x = 150 + jit(4), z = jit(4), y = tops[s] + 15 + k * 32 + 2;
            const i64 yaw = jit(4000), mass = 500 + jit(200);
            const u32 b = W.add_body(box(75, 15, 105), V(x, y, z), yaw_milli_deg(yaw), M(mass));
            books[n++] = { b, false, tops[s] + 15 + k * 30, x, z };
        }
    }
    return n;
}

inline void test_rigid_math() {
    TEST("rigid: atan2, mass properties, the SPD inverse");
    for (int i = 0; i < 360; i += 7) {
        const double a = (i - 180) * M_PI / 180.0;
        const fp y = fp::from_raw(i64(std::sin(a) * 4294967296.0)), x = fp::from_raw(i64(std::cos(a) * 4294967296.0));
        CHECK(std::fabs(D(fp_atan2(y, x)) - std::atan2(std::sin(a), std::cos(a))) < 1e-6);
    }
    CHECK(fp_atan2(fp_zero, fp_zero) == fp_zero);
    // a 0.2 x 0.4 x 0.6 m, 2 kg box: Ixx = m/12 (b² + c²) etc.
    RbPart p; p.shape = box(100, 200, 300);
    const RbMass m = rb_mass_properties(fp::from_int(2), &p, 1);
    const double ixx = 2.0 / 12 * (0.16 + 0.36), iyy = 2.0 / 12 * (0.04 + 0.36), izz = 2.0 / 12 * (0.04 + 0.16);
    CHECK(std::fabs(D(m.inv_inertia.r[0].x) - 1 / ixx) < 1e-4);
    CHECK(std::fabs(D(m.inv_inertia.r[1].y) - 1 / iyy) < 1e-4);
    CHECK(std::fabs(D(m.inv_inertia.r[2].z) - 1 / izz) < 1e-4);
    CHECK(std::fabs(D(m.inv_inertia.r[0].y)) < 1e-6);
    CHECK(m.inv_mass == fp::from_ratio(1, 2));
    // a compound: two equal boxes side by side → COM between them, inertia about it
    RbPart two[2]; two[0].shape = box(100, 100, 100); two[1].shape = box(100, 100, 100);
    two[0].pose.p = V(-100, 0, 0); two[1].pose.p = V(100, 0, 0);
    const RbMass c = rb_mass_properties(fp::from_int(2), two, 2);
    CHECK(fp_abs(c.com.x).raw < 16 && fp_abs(c.com.y).raw < 16);
    const double iyy2 = 2 * (1.0 / 12 * (0.04 + 0.04)) + 2 * 1.0 * 0.01;
    CHECK(std::fabs(D(c.inv_inertia.r[1].y) - 1 / iyy2) < 1e-3);
    // a book-sized tensor survives inversion (its raw determinant would be fp grain)
    RbPart bk; bk.shape = box(15, 110, 80);
    const RbMass b = rb_mass_properties(M(400), &bk, 1);
    const double bxx = 0.4 / 3 * (0.11 * 0.11 + 0.08 * 0.08);
    CHECK(std::fabs(D(b.inv_inertia.r[0].x) * bxx - 1) < 1e-3);
}

inline void test_rigid_narrowphase() {
    TEST("rigid: narrowphase manifolds and rays");
    RbPoint pts[RB_MAX_POINTS];
    RbPose a, b;
    // a box resting 1 mm into a box: a four-point face manifold, normal +Y (B → A)
    a.p = V(0, 199, 0); b.p = V(0, 0, 0);
    u32 n = rb_collide(box(100, 100, 100), a, box(500, 100, 500), b, M(5), pts);
    CHECK(n == 4);
    for (u32 i = 0; i < n; ++i) {
        CHECK(std::fabs(D(pts[i].depth) - 0.001) < 1e-6);
        CHECK(pts[i].n.y > M(999) && fp_abs(pts[i].n.x).raw < 1024);
    }
    // the same yawed 30°: still four points, still face-up
    a.q = yaw_milli_deg(30000);
    n = rb_collide(box(100, 100, 100), a, box(500, 100, 500), b, M(5), pts);
    CHECK(n == 4);
    // swapped: the normal flips with the order
    n = rb_collide(box(500, 100, 500), b, box(100, 100, 100), a, M(5), pts);
    CHECK(n == 4 && pts[0].n.y < M(-999));
    // apart by more than the margin: nothing
    a.q = Quatfp::identity(); a.p = V(0, 220, 0);
    CHECK(rb_collide(box(100, 100, 100), a, box(500, 100, 500), b, M(5), pts) == 0);
    // sphere on a box; a capsule lying on a box (two end contacts)
    a.p = V(0, 149, 0);
    n = rb_collide(sphere(50), a, box(500, 100, 500), b, M(5), pts);
    CHECK(n == 1 && std::fabs(D(pts[0].depth) - 0.001) < 1e-6 && pts[0].n.y > M(999));
    a.p = V(0, 139, 0);
    a.q = q_from_axis_angle({ fp_zero, fp_zero, fp_one }, 0x40000000u);   // capsule axis → X
    n = rb_collide(capsule(40, 200), a, box(500, 100, 500), b, M(5), pts);
    CHECK(n >= 2);
    for (u32 i = 0; i < n; ++i) CHECK(std::fabs(D(pts[i].depth) - 0.001) < 1e-5);
    // box-box edge-on-edge (one box rolled 45° about X and Z sitting on another)
    a.q = q_mul(q_from_axis_angle({ fp_one, fp_zero, fp_zero }, 0x20000000u),
                q_from_axis_angle({ fp_zero, fp_zero, fp_one }, 0x20000000u));
    a.p = V(0, 100 + 165, 0);
    n = rb_collide(box(100, 100, 100), a, box(500, 100, 500), b, M(50), pts);
    CHECK(n >= 1);
    // rays
    fp t; Vec3fp nn;
    RbPose o; o.p = V(0, 0, 0);
    CHECK(rb_ray_shape(box(100, 100, 100), o, V(0, 1000, 0), { fp_zero, -fp_one, fp_zero }, fp::from_int(10), &t, &nn));
    CHECK(std::fabs(D(t) - 0.9) < 1e-6 && nn.y == fp_one);
    CHECK(rb_ray_shape(sphere(500), o, V(-2000, 0, 0), { fp_one, fp_zero, fp_zero }, fp::from_int(10), &t, &nn));
    CHECK(std::fabs(D(t) - 1.5) < 1e-6 && nn.x < M(-999));
    CHECK(rb_ray_shape(capsule(100, 300), o, V(0, 2000, 0), { fp_zero, -fp_one, fp_zero }, fp::from_int(10), &t, &nn));
    CHECK(std::fabs(D(t) - 1.6) < 1e-5);
    CHECK(rb_ray_shape(capsule(100, 300), o, V(-2000, 0, 0), { fp_one, fp_zero, fp_zero }, fp::from_int(10), &t, &nn));
    CHECK(std::fabs(D(t) - 1.9) < 1e-5);
    CHECK(!rb_ray_shape(box(100, 100, 100), o, V(0, 1000, 0), { fp_zero, fp_one, fp_zero }, fp::from_int(10), &t, &nn));
}

// THE RISK, retired first: twenty books on two shelves settle, stay where books belong, and go
// to sleep — and the whole thing is a pure function of its inputs.
// The engine's own settings for a tick rate (shell/main.cpp ▸ physics_advanced_tick): about 200
// substeps a second, asleep after half a second still.
inline void rate_config(RbConfig& c, int hz) {
    c.dt = fp::from_ratio(1, hz);
    c.substeps = u32((200 + hz - 1) / hz);
    c.sleep_ticks = u32((hz + 1) / 2);
}

inline void test_rigid_bookcase(int hz = 10) {
    std::printf("[test] rigid: 20 books stack on shelves and settle to sleep at %d Hz (%d substeps)\n",
                hz, (200 + hz - 1) / hz);
    static World W;
    W.reset();
    rate_config(W.cfg, hz);
    BookInfo books[20];
    const u32 n = build_bookcase(W, books, 42);
    CHECK(n == 20);
    int asleep_at = -1;
    u32 max_contacts = 0;
    for (int t = 0; t < 30 * hz; ++t) {
        W.step();
        if (W.w.stats.contacts_last > max_contacts) max_contacts = W.w.stats.contacts_last;
        if (W.awake() == 0) { asleep_at = t + 1; break; }
    }
    std::printf("  bookcase: all 20 asleep after %d ticks (%.2f s), peak %u contacts\n",
                asleep_at, double(asleep_at) / hz, max_contacts);
    CHECK(asleep_at > 0 && asleep_at <= 6 * hz);      // within six seconds
    double worst_y = 0, worst_xz = 0, worst_tilt = 1;
    for (u32 i = 0; i < n; ++i) {
        const RbBody& b = W.bodies[books[i].body];
        const double dy = std::fabs(D(b.x.y) - books[i].rest_y / 1000.0);
        const double dxz = std::hypot(D(b.x.x) - books[i].x / 1000.0, D(b.x.z) - books[i].z / 1000.0);
        const Vec3fp up = q_rotate(b.q, { fp_zero, fp_one, fp_zero });
        if (dy > worst_y) worst_y = dy;
        if (dxz > worst_xz) worst_xz = dxz;
        if (D(up.y) < worst_tilt) worst_tilt = D(up.y);
    }
    std::printf("  bookcase: worst rest-height error %.2f mm, worst drift %.2f mm, worst up.y %.4f\n",
                worst_y * 1000, worst_xz * 1000, worst_tilt);
    CHECK(worst_y < 0.003);          // every book within 3 mm of its resting height
    CHECK(worst_xz < 0.010);         // and within a centimetre of where it was put
    CHECK(worst_tilt > 0.995);       // standing books stand; piles lie flat
    // asleep means still: a hundred more ticks move nothing at all
    const u64 h = W.hash();
    for (int t = 0; t < 10 * hz; ++t) W.step();
    CHECK(W.hash() == h);
    // asleep is passive (2026-11-26, library scale): no pair is made, nothing is swept or
    // reported — the caller keeps the resting contacts exactly as they were
    u32 swept = 0;
    for (u32 i = 0; i < W.w.ncols; ++i) swept += W.cols[i].swept;
    CHECK(W.w.stats.pairs == 0 && W.w.ntouches == 0 && swept == 0 && W.w.stats.swept == 0);
}

inline void test_rigid_determinism(int hz = 10) {
    std::printf("[test] rigid: replay determinism and a restore taken mid-settle at %d Hz\n", hz);
    static World A, B;
    BookInfo books[20];
    A.reset(); rate_config(A.cfg, hz); build_bookcase(A, books, 99);
    B.reset(); rate_config(B.cfg, hz); build_bookcase(B, books, 99);
    u64 ha[80];
    for (int t = 0; t < 80; ++t) { A.step(); ha[t] = A.hash(); }
    bool same = true;
    for (int t = 0; t < 80; ++t) { B.step(); same = same && B.hash() == ha[t]; }
    CHECK(same);
    // RESTORE MID-SETTLE: at tick 4 the books are still falling into place. Keep ONLY the
    // persistent state (pose, velocity, sleep), build a fresh world from the same scene, lay it
    // over, and the rest of the run must hash identically — nothing the solver needs may live
    // anywhere but there.
    static World C;
    C.reset(); rate_config(C.cfg, hz); build_bookcase(C, books, 99);
    for (int t = 0; t < 4; ++t) C.step();
    struct Keep { Vec3fp x, v, w; Quatfp q; u8 awake; u32 sleep; } keep[20];
    for (u32 i = 0; i < C.w.nbodies; ++i) {
        const RbBody& b = C.bodies[i];
        keep[i] = { b.x, b.v, b.w, b.q, b.awake, b.sleep_ticks };
    }
    CHECK(C.hash() == ha[3]);
    CHECK(C.awake() > 0);
    static World R2;
    R2.reset(); rate_config(R2.cfg, hz); build_bookcase(R2, books, 99);
    for (u32 i = 0; i < R2.w.nbodies; ++i) {
        RbBody& b = R2.bodies[i];
        b.x = keep[i].x; b.v = keep[i].v; b.w = keep[i].w; b.q = keep[i].q;
        b.awake = keep[i].awake; b.sleep_ticks = keep[i].sleep;
    }
    bool resumed = true;
    for (int t = 4; t < 80; ++t) { R2.step(); resumed = resumed && R2.hash() == ha[t]; }
    CHECK(resumed);
}

inline void test_rigid_joints_hold() {
    TEST("rigid: hinge lid stops at its limit, drawer slides to its stop, the hold follows and collides");
    static World W;
    W.reset();
    W.add_static_box(V(0, -50, 0), V(2000, 50, 2000));
    // a lid 0.4 x 0.02 x 0.3 (local +Z runs from its hinge edge to its far edge) hinged to the
    // world along -X at y = 0.5, opened to 80°: gravity closes it, the limit stops it at 10°
    const Vec3fp hinge_w = V(0, 500, 0);
    const Vec3fp nx = { -fp_one, fp_zero, fp_zero };
    const Quatfp q80 = q_from_axis_angle(nx, fp_rad_to_bam(fp::from_ratio(80, 180) * FP_PI));
    const u32 lid = W.add_body(box(200, 10, 150), hinge_w + q_rotate(q80, V(0, 0, 150)), q80, M(800));
    {
        RbJoint& j = W.joints[W.w.njoints++];
        j = RbJoint{};
        j.kind = RBJ_HINGE; j.a = -1; j.b = i32(lid);
        j.ra = hinge_w;                          // the hinge line, world
        j.rb = V(0, 0, -150);                    // the lid's hinge edge, its own frame
        j.axa = nx; j.axb = nx;                  // -X is fixed by a turn about -X
        j.refa = V(0, 0, 1000);                  // 0° = shut, lying toward +Z
        j.refb = V(0, 0, 1000);
        j.limited = 1;
        j.lo = fp::from_ratio(10, 180) * FP_PI; j.hi = fp::from_ratio(90, 180) * FP_PI;
    }
    // a drawer on a slider along +X, from 0 to 0.3 m, pushed by a constant force
    const u32 drawer = W.add_body(box(150, 50, 150), V(1000, 300, 0), Quatfp::identity(), M(1500));
    W.bodies[drawer].gravity_scale = fp_zero;
    W.bodies[drawer].force = { fp::from_int(10), fp_zero, fp_zero };
    {
        RbJoint& j = W.joints[W.w.njoints++];
        j = RbJoint{};
        j.kind = RBJ_SLIDER; j.a = -1; j.b = i32(drawer);
        j.ra = V(1000, 300, 0); j.rb = V(0, 0, 0);
        j.axa = V(1000, 0, 0); j.axb = V(1000, 0, 0);
        j.limited = 1; j.lo = fp_zero; j.hi = M(300);
    }
    // a book held 0.5 m up by the hold spring, the target then dragged sideways INTO a wall
    W.add_static_box(V(-1000, 500, 0), V(50, 500, 500));                  // wall face at x = -0.95
    const u32 held = W.add_body(box(15, 110, 80), V(-500, 300, 0), Quatfp::identity(), M(400));
    RbBody& hb = W.bodies[held];
    hb.hold = 1; hb.hold_rot = 1;
    hb.hold_p0 = hb.hold_p1 = V(-500, 500, 0);
    hb.hold_compliance = fp::from_ratio(1, 2000);       // ~2 kN/m
    hb.hold_ang_compliance = fp::from_ratio(1, 200);
    hb.hold_damping = fp::from_int(8);
    hb.hold_max_force = fp::from_int(60);              // a hand, not a winch
    for (int t = 0; t < 30; ++t) W.step();
    const double follow = std::fabs(D(W.bodies[held].x.y) - 0.5);
    for (int t = 0; t < 20; ++t) {                       // drag the target 1 m left, into the wall
        RbBody& b = W.bodies[held];
        b.hold_p0 = b.hold_p1;
        b.hold_p1 = b.hold_p1 - V(50, 0, 0);
        W.step();
    }
    for (int t = 0; t < 20; ++t) { W.bodies[held].hold_p0 = W.bodies[held].hold_p1; W.step(); }
    const double held_x = D(W.bodies[held].x.x);
    // lid: angle between its face and shut
    const Vec3fp lid_z = q_rotate(W.bodies[lid].q, { fp_zero, fp_zero, fp_one });
    const double lid_deg = std::atan2(D(lid_z.y), D(lid_z.z)) * 180 / M_PI;
    const Vec3fp hinge_pt = W.bodies[lid].x + q_rotate(W.bodies[lid].q, V(0, 0, -150));
    const double hinge_err = std::hypot(D(hinge_pt.y) - 0.5, D(hinge_pt.z));
    const double drawer_x = D(W.bodies[drawer].x.x) - 1.0;
    const double drawer_off = std::hypot(D(W.bodies[drawer].x.y) - 0.3, D(W.bodies[drawer].x.z));
    std::printf("  lid at %.2f° (limit 10°), hinge drift %.2f mm; drawer out %.1f mm (stop 300), off-axis %.3f mm;"
                " hold within %.1f mm, pinned at x=%.3f (wall face -0.95, half-thickness 0.015)\n",
                lid_deg, hinge_err * 1000, drawer_x * 1000, drawer_off * 1000, follow * 1000, held_x);
    CHECK(lid_deg > 8.5 && lid_deg < 11.5);
    CHECK(hinge_err < 0.002);
    CHECK(std::fabs(drawer_x - 0.3) < 0.002 && drawer_off < 0.001);
    CHECK(follow < 0.01);
    CHECK(held_x > -0.95 + 0.012);      // held against the wall, never through it
}

inline void test_rigid_queries() {
    TEST("rigid: raycast, sweep and overlap queries honour layers and bodies");
    static World W;
    W.reset();
    const u32 floor = W.add_static_box(V(0, -50, 0), V(2000, 50, 2000));
    const u32 b = W.add_body(box(100, 100, 100), V(0, 100, 0), Quatfp::identity(), fp_one);
    W.cols[b + 1].layer = 4;      // the body's collider (index 1) on layer bit 2
    rb_refresh_colliders(W.w);
    RbHit hit;
    CHECK(rb_raycast(W.w, V(0, 1000, 0), { fp_zero, -fp_one, fp_zero }, fp::from_int(5), ~0u, false, -1, &hit));
    CHECK(hit.collider == 1 && std::fabs(D(hit.t) - 0.8) < 1e-6);
    CHECK(rb_raycast(W.w, V(0, 1000, 0), { fp_zero, -fp_one, fp_zero }, fp::from_int(5), ~4u, false, -1, &hit));
    CHECK(hit.collider == i32(floor) && std::fabs(D(hit.t) - 1.0) < 1e-6);
    CHECK(rb_raycast(W.w, V(0, 1000, 0), { fp_zero, -fp_one, fp_zero }, fp::from_int(5), ~0u, false, i32(b), &hit));
    CHECK(hit.collider == i32(floor));
    // sweep a 50 mm sphere down from 1 m: it stops touching the box top at y = 0.25
    RbPose from; from.p = V(0, 1000, 0);
    CHECK(rb_sweep(W.w, sphere(50), from, V(0, 0, 0), ~0u, -1, &hit));
    CHECK(hit.collider == 1 && std::fabs(D(hit.t) - 0.75 / 1.0) < 0.002 && hit.normal.y > M(990));
    i32 ov[4];
    RbPose at; at.p = V(0, 150, 0);
    CHECK(rb_overlap(W.w, sphere(100), at, ~0u, false, -1, ov, 4) == 1 && ov[0] == 1);
    // LEAVING FREE (2026-11-28): a sphere starting 5 mm into the floor's top (beside the box), as a
    // walking body ends a step touching a stair's edge. Moving along the floor or up off it: the plain
    // sweep is stuck at t = 0, the leaving-free one is clear. Moving down into it: a hit at t = 0 either
    // way. Moving along the floor into the box: the box stops it, at the box, not at t = 0.
    {
        RbPose in; in.p = V(-800, 45, 0);                                  // radius 50, floor top at 0
        RbHit h2;
        CHECK(rb_sweep(W.w, sphere(50), in, V(-1200, 45, 0), ~0u, -1, &h2) && h2.t.raw == 0);
        CHECK(!rb_sweep(W.w, sphere(50), in, V(-1200, 45, 0), ~0u, -1, &h2, true));            // along: free
        CHECK(!rb_sweep(W.w, sphere(50), in, V(-800, 400, 0), ~0u, -1, &h2, true));             // up and away: free
        CHECK(rb_sweep(W.w, sphere(50), in, V(-800, -40, 0), ~0u, -1, &h2, true) && h2.t.raw == 0 &&
              h2.collider == i32(floor));                                                        // into it: a hit now
        CHECK(rb_sweep(W.w, sphere(50), in, V(0, 45, 0), ~0u, -1, &h2, true) && h2.collider == 1 &&
              std::fabs(D(h2.t) - 0.65 / 0.8) < 0.01);                                          // the box, where it is
    }
}

inline void test_rigid_bench() {
    TEST("rigid: cost per tick (boxes falling into a pile, then asleep)");
    static World W;
    const u32 counts[] = { 20, 50, 100, 200, 400 };
    for (u32 c : counts) {
        W.reset();
        W.add_static_box(V(0, -50, 0), V(5000, 50, 5000));
        Pcg32 rng; rng.seed(c, 3);
        const u32 side = 10;
        for (u32 i = 0; i < c; ++i) {
            const i64 x = i64(i % side) * 220 - 1000 + i64(rng.next_bounded(20)),
                      z = i64((i / side) % side) * 220 - 1000, y = 120 + i64(i / (side * side)) * 260;
            const i64 hx = 80 + i64(rng.next_bounded(30)), yaw = i64(rng.next_bounded(20000));
            W.add_body(box(hx, 100, 100), V(x, y, z), yaw_milli_deg(yaw), M(500));
        }
        double awake_ms = 0; int awake_ticks = 0;
        auto t0 = std::chrono::steady_clock::now();
        int t = 0;
        for (; t < 200 && W.awake(); ++t) {
            auto a = std::chrono::steady_clock::now();
            W.step();
            awake_ms += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count();
            ++awake_ticks;
        }
        auto a = std::chrono::steady_clock::now();
        for (int k = 0; k < 20; ++k) W.step();
        const double sleep_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - a).count() / 20;
        (void)t0;
        std::printf("  %3u bodies: %.2f ms/tick while settling (%d ticks to sleep), %.3f ms/tick asleep, %u awake left\n",
                    c, awake_ms / (awake_ticks ? awake_ticks : 1), awake_ticks, sleep_ms, W.awake());
    }
}

// GOLDEN: the solver's bytes, pinned. These three were produced IDENTICALLY by clang native
// (x64, MSVC ABI) and by emscripten (wasm32) on 2026-11-25 — the bookcase over 12 ticks, a
// 100-box pile over 8, and 2000 random box-box manifolds — so a compiler that disagrees about
// any of it fails here rather than desyncing two peers. Like the fp golden hash: a change to the
// solver that moves them is a change to every advanced-model game's simulation; re-record them
// deliberately, on both compilers, never to make a failure go away.
inline void test_rigid_golden() {
    TEST("rigid: golden hashes (native == wasm, pinned)");
    static World W;
    W.reset(); BookInfo bk[20]; build_bookcase(W, bk, 42);
    for (int t = 0; t < 12; ++t) W.step();
    CHECK(W.hash() == 0xd047c3196505440aULL);
    W.reset();
    W.add_static_box(V(0, -50, 0), V(5000, 50, 5000));
    Pcg32 rng; rng.seed(100, 3);
    for (u32 i = 0; i < 100; ++i) {
        const i64 x = i64(i % 10) * 220 - 1000 + i64(rng.next_bounded(20)), z = i64((i / 10) % 10) * 220 - 1000, y = 120;
        const i64 hx = 80 + i64(rng.next_bounded(30)), yaw = i64(rng.next_bounded(20000));
        W.add_body(box(hx, 100, 100), V(x, y, z), yaw_milli_deg(yaw), M(500));
    }
    for (int t = 0; t < 8; ++t) W.step();
    CHECK(W.hash() == 0xcb6be3ae0bbe5e79ULL);
    u64 h = 1469598103934665603ULL;
    Pcg32 r2; r2.seed(5, 5);
    for (int k = 0; k < 2000; ++k) {
        RbPose a, b;
        const i64 px = i64(r2.next_bounded(400)) - 200, py = i64(r2.next_bounded(400)) - 200, pz = i64(r2.next_bounded(400)) - 200;
        a.p = V(px, py, pz);
        a.q = q_normalize(Quatfp{ M(i64(r2.next_bounded(2000)) - 1000), M(i64(r2.next_bounded(2000)) - 1000),
                                  M(i64(r2.next_bounded(2000)) - 1000), M(i64(r2.next_bounded(2000)) - 1000) });
        RbPoint pts[4];
        const u32 n = rb_collide(box(100, 60, 80), a, box(150, 100, 120), b, M(5), pts);
        h = (h ^ n) * 1099511628211ULL;
        for (u32 i = 0; i < n; ++i) {
            h = (h ^ u64(pts[i].depth.raw)) * 1099511628211ULL;
            h = (h ^ u64(pts[i].pa.x.raw)) * 1099511628211ULL;
            h = (h ^ u64(pts[i].n.y.raw)) * 1099511628211ULL;
        }
    }
    CHECK(h == 0xfc757b9bb886b8cdULL);
}

// FAST THROWS (design ruling, 2026-11-25: no CCD — game code caps throw speed). How fast can a book hit a
// shelf board and still be stopped? A contact is only resolved toward the near face while the
// book's centre has not crossed the board's mid-plane, so per substep it may travel less than
// the two half-thicknesses together: v_max ≈ (t_board + t_book) / 2 × sim_hz × substeps. This
// measures it at a 30 Hz project's settings (7 substeps: 210 a second) for a 25 mm board and a
// book 30 mm thick flying face-first (a 24 mm board here), then holds the documented cap (docs/physics.md) to never
// tunnel, at any angle the book can be thrown square-on.
inline bool throw_passes(int hz, i64 board_half_mm, i64 book_half_mm, i64 speed_mm_s) {
    static World W;
    W.reset(); rate_config(W.cfg, hz);
    W.cfg.gravity = {};
    W.add_static_box(V(0, 0, 0), V(board_half_mm, 1000, 1000));          // a board on edge, face ±X
    const u32 b = W.add_body(box(book_half_mm, 110, 75), V(-400, 0, 0), Quatfp::identity(), M(450));
    W.bodies[b].v = V(speed_mm_s, 0, 0);
    W.bodies[b].lin_damping = fp_zero;
    for (int t = 0; t < hz; ++t) W.step();
    return W.bodies[b].x.x > fp_zero;                                    // ended beyond the board
}
inline void test_rigid_throw_speed() {
    TEST("rigid: the fastest throw a shelf board stops (30 Hz, 7 substeps, no CCD)");
    const int hz = 30;
    i64 first_pass = -1;
    for (i64 v = 1000; v <= 30000 && first_pass < 0; v += 250)
        if (throw_passes(hz, 12, 15, v)) first_pass = v;
    const double theory = (0.012 + 0.015) * hz * ((200 + hz - 1) / hz);
    std::printf("  a 30 mm book face-first at a 24 mm board first passes through at %.2f m/s "
                "(theory %.2f m/s = (12+15) mm x %d substeps/s)\n",
                first_pass / 1000.0, theory, hz * ((200 + hz - 1) / hz));
    CHECK(first_pass > 0);
    // the documented cap: 80% of (t_board + t_book)/2 × sim_hz × substeps — here 4.5 m/s
    const i64 cap = i64(theory * 0.8 * 1000);
    bool held = true;
    for (i64 v = 500; v <= cap; v += 250) held = held && !throw_passes(hz, 12, 15, v);
    CHECK(held);
    CHECK(first_pass > cap);
}

// ---- CONVEX HULLS -------------------------------------------------------------------------
// A prism of n sides (radius r, half height hh along Y), as vertices + face loops. Loops are
// written CLOCKWISE on purpose for the sides, so rb_hull_build's orientation fix-up is exercised.
inline bool make_prism(RbHull& h, int n, i64 r_mm, i64 hh_mm, bool wedge_tilt = false) {
    Vec3fp v[RB_HULL_V];
    u8 loops[RB_HULL_I];
    u32 nl = 0;
    for (int i = 0; i < n; ++i) {
        const bam32 a = bam32(u64(i) * 4294967296ULL / u64(n));
        const fp cx = fp_cos(a) * M(r_mm), cz = fp_sin(a) * M(r_mm);
        // a wedge: the top ring raised on one side only, so the top face slopes
        const fp top = wedge_tilt ? M(hh_mm) + fp_cos(a) * M(hh_mm) : M(hh_mm);
        v[i] = { cx, -M(hh_mm), cz };
        v[n + i] = { cx, top, cz };
    }
    for (int i = n - 1; i >= 0; --i) loops[nl++] = u8(i);          // bottom
    loops[nl++] = 255;
    for (int i = 0; i < n; ++i) loops[nl++] = u8(n + i);          // top
    loops[nl++] = 255;
    for (int i = 0; i < n; ++i) {                                  // sides, deliberately reversed
        const int j = (i + 1) % n;
        loops[nl++] = u8(i); loops[nl++] = u8(n + i); loops[nl++] = u8(n + j); loops[nl++] = u8(j);
        loops[nl++] = 255;
    }
    return rb_hull_build(h, v, u32(2 * n), loops, nl);
}
inline RbShape hull_shape(const RbHull& h) { RbShape s; s.kind = RB_HULL; s.hull = &h; s.half = (h.hi - h.lo) * M(500); return s; }

inline void test_rigid_hull_narrowphase() {
    TEST("rigid: convex hulls — build, manifolds against every shape, rays");
    static RbHull cube, oct, wedge;
    rb_hull_from_box(cube, V(100, 100, 100));
    CHECK(cube.nf == 6 && cube.ne == 12 && cube.nd == 3);
    CHECK(std::fabs(D(cube.volume) - 0.008) < 1e-6);
    CHECK(fp_abs(cube.centroid.x).raw < 64 && fp_abs(cube.centroid.y).raw < 64);
    CHECK(make_prism(oct, 8, 100, 50));
    CHECK(oct.nf == 10 && oct.nd == 5);               // the ring's 4 directions (opposite sides parallel) + the axis
    const double ovol = 0.5 * 8 * 0.1 * 0.1 * std::sin(2 * M_PI / 8) * 0.1;
    CHECK(std::fabs(D(oct.volume) - ovol) < 1e-5);
    for (u32 f = 0; f < oct.nf; ++f) CHECK(fp_dot(oct.fn[f], oct.centroid) < oct.fd[f]);   // all outward
    CHECK(make_prism(wedge, 6, 150, 60, true));
    RbPoint pts[RB_MAX_POINTS];
    RbPose a, b;
    b.p = V(0, 0, 0);
    // a hull cube resting 1 mm into a box: the box's four-point face manifold, through the hull path
    a.p = V(0, 199, 0);
    u32 n = rb_collide(hull_shape(cube), a, box(500, 100, 500), b, M(5), pts);
    CHECK(n == 4);
    for (u32 i = 0; i < n; ++i) CHECK(std::fabs(D(pts[i].depth) - 0.001) < 2e-6 && pts[i].n.y > M(999));
    // the octagonal prism standing on a box: a face manifold of up to four points, all 1 mm deep
    a.p = V(0, 149, 0); a.q = yaw_milli_deg(11000);
    n = rb_collide(hull_shape(oct), a, box(500, 100, 500), b, M(5), pts);
    CHECK(n == 4);
    for (u32 i = 0; i < n; ++i) CHECK(std::fabs(D(pts[i].depth) - 0.001) < 2e-6);
    // ...and on its side, rolled 90° about Z: a line contact along one side edge pair
    a.q = q_from_axis_angle({ fp_zero, fp_zero, fp_one }, 0x40000000u);
    a.p = V(0, 100 + 92, 0);                          // apothem of the octagon is 0.1·cos(22.5°) = 0.0924
    n = rb_collide(hull_shape(oct), a, box(500, 100, 500), b, M(5), pts);
    CHECK(n >= 2);
    // hull on hull: two octagonal prisms stacked, 1 mm into each other
    RbPose c; c.p = V(0, 99, 0);
    a.p = V(0, 0, 0); a.q = Quatfp::identity();
    n = rb_collide(hull_shape(oct), c, hull_shape(oct), a, M(5), pts);
    CHECK(n == 4 && pts[0].n.y > M(999));
    for (u32 i = 0; i < n; ++i) CHECK(std::fabs(D(pts[i].depth) - 0.001) < 2e-6);
    // sphere on the octagon's top face, against a side face, and at a top edge
    RbPose sp; sp.p = V(0, 50 + 39, 0);
    CHECK(rb_collide(sphere(40), sp, hull_shape(oct), a, M(5), pts) == 1 && std::fabs(D(pts[0].depth) - 0.001) < 2e-6);
    sp.p = V(92 + 39, 0, 0);
    CHECK(rb_collide(sphere(40), sp, hull_shape(oct), a, M(5), pts) == 1 && pts[0].n.x > M(999));
    sp.p = V(100 + 20, 50 + 20, 0);                   // diagonally off the corner vertex (0.1, 0.05, 0)
    CHECK(rb_collide(sphere(30), sp, hull_shape(oct), a, M(5), pts) == 1 &&
          std::fabs(D(pts[0].n.x) - D(pts[0].n.y)) < 1e-3);
    // a capsule lying across the top: two end contacts
    RbPose cp; cp.p = V(0, 50 + 29, 0); cp.q = q_from_axis_angle({ fp_zero, fp_zero, fp_one }, 0x40000000u);
    n = rb_collide(capsule(30, 60), cp, hull_shape(oct), a, M(5), pts);
    CHECK(n >= 2);
    // the box-box path is untouched (the goldens hold it), and agrees with the hull path
    RbPoint q2[RB_MAX_POINTS];
    a.p = V(0, 199, 0); b.p = V(0, 0, 0);
    const u32 nb = rb_collide(box(100, 100, 100), a, box(500, 100, 500), b, M(5), q2);
    CHECK(nb == 4);
    // rays: down onto the wedge's sloping top, onto the octagon's side
    fp t; Vec3fp nn;
    RbPose o; o.p = V(0, 0, 0);
    CHECK(rb_ray_shape(hull_shape(oct), o, V(1000, 0, 0), { -fp_one, fp_zero, fp_zero }, fp::from_int(5), &t, &nn));
    CHECK(std::fabs(D(t) - (1.0 - 0.1)) < 1e-4 && nn.x > M(900));   // the vertical edge at x = 0.1
    CHECK(rb_ray_shape(hull_shape(wedge), o, V(0, 1000, 0), { fp_zero, -fp_one, fp_zero }, fp::from_int(5), &t, &nn));
    CHECK(nn.y > M(500) && nn.x < -M(100));           // the top rises toward +X, so it faces up and -X
    CHECK(!rb_ray_shape(hull_shape(oct), o, V(1000, 1000, 0), { fp_zero, fp_one, fp_zero }, fp::from_int(5), &t, &nn));
    // AABB and bound
    Vec3fp lo, hi;
    rb_shape_aabb(hull_shape(oct), o, &lo, &hi);
    CHECK(std::fabs(D(hi.x) - 0.1) < 1e-6 && std::fabs(D(hi.y) - 0.05) < 1e-6);
}

inline void test_rigid_hull_dynamics() {
    TEST("rigid: hulls in motion — a wedge falls and settles, a box holds on a hull ramp, a stack of prisms sleeps");
    static World W;
    static RbHull oct, wedge, ramp;
    make_prism(oct, 8, 100, 50);
    make_prism(wedge, 6, 150, 60, true);
    // a ramp: a static triangular prism, its slope 20° (rise 0.364 over 1 m)
    {
        Vec3fp v[6] = { V(-500, 0, -500), V(500, 0, -500), V(500, 364, -500),
                        V(-500, 0, 500), V(500, 0, 500), V(500, 364, 500) };
        const u8 loops[] = { 0, 1, 2, 255, 3, 5, 4, 255, 0, 3, 4, 1, 255, 1, 4, 5, 2, 255, 0, 2, 5, 3, 255 };
        CHECK(rb_hull_build(ramp, v, 6, loops, sizeof(loops)));
    }
    W.reset(); rate_config(W.cfg, 30);
    W.add_static_box(V(0, -50, 0), V(5000, 50, 5000));
    {   // the ramp, as a static hull collider
        RbCollider& k = W.cols[W.w.ncols++];
        k = RbCollider{}; k.shape = hull_shape(ramp); k.body = -1; k.local.p = V(2000, 0, 0);
        k.friction = fp_one;
    }
    // a wedge dropped tilted from 0.3 m: it must come to rest flat on the floor and sleep
    const u32 wb = W.add_body(hull_shape(wedge), V(0, 400, 0), q_from_axis_angle({ fp_one, fp_zero, fp_zero }, 0x08000000u), M(1500));
    // a box set on the ramp's slope: friction 1 > tan 20°, it must stay put
    const fp slope = fp::from_ratio(364, 1000);
    const Quatfp tilt = q_from_axis_angle({ fp_zero, fp_zero, fp_one }, fp_rad_to_bam(fp_atan2(slope, fp_one)));
    const Vec3fp on_slope = V(2000, 182, 0) + q_rotate(tilt, V(0, 82, 0));
    const u32 rb = W.add_body(box(80, 80, 80), on_slope, tilt, M(1000));
    W.cols[W.w.ncols - 1].friction = fp_one;
    // three octagonal prisms stacked at x = -1
    u32 st[3];
    for (int k = 0; k < 3; ++k) st[k] = W.add_body(hull_shape(oct), V(-1000, 50 + k * 102 + 2, 0), yaw_milli_deg(k * 7000), M(800));
    int asleep = -1;
    for (int t = 0; t < 300; ++t) { W.step(); if (W.awake() == 0) { asleep = t + 1; break; } }
    const Vec3fp wy = q_rotate(W.bodies[wb].q, { fp_zero, fp_one, fp_zero });
    const double box_slide = std::hypot(D(W.bodies[rb].x.x - on_slope.x), D(W.bodies[rb].x.y - on_slope.y));
    const double top_y = D(W.bodies[st[2]].x.y);
    std::printf("  hulls asleep after %d ticks at 30 Hz; wedge at y %.4f (up.y %.3f), box slid %.2f mm on the "
                "20° hull ramp, prism stack top at %.4f (want 0.250)\n",
                asleep, D(W.bodies[wb].x.y), D(wy.y), box_slide * 1000, top_y);
    CHECK(asleep > 0 && asleep <= 180);
    CHECK(D(W.bodies[wb].x.y) > 0.0 && D(W.bodies[wb].x.y) < 0.2);    // on the floor, not through it
    CHECK(box_slide < 0.005);
    CHECK(std::fabs(top_y - 0.250) < 0.004);
    // HULL GOLDEN: identical from clang x64 and emscripten wasm32 (2026-11-25); same discipline as
    // test_rigid_golden — re-record only deliberately, on both compilers.
    W.reset(); rate_config(W.cfg, 30);
    W.add_static_box(V(0, -50, 0), V(5000, 50, 5000));
    for (int k = 0; k < 6; ++k)
        W.add_body(hull_shape(k % 2 ? oct : wedge), V(k * 400 - 1000, 300 + k * 50, 0), yaw_milli_deg(k * 13000), M(900));
    for (int t = 0; t < 40; ++t) W.step();
    CHECK(W.hash() == 0x9d451935897ab4f3ULL);
}

// RESTING IS FREE, WAKING IS LOCAL (2026-11-26, library scale). A row of thirty books packed face to
// face on a board, placed ASLEEP: the solver makes no pair for them at all. A hand pulls the middle
// one straight out: only the books it presses wake (the next tick), the rest stay bit-still, and
// once it is clear they all sleep again. A box dropped on the row wakes the book it lands on, one
// tick later, and not that book's neighbours; a kinematic paddle wakes what it reaches at once.
// The whole run replays bit for bit.
inline void test_rigid_resting_and_local_wake() {
    TEST("rigid: a sleeping row makes no pairs; a pull, a drop and a paddle wake only what they press");
    static World W, R;
    auto build = [](World& w, u32* row) {
        w.reset();
        w.add_static_box(V(0, -50, 0), V(5000, 50, 5000));                  // the floor
        w.add_static_box(V(0, 290, 0), V(600, 10, 150));                    // the board, top at 300
        for (u32 k = 0; k < 30; ++k) {
            row[k] = w.add_body(box(15, 110, 80), V(i64(k) * 30 - 435, 410, 0), Quatfp::identity(), M(450));
            w.bodies[row[k]].awake = 0;
        }
    };
    static u32 row[30];
    build(W, row);
    W.step(); W.step();
    u32 swept = 0;
    for (u32 i = 0; i < W.w.ncols; ++i) swept += W.cols[i].swept;
    CHECK(W.w.stats.pairs == 0 && swept == 0 && W.awake() == 0);
    // the pull: the middle book held at its front face and drawn out along +z, 0.5 m/s
    const u32 mid = row[15];
    Vec3fp pos0[30]; Quatfp q0[30];
    for (u32 k = 0; k < 30; ++k) { pos0[k] = W.bodies[row[k]].x; q0[k] = W.bodies[row[k]].q; }
    RbBody& h = W.bodies[mid];
    h.hold = 1; h.hold_r = V(0, 0, 80);
    h.hold_p0 = h.hold_p1 = h.x + V(0, 0, 80);
    h.hold_compliance = fp_one / fp::from_int(2000); h.hold_damping = fp::from_int(10); h.hold_max_force = fp::from_int(150);
    u32 awake_max = 0, woken = 0;
    u64 trace = 1469598103934665603ULL;
    for (int t = 0; t < 30; ++t) {
        h.hold_p0 = h.hold_p1;
        if (t < 8) h.hold_p1 = pos0[15] + V(0, 5, 80 + 50 * (t + 1));
        W.step();
        if (W.awake() > awake_max) awake_max = W.awake();
        woken += W.w.stats.woken;
        trace = (trace ^ W.hash()) * 1099511628211ULL;
    }
    u32 others_moved = 0;
    for (u32 k = 0; k < 30; ++k) {
        if (k >= 14 && k <= 16) continue;
        const RbBody& b = W.bodies[row[k]];
        if (!(b.x == pos0[k]) || !(b.q.x == q0[k].x && b.q.y == q0[k].y && b.q.z == q0[k].z && b.q.w == q0[k].w)) ++others_moved;
    }
    const double nd = std::hypot(D(W.bodies[row[14]].x.x - pos0[14].x), D(W.bodies[row[14]].x.z - pos0[14].z));
    std::printf("  pull: %u awake at most (%u woken by a push), %u other books moved, the neighbour %.2f mm, %u awake at the end\n",
                awake_max, woken, others_moved, nd * 1000, W.awake());
    CHECK(awake_max <= 3);
    CHECK(others_moved == 0);
    CHECK(nd < 0.002);
    CHECK(W.awake() == 1);                                             // the held one
    // the same run again: the same bits every tick
    static u32 row2[30];
    build(R, row2);
    R.step(); R.step();
    RbBody& h2 = R.bodies[row2[15]];
    h2.hold = 1; h2.hold_r = V(0, 0, 80); h2.hold_p0 = h2.hold_p1 = h2.x + V(0, 0, 80);
    h2.hold_compliance = fp_one / fp::from_int(2000); h2.hold_damping = fp::from_int(10); h2.hold_max_force = fp::from_int(150);
    u64 trace2 = 1469598103934665603ULL;
    for (int t = 0; t < 30; ++t) {
        h2.hold_p0 = h2.hold_p1;
        if (t < 8) h2.hold_p1 = pos0[15] + V(0, 5, 80 + 50 * (t + 1));
        R.step();
        trace2 = (trace2 ^ R.hash()) * 1099511628211ULL;
    }
    CHECK(trace == trace2);

    // the drop: a box falls onto book 5 of a sleeping row
    build(W, row);
    W.step();
    const u32 drop = W.add_body(box(10, 20, 60), V(i64(5) * 30 - 435, 600, 0), Quatfp::identity(), M(300));   // narrower than a book
    int first_woken_tick = -1;
    bool neighbour_woke = false;
    for (int t = 0; t < 20; ++t) {
        W.step();
        for (u32 k = 0; k < 30; ++k) if (W.bodies[row[k]].awake && first_woken_tick < 0) first_woken_tick = t;
        if (W.bodies[row[3]].awake || W.bodies[row[7]].awake || W.bodies[row[0]].awake || W.bodies[row[29]].awake) neighbour_woke = true;
    }
    std::printf("  drop: the row woke at tick %d of the fall, far books woke: %s\n", first_woken_tick, neighbour_woke ? "yes" : "no");
    CHECK(first_woken_tick > 0 && !neighbour_woke);
    CHECK(W.bodies[drop].x.y > M(500));                                 // it rests on the row, not through it

    // the paddle: a kinematic box swept into book 0 wakes it the tick it arrives
    build(W, row);
    W.step();
    RbBody& kp = W.bodies[W.add_body(box(20, 100, 100), V(-560, 410, 0), Quatfp::identity(), M(1000))];
    kp.kind = RB_KINEMATIC;
    bool woke_same_tick = false;
    for (int t = 0; t < 6 && !woke_same_tick; ++t) {
        kp.x_end = kp.x + V(30, 0, 0); kp.q_end = kp.q;
        W.step();
        kp.x = kp.x_end;
        if (W.bodies[row[0]].awake) woke_same_tick = true;
    }
    CHECK(woke_same_tick);
}

// THE SETTLE BUDGET AND WAKING AT REST (2026-11-27). Twenty rows of fifteen boxes, each row an
// island, all asleep. Woken by the game with nothing pushing them, they sleep again after one
// solved tick. Pushed, with a budget of 100: no tick solves more than 100, the islands take turns
// (no body waits longer than the queue is long), a held box is solved every tick, everything
// settles, and the whole run replays bit for bit.
inline void test_rigid_settle_budget() {
    TEST("rigid: the settle budget takes islands in turn; a body woken at rest sleeps again at once");
    static World W;
    static u32 ids[300];
    auto build = [&]() {
        W.reset(); rate_config(W.cfg, 30);
        W.add_static_box(V(0, -50, 0), V(20000, 50, 20000));
        for (u32 r = 0; r < 20; ++r)
            for (u32 k = 0; k < 15; ++k) {
                const u32 b = W.add_body(box(15, 110, 80), V(i64(k) * 30 - 210, 110, i64(r) * 400 - 4000), Quatfp::identity(), M(450));
                W.bodies[b].awake = 0;
                ids[r * 15 + k] = b;
            }
    };
    // woken by the game, at rest
    build();
    W.step();
    for (u32 i = 0; i < 300; ++i) W.bodies[ids[i]].wake = 1;
    W.cfg.awake_budget = 0;
    W.step();
    CHECK(W.awake() == 0);
    // pushed, under a budget of 100, the middle box of row 7 held
    auto run = [&](u64* trace) {
        build();
        W.cfg.awake_budget = 100;
        W.step();
        Pcg32 rng; rng.seed(9, 9);
        for (u32 i = 0; i < 300; ++i) {
            const i64 jx = i64(rng.next_bounded(61)) - 30;
            const i64 jz = i64(rng.next_bounded(61)) - 30;
            RbBody& b = W.bodies[ids[i]];
            b.wake = 1;
            b.v = V(jx, 20, jz) * b.inv_mass;
        }
        RbBody& h = W.bodies[ids[7 * 15 + 7]];
        h.hold = 1; h.hold_r = Vec3fp{}; h.hold_p0 = h.hold_p1 = h.x;
        h.hold_compliance = fp_one / fp::from_int(2000); h.hold_damping = fp::from_int(10); h.hold_max_force = fp::from_int(150);
        u32 solved_max = 0, wait_max = 0, held_waited = 0;
        int settled = -1;
        u64 tr = 1469598103934665603ULL;
        for (int t = 0; t < 300; ++t) {
            W.step();
            const u32 solved = W.w.stats.awake;           // awake, minus the deferred: what was solved
            if (solved > solved_max) solved_max = solved;
            for (u32 i = 0; i < 300; ++i) if (W.bodies[ids[i]].wait > wait_max) wait_max = W.bodies[ids[i]].wait;
            held_waited += h.wait;
            tr = (tr ^ W.hash()) * 1099511628211ULL;
            if (W.awake() <= 1 && settled < 0) settled = t + 1;
        }
        *trace = tr;
        std::printf("  budget 100: at most %u solved a tick, a body waited %u ticks at most, the held one %u, all asleep but the held box after %d ticks\n",
                    solved_max, wait_max, held_waited, settled);
        CHECK(solved_max <= 100 + 15);                    // whole islands (15) may round the last one up
        CHECK(wait_max <= 3);                             // 300 bodies, 100 a tick: nobody waits past its turn
        CHECK(held_waited == 0);
        CHECK(settled > 0);
    };
    u64 a = 0, b = 0;
    run(&a);
    run(&b);
    CHECK(a == b);
}

// A light, thin body held by one end and yanked: a 0.05 kg cord (a capsule 6 mm thick, 0.5 m
// long) on the game's default hand (2 kN/m, 200 N m/rad, 150 N), its target thrown across the
// room and spun a half turn a tick. Its inverse inertia about its own axis is ~10^7, so a hold
// or contact impulse used to spin it past what fp32.32 can turn into a quaternion (a BLISS_ASSERT
// in q_normalize, or silent garbage in release). The cap keeps |v| and |w| under the documented
// limits, and the run stays exact on replay.
inline void test_rigid_velocity_cap() {
    TEST("rigid: a light thin body held and yanked stays inside the velocity cap");
    static World W;
    double worst_v = 0, worst_w = 0, worst_qerr = 0;
    bool sane = true;
    u64 hashes[2] = {};
    auto len = [](const Vec3fp& v) { return std::sqrt(D(v.x) * D(v.x) + D(v.y) * D(v.y) + D(v.z) * D(v.z)); };
    for (int run = 0; run < 2; ++run) {
        W.reset();
        W.cfg.dt = fp::from_ratio(1, 30); W.cfg.substeps = 7;
        W.add_static_box(V(0, -50, 0), V(3000, 50, 3000));
        W.add_static_box(V(1500, 500, 0), V(50, 500, 3000));              // a wall to be yanked into
        const u32 cord = W.add_body(capsule(3, 247), V(0, 300, 0), Quatfp::identity(), M(50));
        const u32 light = W.add_body(box(1, 150, 1), V(-500, 300, 0), Quatfp::identity(), M(5));   // 5 g, 2 mm square
        for (u32 who : { cord, light }) {
            RbBody& b = W.bodies[who];
            b.lin_damping = fp_zero; b.ang_damping = fp_zero;           // nothing to hide behind
            b.hold = 1; b.hold_rot = 1;
            b.hold_r = V(0, who == cord ? 250 : 150, 0);                // by one end
            b.hold_p0 = b.hold_p1 = b.x + b.hold_r;
            b.hold_compliance = fp::from_ratio(1, 2000);
            b.hold_ang_compliance = fp::from_ratio(1, 200);
            b.hold_damping = fp::from_int(10);
            b.hold_max_force = fp::from_int(150);
        }
        const Vec3fp axes[3] = { { fp_one, fp_zero, fp_zero }, { fp_zero, fp_one, fp_zero }, { fp_zero, fp_zero, fp_one } };
        for (int t = 0; t < 120; ++t) {
            for (u32 who : { cord, light }) {
                RbBody& b = W.bodies[who];
                b.hold_p0 = b.hold_p1; b.hold_q0 = b.hold_q1;
                // yanked: 2 m one way, then back, then up into the wall; turned half a turn a tick
                const i64 k = (t / 5) % 4;
                const Vec3fp to = k == 0 ? V(1400, 400, 0) : k == 1 ? V(-1400, 400, 0) : k == 2 ? V(1450, 900, 500) : V(0, 20, 0);
                b.hold_p1 = to;
                b.hold_q1 = q_mul(q_from_axis_angle(axes[t % 3], 0x80000000u), b.hold_q1);
                // and released for a tick now and then, at whatever it was doing
                b.hold = (t % 17) != 16;
            }
            W.step();
            for (u32 who : { cord, light }) {
                const RbBody& b = W.bodies[who];
                const double qn = std::sqrt(D(b.q.x) * D(b.q.x) + D(b.q.y) * D(b.q.y) + D(b.q.z) * D(b.q.z) + D(b.q.w) * D(b.q.w));
                worst_v = std::fmax(worst_v, len(b.v));
                worst_w = std::fmax(worst_w, len(b.w));
                worst_qerr = std::fmax(worst_qerr, std::fabs(qn - 1));
                if (std::fabs(D(b.x.x)) > 100 || std::fabs(D(b.x.y)) > 100 || std::fabs(D(b.x.z)) > 100) sane = false;
            }
        }
        hashes[run] = W.hash();
    }
    std::printf("  worst |v| %.1f m/s (cap %.0f), worst |w| %.1f rad/s (cap %.0f), |q|-1 at most %.2g; replay %s\n",
                worst_v, D(RbConfig{}.max_lin_speed), worst_w, D(RbConfig{}.max_ang_speed), worst_qerr,
                hashes[0] == hashes[1] ? "exact" : "DIFFERS");
    CHECK(worst_v <= D(RbConfig{}.max_lin_speed) + 1e-6);
    CHECK(worst_w <= D(RbConfig{}.max_ang_speed) + 1e-6);
    CHECK(worst_qerr < 1e-6);
    CHECK(sane);
    CHECK(hashes[0] == hashes[1]);
}

// FLAT HEAPS STAY FLAT (2026-11-28). Thin boxes (20 to 100 mm thick) lying on
// their broad faces, alone and in heaps of three, each tilted by 1.5 degrees or less. They are
// authored asleep and a few millimetres into the box below or into the floor, as hand-placed
// scenes are: a 1.5 degree tilt alone digs a 300 mm box's corner 4 mm into the one under it.
// Woken by the game, or bumped by a paddle pushing the bottom of the heap, they must stay flat.
// Before, the solver pushed the authored overlap out in one substep: 8 mm became 1.7 m/s, and the
// heap jumped onto its edges, 40 to 89 degrees, some never lying flat again. Now the overlap of a
// body woken at rest comes out at RbConfig::depen_speed (rb_step: RB_OVERLAP_SLOW). The run
// replays exactly, and the same heap with depen_speed 0 is shown to tip.
inline void test_rigid_flat_heap() {
    TEST("rigid: a heap of thin flat boxes, authored overlapping, stays flat when woken or bumped");
    static World W;
    auto lying = [](i64 tilt_md, i64 yaw_md, i64 roll_md) {   // local X (the thickness) up; milli-degrees
        auto turn = [](Vec3fp ax, i64 md) { return q_from_axis_angle(ax, fp_rad_to_bam(fp::from_ratio(md, 180000) * FP_PI)); };
        const Vec3fp X = { fp_one, fp_zero, fp_zero }, Y = { fp_zero, fp_one, fp_zero }, Z = { fp_zero, fp_zero, fp_one };
        return q_normalize(q_mul(turn(Y, yaw_md), q_mul(turn(X, tilt_md), q_mul(turn(Z, roll_md), turn(Z, 90000)))));
    };
    auto tilt = [](const RbBody& b) {                         // the thickness axis from world up, degrees
        const Vec3fp a = q_rotate(b.q, { fp_one, fp_zero, fp_zero });
        return std::acos(std::fmin(1.0, std::fabs(D(a.y)))) * 180 / M_PI;
    };
    struct Kind { i64 hx, hy, hz, mass; };
    const Kind kinds[] = { { 10, 115, 75, 80 }, { 18, 150, 118, 300 }, { 50, 160, 120, 733 } };
    // returns the worst tilt seen and the worst at the end; *settled the ticks to sleep
    bool woke_all = true;            // every bumped heap really was woken by the bump
    auto run = [&](const Kind& k, i64 overlap, bool bump, fp depen, double* end, int* settled, u64* hash) {
        W.reset(); rate_config(W.cfg, 30); W.cfg.depen_speed = depen;
        W.add_static_box(V(0, -50, 0), V(5000, 50, 5000));
        u32 ids[3]; i64 y = 0;
        const i64 tilts[3][3] = { { 600, 0, -800 }, { 1500, 17000, -800 }, { -1000, 34000, 1200 } };
        for (int h = 0; h < 3; ++h) {
            y += k.hx - overlap;
            const u32 b = W.add_body(box(k.hx, k.hy, k.hz), V(h * 12, y, h * -9), lying(tilts[h][0], tilts[h][1], tilts[h][2]), M(k.mass));
            RbBody& B = W.bodies[b];
            B.lin_damping = M(200); B.ang_damping = M(400); B.awake = 0;
            W.cols[W.w.ncols - 1].friction = M(700); W.cols[W.w.ncols - 1].restitution = M(50);
            ids[h] = b; y += k.hx;
        }
        // the bump: a paddle (kinematic) pushes the bottom box at its mid-thickness, 10 mm a tick
        // for five ticks from 15 mm away, then stops
        u32 pad = ~0u;
        if (bump) {
            pad = W.add_body(box(20, k.hx * 7 / 10, 60), V(-(k.hy + 20 + 15), k.hx - overlap, 0), Quatfp::identity(), M(1000));
            W.bodies[pad].kind = RB_KINEMATIC;
        }
        auto heap_awake = [&] { u32 n = 0; for (u32 id : ids) n += W.bodies[id].awake; return n; };
        auto step = [&](int t) {
            if (pad != ~0u) {
                RbBody& p = W.bodies[pad];
                p.x_end = p.x + (t < 5 ? V(10, 0, 0) : V(0, 0, 0)); p.q_end = p.q;
                W.step();
                p.x = p.x_end;
            } else {
                W.step();
            }
        };
        step(-1);
        if (!bump) for (u32 id : ids) W.bodies[id].wake = 1;  // the game wakes the heap
        double worst = 0; *settled = -1; bool woke = false;
        for (int t = 0; t < 300; ++t) {
            step(t);
            woke = woke || W.bodies[ids[0]].awake;
            for (u32 id : ids) worst = std::fmax(worst, tilt(W.bodies[id]));
            if (t >= 5 && !heap_awake()) { *settled = t + 1; break; }
        }
        if (bump && !woke) woke_all = false;
        *end = 0; for (u32 id : ids) *end = std::fmax(*end, tilt(W.bodies[id]));
        if (hash) *hash = W.hash();
        return worst;
    };
    const fp depen = RbConfig{}.depen_speed;
    double worst = 0, end_worst = 0; int slowest = 0; bool all_settled = true;
    for (const Kind& k : kinds)
        for (i64 ov : { 4, 8 })
            for (bool bump : { false, true }) {
                double end; int settled;
                worst = std::fmax(worst, run(k, ov, bump, depen, &end, &settled, nullptr));
                end_worst = std::fmax(end_worst, end);
                if (settled < 0) all_settled = false; else slowest = settled > slowest ? settled : slowest;
            }
    u64 h1 = 0, h2 = 0; double e1, e2; int s1, s2;
    run(kinds[0], 8, false, depen, &e1, &s1, &h1);
    run(kinds[0], 8, false, depen, &e2, &s2, &h2);
    double e0, eb0; int s0, sb0;
    const double before = run(kinds[0], 8, false, fp_zero, &e0, &s0, nullptr);
    const double before_bump = run(kinds[2], 8, true, fp_zero, &eb0, &sb0, nullptr);
    std::printf("  12 heaps of three (4 and 8 mm into each other, woken or bumped): worst tilt %.1f deg, %.1f at"
                " the end, asleep within %d ticks; replay %s; with no limit on the push-out: woken %.1f deg (%.1f at"
                " the end), bumped %.1f deg (%.1f at the end)\n",
                worst, end_worst, slowest, h1 == h2 ? "exact" : "DIFFERS", before, e0, before_bump, eb0);
    CHECK(all_settled);
    CHECK(woke_all);
    // a heap settling its authored tilts (a bumped one, its bottom box shoved 35 mm out from under
    // 8 mm of overlap, tilts up to ~15 degrees on the way), not one jumping onto its edges
    CHECK(worst < 20.0);
    CHECK(end_worst < 2.0);        // and lying flat again
    CHECK(h1 == h2);
    CHECK(before > 30.0 && before_bump > 30.0);   // what this guards really does tip without the limit
}

// PUSHED OUT OF OLD OVERLAP, NOT FIRED (2026-11-28, the curse stress run). A book authored asleep
// 50 mm down into a case top is pushed sideways at 0.8 m/s (a curse's impulse, the game's wake). Its
// old overlap must come out at RbConfig::depen_speed like any woken sleeper's, not in one substep:
// before, only a body woken STILL carried RB_OVERLAP_SLOW, and this one left upward at 11 m/s. With
// no limit on the push-out it is shown to fly; the run replays.
inline void test_rigid_pushed_overlap() {
    TEST("rigid: a sleeper in old overlap, woken by a push, leaves at the push's speed");
    static World W;
    auto run = [&](fp depen, double* vmax, double* rise, u64* hash) {
        W.reset(); rate_config(W.cfg, 30); W.cfg.depen_speed = depen;
        W.add_static_box(V(0, -50, 0), V(5000, 50, 5000));                 // the floor
        W.add_static_box(V(0, 400, 0), V(600, 50, 300));                  // a case top at 0.45 m
        const u32 b = W.add_body(box(15, 110, 80), V(0, 450 + 110 - 50, 0), Quatfp::identity(), M(450));   // 50 mm into it
        W.bodies[b].awake = 0;
        W.step();                                                           // asleep: untouched
        const fp y0 = W.bodies[b].x.y;
        W.bodies[b].v = V(-530, 0, 600);                                    // the push: 0.8 m/s, level
        W.bodies[b].wake = 1;
        *vmax = 0;
        for (int t = 0; t < 30; ++t) {
            W.step();
            *vmax = std::fmax(*vmax, D(fp_length(W.bodies[b].v)));
        }
        *rise = D(W.bodies[b].x.y - y0);
        *hash = W.hash();
    };
    double v1, r1, v2, r2, v0, r0; u64 h1, h2, h0;
    run(RbConfig{}.depen_speed, &v1, &r1, &h1);
    run(RbConfig{}.depen_speed, &v2, &r2, &h2);
    run(fp_zero, &v0, &r0, &h0);
    std::printf("  a book 50 mm in a case top, pushed at 0.8 m/s: fastest %.2f m/s, rose %.0f mm; replay %s; with no limit on the "
                "push-out: fastest %.2f m/s, rose %.0f mm\n", v1, r1 * 1000, h1 == h2 ? "exact" : "DIFFERS", v0, r0 * 1000);
    CHECK(v1 < 1.5);               // the push, and the slow push-out: nothing more
    CHECK(h1 == h2);
    CHECK(v0 > 3.0);               // what this guards really does fire the book without the limit (3.9 m/s here)
}

// JAMMED, NOT TREMBLING (2026-11-28). A flat box (36 mm thick, 0.26 kg) authored with part of it
// inside a stair's solid ramp, a static convex wedge whose underside lies on the floor. The ramp
// pushes it down and the floor pushes it up, so the slow push-out (RB_OVERLAP_SLOW) can never
// finish. Pushed on, it rocks at 0.2-0.5 rad/s and creeps along the ramp's foot, awake, with no
// end. Now, after depen_ticks in that overlap, it keeps the overlap it has (RB_OVERLAP_KEPT), comes
// to rest and sleeps, a few centimetres from where it was, and the run replays exactly. The pose is
// the one a woken heap left a box in, beside a 3 m stair (a scene's real geometry, in metres).
inline void test_rigid_jammed() {
    TEST("rigid: a box jammed into a stair's ramp by the floor sleeps instead of trembling");
    static World W;
    static RbHull ramp;
    auto U = [](i64 micro) { return fp::from_ratio(micro, 1000000); };
    {   // the ramp: 2.4 x 3.0 x 5.4 m, its slope from 0.17 m at its toe to 3 m
        const i64 P[8][3] = { { -1200000, -1500000, 2700000 }, { -1200000, 1500000, -2700000 }, { -1200000, -1500000, -2700000 },
                              { -1200000, -1333333, 2700000 }, { 1200000, -1500000, 2700000 }, { 1200000, 1500000, -2700000 },
                              { 1200000, -1500000, -2700000 }, { 1200000, -1333333, 2700000 } };
        Vec3fp v[8];
        for (int i = 0; i < 8; ++i) v[i] = { U(P[i][0]), U(P[i][1]), U(P[i][2]) };
        const u8 loops[] = { 7, 5, 1, 3, 255, 5, 7, 4, 6, 255, 6, 2, 1, 5, 255, 1, 2, 0, 3, 255, 7, 3, 0, 4, 255, 6, 4, 0, 2, 255 };
        CHECK(rb_hull_build(ramp, v, 8, loops, sizeof(loops)));
    }
    auto run = [&](u32 depen_ticks, int* slept, double* moved, double* w_late, u64* hash) {
        W.reset(); rate_config(W.cfg, 30); W.cfg.depen_ticks = depen_ticks;
        W.add_static_box(V(6000, -50, -3000), V(5000, 50, 5000));          // floor top at y = 0
        RbCollider& k = W.cols[W.w.ncols++];
        k = RbCollider{}; k.shape = hull_shape(ramp); k.body = -1;
        k.local.p = V(5400, 1500, -3650); k.local.q = Quatfp{ fp_zero, fp_one, fp_zero, fp_zero };   // turned half round
        const Quatfp q = q_normalize(Quatfp{ M(700), M(713), M(27), M(30) });
        const Vec3fp origin = { U(6530000), U(14000), U(-3357000) };
        const u32 b = W.add_body(box(18, 150, 118), origin + q_rotate(q, V(0, 150, 0)), q, M(260));
        RbBody& B = W.bodies[b];
        B.lin_damping = M(200); B.ang_damping = M(400); B.awake = 0;
        W.cols[W.w.ncols - 1].friction = M(700); W.cols[W.w.ncols - 1].restitution = M(50);
        const Vec3fp x0 = B.x;
        W.step();
        W.bodies[b].wake = 1;
        *slept = -1; *w_late = 0;
        for (int t = 0; t < 300 && *slept < 0; ++t) {
            W.step();
            const Vec3fp w = W.bodies[b].w;
            if (t >= 90) *w_late = std::fmax(*w_late, std::sqrt(D(w.x) * D(w.x) + D(w.y) * D(w.y) + D(w.z) * D(w.z)));
            if (!W.bodies[b].awake) *slept = t + 1;
        }
        const Vec3fp d = W.bodies[b].x - x0;
        *moved = std::sqrt(D(d.x) * D(d.x) + D(d.y) * D(d.y) + D(d.z) * D(d.z));
        if (hash) *hash = W.hash();
    };
    int slept, slept2, late; double moved, moved2, w, w2, wl, ml; u64 h1, h2;
    run(60, &slept, &moved, &w, &h1);                   // the shell's setting at 30 Hz: two seconds
    run(60, &slept2, &moved2, &w2, &h2);
    run(255, &late, &ml, &wl, nullptr);                 // pushed on for 255 ticks: what "never" looked like
    std::printf("  jammed against a stair's ramp: asleep after %d ticks, moved %.0f mm; replay %s; pushed on for 255 ticks"
                " instead: asleep after %d, still turning %.2f rad/s at 3 s, crept %.0f mm\n",
                slept, moved * 1000, h1 == h2 ? "exact" : "DIFFERS", late, wl, ml * 1000);
    CHECK(slept > 0 && slept <= 60 + 30);              // rests once it is called jammed
    CHECK(moved < 0.08);                               // not flung, not walked away
    CHECK(h1 == h2 && slept == slept2);
    CHECK(wl > 0.15);                                  // the tremble this guards was real
}
inline void run_all() {
    test_rigid_hull_narrowphase();
    test_rigid_hull_dynamics();
    test_rigid_golden();
    test_rigid_math();
    test_rigid_narrowphase();
    test_rigid_bookcase(10);
    test_rigid_bookcase(30);            // a 30 Hz project: 7 substeps
    test_rigid_determinism(10);
    test_rigid_determinism(30);
    test_rigid_joints_hold();
    test_rigid_velocity_cap();
    test_rigid_throw_speed();
    test_rigid_queries();
    test_rigid_resting_and_local_wake();
    test_rigid_settle_budget();
    test_rigid_flat_heap();
    test_rigid_pushed_overlap();
    test_rigid_jammed();
    test_rigid_bench();
}

} // namespace rigid_test
