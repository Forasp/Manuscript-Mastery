// Bliss Engine — the ADVANCED physics model: deterministic fixed-point rigid bodies.
//
// project.json "physics_model": "advanced" selects this; "simple" (the default) keeps the
// positional response in collision.h, byte-identical to every Bliss game before this file
// existed. See docs/decisions.md ▸ "Physics & collision" ▸ the two models (design ruling, 2026-11-25).
//
// WHAT IT IS. A substepped XPBD rigid-body solver (Müller et al., "Detailed Rigid Body
// Simulation with Extended Position Based Dynamics", 2020) written in fp32.32:
//   * each sim tick is split into `substeps` equal substeps;
//   * each substep integrates velocity and pose, regenerates contacts for the broad-phase
//     pairs, solves positions ONCE (contacts with static friction, joints, holds), derives
//     velocities from the change in pose, and runs one velocity pass (dynamic friction,
//     restitution, damping).
// Small steps with one iteration each is what makes stacks stand without warm starting —
// and needing no warm starting is what makes it cheap to keep in lockstep: NOTHING persists
// across ticks except each body's pose, velocity, sleep counter and hold target. There is no
// contact cache, no accumulated impulse, no iteration count to tune. A save is the bodies.
//
// DETERMINISM. fp32.32 and integers only — no float, no libm. Every loop runs in index
// order; pairs come out of a total-order sort; nothing iterates a hash map or depends on an
// address. Two machines given the same bodies produce the same bytes.
//
// SCENE-FREE. This header knows nothing about entities or components: the caller (the
// engine's pass in shell/main.cpp) fills flat arrays of bodies, colliders and joints, owns
// every buffer, and reads the results back. That is what lets bliss_tests drive it alone.
#pragma once

#include "../fpmath/fp.h"
#include "../fpmath/quat.h"

namespace bliss {

// ---- linear algebra the solver needs ----------------------------------------------------
struct Mat3fp { Vec3fp r[3]; };       // rows

inline constexpr Vec3fp v3_neg(const Vec3fp& a) { return { -a.x, -a.y, -a.z }; }
inline Vec3fp m3_mul(const Mat3fp& m, const Vec3fp& v) {
    return { fp_dot(m.r[0], v), fp_dot(m.r[1], v), fp_dot(m.r[2], v) };
}
Mat3fp m3_from_quat(const Quatfp& q);                 // q unit
Mat3fp m3_transpose(const Mat3fp& m);
Mat3fp m3_mul_m3(const Mat3fp& a, const Mat3fp& b);
Mat3fp m3_rotate_sym(const Mat3fp& r, const Mat3fp& s);   // r s rᵀ
// Inverse of a symmetric positive-definite 3x3 (an inertia tensor). Normalised by the
// largest diagonal entry first, so a small box's 1e-3 kg m² entries do not vanish into the fp
// grain the way a raw determinant (~1e-9) would. False when singular.
bool m3_inverse_spd(const Mat3fp& m, Mat3fp* out);

// atan2 in radians, (-π, π], by CORDIC: 32 shift-and-add steps and a checked-in table.
fp fp_atan2(fp y, fp x);
inline constexpr fp FP_PI = fp::from_raw(13493037705LL);
// radians → a binary angle (2^32 = one turn), for q_from_axis_angle / fp_sin
bam32 fp_rad_to_bam(fp rad);

// ---- shapes ------------------------------------------------------------------------------
enum RbShapeKind : u8 { RB_SPHERE = 0, RB_BOX = 1, RB_CAPSULE = 2, RB_HULL = 3 };

// A CONVEX HULL (design ruling, 2026-11-25: build real hulls): vertices and outward planar faces in the
// shape's own frame, with the edges and their distinct directions the SAT needs. Built once from
// its data (rb_hull_build) and shared by every collider that uses it; the solver only reads it.
// Collided by SAT over face normals and edge-edge axes with reference-face clipping (against a
// box, a hull is met as the box's own hull), and against spheres and capsules by closest points.
inline constexpr u32 RB_HULL_V = 32, RB_HULL_F = 32, RB_HULL_I = 192, RB_HULL_E = 96;
struct RbHull {
    u32 nv = 0, nf = 0, ne = 0, nd = 0;
    Vec3fp v[RB_HULL_V];
    Vec3fp fn[RB_HULL_F];       // outward unit face normals
    fp fd[RB_HULL_F];           // plane offsets: fn·x = fd on the face
    u16 fs[RB_HULL_F + 1];      // face f's loop is fi[fs[f] .. fs[f+1]), counter-clockwise outside
    u8 fi[RB_HULL_I];
    u8 e0[RB_HULL_E], e1[RB_HULL_E], ed[RB_HULL_E];   // edge vertex pair, its direction index
    Vec3fp dir[RB_HULL_E];      // distinct unit edge directions
    Vec3fp centroid;            // of the solid
    fp volume;
    Vec3fp lo, hi;              // bounds in the shape frame
    fp bound;                   // max |v|: the sphere about the shape origin that holds it
};
// From vertices and face loops (vertex indices, each loop ended by 255; either winding — the
// outside is found from the centroid). False when over the limits above or degenerate.
bool rb_hull_build(RbHull& h, const Vec3fp* v, u32 nv, const u8* loops, u32 nloops_bytes);
// A box as a hull (8 vertices, 6 faces): how a box meets a hull.
void rb_hull_from_box(RbHull& h, const Vec3fp& half);

struct RbShape {
    u8 kind = RB_SPHERE;
    fp radius;                  // sphere, capsule
    Vec3fp half;                // box half extents; capsule: half.y = half the SEGMENT (axis = local Y)
    const RbHull* hull = nullptr;   // RB_HULL: the hull, owned by the caller, alive for the tick
};
struct RbPose { Vec3fp p; Quatfp q = Quatfp::identity(); };

// One contact point. `n` points from B to A; `pa` is A's deepest point, `pb` B's surface
// point; depth > 0 is penetration, depth < 0 a gap (kept within `margin`, so a resting
// contact survives the substep that lifts it by a hair).
struct RbPoint { Vec3fp pa, pb, n; fp depth; };
inline constexpr u32 RB_MAX_POINTS = 4;
u32 rb_collide(const RbShape& a, const RbPose& pa, const RbShape& b, const RbPose& pb,
               fp margin, RbPoint out[RB_MAX_POINTS]);
// World AABB of a posed shape.
void rb_shape_aabb(const RbShape& s, const RbPose& p, Vec3fp* lo, Vec3fp* hi);
// The radius of the sphere about the shape's own origin that encloses it.
fp rb_shape_bound(const RbShape& s);
// Ray (origin o, UNIT direction d) against one posed shape: nearest t in [0, max_t] and the
// surface normal there. A ray starting inside hits at t = 0.
bool rb_ray_shape(const RbShape& s, const RbPose& p, const Vec3fp& o, const Vec3fp& d,
                  fp max_t, fp* t_out, Vec3fp* n_out);

// Closest points of two segments p0+s(p1-p0), q0+t(q1-q0). Ericson, RTCD §5.1.9.
void rb_closest_segments(const Vec3fp& p0, const Vec3fp& p1, const Vec3fp& q0, const Vec3fp& q1,
                         Vec3fp* cp, Vec3fp* cq);

// ---- mass ---------------------------------------------------------------------------------
// A part of a compound body, posed in the body object's own frame.
struct RbPart { RbShape shape; RbPose pose; };
struct RbMass {
    fp inv_mass;
    Vec3fp com;                 // centre of mass in the object frame
    Mat3fp inv_inertia;         // about the COM, object frame
};
// `mass` is the WHOLE body's, spread over the parts by volume (uniform density). No parts:
// a solid sphere of radius 0.25 about the origin.
RbMass rb_mass_properties(fp mass, const RbPart* parts, u32 n);

// ---- bodies, colliders, joints ------------------------------------------------------------
enum : u8 { RB_DYNAMIC = 0, RB_KINEMATIC = 1 };
// RbBody::sleep_ticks with this bit: woken while still (by the game, a probe, a joint), not yet
// solved since — its first solved tick decides whether it sleeps again at once (rb_step ▸ 5).
inline constexpr u32 RB_REST_WOKEN = 0x40000000u;
// ...and this one: woken at rest, and still in OLD OVERLAP (a box authored a few millimetres into
// another, or into the floor). Its contacts push that overlap out at no more than
// RbConfig::depen_speed. The bit stays while any of its contacts still overlaps past depen_slop at
// the end of a tick. A body that was never asleep never has it: a pile landing, a stack resting,
// an impact are solved as ever (2026-11-28).
inline constexpr u32 RB_OVERLAP_SLOW = 0x20000000u;
// ...and, while RB_OVERLAP_SLOW lasts, the ticks it has lasted (bits 20-27). After
// RbConfig::depen_ticks, a body that is still overlapping is jammed, not slow: it is wedged into
// something it cannot leave (a box authored inside a static one, with the floor beneath). It then
// carries RB_OVERLAP_KEPT and keeps the overlap it has, so it comes to rest and sleeps instead of
// trembling there for ever (2026-11-28). Only new overlap is resolved. Everything clears when it
// sleeps, or once nothing it touches overlaps past depen_slop.
inline constexpr u32 RB_OVERLAP_KEPT = 0x10000000u;
inline constexpr u32 RB_OVERLAP_TICK = 0x00100000u;
inline constexpr u32 RB_OVERLAP_TICKS = 0x0FF00000u;
inline constexpr u32 RB_SLEEP_FLAGS = RB_REST_WOKEN | RB_OVERLAP_SLOW | RB_OVERLAP_KEPT | RB_OVERLAP_TICKS;

struct RbBody {
    // ---- in: the caller sets these every tick ----
    u8 kind = RB_DYNAMIC;
    u8 awake = 1;               // in/out: asleep bodies are not integrated
    u8 wake = 0;                // in: something outside the solver disturbed it this tick
    u8 hold = 0;                // in: the hold spring is on
    u8 hold_rot = 0;            // in: the hold also drives orientation
    u8 moving = 0;              // scratch: a kinematic body given a move this tick (else it is still)
    // in: an ASLEEP body whose mass and inertia the caller has not filled (they are never read
    // while it sleeps): rb_step asks RbWorld::mass_fn for them if it wakes it. Its COM must be
    // its x as given (a single shape centred on the body).
    u8 mass_pending = 0;
    u8 deferred = 0;            // scratch: the settle budget left it for a later tick (rb_step)
    u32 sleep_ticks = 0;        // in/out: consecutive ticks under the sleep thresholds
    u32 wait = 0;               // in/out: ticks the settle budget has deferred it in a row
    Vec3fp x;                   // COM, world (kinematic: the START of the tick)
    Quatfp q = Quatfp::identity();
    Vec3fp v, w;                // linear / angular velocity, world
    Vec3fp x_end;               // kinematic only: where it is at the END of the tick
    Quatfp q_end = Quatfp::identity();
    fp inv_mass;                // 0: immovable (kinematic bodies are forced to 0)
    Mat3fp inv_inertia;         // object frame, about the COM
    fp gravity_scale = fp_one;
    fp lin_damping, ang_damping;    // per second
    Vec3fp force, torque;       // world, held constant over the tick, applied at the COM
    // THE HOLD: a soft spring from a point on the body to a target that moves from p0/q0 at
    // the start of the tick to p1/q1 at its end. Compliance is XPBD's α (metres per newton —
    // 0 is rigid); damping pulls the body's velocity toward the target's, per second.
    Vec3fp hold_r;              // grab point minus COM, object frame
    Vec3fp hold_p0, hold_p1;
    Quatfp hold_q0 = Quatfp::identity(), hold_q1 = Quatfp::identity();
    fp hold_compliance, hold_ang_compliance, hold_damping;
    fp hold_max_force;          // newtons; 0 = no cap (the hand can pull as hard as it likes)
    // ---- scratch: the solver's own, meaningless between ticks ----
    Vec3fp xp, x0, vp, wp;
    Quatfp qp = Quatfp::identity(), q0 = Quatfp::identity();
    Mat3fp iw;                  // world inverse inertia, this substep
    i32 island = 0;
    u8 overlap_left = 0;        // scratch: an RB_OVERLAP_SLOW contact still overlaps past the slop
    u8 pad2_[3] = {};
};

struct RbCollider {
    RbShape shape;
    i32 body = -1;              // index into bodies; -1 = static, part of the world
    RbPose local;               // relative to the body's COM in its frame; static: the WORLD pose
    fp friction = fp::from_ratio(1, 2);
    fp restitution;
    u32 layer = 1;              // ONE bit
    u32 mask = ~0u;             // the layers it meets
    i32 group = 0;              // same nonzero group: reported, never pushed apart
    u8 trigger = 0;             // reported, never pushed apart
    // out: the last rb_step SWEPT this collider (it was active, or its body woke): its pairs were
    // made and reported. 0: PASSIVE — the world, an asleep body, a still kinematic one — whose
    // pairs with other passive colliders were not made, because nothing in them can change: the
    // caller keeps last tick's contacts between two passive colliders exactly as they were.
    u8 swept = 0;
    u8 pad_[2] = {};
    // scratch, refreshed by rb_step / rb_refresh_colliders
    RbPose world;
    Vec3fp lo, hi;
};

enum RbJointKind : u8 { RBJ_HINGE = 0, RBJ_SLIDER = 1, RBJ_FIXED = 2 };
struct RbJoint {
    u8 kind = RBJ_HINGE;
    u8 limited = 0;
    u8 pad_[2] = {};
    i32 a = -1, b = -1;         // body indices; -1 = the world
    Vec3fp ra, rb;              // anchor: minus COM in the body frame (the world point for -1)
    Vec3fp axa, axb;            // unit hinge / slide axis, in each frame (world for -1)
    Vec3fp refa, refb;          // unit ⟂ the axis: where hinge angle 0 is, in each frame
    Quatfp qrel = Quatfp::identity();   // slider / fixed: rest orientation q_a⁻¹ q_b
    fp lo, hi;                  // hinge: radians; slider: metres along the axis
    fp compliance;              // XPBD α of the positional + angular parts (0 rigid)
    fp damping;                 // relative angular (hinge) / linear (slider) damping, per second
};

// A touching collider pair after a tick: what the caller turns into contact events.
struct RbTouch {
    u32 ca, cb;                 // collider indices, ca < cb
    u8 trigger;                 // report-only pair (trigger or same group)
    u8 dormant;                 // both sides asleep (or asleep against the world): not
                                // re-tested this tick — the caller keeps last tick's answer
    u8 pad_[2];
    fp impulse;                 // normal impulse over the tick, N·s
    Vec3fp point, normal;       // the deepest point (on B) and the normal (B → A)
};

struct RbConfig {
    Vec3fp gravity = { fp_zero, fp::from_ratio(-981, 100), fp_zero };
    fp dt = fp::from_ratio(1, 10);          // one sim tick, seconds
    u32 substeps = 20;
    u32 iterations = 1;                     // contact position passes per substep
    u32 manifold_iterations = 2;            // local passes over one pair's points, per pass
    fp stack_scale = fp::from_ratio(1, 4);  // resting stacks: the lower body's share (1 = off)
    // THE VELOCITY CAP (2026-11-27): no dynamic body moves faster than max_lin_speed or turns
    // faster than max_ang_speed, and no single position correction (a contact, a joint, the
    // hold) turns one further than max_ang_speed × the substep. A light, thin body (a 0.05 kg
    // cord) has an inverse inertia near 10^7 about its own axis; uncapped, one hold or contact
    // impulse spun it past what fp32.32 can turn into a quaternion. Ordinary motion never
    // reaches either cap (a dropped box needs a 500 m fall for 100 m/s). 0 = no cap.
    fp max_lin_speed = fp::from_int(100);   // m/s
    fp max_ang_speed = fp::from_int(100);   // rad/s (about 16 turns a second)
    u32 sleep_ticks = 5;                    // under the thresholds this many ticks → asleep
    fp sleep_lin = fp::from_ratio(5, 100);  // m/s
    fp sleep_ang = fp::from_ratio(10, 100); // rad/s
    fp margin = fp::from_ratio(5, 1000);    // contact search distance, m
    // THE SETTLE BUDGET (2026-11-27): at most this many awake dynamic bodies are solved in one
    // tick (0 = no limit). Above it, whole islands are solved in turn — the longest-waiting first —
    // and the rest wait a tick standing still, as if asleep; an island bigger than the budget is
    // solved in index-ordered parts. A held body is always solved. Deterministic: the order is
    // each body's `wait`, which the caller keeps with the body.
    u32 awake_budget = 0;
    // AUTHORED OVERLAP COMES OUT SLOWLY (2026-11-28). A body woken at rest (RB_OVERLAP_SLOW) that
    // starts a substep already overlapping something (a box authored a few millimetres into
    // another, or into the floor) is pushed apart at no more than depen_speed. Only the overlap
    // beyond depen_slop counts, and overlap made this substep is still resolved in full. Pushed
    // apart in one substep, 8 mm became 1.7 m/s, and a heap of flat thin boxes jumped onto their
    // edges. 0 = no limit.
    fp depen_speed = fp::from_ratio(10, 100);   // m/s
    fp depen_slop = fp::from_ratio(1, 1000);    // m
    u32 depen_ticks = 20;                       // still overlapping after this many ticks: jammed (≤ 255)
    // ANY OLD OVERLAP, NO FASTER THAN THIS (2026-12-04, late-join's set-down trace: a held letter set down into
    // a neighbour flung both 19 m in 12 ticks). An awake body, or one teleported into place, never carries
    // RB_OVERLAP_SLOW, so whatever it overlapped at the start of a substep came out in that substep: depth / h,
    // 30 mm at 210 substeps a second is 6 m/s, more for deeper. Every contact's overlap at the start of a
    // substep, past depen_slop, now comes out at no more than depen_max (an RB_OVERLAP_SLOW body's is still
    // limited to depen_speed, the lower). Overlap made this substep (a landing, an impact, a weight) is still
    // resolved in full. 0 = no limit (the default: the rigid goldens); the shell sets 1 m/s (a body let go at 1 m/s rises 5 cm;
    // at 2 m/s, 20).
    fp depen_max = fp_zero;                     // m/s
};

// Scratch the caller owns. Capacities in elements.
struct RbScratch {
    u64* keys = nullptr;  u64* keys2 = nullptr;      // ≥ collider count
    struct Pair { u32 a, b; u8 flags; u8 pad_[3]; fp impulse; RbPoint deep; u8 touched; u8 pad2_[7]; fp friction, restitution; };
    Pair* pairs = nullptr; u32 pair_cap = 0;
    u64* order = nullptr; u64* order2 = nullptr;     // ≥ pair_cap: the solve order
    struct Contact {
        u32 pair; i32 ba, bb;
        Vec3fp ra, rb;          // anchor offsets in each body frame (world points for statics)
        Vec3fp n;               // B → A, world
        fp lambda_n;            // this substep's normal multiplier
        fp friction, restitution;
        fp vn0;                 // normal velocity before the substep (for restitution)
        fp keep;                // overlap left for later substeps (old overlap past depen_speed × h)
    };
    Contact* contacts = nullptr; u32 contact_cap = 0;
    i32* uf = nullptr;                               // ≥ 2 × body count
    u32* aux = nullptr;                              // ≥ 3 × collider count + 1: sweep flags and skips
    i32* blist = nullptr;                            // ≥ body count: the bodies that move this tick
    u64* bkeys = nullptr;                            // ≥ 2 × (body count + 1): the settle budget's order
};

struct RbStats {
    u32 bodies, awake, pairs, active_pairs, contacts_last, overflow;
    u32 woken;                  // asleep bodies an energetic neighbour woke this tick
    u32 swept;                  // colliders whose pairs were made (the rest were passive)
    u32 deferred;               // awake bodies the settle budget left for a later tick
};

struct RbWorld {
    RbBody* bodies = nullptr;   u32 nbodies = 0;
    RbCollider* cols = nullptr; u32 ncols = 0;
    RbJoint* joints = nullptr;  u32 njoints = 0;
    RbScratch scratch;
    RbTouch* touches = nullptr; u32 ntouches = 0; u32 touch_cap = 0;
    RbStats stats = {};
    // fills inv_mass / inv_inertia of a body flagged mass_pending when the tick wakes it
    void (*mass_fn)(void* ctx, u32 body, RbBody& b) = nullptr;
    void* mass_ctx = nullptr;
};

// One sim tick.
void rb_step(RbWorld& w, const RbConfig& c);

// Collider world poses and AABBs from the bodies' current poses (rb_step does this itself;
// call it before queries when bodies or statics moved since).
void rb_refresh_colliders(RbWorld& w);

// Apply an impulse J (N·s, world) at world offset r from the COM. Wakes the body.
void rb_apply_impulse(RbBody& b, const Vec3fp& j, const Vec3fp& r);
// The world inverse inertia of a body at its current orientation.
Mat3fp rb_world_inv_inertia(const RbBody& b);

// ---- queries (deterministic: fine to use in the sim) ---------------------------------------
struct RbHit {
    i32 collider = -1;
    fp t;                       // distance along the ray / fraction of the sweep
    Vec3fp point, normal;       // world; normal faces the query
};
// Nearest collider whose layer is in `mask`, from o along UNIT d, within max_t. Triggers
// are skipped unless `triggers`; colliders of body `ignore_body` (-1: none) are skipped.
bool rb_raycast(const RbWorld& w, const Vec3fp& o, const Vec3fp& d, fp max_t, u32 mask,
                bool triggers, i32 ignore_body, RbHit* out);
// Move `shape` from `from` to `to` (orientation fixed) and report the first collider it
// touches: t is the fraction [0,1] of the move at which it does. Conservative advancement in
// steps no longer than the shape is thin, then bisection.
// A shape that STARTS overlapping a collider is hit at t = 0 by it. With `leaving_free`, only a
// collider the move goes INTO (the move against its contact normal) is; one the move leaves or
// slides along is passed over for the rest of the sweep (2026-11-28). A character controller wants
// this: a body that ends a step touching the stair's edge, a chair's back or a gallery's underside
// must still be able to walk away from it, not stand frozen. A straight move out of a convex shape
// cannot come back into it, so passing it over lets nothing through.
bool rb_sweep(const RbWorld& w, const RbShape& shape, const RbPose& from, const Vec3fp& to,
              u32 mask, i32 ignore_body, RbHit* out, bool leaving_free = false);
// Colliders overlapping a posed shape; returns the count (writes at most cap indices).
u32 rb_overlap(const RbWorld& w, const RbShape& shape, const RbPose& pose, u32 mask,
               bool triggers, i32 ignore_body, i32* out, u32 cap);

// ---- the contact a listener hears (the engine's pass publishes it; game code subscribes) -------
// A contact as a listener sees it: the rich twin of CollisionEvent, on CH_PHYSICS_CONTACT.
// Collider entities ordered a < b (as CH_COLLISION orders them), their RigidBody objects (-1 for
// the world), the tick's normal impulse (N s), and the deepest point and the normal from b to a,
// all fp raw. A pair whose bodies are BOTH ASLEEP sends nothing (no STAY) — it is still touching,
// and its EXIT will come when it stops.
struct PhysicsContactEvent {
    i32 a, b;
    i32 body_a, body_b;
    u8 phase;               // ContactPhase
    u8 trigger;             // a trigger or same-group pair: reported, never pushed
    u8 pad_[6];
    i64 impulse;
    i64 px, py, pz;
    i64 nx, ny, nz;
};
// Channel 3: 2 is the lockstep layer's CH_NET_PEER (mp late-join), and a channel registered twice
// is an assert. Listeners use the constant, never the number.
inline constexpr u16 CH_PHYSICS_CONTACT = 3;

} // namespace bliss
