#include "collision.h"

#include <algorithm>

namespace bliss {

// After a rewind the two bodies land EXACTLY on contact in exact arithmetic —
// but fp_sqrt floors, so in fixed point they can land a hair inside. This bias
// is added to whatever penetration survives the rewind so a resolved pair ends
// strictly clear rather than one raw unit overlapped (which would re-fire the
// same contact forever). 2⁻²⁴ ≈ 6e-8 world units: invisible at a scale where a
// fighter is 0.02 and an orbit is 60.
static constexpr fp SEPARATION_BIAS = fp::from_raw(256);

// BROADPHASE: sweep-and-prune on X. Every body gets an interval [x - r, x + r]
// from its bounding radius; sorted by the low end (index as the tiebreak, so the
// order is a pure function of state and two peers agree), a pair is only tested
// while the second interval starts before the first ends. A large scene has
// thousands of colliders, almost all of them walls kilometres apart; the old
// all-pairs loop was the whole tick. Pairs come out as {lower, higher} index,
// as before.
static constexpr u32 SAP_MAX = 8192;
static u32 g_sap_order[SAP_MAX];
static u32 g_sap_next[SAP_MAX + 1];        // per sorted position: the next one that is not a still box
static fp  g_sap_lo[SAP_MAX], g_sap_hi[SAP_MAX];
u32 collide_detect(const ColliderBody* bodies, u32 n, ContactPair* out, u32 cap) {
    u32 count = 0;
    if (n > SAP_MAX) n = SAP_MAX;
    for (u32 i = 0; i < n; ++i) {
        const fp r = collide_bound_radius(bodies[i]);
        g_sap_lo[i] = bodies[i].pos.x - r; g_sap_hi[i] = bodies[i].pos.x + r;
        g_sap_order[i] = i;
    }
    std::sort(g_sap_order, g_sap_order + n, [](u32 a, u32 b) {
        return g_sap_lo[a] < g_sap_lo[b] || (g_sap_lo[a] == g_sap_lo[b] && a < b);
    });
    // RESTING IS FREE (2026-11-26, large-world scale): a box that kept its place (pos == prev) never
    // meets another such box (below), so for one of them the sweep walks only the colliders that
    // are NOT still boxes, through a skip list over the sorted order. The pairs, and their order,
    // are exactly the full sweep's — it only stops visiting pairs that would be skipped anyway.
    auto still_box = [&](u32 k) { return bodies[k].shape == SHAPE_BOX && bodies[k].pos == bodies[k].prev; };
    g_sap_next[n] = n;
    for (u32 oi = n; oi-- > 0;) g_sap_next[oi] = still_box(g_sap_order[oi]) ? g_sap_next[oi + 1] : oi;
    for (u32 oi = 0; oi < n; ++oi) {
        const u32 i = g_sap_order[oi];
        const fp hi = g_sap_hi[i];
        const bool resting = still_box(i);
        for (u32 oj = resting ? g_sap_next[oi + 1] : oi + 1; oj < n; oj = resting ? g_sap_next[oj + 1] : oj + 1) {
            const u32 j = g_sap_order[oj];
            if (g_sap_lo[j] > hi) break;
            // STATIC GEOMETRY never meets static geometry: two boxes that both kept their
            // place this tick (a wall's trajectory is its LOCAL motion, so the walls of a
            // moving vehicle are still) are not a contact. Box-box is a bounding-sphere test,
            // so a room's adjacent walls would otherwise all "touch" — thousands of pairs
            // that crowd the pair cap and the contact lists the characters need.
            if (bodies[i].shape == SHAPE_BOX && bodies[j].shape == SHAPE_BOX &&
                bodies[i].pos == bodies[i].prev && bodies[j].pos == bodies[j].prev) continue;
            if (!collide_overlapping(bodies[i], bodies[j])) continue;
            if (count >= cap) return count;
            out[count++] = i < j ? ContactPair{ i, j } : ContactPair{ j, i };
        }
    }
    return count;
}

// ---- shapes -----------------------------------------------------------------
bool collide_box_closest(const ColliderBody& bx, const Vec3fp& p,
                         Vec3fp* local_out, Vec3fp* closest_local_out) {
    const Vec3fp l = q_rotate(q_conjugate(bx.rot), p - bx.pos);
    const Vec3fp c = { fp_clamp(l.x, -bx.half.x, bx.half.x),
                       fp_clamp(l.y, -bx.half.y, bx.half.y),
                       fp_clamp(l.z, -bx.half.z, bx.half.z) };
    if (local_out) *local_out = l;
    if (closest_local_out) *closest_local_out = c;
    return l == c;
}

// Sphere `s` against box `b`: distance from the sphere's centre to the box
// surface minus the radius. Inside the box the distance is NEGATIVE (the depth
// to the nearest face), so the gap keeps decreasing as the centre goes deeper,
// which is what a bisection needs to stay monotone.
static fp gap_sphere_box(const ColliderBody& s, const ColliderBody& b) {
    Vec3fp l, c;
    if (collide_box_closest(b, s.pos, &l, &c)) {
        fp depth = b.half.x - fp_abs(l.x);
        depth = fp_min(depth, b.half.y - fp_abs(l.y));
        depth = fp_min(depth, b.half.z - fp_abs(l.z));
        return -depth - s.radius;
    }
    return fp_length(l - c) - s.radius;
}

fp collide_gap(const ColliderBody& a, const ColliderBody& b) {
    if (a.shape == SHAPE_SPHERE && b.shape == SHAPE_SPHERE)
        return fp_length(b.pos - a.pos) - (a.radius + b.radius);
    if (a.shape == SHAPE_SPHERE) return gap_sphere_box(a, b);
    if (b.shape == SHAPE_SPHERE) return gap_sphere_box(b, a);
    return fp_length(b.pos - a.pos) - (collide_bound_radius(a) + collide_bound_radius(b));
}

// The contact normal of a sphere against a box, pointing from the box toward
// the sphere, and the penetration depth along it. Outside: from the closest
// surface point to the centre. Inside: the nearest face's outward axis (the
// direction of least travel out), which is the same face gap_sphere_box picked.
static void sphere_box_normal(const ColliderBody& s, const ColliderBody& b,
                              Vec3fp* n_out, fp* pen_out) {
    Vec3fp l, c;
    if (!collide_box_closest(b, s.pos, &l, &c)) {
        const Vec3fp d = l - c;
        const fp dist = fp_length(d);
        const Vec3fp nl = dist.raw > 0 ? Vec3fp{ d.x / dist, d.y / dist, d.z / dist }
                                       : Vec3fp{ fp_one, fp_zero, fp_zero };
        *n_out = q_rotate(b.rot, nl);
        *pen_out = s.radius - dist;
        return;
    }
    fp dx = b.half.x - fp_abs(l.x), dy = b.half.y - fp_abs(l.y), dz = b.half.z - fp_abs(l.z);
    Vec3fp nl; fp depth;
    if (dx <= dy && dx <= dz)      { nl = { l.x.raw < 0 ? -fp_one : fp_one, fp_zero, fp_zero }; depth = dx; }
    else if (dy <= dz)             { nl = { fp_zero, l.y.raw < 0 ? -fp_one : fp_one, fp_zero }; depth = dy; }
    else                           { nl = { fp_zero, fp_zero, l.z.raw < 0 ? -fp_one : fp_one }; depth = dz; }
    *n_out = q_rotate(b.rot, nl);
    *pen_out = depth + s.radius;
}

// Sphere S into box B: the same two stages as the sphere pair, with the rewind
// found by BISECTION rather than a quadratic, because the gap is piecewise. A
// fixed iteration count in fixed point is deterministic; 24 halvings of one
// tick's motion is far below the fp grain.
static void resolve_sphere_box(ColliderBody& S, ColliderBody& B) {
    if (collide_gap(S, B).raw >= 0) return;
    const Vec3fp ts = collide_trajectory(S);
    const Vec3fp tb = collide_trajectory(B);
    const Vec3fp s0 = S.pos, b0 = B.pos;
    ColliderBody s = S, b = B;
    s.pos = s0 - ts; b.pos = b0 - tb;             // u = 1: the whole tick undone
    if (collide_gap(s, b).raw >= 0) {
        // clear somewhere in [0,1]: find the first moment, going backwards, at
        // which the pair is merely touching: the smallest u with gap >= 0
        fp lo = fp_zero, hi = fp_one;
        for (int i = 0; i < 24; ++i) {
            const fp mid = fp::from_raw((lo.raw + hi.raw) >> 1);
            s.pos = s0 - ts * mid; b.pos = b0 - tb * mid;
            if (collide_gap(s, b).raw >= 0) hi = mid; else lo = mid;
        }
        S.pos = s0 - ts * hi; B.pos = b0 - tb * hi;
    }
    // whatever the rewind could not reach (or a pre-existing overlap) is
    // pushed out along the contact normal, split by trajectory magnitudes
    fp pen; Vec3fp n;
    sphere_box_normal(S, B, &n, &pen);
    if (pen.raw <= 0) return;
    pen += SEPARATION_BIAS;
    const fp ms = fp_length(ts), mb = fp_length(tb);
    const fp total = ms + mb;
    if (total.raw == 0) return;
    S.pos = S.pos + n * (pen * ms / total);
    B.pos = B.pos - n * (pen * mb / total);
}

void collide_resolve(ColliderBody& A, ColliderBody& B) {
    if (A.shape != B.shape) {                     // exactly one is a box
        if (A.shape == SHAPE_SPHERE) resolve_sphere_box(A, B);
        else                          resolve_sphere_box(B, A);
        return;
    }
    if (A.shape == SHAPE_BOX) {                   // box-box: bounding spheres
        ColliderBody a = A, b = B;
        a.shape = b.shape = SHAPE_SPHERE;
        a.radius = collide_bound_radius(A); b.radius = collide_bound_radius(B);
        collide_resolve(a, b);
        A.pos = a.pos; B.pos = b.pos;
        return;
    }
    const fp R = A.radius + B.radius;
    Vec3fp d = B.pos - A.pos;
    const fp c = fp_dot(d, d) - R * R;
    if (c.raw >= 0) return;                       // already clear

    const Vec3fp ta = collide_trajectory(A);
    const Vec3fp tb = collide_trajectory(B);
    const Vec3fp w = ta - tb;                     // how the gap opens as we rewind

    // ---- 1. rewind both bodies by the same fraction of their own motion ----
    // |d + u·w|² = R²  ⇒  (w·w)u² + 2(d·w)u + (d·d − R²) = 0.
    // d·d − R² < 0 and w·w > 0, so exactly one root is non-negative; that root
    // is the first moment going backwards at which the pair is merely touching.
    fp u = fp_one;                                // default: undo the whole tick
    const fp qa = fp_dot(w, w);
    if (qa.raw > 0) {
        const fp qb = fp_dot(d, w);
        fp disc = qb * qb - qa * c;
        if (disc.raw < 0) disc = fp_zero;         // rounding guard; fp_sqrt asserts
        fp root = (fp_sqrt(disc) - qb) / qa;
        if (root.raw < 0) root = fp_zero;
        if (root < u) u = root;
    }
    if (u.raw > 0) {
        A.pos = A.pos - ta * u;
        B.pos = B.pos - tb * u;
    }

    // ---- 2. push out whatever the rewind could not reach ----
    // Identical trajectories (w == 0) never change the separation, and an
    // overlap that already existed at the start of the tick cannot be undone by
    // rewinding that tick. Both land here.
    d = B.pos - A.pos;
    const fp dist = fp_length(d);
    fp pen = R - dist;
    if (pen.raw <= 0) return;
    pen += SEPARATION_BIAS;

    const fp ma = fp_length(ta), mb = fp_length(tb);
    const fp total = ma + mb;
    // Neither body moved. Nothing that happened this tick caused this overlap,
    // so the engine does not invent a direction for it — two authored,
    // deliberately interpenetrating objects stay where the designer put them.
    if (total.raw == 0) return;

    // Degenerate concentric case: no normal exists, so pick one deterministically
    // rather than dividing by zero. +X is arbitrary and that is fine — what
    // matters is that every peer picks the same arbitrary axis.
    const Vec3fp n = dist.raw > 0
        ? Vec3fp{ d.x / dist, d.y / dist, d.z / dist }
        : Vec3fp{ fp_one, fp_zero, fp_zero };

    A.pos = A.pos - n * (pen * ma / total);
    B.pos = B.pos + n * (pen * mb / total);
}

} // namespace bliss
