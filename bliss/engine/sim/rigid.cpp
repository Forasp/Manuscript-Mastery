// Bliss Engine — the ADVANCED physics model. See rigid.h for the method and the rules.
#include "rigid.h"
#include "../core/sort.h"
#include "../core/prof.h"
#include <cstdint>

namespace bliss {

namespace {

constexpr fp R(i64 n, i64 d) { return fp::from_ratio(n, d); }
constexpr Vec3fp V0 = { fp_zero, fp_zero, fp_zero };

inline Vec3fp v3_scale_inv(const Vec3fp& v, fp len) {   // v / len, one division
    const fp inv = fp_one / len;
    return v * inv;
}
inline Vec3fp v3_unit(const Vec3fp& v, fp* len_out = nullptr) {
    const fp len = fp_length(v);
    if (len_out) *len_out = len;
    if (len.raw == 0) return V0;
    return v3_scale_inv(v, len);
}
inline Vec3fp v3_lerp(const Vec3fp& a, const Vec3fp& b, fp t) { return a + (b - a) * t; }
inline Vec3fp col(const Mat3fp& m, int i) {
    return i == 0 ? Vec3fp{ m.r[0].x, m.r[1].x, m.r[2].x }
         : i == 1 ? Vec3fp{ m.r[0].y, m.r[1].y, m.r[2].y }
                  : Vec3fp{ m.r[0].z, m.r[1].z, m.r[2].z };
}
inline fp comp(const Vec3fp& v, int i) { return i == 0 ? v.x : i == 1 ? v.y : v.z; }
inline bool q_is_identity(const Quatfp& q) {
    return q.x.raw == 0 && q.y.raw == 0 && q.z.raw == 0 && q.w == fp_one;
}
// q + 0.5 [θ, 0] q, renormalised by the caller when it suits
inline Quatfp q_add_rot(const Quatfp& q, const Vec3fp& th) {
    const Quatfp d = q_mul(Quatfp{ th.x, th.y, th.z, fp_zero }, q);
    const fp k = R(1, 2);
    return { q.x + d.x * k, q.y + d.y * k, q.z + d.z * k, q.w + d.w * k };
}

} // namespace

// ---- linear algebra ----------------------------------------------------------------------
Mat3fp m3_from_quat(const Quatfp& q) {
    const fp two = fp::from_int(2);
    const fp xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z;
    const fp xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z;
    const fp wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    Mat3fp m;
    m.r[0] = { fp_one - two * (yy + zz), two * (xy - wz), two * (xz + wy) };
    m.r[1] = { two * (xy + wz), fp_one - two * (xx + zz), two * (yz - wx) };
    m.r[2] = { two * (xz - wy), two * (yz + wx), fp_one - two * (xx + yy) };
    return m;
}
Mat3fp m3_transpose(const Mat3fp& m) {
    Mat3fp t;
    t.r[0] = col(m, 0); t.r[1] = col(m, 1); t.r[2] = col(m, 2);
    return t;
}
Mat3fp m3_mul_m3(const Mat3fp& a, const Mat3fp& b) {
    const Mat3fp bt = m3_transpose(b);
    Mat3fp o;
    for (int i = 0; i < 3; ++i)
        o.r[i] = { fp_dot(a.r[i], bt.r[0]), fp_dot(a.r[i], bt.r[1]), fp_dot(a.r[i], bt.r[2]) };
    return o;
}
Mat3fp m3_rotate_sym(const Mat3fp& r, const Mat3fp& s) {
    const Mat3fp t = m3_mul_m3(r, s);          // rows of t · rows of r = (r s rᵀ)
    Mat3fp o;
    for (int i = 0; i < 3; ++i)
        o.r[i] = { fp_dot(t.r[i], r.r[0]), fp_dot(t.r[i], r.r[1]), fp_dot(t.r[i], r.r[2]) };
    return o;
}
bool m3_inverse_spd(const Mat3fp& m, Mat3fp* out) {
    fp k = fp_max(fp_abs(m.r[0].x), fp_max(fp_abs(m.r[1].y), fp_abs(m.r[2].z)));
    if (k.raw <= 0) return false;
    const fp ik = fp_one / k;
    fp a[3][3];
    for (int i = 0; i < 3; ++i) {
        a[i][0] = m.r[i].x * ik; a[i][1] = m.r[i].y * ik; a[i][2] = m.r[i].z * ik;
    }
    fp c[3][3];
    c[0][0] = a[1][1] * a[2][2] - a[1][2] * a[2][1];
    c[0][1] = a[1][2] * a[2][0] - a[1][0] * a[2][2];
    c[0][2] = a[1][0] * a[2][1] - a[1][1] * a[2][0];
    c[1][0] = a[0][2] * a[2][1] - a[0][1] * a[2][2];
    c[1][1] = a[0][0] * a[2][2] - a[0][2] * a[2][0];
    c[1][2] = a[0][1] * a[2][0] - a[0][0] * a[2][1];
    c[2][0] = a[0][1] * a[1][2] - a[0][2] * a[1][1];
    c[2][1] = a[0][2] * a[1][0] - a[0][0] * a[1][2];
    c[2][2] = a[0][0] * a[1][1] - a[0][1] * a[1][0];
    const fp det = a[0][0] * c[0][0] + a[0][1] * c[0][1] + a[0][2] * c[0][2];
    if (det.raw <= (1 << 8)) return false;
    const fp s = ik / det;                      // (a/k)⁻¹ = adj/det, and m⁻¹ = that / k
    // inverse = adjᵀ / det; adj of a symmetric matrix is symmetric, so cᵀ = c
    for (int i = 0; i < 3; ++i)
        out->r[i] = { c[0][i] * s, c[1][i] * s, c[2][i] * s };
    return true;
}

// CORDIC arctangent table: atan(2^-i) in fp raw radians (checked in, like the sine LUT).
static constexpr i64 ATAN_TAB[32] = {
    3373259426LL, 1991351318LL, 1052175346LL, 534100635LL, 268086748LL, 134174063LL,
    67103403LL, 33553749LL, 16777131LL, 8388597LL, 4194303LL, 2097152LL, 1048576LL, 524288LL,
    262144LL, 131072LL, 65536LL, 32768LL, 16384LL, 8192LL, 4096LL, 2048LL, 1024LL, 512LL,
    256LL, 128LL, 64LL, 32LL, 16LL, 8LL, 4LL, 2LL };

fp fp_atan2(fp y, fp x) {
    i64 X = x.raw, Y = y.raw;
    if (X == 0 && Y == 0) return fp_zero;
    i64 add = 0;
    if (X < 0) { add = Y >= 0 ? FP_PI.raw : -FP_PI.raw; X = -X; Y = -Y; }
    // keep the magnitudes where the shifts are exact and the gain (×1.65) cannot overflow
    auto mag = [](i64 v) { return v < 0 ? -v : v; };
    while (mag(X) > (i64(1) << 60) || mag(Y) > (i64(1) << 60)) { X >>= 1; Y >>= 1; }
    while (mag(X) < (i64(1) << 40) && mag(Y) < (i64(1) << 40)) { X <<= 8; Y <<= 8; }
    i64 ang = 0;
    for (int i = 0; i < 32; ++i) {
        const i64 xs = X >> i, ys = Y >> i;
        if (Y > 0) { X += ys; Y -= xs; ang += ATAN_TAB[i]; }
        else       { X -= ys; Y += xs; ang -= ATAN_TAB[i]; }
    }
    i64 r = ang + add;
    if (r > FP_PI.raw) r -= 2 * FP_PI.raw;
    if (r <= -FP_PI.raw) r += 2 * FP_PI.raw;
    return fp::from_raw(r);
}
bam32 fp_rad_to_bam(fp rad) {
    const fp turns = rad / (FP_PI * fp::from_int(2));
    return bam32(u32(u64(turns.raw)));
}

// ---- shapes ------------------------------------------------------------------------------
fp rb_shape_bound(const RbShape& s) {
    switch (s.kind) {
    case RB_HULL: if (s.hull) return s.hull->bound; return fp_length(s.half);
    case RB_BOX: return fp_length(s.half);
    case RB_CAPSULE: return s.half.y + s.radius;
    default: return s.radius;
    }
}

void rb_shape_aabb(const RbShape& s, const RbPose& p, Vec3fp* lo, Vec3fp* hi) {
    if (s.kind == RB_HULL && s.hull) {
        const RbHull& h = *s.hull;
        Vec3fp l = p.p + q_rotate(p.q, h.v[0]), u = l;
        for (u32 i = 1; i < h.nv; ++i) {
            const Vec3fp w = p.p + q_rotate(p.q, h.v[i]);
            l = { fp_min(l.x, w.x), fp_min(l.y, w.y), fp_min(l.z, w.z) };
            u = { fp_max(u.x, w.x), fp_max(u.y, w.y), fp_max(u.z, w.z) };
        }
        *lo = l; *hi = u;
        return;
    }
    Vec3fp e;
    if (s.kind == RB_BOX || s.kind == RB_HULL) {
        const Mat3fp m = m3_from_quat(p.q);
        e = { fp_abs(m.r[0].x) * s.half.x + fp_abs(m.r[0].y) * s.half.y + fp_abs(m.r[0].z) * s.half.z,
              fp_abs(m.r[1].x) * s.half.x + fp_abs(m.r[1].y) * s.half.y + fp_abs(m.r[1].z) * s.half.z,
              fp_abs(m.r[2].x) * s.half.x + fp_abs(m.r[2].y) * s.half.y + fp_abs(m.r[2].z) * s.half.z };
    } else if (s.kind == RB_CAPSULE) {
        const Vec3fp ax = q_rotate(p.q, { fp_zero, s.half.y, fp_zero });
        e = { fp_abs(ax.x) + s.radius, fp_abs(ax.y) + s.radius, fp_abs(ax.z) + s.radius };
    } else {
        e = { s.radius, s.radius, s.radius };
    }
    *lo = p.p - e; *hi = p.p + e;
}

void rb_closest_segments(const Vec3fp& p0, const Vec3fp& p1, const Vec3fp& q0, const Vec3fp& q1,
                         Vec3fp* cp, Vec3fp* cq) {
    const Vec3fp d1 = p1 - p0, d2 = q1 - q0, r = p0 - q0;
    const fp a = fp_dot(d1, d1), e = fp_dot(d2, d2), f = fp_dot(d2, r);
    const fp eps = fp::from_raw(64);
    fp s = fp_zero, t = fp_zero;
    if (a <= eps && e <= eps) {
    } else if (a <= eps) {
        t = fp_clamp(f / e, fp_zero, fp_one);
    } else {
        const fp c = fp_dot(d1, r);
        if (e <= eps) {
            s = fp_clamp(-c / a, fp_zero, fp_one);
        } else {
            const fp b = fp_dot(d1, d2);
            const fp denom = a * e - b * b;
            // near-parallel: any s is as good as another; 0, and let t follow
            if (denom.raw > ((a * e).raw >> 20)) s = fp_clamp((b * f - c * e) / denom, fp_zero, fp_one);
            t = (b * s + f) / e;
            if (t < fp_zero) { t = fp_zero; s = fp_clamp(-c / a, fp_zero, fp_one); }
            else if (t > fp_one) { t = fp_one; s = fp_clamp((b - c) / a, fp_zero, fp_one); }
        }
    }
    *cp = p0 + d1 * s;
    *cq = q0 + d2 * t;
}

namespace {

struct Box { Vec3fp c; Vec3fp u[3]; fp e[3]; };
Box make_box(const RbShape& s, const RbPose& p) {
    Box b; b.c = p.p;
    const Mat3fp m = m3_from_quat(p.q);
    b.u[0] = col(m, 0); b.u[1] = col(m, 1); b.u[2] = col(m, 2);
    b.e[0] = s.half.x; b.e[1] = s.half.y; b.e[2] = s.half.z;
    return b;
}
void capsule_seg(const RbShape& s, const RbPose& p, Vec3fp* a, Vec3fp* b) {
    const Vec3fp ax = q_rotate(p.q, { fp_zero, s.half.y, fp_zero });
    *a = p.p - ax; *b = p.p + ax;
}
Vec3fp closest_on_seg(const Vec3fp& a, const Vec3fp& b, const Vec3fp& p) {
    const Vec3fp d = b - a;
    const fp dd = fp_dot(d, d);
    if (dd.raw <= 64) return a;
    return a + d * fp_clamp(fp_dot(p - a, d) / dd, fp_zero, fp_one);
}

// Keep the deepest points: a near-duplicate (within tol) is merged into the deeper one.
u32 add_point(RbPoint* out, u32 n, const RbPoint& p, fp tol) {
    for (u32 i = 0; i < n; ++i) {
        const Vec3fp d = out[i].pa - p.pa;
        if (fp_abs(d.x) <= tol && fp_abs(d.y) <= tol && fp_abs(d.z) <= tol) {
            if (p.depth > out[i].depth) out[i] = p;
            return n;
        }
    }
    if (n < RB_MAX_POINTS) { out[n] = p; return n + 1; }
    u32 lo = 0;
    for (u32 i = 1; i < n; ++i) if (out[i].depth < out[lo].depth) lo = i;
    if (p.depth > out[lo].depth) out[lo] = p;
    return n;
}

bool sphere_sphere(const Vec3fp& ca, fp ra, const Vec3fp& cb, fp rb, fp margin, RbPoint* o) {
    const Vec3fp d = ca - cb;
    const fp rr = ra + rb + margin;
    if (fp_abs(d.x) > rr || fp_abs(d.y) > rr || fp_abs(d.z) > rr) return false;
    fp dist;
    Vec3fp n = v3_unit(d, &dist);
    if (dist > rr) return false;
    if (dist.raw == 0) n = { fp_zero, fp_one, fp_zero };
    o->n = n; o->pa = ca - n * ra; o->pb = cb + n * rb; o->depth = ra + rb - dist;
    return true;
}

bool sphere_box(const Vec3fp& c, fp r, const Box& b, fp margin, RbPoint* o) {
    const Vec3fp d = c - b.c;
    fp l[3] = { fp_dot(d, b.u[0]), fp_dot(d, b.u[1]), fp_dot(d, b.u[2]) };
    bool inside = true;
    fp q[3];
    for (int k = 0; k < 3; ++k) {
        q[k] = fp_clamp(l[k], -b.e[k], b.e[k]);
        if (!(q[k] == l[k])) inside = false;
    }
    if (!inside) {
        const Vec3fp qp = b.c + b.u[0] * q[0] + b.u[1] * q[1] + b.u[2] * q[2];
        const Vec3fp diff = c - qp;
        const fp rr = r + margin;
        if (fp_abs(diff.x) > rr || fp_abs(diff.y) > rr || fp_abs(diff.z) > rr) return false;
        fp dist;
        const Vec3fp n = v3_unit(diff, &dist);
        if (dist > rr || dist.raw == 0) return false;
        o->n = n; o->pa = c - n * r; o->pb = qp; o->depth = r - dist;
        return true;
    }
    int k = 0;
    fp best = b.e[0] - fp_abs(l[0]);
    for (int i = 1; i < 3; ++i) {
        const fp g = b.e[i] - fp_abs(l[i]);
        if (g < best) { best = g; k = i; }
    }
    const Vec3fp n = l[k] >= fp_zero ? b.u[k] : v3_neg(b.u[k]);
    o->n = n; o->pb = c + n * best; o->pa = c - n * r; o->depth = r + best;
    return true;
}

u32 sphere_capsule(const Vec3fp& c, fp r, const RbShape& cs, const RbPose& cp, fp margin, RbPoint* out) {
    Vec3fp a, b; capsule_seg(cs, cp, &a, &b);
    return sphere_sphere(c, r, closest_on_seg(a, b, c), cs.radius, margin, out) ? 1u : 0u;
}

u32 capsule_capsule(const RbShape& sa, const RbPose& pa, const RbShape& sb, const RbPose& pb,
                    fp margin, RbPoint* out) {
    Vec3fp a0, a1, b0, b1;
    capsule_seg(sa, pa, &a0, &a1); capsule_seg(sb, pb, &b0, &b1);
    const fp tol = fp_min(sa.radius, sb.radius) / fp::from_int(4);
    u32 n = 0;
    RbPoint p;
    Vec3fp ca, cb;
    rb_closest_segments(a0, a1, b0, b1, &ca, &cb);
    if (sphere_sphere(ca, sa.radius, cb, sb.radius, margin, &p)) n = add_point(out, n, p, tol);
    const Vec3fp ends[4][2] = { { a0, closest_on_seg(b0, b1, a0) }, { a1, closest_on_seg(b0, b1, a1) },
                                { closest_on_seg(a0, a1, b0), b0 }, { closest_on_seg(a0, a1, b1), b1 } };
    for (int i = 0; i < 4; ++i)
        if (sphere_sphere(ends[i][0], sa.radius, ends[i][1], sb.radius, margin, &p)) n = add_point(out, n, p, tol);
    return n;
}

u32 capsule_box(const RbShape& cs, const RbPose& cp, const Box& b, fp margin, RbPoint* out) {
    Vec3fp a0, a1; capsule_seg(cs, cp, &a0, &a1);
    const fp tol = cs.radius / fp::from_int(4);
    u32 n = 0;
    RbPoint p;
    if (sphere_box(a0, cs.radius, b, margin, &p)) n = add_point(out, n, p, tol);
    if (sphere_box(a1, cs.radius, b, margin, &p)) n = add_point(out, n, p, tol);
    // the segment's point nearest the box, by alternating projection
    Vec3fp s = (a0 + a1) * R(1, 2);
    for (int it = 0; it < 4; ++it) {
        const Vec3fp d = s - b.c;
        Vec3fp q = b.c;
        for (int k = 0; k < 3; ++k) q = q + b.u[k] * fp_clamp(fp_dot(d, b.u[k]), -b.e[k], b.e[k]);
        s = closest_on_seg(a0, a1, q);
    }
    if (sphere_box(s, cs.radius, b, margin, &p)) n = add_point(out, n, p, tol);
    return n;
}

// Clip a convex polygon (n ≤ 8) to dot(nrm, p) ≤ off.
u32 clip_poly(const Vec3fp* in, u32 n, const Vec3fp& nrm, fp off, Vec3fp* out) {
    u32 m = 0;
    for (u32 i = 0; i < n; ++i) {
        const Vec3fp& a = in[i];
        const Vec3fp& b = in[(i + 1) % n];
        const fp da = fp_dot(nrm, a) - off, db = fp_dot(nrm, b) - off;
        const bool ia = da.raw <= 0, ib = db.raw <= 0;
        if (ia) out[m++] = a;
        if (ia != ib) {
            const fp den = da - db;
            if (den.raw != 0) out[m++] = a + (b - a) * (da / den);
        }
    }
    return m;
}

// FACE CONTACT: reference box `rf` (its face on axis i, outward normal nref pointing at the
// incident box) against incident box `ic`.
u32 box_face(const Box& rf, const Box& ic, int i, const Vec3fp& nref, fp margin, bool ref_is_a,
             RbPoint* out) {
    // the incident face: the one most anti-parallel to nref
    int j = 0;
    fp best = fp_abs(fp_dot(ic.u[0], nref));
    for (int k = 1; k < 3; ++k) {
        const fp d = fp_abs(fp_dot(ic.u[k], nref));
        if (d > best) { best = d; j = k; }
    }
    const Vec3fp ni = fp_dot(ic.u[j], nref) > fp_zero ? v3_neg(ic.u[j]) : ic.u[j];
    const Vec3fp fc = ic.c + ni * ic.e[j];
    const int j1 = (j + 1) % 3, j2 = (j + 2) % 3;
    const Vec3fp s1 = ic.u[j1] * ic.e[j1], s2 = ic.u[j2] * ic.e[j2];
    Vec3fp poly[8], tmp[8];
    poly[0] = fc + s1 + s2; poly[1] = fc - s1 + s2; poly[2] = fc - s1 - s2; poly[3] = fc + s1 - s2;
    u32 n = 4;
    const int i1 = (i + 1) % 3, i2 = (i + 2) % 3;
    const int side[2] = { i1, i2 };
    for (int sdx = 0; sdx < 2 && n; ++sdx) {
        const int k = side[sdx];
        const fp o = fp_dot(rf.u[k], rf.c);
        n = clip_poly(poly, n, rf.u[k], o + rf.e[k], tmp);
        n = clip_poly(tmp, n, v3_neg(rf.u[k]), -o + rf.e[k], poly);
    }
    if (!n) return 0;
    const fp face = fp_dot(nref, rf.c) + rf.e[i];
    RbPoint cand[8];
    u32 nc = 0;
    for (u32 k = 0; k < n; ++k) {
        const fp s = fp_dot(nref, poly[k]) - face;     // < 0: inside the reference box
        if (s > margin) continue;
        RbPoint p;
        const Vec3fp proj = poly[k] - nref * s;
        if (ref_is_a) { p.pa = proj; p.pb = poly[k]; p.n = v3_neg(nref); }
        else          { p.pa = poly[k]; p.pb = proj; p.n = nref; }
        p.depth = -s;
        cand[nc++] = p;
    }
    // Clipping a face against an identical, aligned face puts corners ON the side planes, so
    // the polygon comes back with near-duplicates of them: merge those first.
    const fp tol = R(1, 2000);
    u32 nu = 0;
    for (u32 k = 0; k < nc; ++k) {
        bool dup = false;
        for (u32 q = 0; q < nu; ++q) {
            const Vec3fp d = cand[q].pb - cand[k].pb;
            if (fp_abs(d.x) <= tol && fp_abs(d.y) <= tol && fp_abs(d.z) <= tol) {
                if (cand[k].depth > cand[q].depth) cand[q] = cand[k];
                dup = true; break;
            }
        }
        if (!dup) cand[nu++] = cand[k];
    }
    if (nu <= RB_MAX_POINTS) {
        for (u32 k = 0; k < nu; ++k) out[k] = cand[k];
        return nu;
    }
    // More than four: the extremes along the reference face's DIAGONALS. (Along its axes, a
    // rectangle's corners tie in pairs, and a tie can leave all four picks on two corners —
    // a box then stands on one edge and rocks.)
    const Vec3fp t1 = rf.u[i1], t2 = rf.u[i2];
    const Vec3fp dirs[4] = { t1 + t2, t1 - t2, v3_neg(t1) + t2, v3_neg(t1) - t2 };
    u32 m = 0;
    bool used[8] = {};
    for (int a = 0; a < 4; ++a) {
        u32 best = 0;
        for (u32 k = 1; k < nu; ++k)
            if (fp_dot(cand[k].pb, dirs[a]) > fp_dot(cand[best].pb, dirs[a])) best = k;
        if (!used[best]) { used[best] = true; out[m++] = cand[best]; }
    }
    while (m < RB_MAX_POINTS) {                 // a tie between diagonals: add the deepest left
        u32 best = nu;
        for (u32 k = 0; k < nu; ++k)
            if (!used[k] && (best == nu || cand[k].depth > cand[best].depth)) best = k;
        if (best == nu) break;
        used[best] = true; out[m++] = cand[best];
    }
    return m;
}

u32 box_box(const Box& A, const Box& B, fp margin, RbPoint* out) {
    const Vec3fp T = B.c - A.c;
    fp ab[3][3];                                     // |uA_i · uB_j|
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) ab[i][j] = fp_abs(fp_dot(A.u[i], B.u[j]));
    fp sa = fp::from_raw(INT64_MIN), sb = sa, se = sa;
    int ia = 0, ib = 0, ei = -1, ej = -1;
    Vec3fp eaxis = V0;
    for (int i = 0; i < 3; ++i) {                    // A's faces
        const fp rb = B.e[0] * ab[i][0] + B.e[1] * ab[i][1] + B.e[2] * ab[i][2];
        const fp s = fp_abs(fp_dot(T, A.u[i])) - A.e[i] - rb;
        if (s > margin) return 0;
        if (s > sa) { sa = s; ia = i; }
    }
    for (int j = 0; j < 3; ++j) {                    // B's faces
        const fp ra = A.e[0] * ab[0][j] + A.e[1] * ab[1][j] + A.e[2] * ab[2][j];
        const fp s = fp_abs(fp_dot(T, B.u[j])) - B.e[j] - ra;
        if (s > margin) return 0;
        if (s > sb) { sb = s; ib = j; }
    }
    // Prefer faces: a face manifold has up to four points and stacks; an edge contact is one.
    const fp krel = R(95, 100), kabs = R(5, 10000);
    const bool use_b = sb > sa * krel + kabs;
    const fp sf = use_b ? sb : sa;
    const fp thr = sf * krel + kabs;                  // an edge must beat this to be chosen
    // EDGE AXES, UNNORMALISED: the separation along L = uA × uB is s'/|L|, and every test below
    // is a comparison, so each is made against |L|² without a square root (nine of them a pair,
    // every substep, were half the narrowphase). Only the winner is normalised.
    // a/|L| > t  ⟺  a > t|L|, decided by signs and squares; L2 = |L|² > 0
    auto beats = [](fp a, fp t, fp L2) {
        if (a.raw >= 0 && t.raw < 0) return true;
        if (a.raw < 0 && t.raw >= 0) return false;
        const __int128 a2 = __int128(a.raw) * a.raw, t2l = (__int128(t.raw) * t.raw >> 32) * L2.raw;
        return a.raw >= 0 ? a2 > t2l : a2 < t2l;
    };
    const fp par = R(999, 1000);                      // edges this parallel are a face case
    fp best_a = fp_zero, best_l2 = fp_one;            // the winning edge's s' and |L|²
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j) {
            if (ab[i][j] >= par) continue;
            const Vec3fp L = fp_cross(A.u[i], B.u[j]);
            const fp L2 = fp_dot(L, L);
            if (L2.raw <= 0) continue;
            const fp ra = A.e[0] * fp_abs(fp_dot(A.u[0], L)) + A.e[1] * fp_abs(fp_dot(A.u[1], L)) +
                          A.e[2] * fp_abs(fp_dot(A.u[2], L));
            const fp rb = B.e[0] * fp_abs(fp_dot(B.u[0], L)) + B.e[1] * fp_abs(fp_dot(B.u[1], L)) +
                          B.e[2] * fp_abs(fp_dot(B.u[2], L));
            const fp sp = fp_abs(fp_dot(T, L)) - ra - rb;
            if (beats(sp, margin, L2)) return 0;      // separated along this edge axis
            if (!beats(sp, thr, L2)) continue;        // not better than the faces
            // better than the best edge so far? sp/√L2 > best_a/√best_l2
            if (ei >= 0) {
                const bool sp_pos = sp.raw >= 0, b_pos = best_a.raw >= 0;
                bool better;
                if (sp_pos != b_pos) better = sp_pos;
                else {
                    const __int128 l = (__int128(sp.raw) * sp.raw >> 32) * best_l2.raw;
                    const __int128 r = (__int128(best_a.raw) * best_a.raw >> 32) * L2.raw;
                    better = sp_pos ? l > r : l < r;
                }
                if (!better) continue;
            }
            ei = i; ej = j; best_a = sp; best_l2 = L2; eaxis = L;
        }
    (void)se;
    if (ei >= 0) {
        Vec3fp L = v3_unit(eaxis);
        if (fp_dot(L, T) < fp_zero) L = v3_neg(L);     // A → B
        Vec3fp pa0 = A.c, pb0 = B.c;
        for (int k = 0; k < 3; ++k) {
            if (k != ei) pa0 = pa0 + A.u[k] * (fp_dot(A.u[k], L) >= fp_zero ? A.e[k] : -A.e[k]);
            if (k != ej) pb0 = pb0 + B.u[k] * (fp_dot(B.u[k], L) >= fp_zero ? -B.e[k] : B.e[k]);
        }
        Vec3fp cpa, cpb;
        rb_closest_segments(pa0 - A.u[ei] * A.e[ei], pa0 + A.u[ei] * A.e[ei],
                            pb0 - B.u[ej] * B.e[ej], pb0 + B.u[ej] * B.e[ej], &cpa, &cpb);
        out[0].pa = cpa; out[0].pb = cpb; out[0].n = v3_neg(L);
        out[0].depth = fp_dot(cpa - cpb, L);
        return out[0].depth >= -margin ? 1u : 0u;
    }
    if (!use_b) {
        const Vec3fp nref = fp_dot(T, A.u[ia]) >= fp_zero ? A.u[ia] : v3_neg(A.u[ia]);
        return box_face(A, B, ia, nref, margin, true, out);
    }
    const Vec3fp nref = fp_dot(T, B.u[ib]) >= fp_zero ? v3_neg(B.u[ib]) : B.u[ib];   // B → A
    return box_face(B, A, ib, nref, margin, false, out);
}

// ---- CONVEX HULLS ------------------------------------------------------------------------
// A posed hull, in world space, for one narrowphase call.
struct HullW {
    const RbHull* h;
    Vec3fp c;                                   // the solid's centroid
    Vec3fp v[RB_HULL_V];
    Vec3fp n[RB_HULL_F];
    fp d[RB_HULL_F];
    Vec3fp dir[RB_HULL_E];
};
void pose_hull(const RbHull& h, const RbPose& p, HullW& w) {
    w.h = &h;
    w.c = p.p + q_rotate(p.q, h.centroid);
    for (u32 i = 0; i < h.nv; ++i) w.v[i] = p.p + q_rotate(p.q, h.v[i]);
    for (u32 f = 0; f < h.nf; ++f) {
        w.n[f] = q_rotate(p.q, h.fn[f]);
        w.d[f] = h.fd[f] + fp_dot(w.n[f], p.p);
    }
    for (u32 e = 0; e < h.nd; ++e) w.dir[e] = q_rotate(p.q, h.dir[e]);
}
// is a point on face f's plane inside its polygon (within tol)?
bool hull_face_contains(const HullW& w, u32 f, const Vec3fp& x, fp tol) {
    const RbHull& h = *w.h;
    const u32 a = h.fs[f], b = h.fs[f + 1];
    for (u32 k = a; k < b; ++k) {
        const Vec3fp& p = w.v[h.fi[k]];
        const Vec3fp& q = w.v[h.fi[k + 1 < b ? k + 1 : a]];
        const Vec3fp m = fp_cross(q - p, w.n[f]);              // outward, in the face plane
        const fp ml = fp_length(m);
        if (ml.raw == 0) continue;
        if (fp_dot(m, x - p) > tol * ml) return false;
    }
    return true;
}
// The point of the (solid) hull nearest x; *inside when x is in it (then the face it is
// shallowest under comes back in *face and the answer is x itself).
Vec3fp hull_closest(const HullW& w, const Vec3fp& x, bool* inside, u32* face) {
    const RbHull& h = *w.h;
    fp maxd = fp::from_raw(INT64_MIN);
    u32 mf = 0;
    for (u32 f = 0; f < h.nf; ++f) {
        const fp s = fp_dot(w.n[f], x) - w.d[f];
        if (s > maxd) { maxd = s; mf = f; }
    }
    if (face) *face = mf;
    if (maxd.raw <= 0) { *inside = true; return x; }
    *inside = false;
    Vec3fp best = x;
    fp bd = fp::from_raw(INT64_MAX);
    for (u32 f = 0; f < h.nf; ++f) {
        const fp s = fp_dot(w.n[f], x) - w.d[f];
        if (s.raw <= 0) continue;
        const Vec3fp proj = x - w.n[f] * s;
        if (s < bd && hull_face_contains(w, f, proj, fp::from_raw(64))) { bd = s; best = proj; }
    }
    for (u32 e = 0; e < h.ne; ++e) {
        const Vec3fp q = closest_on_seg(w.v[h.e0[e]], w.v[h.e1[e]], x);
        const fp dd = fp_length(x - q);
        if (dd < bd) { bd = dd; best = q; }
    }
    return best;
}
bool sphere_hull(const Vec3fp& c, fp r, const HullW& w, fp margin, RbPoint* o) {
    bool inside; u32 f;
    const Vec3fp q = hull_closest(w, c, &inside, &f);
    if (inside) {
        const fp s = fp_dot(w.n[f], c) - w.d[f];                // ≤ 0: how deep under face f
        o->n = w.n[f]; o->pb = c - w.n[f] * s; o->pa = c - w.n[f] * r; o->depth = r - s;
        return true;
    }
    const Vec3fp diff = c - q;
    fp dist;
    const Vec3fp n = v3_unit(diff, &dist);
    if (dist > r + margin || dist.raw == 0) return false;
    o->n = n; o->pa = c - n * r; o->pb = q; o->depth = r - dist;
    return true;
}
u32 capsule_hull(const RbShape& cs, const RbPose& cp, const HullW& w, fp margin, RbPoint* out) {
    Vec3fp a0, a1; capsule_seg(cs, cp, &a0, &a1);
    const fp tol = cs.radius / fp::from_int(4);
    u32 n = 0;
    RbPoint p;
    if (sphere_hull(a0, cs.radius, w, margin, &p)) n = add_point(out, n, p, tol);
    if (sphere_hull(a1, cs.radius, w, margin, &p)) n = add_point(out, n, p, tol);
    Vec3fp s = (a0 + a1) * R(1, 2);
    for (int it = 0; it < 4; ++it) {
        bool inside; u32 f;
        const Vec3fp q = hull_closest(w, s, &inside, &f);
        if (inside) break;
        s = closest_on_seg(a0, a1, q);
    }
    if (sphere_hull(s, cs.radius, w, margin, &p)) n = add_point(out, n, p, tol);
    return n;
}
// Clip a convex polygon (≤ 64 points) to dot(nrm, x) ≤ off.
u32 clip_poly64(const Vec3fp* in, u32 n, const Vec3fp& nrm, fp off, Vec3fp* out) {
    u32 m = 0;
    for (u32 i = 0; i < n && m < 62; ++i) {
        const Vec3fp& a = in[i];
        const Vec3fp& b = in[(i + 1) % n];
        const fp da = fp_dot(nrm, a) - off, db = fp_dot(nrm, b) - off;
        const bool ia = da.raw <= 0, ib = db.raw <= 0;
        if (ia) out[m++] = a;
        if (ia != ib) {
            const fp den = da - db;
            if (den.raw != 0) out[m++] = a + (b - a) * (da / den);
        }
    }
    return m;
}
// Reference face f of `rf` (outward normal pointing at `ic`) against the incident hull.
u32 hull_face(const HullW& rf, u32 f, const HullW& ic, fp margin, bool ref_is_a, RbPoint* out) {
    const RbHull& R_ = *rf.h;
    const RbHull& I_ = *ic.h;
    const Vec3fp nref = rf.n[f];
    u32 j = 0;
    fp best = fp::from_raw(INT64_MAX);
    for (u32 g = 0; g < I_.nf; ++g) {
        const fp dd = fp_dot(ic.n[g], nref);
        if (dd < best) { best = dd; j = g; }
    }
    Vec3fp poly[64], tmp[64];
    u32 n = 0;
    for (u32 k = I_.fs[j]; k < I_.fs[j + 1] && n < 64; ++k) poly[n++] = ic.v[I_.fi[k]];
    const u32 a = R_.fs[f], b = R_.fs[f + 1];
    for (u32 k = a; k < b && n; ++k) {
        const Vec3fp& p = rf.v[R_.fi[k]];
        const Vec3fp& q = rf.v[R_.fi[k + 1 < b ? k + 1 : a]];
        const Vec3fp m = v3_unit(fp_cross(q - p, nref));
        n = clip_poly64(poly, n, m, fp_dot(m, p), tmp);
        for (u32 i = 0; i < n; ++i) poly[i] = tmp[i];
    }
    if (!n) return 0;
    RbPoint cand[64];
    u32 nc = 0;
    const fp tol = R(1, 2000);
    for (u32 k = 0; k < n; ++k) {
        const fp s = fp_dot(nref, poly[k]) - rf.d[f];          // < 0: under the reference face
        if (s > margin) continue;
        RbPoint pt;
        const Vec3fp proj = poly[k] - nref * s;
        if (ref_is_a) { pt.pa = proj; pt.pb = poly[k]; pt.n = v3_neg(nref); }
        else          { pt.pa = poly[k]; pt.pb = proj; pt.n = nref; }
        pt.depth = -s;
        bool dup = false;
        for (u32 q = 0; q < nc; ++q) {
            const Vec3fp dv = cand[q].pb - pt.pb;
            if (fp_abs(dv.x) <= tol && fp_abs(dv.y) <= tol && fp_abs(dv.z) <= tol) {
                if (pt.depth > cand[q].depth) cand[q] = pt;
                dup = true; break;
            }
        }
        if (!dup) cand[nc++] = pt;
    }
    if (nc <= RB_MAX_POINTS) {
        for (u32 k = 0; k < nc; ++k) out[k] = cand[k];
        return nc;
    }
    // the extremes along the reference face's diagonals (see box_face)
    const Vec3fp t1 = v3_unit(rf.v[R_.fi[a + 1]] - rf.v[R_.fi[a]]);
    const Vec3fp t2 = fp_cross(nref, t1);
    const Vec3fp dirs[4] = { t1 + t2, t1 - t2, v3_neg(t1) + t2, v3_neg(t1) - t2 };
    bool used[64] = {};
    u32 m = 0;
    for (int d = 0; d < 4; ++d) {
        u32 bi = 0;
        for (u32 k = 1; k < nc; ++k) if (fp_dot(cand[k].pb, dirs[d]) > fp_dot(cand[bi].pb, dirs[d])) bi = k;
        if (!used[bi]) { used[bi] = true; out[m++] = cand[bi]; }
    }
    while (m < RB_MAX_POINTS) {
        u32 bi = nc;
        for (u32 k = 0; k < nc; ++k) if (!used[k] && (bi == nc || cand[k].depth > cand[bi].depth)) bi = k;
        if (bi == nc) break;
        used[bi] = true; out[m++] = cand[bi];
    }
    return m;
}
u32 hull_hull(const HullW& A, const HullW& B, fp margin, RbPoint* out) {
    const RbHull& ha = *A.h;
    const RbHull& hb = *B.h;
    fp sa = fp::from_raw(INT64_MIN), sb = sa;
    u32 fa = 0, fb = 0;
    for (u32 f = 0; f < ha.nf; ++f) {                 // A's faces against B's vertices
        fp mn = fp::from_raw(INT64_MAX);
        for (u32 j = 0; j < hb.nv; ++j) mn = fp_min(mn, fp_dot(A.n[f], B.v[j]));
        const fp s = mn - A.d[f];
        if (s > margin) return 0;
        if (s > sa) { sa = s; fa = f; }
    }
    for (u32 f = 0; f < hb.nf; ++f) {
        fp mn = fp::from_raw(INT64_MAX);
        for (u32 j = 0; j < ha.nv; ++j) mn = fp_min(mn, fp_dot(B.n[f], A.v[j]));
        const fp s = mn - B.d[f];
        if (s > margin) return 0;
        if (s > sb) { sb = s; fb = f; }
    }
    const fp krel = R(95, 100), kabs = R(5, 10000);
    const bool use_b = sb > sa * krel + kabs;
    const fp sf = use_b ? sb : sa;
    const fp thr = sf * krel + kabs;
    // edge-edge axes, compared unnormalised as box_box does
    auto beats = [](fp a, fp t, fp L2) {
        if (a.raw >= 0 && t.raw < 0) return true;
        if (a.raw < 0 && t.raw >= 0) return false;
        const __int128 a2 = __int128(a.raw) * a.raw, t2l = (__int128(t.raw) * t.raw >> 32) * L2.raw;
        return a.raw >= 0 ? a2 > t2l : a2 < t2l;
    };
    const Vec3fp T = B.c - A.c;
    i32 ia = -1, ib = -1;
    fp best_a = fp_zero, best_l2 = fp_one;
    Vec3fp eL = {};
    const fp par = R(999, 1000);
    for (u32 i = 0; i < ha.nd; ++i)
        for (u32 j = 0; j < hb.nd; ++j) {
            if (fp_abs(fp_dot(A.dir[i], B.dir[j])) >= par) continue;
            Vec3fp L = fp_cross(A.dir[i], B.dir[j]);
            const fp L2 = fp_dot(L, L);
            if (L2.raw <= 0) continue;
            if (fp_dot(L, T) < fp_zero) L = v3_neg(L);
            fp mxa = fp::from_raw(INT64_MIN), mnb = fp::from_raw(INT64_MAX);
            for (u32 k = 0; k < ha.nv; ++k) mxa = fp_max(mxa, fp_dot(L, A.v[k]));
            for (u32 k = 0; k < hb.nv; ++k) mnb = fp_min(mnb, fp_dot(L, B.v[k]));
            const fp sp = mnb - mxa;
            if (beats(sp, margin, L2)) return 0;
            if (!beats(sp, thr, L2)) continue;
            if (ia >= 0) {
                const bool sp_pos = sp.raw >= 0, b_pos = best_a.raw >= 0;
                bool better;
                if (sp_pos != b_pos) better = sp_pos;
                else {
                    const __int128 l = (__int128(sp.raw) * sp.raw >> 32) * best_l2.raw;
                    const __int128 r = (__int128(best_a.raw) * best_a.raw >> 32) * L2.raw;
                    better = sp_pos ? l > r : l < r;
                }
                if (!better) continue;
            }
            ia = i32(i); ib = i32(j); best_a = sp; best_l2 = L2; eL = L;
        }
    if (ia >= 0) {
        const Vec3fp L = v3_unit(eL);
        // the edges carrying those directions that reach furthest along L (A) and least (B)
        i32 ea = -1, eb = -1;
        fp sa2 = fp::from_raw(INT64_MIN), sb2 = fp::from_raw(INT64_MAX);
        for (u32 e = 0; e < ha.ne; ++e) {
            if (ha.ed[e] != u32(ia)) continue;
            const fp s = fp_dot(L, A.v[ha.e0[e]] + A.v[ha.e1[e]]);
            if (s > sa2) { sa2 = s; ea = i32(e); }
        }
        for (u32 e = 0; e < hb.ne; ++e) {
            if (hb.ed[e] != u32(ib)) continue;
            const fp s = fp_dot(L, B.v[hb.e0[e]] + B.v[hb.e1[e]]);
            if (s < sb2) { sb2 = s; eb = i32(e); }
        }
        if (ea >= 0 && eb >= 0) {
            Vec3fp cpa, cpb;
            rb_closest_segments(A.v[ha.e0[ea]], A.v[ha.e1[ea]], B.v[hb.e0[eb]], B.v[hb.e1[eb]], &cpa, &cpb);
            out[0].pa = cpa; out[0].pb = cpb; out[0].n = v3_neg(L);
            out[0].depth = fp_dot(cpa - cpb, L);
            return out[0].depth >= -margin ? 1u : 0u;
        }
    }
    if (!use_b) return hull_face(A, fa, B, margin, true, out);
    return hull_face(B, fb, A, margin, false, out);
}
bool ray_hull(const RbHull& h, const RbPose& p, const Vec3fp& o, const Vec3fp& d, fp max_t, fp* t, Vec3fp* n_out) {
    fp tmin = fp_zero, tmax = max_t;
    i32 enter = -1;
    const fp eps = R(1, 100000);
    for (u32 f = 0; f < h.nf; ++f) {
        const Vec3fp n = q_rotate(p.q, h.fn[f]);
        const fp dw = h.fd[f] + fp_dot(n, p.p);
        const fp den = fp_dot(n, d), num = dw - fp_dot(n, o);
        if (fp_abs(den) < eps) { if (num.raw < 0) return false; continue; }
        const fp tt = num / den;
        if (den.raw < 0) { if (tt > tmin) { tmin = tt; enter = i32(f); } }
        else if (tt < tmax) tmax = tt;
        if (tmin > tmax) return false;
    }
    *t = tmin;
    *n_out = enter < 0 ? v3_neg(d) : q_rotate(p.q, h.fn[enter]);
    return true;
}

void flip(RbPoint* p, u32 n) {
    for (u32 i = 0; i < n; ++i) {
        const Vec3fp t = p[i].pa; p[i].pa = p[i].pb; p[i].pb = t; p[i].n = v3_neg(p[i].n);
    }
}

} // namespace

// ---- hull construction -------------------------------------------------------------------
bool rb_hull_build(RbHull& h, const Vec3fp* v, u32 nv, const u8* loops, u32 nbytes) {
    h = RbHull{};
    if (nv < 4 || nv > RB_HULL_V) return false;
    for (u32 i = 0; i < nv; ++i) h.v[i] = v[i];
    h.nv = nv;
    Vec3fp c = {};
    for (u32 i = 0; i < nv; ++i) c = c + v[i];
    c = c * fp::from_ratio(1, nv);                    // a point inside, to tell outside from in
    // faces
    u32 k = 0, ni = 0;
    while (k < nbytes) {
        u32 e = k;
        while (e < nbytes && loops[e] != 255) ++e;
        const u32 len = e - k;
        if (len >= 3) {
            if (h.nf >= RB_HULL_F || ni + len > RB_HULL_I) return false;
            for (u32 q = 0; q < len; ++q) if (loops[k + q] >= nv) return false;
            Vec3fp n = {};                            // Newell's normal
            for (u32 q = 0; q < len; ++q) {
                const Vec3fp& a = v[loops[k + q]];
                const Vec3fp& b = v[loops[k + (q + 1) % len]];
                n.x += (a.y - b.y) * (a.z + b.z);
                n.y += (a.z - b.z) * (a.x + b.x);
                n.z += (a.x - b.x) * (a.y + b.y);
            }
            fp nl;
            n = v3_unit(n, &nl);
            if (nl.raw == 0) return false;
            fp d = fp_zero;
            for (u32 q = 0; q < len; ++q) d += fp_dot(n, v[loops[k + q]]);
            d = d * fp::from_ratio(1, len);
            const bool flip_it = fp_dot(n, c) > d;    // the inside is on the normal's side: reverse
            h.fs[h.nf] = u16(ni);
            for (u32 q = 0; q < len; ++q) h.fi[ni++] = loops[k + (flip_it ? len - 1 - q : q)];
            h.fn[h.nf] = flip_it ? v3_neg(n) : n;
            h.fd[h.nf] = flip_it ? -d : d;
            ++h.nf;
        }
        k = e + 1;
    }
    h.fs[h.nf] = u16(ni);
    if (h.nf < 4) return false;
    // edges and their distinct directions
    for (u32 f = 0; f < h.nf; ++f)
        for (u32 q = h.fs[f]; q < h.fs[f + 1]; ++q) {
            u8 a = h.fi[q], b = h.fi[q + 1 < h.fs[f + 1] ? q + 1 : h.fs[f]];
            if (a > b) { const u8 t = a; a = b; b = t; }
            bool seen = false;
            for (u32 e = 0; e < h.ne; ++e) if (h.e0[e] == a && h.e1[e] == b) { seen = true; break; }
            if (seen) continue;
            if (h.ne >= RB_HULL_E) return false;
            Vec3fp dv = v3_unit(v[b] - v[a]);
            // one sign per direction: the first nonzero component positive
            if (dv.x.raw < 0 || (dv.x.raw == 0 && (dv.y.raw < 0 || (dv.y.raw == 0 && dv.z.raw < 0)))) dv = v3_neg(dv);
            u32 di = h.nd;
            for (u32 j = 0; j < h.nd; ++j)
                if (fp_dot(h.dir[j], dv) >= R(99999, 100000)) { di = j; break; }
            if (di == h.nd) h.dir[h.nd++] = dv;
            h.e0[h.ne] = a; h.e1[h.ne] = b; h.ed[h.ne] = u8(di); ++h.ne;
        }
    // the solid: volume and centroid by tetrahedra from c, bounds, the bounding radius
    fp vol6 = fp_zero;
    Vec3fp cen = {};
    for (u32 f = 0; f < h.nf; ++f) {
        const u32 a = h.fs[f];
        for (u32 q = a + 1; q + 1 < h.fs[f + 1]; ++q) {
            const Vec3fp p0 = v[h.fi[a]] - c, p1 = v[h.fi[q]] - c, p2 = v[h.fi[q + 1]] - c;
            const fp t = fp_dot(p0, fp_cross(p1, p2));
            vol6 += t;
            cen = cen + (p0 + p1 + p2) * t;
        }
    }
    if (vol6.raw <= 0) return false;
    h.volume = vol6 * fp::from_ratio(1, 6);
    h.centroid = c + cen * (fp_one / (vol6 * fp::from_int(4)));
    h.lo = h.hi = v[0];
    h.bound = fp_zero;
    for (u32 i = 0; i < nv; ++i) {
        h.lo = { fp_min(h.lo.x, v[i].x), fp_min(h.lo.y, v[i].y), fp_min(h.lo.z, v[i].z) };
        h.hi = { fp_max(h.hi.x, v[i].x), fp_max(h.hi.y, v[i].y), fp_max(h.hi.z, v[i].z) };
        h.bound = fp_max(h.bound, fp_length(v[i]));
    }
    return true;
}

void rb_hull_from_box(RbHull& h, const Vec3fp& e) {
    Vec3fp v[8];
    for (int i = 0; i < 8; ++i)
        v[i] = { (i & 1) ? e.x : -e.x, (i & 2) ? e.y : -e.y, (i & 4) ? e.z : -e.z };
    static const u8 loops[] = { 0, 2, 6, 4, 255, 1, 5, 7, 3, 255, 0, 4, 5, 1, 255,
                                2, 3, 7, 6, 255, 0, 1, 3, 2, 255, 4, 6, 7, 5, 255 };
    rb_hull_build(h, v, 8, loops, sizeof(loops));
}

u32 rb_collide(const RbShape& a, const RbPose& pa, const RbShape& b, const RbPose& pb,
               fp margin, RbPoint out[RB_MAX_POINTS]) {
    if (a.kind > b.kind) {
        const u32 n = rb_collide(b, pb, a, pa, margin, out);
        flip(out, n);
        return n;
    }
    if ((a.kind == RB_HULL && !a.hull) || (b.kind == RB_HULL && !b.hull)) {
        // a hull with no data reads as its box (the Collider's half extents)
        RbShape a2 = a, b2 = b;
        if (a2.kind == RB_HULL && !a2.hull) a2.kind = RB_BOX;
        if (b2.kind == RB_HULL && !b2.hull) b2.kind = RB_BOX;
        return rb_collide(a2, pa, b2, pb, margin, out);
    }
    switch (a.kind * 4 + b.kind) {
    case RB_SPHERE * 4 + RB_HULL: {
        HullW w; pose_hull(*b.hull, pb, w);
        return sphere_hull(pa.p, a.radius, w, margin, out) ? 1u : 0u;
    }
    case RB_BOX * 4 + RB_HULL: {
        RbHull bh; rb_hull_from_box(bh, a.half);
        HullW wa, wb; pose_hull(bh, pa, wa); pose_hull(*b.hull, pb, wb);
        return hull_hull(wa, wb, margin, out);
    }
    case RB_CAPSULE * 4 + RB_HULL: {
        HullW w; pose_hull(*b.hull, pb, w);
        return capsule_hull(a, pa, w, margin, out);
    }
    case RB_HULL * 4 + RB_HULL: {
        HullW wa, wb; pose_hull(*a.hull, pa, wa); pose_hull(*b.hull, pb, wb);
        return hull_hull(wa, wb, margin, out);
    }
    case RB_SPHERE * 4 + RB_SPHERE:
        return sphere_sphere(pa.p, a.radius, pb.p, b.radius, margin, out) ? 1u : 0u;
    case RB_SPHERE * 4 + RB_BOX:
        return sphere_box(pa.p, a.radius, make_box(b, pb), margin, out) ? 1u : 0u;
    case RB_SPHERE * 4 + RB_CAPSULE:
        return sphere_capsule(pa.p, a.radius, b, pb, margin, out);
    case RB_BOX * 4 + RB_BOX:
        return box_box(make_box(a, pa), make_box(b, pb), margin, out);
    case RB_BOX * 4 + RB_CAPSULE: {
        const u32 n = capsule_box(b, pb, make_box(a, pa), margin, out);
        flip(out, n);
        return n;
    }
    case RB_CAPSULE * 4 + RB_CAPSULE:
        return capsule_capsule(a, pa, b, pb, margin, out);
    default: return 0;
    }
}

bool rb_ray_shape(const RbShape& s, const RbPose& p, const Vec3fp& o, const Vec3fp& d,
                  fp max_t, fp* t_out, Vec3fp* n_out) {
    auto ray_sphere = [&](const Vec3fp& c, fp r, fp* t, Vec3fp* n) {
        const Vec3fp m = o - c;
        const fp b = fp_dot(m, d), cc = fp_dot(m, m) - r * r;
        if (cc > fp_zero && b > fp_zero) return false;
        const fp disc = b * b - cc;
        if (disc < fp_zero) return false;
        fp tt = -b - fp_sqrt(disc);
        if (tt < fp_zero) tt = fp_zero;
        if (tt > max_t) return false;
        *t = tt;
        *n = cc <= fp_zero ? v3_neg(d) : v3_unit(o + d * tt - c);
        return true;
    };
    if (s.kind == RB_SPHERE) return ray_sphere(p.p, s.radius, t_out, n_out);
    if (s.kind == RB_HULL && s.hull) return ray_hull(*s.hull, p, o, d, max_t, t_out, n_out);
    if (s.kind == RB_BOX || s.kind == RB_HULL) {
        const Box b = make_box(s, p);
        const Vec3fp m = o - b.c;
        fp tmin = fp_zero, tmax = max_t;
        int axis = -1; bool neg = false;
        const fp eps = R(1, 10000);
        for (int k = 0; k < 3; ++k) {
            const fp ok = fp_dot(m, b.u[k]), dk = fp_dot(d, b.u[k]);
            if (fp_abs(dk) < eps) {
                if (fp_abs(ok) > b.e[k]) return false;
                continue;
            }
            const fp inv = fp_one / dk;
            fp t1 = (-b.e[k] - ok) * inv, t2 = (b.e[k] - ok) * inv;
            bool n1 = true;                          // t1 is the -face
            if (t1 > t2) { const fp t = t1; t1 = t2; t2 = t; n1 = false; }
            if (t1 > tmin) { tmin = t1; axis = k; neg = n1; }
            if (t2 < tmax) tmax = t2;
            if (tmin > tmax) return false;
        }
        *t_out = tmin;
        *n_out = axis < 0 ? v3_neg(d) : (neg ? v3_neg(b.u[axis]) : b.u[axis]);
        return true;
    }
    // capsule: the nearer of the cylinder wall and the two end spheres
    Vec3fp a0, a1; capsule_seg(s, p, &a0, &a1);
    bool hit = false; fp best = max_t; Vec3fp bn = V0;
    fp t; Vec3fp n;
    if (ray_sphere(a0, s.radius, &t, &n) && t <= best) { best = t; bn = n; hit = true; }
    if (ray_sphere(a1, s.radius, &t, &n) && t <= best) { best = t; bn = n; hit = true; }
    const Vec3fp ax = v3_unit(a1 - a0);
    const fp hl = s.half.y;
    const Vec3fp m = o - p.p;
    const Vec3fp mp = m - ax * fp_dot(m, ax), dp = d - ax * fp_dot(d, ax);
    const fp A = fp_dot(dp, dp), B = fp_dot(mp, dp), C = fp_dot(mp, mp) - s.radius * s.radius;
    if (A.raw > 0) {
        const fp disc = B * B - A * C;
        if (disc >= fp_zero) {
            fp tc = (-B - fp_sqrt(disc)) / A;
            if (tc < fp_zero && C <= fp_zero) tc = fp_zero;
            if (tc >= fp_zero && tc <= best) {
                const fp along = fp_dot(m + d * tc, ax);
                if (fp_abs(along) <= hl) {
                    best = tc; hit = true;
                    const Vec3fp q = m + d * tc;
                    bn = C <= fp_zero ? v3_neg(d) : v3_unit(q - ax * along);
                }
            }
        }
    }
    if (hit) { *t_out = best; *n_out = bn; }
    return hit;
}

// ---- mass --------------------------------------------------------------------------------
RbMass rb_mass_properties(fp mass, const RbPart* parts, u32 n) {
    RbMass out{};
    if (mass.raw <= 0) return out;             // immovable
    RbPart one;
    if (!n) { one.shape.kind = RB_SPHERE; one.shape.radius = R(1, 4); parts = &one; n = 1; }
    const fp ten = fp::from_int(10), pi = R(355, 113), four3 = R(4, 3);
    // volumes in decilitre-ish units (dimensions ×10), so a small box's 1e-3 m³ is not fp grain
    fp vol[16]; fp vsum = fp_zero;
    const u32 m = n < 16 ? n : 16;
    for (u32 i = 0; i < m; ++i) {
        const RbShape& s = parts[i].shape;
        const fp r = s.radius * ten;
        fp v;
        if (s.kind == RB_HULL && s.hull) v = s.hull->volume * fp::from_int(1000);
        else if (s.kind == RB_BOX || s.kind == RB_HULL) v = fp::from_int(8) * (s.half.x * ten) * (s.half.y * ten) * (s.half.z * ten);
        else if (s.kind == RB_CAPSULE) v = pi * r * r * (s.half.y * ten * fp::from_int(2)) + four3 * pi * r * r * r;
        else v = four3 * pi * r * r * r;
        if (v.raw <= 0) v = fp::from_raw(1);
        vol[i] = v; vsum += v;
    }
    fp pm[16];
    Vec3fp pc[16];                                   // each part's own centre of mass
    Vec3fp com = V0;
    for (u32 i = 0; i < m; ++i) {
        pm[i] = mass * (vol[i] / vsum);
        const RbShape& s = parts[i].shape;
        pc[i] = (s.kind == RB_HULL && s.hull) ? parts[i].pose.p + q_rotate(parts[i].pose.q, s.hull->centroid)
                                              : parts[i].pose.p;
        com = com + pc[i] * pm[i];
    }
    com = v3_scale_inv(com, mass);
    Mat3fp I{};
    const fp k2 = R(2, 5), third = R(1, 3), twelfth = R(1, 12);
    for (u32 i = 0; i < m; ++i) {
        const RbShape& s = parts[i].shape;
        const fp pmi = pm[i];
        fp ix, iy, iz;
        if (s.kind == RB_HULL && s.hull) {
            // a hull's inertia is its bounding box's, about its own centroid: a solid of the
            // right mass in the right place, spread a little wider than the hull
            const Vec3fp hh = (s.hull->hi - s.hull->lo) * R(1, 2);
            const fp x2 = hh.x * hh.x, y2 = hh.y * hh.y, z2 = hh.z * hh.z;
            ix = pmi * third * (y2 + z2); iy = pmi * third * (x2 + z2); iz = pmi * third * (x2 + y2);
        } else if (s.kind == RB_BOX || s.kind == RB_HULL) {
            const fp x2 = s.half.x * s.half.x, y2 = s.half.y * s.half.y, z2 = s.half.z * s.half.z;
            ix = pmi * third * (y2 + z2); iy = pmi * third * (x2 + z2); iz = pmi * third * (x2 + y2);
        } else if (s.kind == RB_CAPSULE) {
            const fp r = s.radius, hl = s.half.y, r2 = r * r, L = hl * fp::from_int(2);
            const fp vc = pi * r2 * L, vs = four3 * pi * r2 * r, vt = vc + vs;
            const fp mc = vt.raw > 0 ? pmi * (vc / vt) : fp_zero, ms = pmi - mc;
            iy = mc * r2 * R(1, 2) + ms * k2 * r2;
            ix = mc * (fp::from_int(3) * r2 + L * L) * twelfth + ms * (k2 * r2 + hl * hl + R(3, 4) * hl * r);
            iz = ix;
        } else {
            ix = iy = iz = pmi * k2 * s.radius * s.radius;
        }
        Mat3fp D{};
        D.r[0].x = ix; D.r[1].y = iy; D.r[2].z = iz;
        const Mat3fp Ir = q_is_identity(parts[i].pose.q) ? D : m3_rotate_sym(m3_from_quat(parts[i].pose.q), D);
        const Vec3fp d = pc[i] - com;
        const fp dd = fp_dot(d, d);
        Mat3fp P;
        P.r[0] = { pmi * (dd - d.x * d.x), -pmi * d.x * d.y, -pmi * d.x * d.z };
        P.r[1] = { -pmi * d.y * d.x, pmi * (dd - d.y * d.y), -pmi * d.y * d.z };
        P.r[2] = { -pmi * d.z * d.x, -pmi * d.z * d.y, pmi * (dd - d.z * d.z) };
        for (int r = 0; r < 3; ++r) I.r[r] = I.r[r] + Ir.r[r] + P.r[r];
    }
    out.inv_mass = fp_one / mass;
    out.com = com;
    if (!m3_inverse_spd(I, &out.inv_inertia)) out.inv_inertia = Mat3fp{};
    return out;
}

Mat3fp rb_world_inv_inertia(const RbBody& b) {
    if (b.inv_mass.raw == 0 || b.kind != RB_DYNAMIC) return Mat3fp{};
    return m3_rotate_sym(m3_from_quat(b.q), b.inv_inertia);
}

void rb_apply_impulse(RbBody& b, const Vec3fp& j, const Vec3fp& r) {
    if (b.kind != RB_DYNAMIC || b.inv_mass.raw == 0) return;
    b.v = b.v + j * b.inv_mass;
    b.w = b.w + m3_mul(rb_world_inv_inertia(b), fp_cross(r, j));
    b.wake = 1;
}

// ---- the solver --------------------------------------------------------------------------
namespace {

inline bool movable(const RbBody* b) {
    return b && b->kind == RB_DYNAMIC && b->awake && b->inv_mass.raw != 0;
}
inline Vec3fp body_point(const RbBody* b, const Vec3fp& r) {   // r: offset in the body frame
    return b ? b->x + q_rotate(b->q, r) : r;
}
inline fp gim_pos(const RbBody* b, const Vec3fp& r, const Vec3fp& n) {
    if (!movable(b)) return fp_zero;
    const Vec3fp rn = fp_cross(r, n);
    return b->inv_mass + fp_dot(rn, m3_mul(b->iw, rn));
}
inline fp gim_rot(const RbBody* b, const Vec3fp& n) {
    if (!movable(b)) return fp_zero;
    return fp_dot(n, m3_mul(b->iw, n));
}
// The velocity cap (RbConfig::max_lin_speed / max_ang_speed). fp_length sums its squares in 128
// bits, so a vector far past the cap is measured right rather than overflowing.
inline Vec3fp v3_cap(const Vec3fp& v, fp cap) {
    if (cap.raw <= 0) return v;
    const fp l = fp_length(v);
    return l > cap ? v * (cap / l) : v;
}
// The most one position correction may turn a body: max_ang_speed × h, set by rb_step for the
// tick it runs (the solver is single-threaded; 0 = no cap). A correction cut to it renormalises
// the orientation at once, so a string of large ones never grows the quaternion out of range.
fp s_turn_cap;
inline void add_turn(RbBody* b, const Vec3fp& th) {
    if (s_turn_cap.raw > 0) {
        const fp l = fp_length(th);
        if (l > s_turn_cap) { b->q = q_normalize(q_add_rot(b->q, th * (s_turn_cap / l))); return; }
    }
    b->q = q_add_rot(b->q, th);
}
inline void apply_pos(RbBody* b, const Vec3fp& p, const Vec3fp& r) {
    if (!movable(b)) return;
    b->x = b->x + p * b->inv_mass;
    add_turn(b, m3_mul(b->iw, fp_cross(r, p)));
}
inline void apply_rot(RbBody* b, const Vec3fp& p) {
    if (!movable(b)) return;
    add_turn(b, m3_mul(b->iw, p));
}
inline void apply_vel(RbBody* b, const Vec3fp& p, const Vec3fp& r) {
    if (!movable(b)) return;
    b->v = b->v + p * b->inv_mass;
    b->w = b->w + m3_mul(b->iw, fp_cross(r, p));
}
inline Vec3fp point_vel(const RbBody* b, const Vec3fp& r) {
    if (!b) return V0;
    return b->v + fp_cross(b->w, r);
}

// Move A by +corr relative to B (anchors at world offsets ra, rb from each COM). XPBD, α̃ =
// compliance / h². Returns the multiplier.
fp solve_pos(RbBody* A, RbBody* B, const Vec3fp& ra, const Vec3fp& rb, const Vec3fp& corr, fp atilde,
             fp max_dl = fp_zero) {
    fp c;
    const Vec3fp n = v3_unit(corr, &c);
    if (c.raw == 0) return fp_zero;
    const fp w = gim_pos(A, ra, n) + gim_pos(B, rb, n) + atilde;
    if (w.raw <= 0) return fp_zero;
    fp dl = c / w;
    if (max_dl.raw > 0 && dl > max_dl) dl = max_dl;   // a force cap: λ ≤ F h²
    const Vec3fp p = n * dl;
    apply_pos(A, p, ra);
    apply_pos(B, v3_neg(p), rb);
    return dl;
}
// The same, with each side's share scaled (contact mass scaling for resting stacks).
fp solve_pos_scaled(RbBody* A, RbBody* B, const Vec3fp& ra, const Vec3fp& rb, const Vec3fp& corr,
                    fp sa, fp sb) {
    fp c;
    const Vec3fp n = v3_unit(corr, &c);
    if (c.raw == 0) return fp_zero;
    const fp wa = gim_pos(A, ra, n) * sa, wb = gim_pos(B, rb, n) * sb;
    const fp w = wa + wb;
    if (w.raw <= 0) return fp_zero;
    const fp dl = c / w;
    if (wa.raw) apply_pos(A, n * (dl * sa), ra);
    if (wb.raw) apply_pos(B, n * -(dl * sb), rb);
    return dl;
}
// Rotate A by +dphi relative to B.
void solve_rot(RbBody* A, RbBody* B, const Vec3fp& dphi, fp atilde) {
    fp th;
    const Vec3fp n = v3_unit(dphi, &th);
    if (th.raw == 0) return;
    const fp w = gim_rot(A, n) + gim_rot(B, n) + atilde;
    if (w.raw <= 0) return;
    const Vec3fp p = n * (th / w);
    apply_rot(A, p);
    apply_rot(B, v3_neg(p));
}
inline Vec3fp axis_world(const RbBody* b, const Vec3fp& a) { return b ? q_rotate(b->q, a) : a; }

} // namespace

void rb_refresh_colliders(RbWorld& W) {
    for (u32 i = 0; i < W.ncols; ++i) {
        RbCollider& c = W.cols[i];
        if (c.body < 0) {
            c.world = c.local;
        } else {
            const RbBody& b = W.bodies[c.body];
            c.world.p = b.x + q_rotate(b.q, c.local.p);
            c.world.q = q_is_identity(c.local.q) ? b.q : q_mul(b.q, c.local.q);
        }
        rb_shape_aabb(c.shape, c.world, &c.lo, &c.hi);
    }
}

namespace {
inline i32 qkey(fp v) {
    const i64 k = v.raw >> 16;
    return k > INT32_MAX ? INT32_MAX : k < INT32_MIN ? INT32_MIN : i32(k);
}
inline bool aabb_overlap(const RbCollider& a, const RbCollider& b) {
    return !(a.hi.x < b.lo.x || b.hi.x < a.lo.x || a.hi.y < b.lo.y || b.hi.y < a.lo.y ||
             a.hi.z < b.lo.z || b.hi.z < a.lo.z);
}
i32 uf_find(i32* uf, i32 i) {
    while (uf[i] != i) { uf[i] = uf[uf[i]]; i = uf[i]; }
    return i;
}
void uf_union(i32* uf, i32 a, i32 b) {
    a = uf_find(uf, a); b = uf_find(uf, b);
    if (a == b) return;
    if (a < b) uf[b] = a; else uf[a] = b;       // the lower index is the root: deterministic
}
enum : u8 { PF_TRIGGER = 1, PF_ACTIVE = 2, PF_PROBE = 4 };
} // namespace

void rb_step(RbWorld& W, const RbConfig& C) {
    RbStats st{};
    st.bodies = W.nbodies;
    const u32 N = C.substeps ? C.substeps : 1;
    const fp dt = C.dt;
    const fp h = fp::from_raw(dt.raw / i64(N));
    const fp inv_h = fp_one / h, inv_dt = fp_one / dt;
    const fp h2 = h * h;
    s_turn_cap = C.max_ang_speed * h;
    const fp depen_step = C.depen_speed * h;            // old overlap resolved per substep
    const fp depen_cap = C.depen_max * h;               // ...any body's (0: no limit)
    const fp glen = fp_length(C.gravity);
    const fp rest_thresh = glen * h * fp::from_int(2);
    const fp touch_slop = fp::from_raw(C.margin.raw >> 2);
    const Vec3fp up = glen.raw ? v3_neg(v3_scale_inv(C.gravity, glen)) : Vec3fp{ fp_zero, fp_one, fp_zero };
    const Vec3fp up_abs = { fp_abs(up.x), fp_abs(up.y), fp_abs(up.z) };
    const fp stack_cos = R(7, 10), stack_vel = R(1, 2);
    RbBody* const bodies = W.bodies;

    // 0. Kinematic bodies take their velocity from the move they were given; everything
    //    remembers where the tick began.
    for (u32 i = 0; i < W.nbodies; ++i) {
        RbBody& b = bodies[i];
        b.x0 = b.x; b.q0 = b.q;
        b.overlap_left = 0;
        if (b.kind == RB_KINEMATIC) {
            b.inv_mass = fp_zero; b.inv_inertia = Mat3fp{}; b.iw = Mat3fp{};
            b.awake = 1;
            b.v = (b.x_end - b.x) * inv_dt;
            Quatfp dq = q_mul(b.q_end, q_conjugate(b.q));
            if (dq.w < fp_zero) dq = { -dq.x, -dq.y, -dq.z, -dq.w };
            b.w = Vec3fp{ dq.x, dq.y, dq.z } * (fp::from_int(2) * inv_dt);
            b.vp = b.v; b.wp = b.w;
            // a STILL kinematic body (a frozen, racked crate) is part of the scenery this tick:
            // no interpolation, no re-posing of its colliders, substep after substep
            b.moving = !(b.x_end == b.x && b.q_end.x == b.q.x && b.q_end.y == b.q.y &&
                         b.q_end.z == b.q.z && b.q_end.w == b.q.w);
            b.xp = b.x; b.qp = b.q;
        } else if (b.awake || b.wake || b.hold) {
            b.iw = rb_world_inv_inertia(b);                     // (an asleep body gets it when it wakes)
        }
    }

    // 1. Collider bounds at the start of the tick, grown by how far each body can move in it.
    rb_refresh_colliders(W);
    for (u32 i = 0; i < W.ncols; ++i) {
        RbCollider& c = W.cols[i];
        fp e = C.margin;
        if (c.body >= 0) {
            const RbBody& b = bodies[c.body];
            const fp reach = fp_length(c.local.p) + rb_shape_bound(c.shape);
            if (b.kind == RB_KINEMATIC) {
                e += fp_length(b.x_end - b.x) + fp_length(b.w) * dt * reach;
            } else if (b.awake || b.wake || b.hold) {
                e += fp_length(b.v) * dt + glen * fp_abs(b.gravity_scale) * dt * dt;
                e += fp_length(b.w) * dt * reach;
                e += fp_length(b.force) * b.inv_mass * dt * dt;
                if (b.hold) e += fp_length(b.hold_p1 - (b.x + q_rotate(b.q, b.hold_r))) + reach;
            }
        }
        const Vec3fp ev = { e, e, e };
        c.lo = c.lo - ev; c.hi = c.hi + ev;
    }

    // 2. Broad phase: sweep and prune on x. The keys are (quantised min x, index), a total
    //    order, so the pair list is the same on every machine.
    //
    //    RESTING IS FREE (2026-11-26, large-world scale). A collider is ACTIVE when its body is
    //    awake, disturbed or held, or is a kinematic body given a move, or it is a trigger;
    //    everything else — the world, asleep bodies, still kinematic bodies — is PASSIVE. A pair
    //    of two passive colliders is never made: nothing in it can change this tick, and the
    //    caller keeps its contact exactly as it was (RbCollider::swept). The sweep walks passive
    //    colliders past each other through a skip list of the active ones, so a rack of a
    //    thousand sleeping crates costs its sort and one step each.
    u32 np = 0;
    RbScratch& S = W.scratch;
    const u32 ncol = W.ncols;
    for (u32 i = 0; i < ncol; ++i) S.keys[i] = sort_key(qkey(W.cols[i].lo.x), i);
    sort_u64(S.keys, ncol, S.keys2);
    auto is_dyn = [&](const RbCollider& c) { return c.body >= 0 && bodies[c.body].kind == RB_DYNAMIC; };
    enum : u32 { CF_PASSIVE = 0, CF_ACTIVE = 1, CF_WOKEN = 2 };
    u32* const cf = S.aux;                       // per collider: CF_*
    u32* const skip = S.aux + ncol;              // per sorted position: the next flagged one (ncol: none)
    auto active_body = [&](i32 bi) {
        if (bi < 0) return false;
        const RbBody& b = bodies[bi];
        return b.kind == RB_KINEMATIC ? b.moving != 0 : (b.awake || b.wake || b.hold);
    };
    for (u32 i = 0; i < ncol; ++i) {
        const RbCollider& c = W.cols[i];
        cf[i] = (c.trigger || active_body(c.body)) ? CF_ACTIVE : CF_PASSIVE;
    }
    auto build_skip = [&](u32 want) {
        u32 next = ncol;
        for (u32 ii = ncol; ii-- > 0;) {
            if (cf[sort_key_index(S.keys[ii])] == want) next = ii;
            skip[ii] = next;
        }
        skip[ncol] = ncol;
    };
    auto make_pair = [&](u32 i, u32 j) {
        const RbCollider& a = W.cols[i];
        const RbCollider& b = W.cols[j];
        if (a.body >= 0 && a.body == b.body) return;
        if (!is_dyn(a) && !is_dyn(b) && !(a.trigger || b.trigger)) return;
        if (a.body < 0 && b.body < 0) return;
        if (!(a.mask & b.layer) || !(b.mask & a.layer)) return;
        if (!aabb_overlap(a, b)) return;
        if (np >= S.pair_cap) { ++st.overflow; return; }
        RbScratch::Pair& p = S.pairs[np++];
        p = RbScratch::Pair{};
        p.a = i < j ? i : j; p.b = i < j ? j : i;
        if (a.trigger || b.trigger || (a.group != 0 && a.group == b.group)) p.flags |= PF_TRIGGER;
        // (friction and restitution are worked out for the pairs that are solved: below)
    };
    // One sweep: every pair whose earlier-sorted collider is `lead` (all of its forward
    // neighbours but those `exclude` names), plus every pair of any other collider with a
    // forward neighbour flagged `lead` (through the skip list).
    auto sweep = [&](u32 lead, u32 exclude) {
        build_skip(lead);
        for (u32 ii = 0; ii < ncol; ++ii) {
            const u32 i = sort_key_index(S.keys[ii]);
            const i32 amax = qkey(W.cols[i].hi.x);
            if (cf[i] == lead) {
                for (u32 jj = ii + 1; jj < ncol; ++jj) {
                    const u32 j = sort_key_index(S.keys[jj]);
                    if (qkey(W.cols[j].lo.x) > amax) break;
                    if (cf[j] == exclude) continue;
                    make_pair(i, j);
                }
            } else if (cf[i] != exclude) {
                for (u32 jj = skip[ii + 1]; jj < ncol; jj = skip[jj + 1]) {
                    const u32 j = sort_key_index(S.keys[jj]);
                    if (qkey(W.cols[j].lo.x) > amax) break;
                    make_pair(i, j);
                }
            }
        }
    };
    // 2a. every pair with an active collider in it
    sweep(CF_ACTIVE, ~0u);
    const u32 np1 = np;

    // 3. Waking. A sleeping body is immovable to the solver until something wakes it:
    //    * an ENERGETIC dynamic body — moving above the sleep thresholds, held, or pushed by the
    //      game — that actually PUSHES it this tick (a contact with a normal impulse; bounds that
    //      merely overlap are not a push). The pair is a PROBE: solved with the sleeper standing
    //      firm, and the sleeper wakes at the end of the tick, to answer from the next;
    //    * a kinematic body given a move that reaches it (at once: two immovables push nothing);
    //    * a joint to a body that is awake (at once).
    //    A body that is awake but still (just woken, settling) wakes nobody. So pulling a crate from
    //    a packed rack wakes the crates it presses against, not the rack, and a warehouse of
    //    sleeping crates never wakes itself one neighbour at a time.
    const i32 nb = i32(W.nbodies);
    i32* uf = S.uf;
    i32* island_awake = uf + nb;                 // second half of the scratch
    for (i32 i = 0; i < nb; ++i) {               // energetic, at the start of the tick
        const RbBody& b = bodies[i];
        island_awake[i] = b.kind == RB_KINEMATIC ? (b.moving ? 1 : 0)
            : (b.wake || b.hold || (b.awake && (fp_length(b.v) >= C.sleep_lin || fp_length(b.w) >= C.sleep_ang)) ||
               !(b.force == V0) || !(b.torque == V0)) ? 1 : 0;
    }
    auto ensure_mass = [&](i32 bi) {
        RbBody& b = bodies[bi];
        if (b.mass_pending && W.mass_fn) W.mass_fn(W.mass_ctx, u32(bi), b);
        b.mass_pending = 0;
    };
    // A body woken while it is STILL (no velocity, no force, not held) starts one still tick short
    // of sleep: if the tick it is solved leaves it still, it sleeps again at once, instead of
    // staying awake the half-second a body coming to rest needs (2026-11-27: waking a room of
    // racked bodies without moving them costs a tick, not a settle). Moving at all resets the count as ever.
    // Any body woken from sleep carries RB_OVERLAP_SLOW: what it overlapped while it slept is OLD overlap,
    // whether the wake was a nudge or a push (2026-11-28, the curse stress run: a book authored 5 cm into a
    // case, pushed away at 0.8 m/s by a curse, had the whole 5 cm pushed out in one substep and left at
    // 11 m/s). Only a still wake is RB_REST_WOKEN (its first solved tick decides whether it sleeps again).
    auto rest_count = [&](const RbBody& b) {
        const bool still = b.v == V0 && b.w == V0 && b.force == V0 && b.torque == V0 && !b.hold;
        return still ? RB_REST_WOKEN | RB_OVERLAP_SLOW : RB_OVERLAP_SLOW;
    };
    auto wake_body = [&](i32 bi) {
        RbBody& b = bodies[bi];
        ensure_mass(bi);
        b.awake = 1; b.sleep_ticks = rest_count(b); b.iw = rb_world_inv_inertia(b);
        ++st.woken;
    };
    for (i32 i = 0; i < nb; ++i) {               // the disturbed and the held are awake now
        RbBody& b = bodies[i];
        if (b.kind == RB_DYNAMIC && !b.awake && (b.wake || b.hold)) { ensure_mass(i); b.awake = 1; b.sleep_ticks = rest_count(b); b.iw = rb_world_inv_inertia(b); }
    }
    u32 woke = 0;
    for (u32 k = 0; k < np1; ++k) {
        const RbScratch::Pair& p = S.pairs[k];
        if (p.flags & PF_TRIGGER) continue;
        const i32 ba = W.cols[p.a].body, bb = W.cols[p.b].body;
        for (int s = 0; s < 2; ++s) {
            const i32 sl = s ? bb : ba, en = s ? ba : bb;
            if (sl < 0 || en < 0 || bodies[sl].kind != RB_DYNAMIC || bodies[sl].awake || !island_awake[en]) continue;
            if (bodies[en].kind == RB_DYNAMIC) { S.pairs[k].flags |= PF_PROBE; continue; }
            wake_body(sl); ++woke;
        }
    }
    for (u32 pass = 0; pass <= W.njoints; ++pass) {   // through joints, to a fixed point
        bool more = false;
        for (u32 k = 0; k < W.njoints; ++k) {
            const RbJoint& j = W.joints[k];
            if (j.a < 0 || j.b < 0 || bodies[j.a].kind != RB_DYNAMIC || bodies[j.b].kind != RB_DYNAMIC) continue;
            if (bodies[j.a].awake != bodies[j.b].awake) { wake_body(bodies[j.a].awake ? j.b : j.a); ++woke; more = true; }
        }
        if (!more) break;
    }
    // 2b. the bodies that just woke meet everything passive they reach (the rack under them,
    //     the crates beside them), so a woken body is never solved without its supports
    if (woke) {
        for (u32 i = 0; i < ncol; ++i) {
            const RbCollider& c = W.cols[i];
            if (cf[i] == CF_PASSIVE && c.body >= 0 && bodies[c.body].kind == RB_DYNAMIC && bodies[c.body].awake)
                cf[i] = CF_WOKEN;
        }
        sweep(CF_WOKEN, CF_ACTIVE);
    }
    st.pairs = np;
    for (u32 i = 0; i < ncol; ++i) { W.cols[i].swept = cf[i] != CF_PASSIVE ? 1 : 0; st.swept += W.cols[i].swept; }

    // THE SETTLE BUDGET (2026-11-27). More awake bodies than RbConfig::awake_budget: solve whole
    // islands in turn, the ones whose bodies have waited longest first (ties: the island's lowest
    // index), and let the rest wait this tick standing still — immovable to the solver, as if
    // asleep, their velocity kept — to be solved in a later one. An island bigger than the whole
    // budget is solved in index-ordered parts; a held body is always solved. A room of woken crates
    // then costs a bounded tick and settles over a few more of them, the same way on every peer.
    if (C.awake_budget) {
        BLISS_PROF_SCOPE("phys.settle");                   // (2026-12-07: its own zone, inside phys.step)
        u32 naw = 0;
        for (i32 i = 0; i < nb; ++i) if (bodies[i].kind == RB_DYNAMIC && bodies[i].awake) ++naw;
        if (naw > C.awake_budget) {
            for (i32 i = 0; i < nb; ++i) uf[i] = i;
            for (u32 k = 0; k < np; ++k) {
                const RbScratch::Pair& p = S.pairs[k];
                if (p.flags & PF_TRIGGER) continue;
                const RbCollider& a = W.cols[p.a];
                const RbCollider& b = W.cols[p.b];
                if (is_dyn(a) && is_dyn(b) && bodies[a.body].awake && bodies[b.body].awake) uf_union(uf, a.body, b.body);
            }
            for (u32 k = 0; k < W.njoints; ++k) {
                const RbJoint& j = W.joints[k];
                if (j.a >= 0 && j.b >= 0 && bodies[j.a].kind == RB_DYNAMIC && bodies[j.b].kind == RB_DYNAMIC)
                    uf_union(uf, j.a, j.b);
            }
            i32* const isz = island_awake;           // per island root: its size (the energetic flags are spent)
            i32* const prio = S.blist;               // per island root: its longest wait (blist is built below)
            for (i32 i = 0; i < nb; ++i) { isz[i] = 0; prio[i] = -1; }
            for (i32 i = 0; i < nb; ++i) {
                const RbBody& b = bodies[i];
                if (b.kind != RB_DYNAMIC || !b.awake) continue;
                const i32 r = uf_find(uf, i);
                ++isz[r];
                const i32 w = b.hold ? 0x7fffffff : i32(b.wait < 0x7ffffffeu ? b.wait : 0x7ffffffeu);
                if (w > prio[r]) prio[r] = w;
            }
            u32 nk = 0;
            for (i32 i = 0; i < nb; ++i)
                if (bodies[i].kind == RB_DYNAMIC && bodies[i].awake && uf_find(uf, i) == i)
                    S.bkeys[nk++] = (u64(u32(0x7fffffff - prio[i])) << 32) | u32(i);
            sort_u64(S.bkeys, nk, S.bkeys + nk);
            const u32 budget = C.awake_budget;
            u32 sel = 0;
            i32 split = -1;
            u32 part = 0;
            // (2026-12-06, round 41's Of Sparks: an island that did not fit was split only when it came
            // first, so behind a held book's island — first every tick, its wait the highest — the
            // chandlery's pile of 201 never fitted, was never split, and stood still for good with the
            // curse's speed kept. Now the first island that does not fit fills what is left of the
            // budget; and a part is its longest-waiting bodies, not always its lowest indices.)
            for (u32 k = 0; k < nk && sel < budget; ++k) {
                const i32 r = i32(S.bkeys[k] & 0xffffffffu);
                const u32 sz = u32(isz[r]);
                if (sel + sz <= budget) { isz[r] = -isz[r]; sel += sz; }        // the whole island
                else if (split < 0) { split = r; part = budget - sel; sel = budget; }   // a part of it
            }
            u64 cut = ~0ull;
            auto part_key = [&](i32 i) {
                const RbBody& b = bodies[i];
                const u32 w = b.hold ? 0x7fffffffu : (b.wait < 0x7ffffffeu ? b.wait : 0x7ffffffeu);
                return (u64(0x7fffffffu - w) << 32) | u32(i);
            };
            if (split >= 0) {
                u32 n = 0;
                for (i32 i = 0; i < nb; ++i)
                    if (bodies[i].kind == RB_DYNAMIC && bodies[i].awake && uf_find(uf, i) == split)
                        S.bkeys[n++] = part_key(i);
                sort_u64(S.bkeys, n, S.bkeys + n);
                cut = n > part ? S.bkeys[part - 1] : ~0ull;
            }
            for (i32 i = 0; i < nb; ++i) {
                RbBody& b = bodies[i];
                if (b.kind != RB_DYNAMIC || !b.awake) continue;
                const i32 r = uf_find(uf, i);
                const bool solve = isz[r] < 0 || b.hold || (r == split && part_key(i) <= cut);
                if (!solve) { b.deferred = 1; b.awake = 0; ++st.deferred; }
            }
        }
    }
    // the bodies that move this tick, in index order: every per-substep loop walks only these
    i32* const blist = S.blist;
    i32 nmov = 0;
    for (i32 i = 0; i < nb; ++i) {
        RbBody& b = bodies[i];
        if (b.kind == RB_KINEMATIC) { if (b.moving) blist[nmov++] = i; continue; }
        b.wake = 0;
        if (b.awake) { ++st.awake; blist[nmov++] = i; }
    }
    // ...and their colliders, after the flags above (cf reused as the list)
    u32 nmc = 0;
    for (u32 i = 0; i < ncol; ++i) {
        const RbCollider& c = W.cols[i];
        if (c.body < 0) continue;
        const RbBody& b = bodies[c.body];
        if (b.kind == RB_DYNAMIC ? b.awake : b.moving) cf[nmc++] = i;
    }
    for (u32 k = 0; k < np; ++k) {
        RbScratch::Pair& p = S.pairs[k];
        if (p.flags & PF_TRIGGER) continue;
        const RbCollider& a = W.cols[p.a];
        const RbCollider& b = W.cols[p.b];
        if ((is_dyn(a) && bodies[a.body].awake) || (is_dyn(b) && bodies[b.body].awake)) {
            p.flags |= PF_ACTIVE;
            p.friction = fp_sqrt(a.friction * b.friction);  // a pair meets at the geometric mean
            p.restitution = fp_max(a.restitution, b.restitution);
            // BOTTOM UP. Active pairs are solved in order of height against gravity (the
            // higher of the two colliders' lowest points), so one pass carries the floor's
            // support up a pile instead of one box per substep. Ties: pair index.
            const fp ha = fp_dot(a.world.p, up) - fp_dot(a.hi - a.world.p, up_abs);
            const fp hb = fp_dot(b.world.p, up) - fp_dot(b.hi - b.world.p, up_abs);
            S.order[st.active_pairs++] = sort_key(qkey(fp_max(ha, hb)), k);
        }
    }
    const u32 nact = st.active_pairs;
    sort_u64(S.order, nact, S.order2);

    // 4. The substeps.
    u32 nc = 0;
    for (u32 s = 0; s < N; ++s) {
        const fp f0 = fp::from_ratio(s, N), f1 = fp::from_ratio(s + 1, N);
        // integrate (the bodies that move: blist, in index order)
        for (i32 bi = 0; bi < nmov; ++bi) {
            RbBody& b = bodies[blist[bi]];
            if (b.kind == RB_KINEMATIC) {
                if (!b.moving) continue;
                b.xp = v3_lerp(b.x0, b.x_end, f0); b.qp = q_nlerp(b.q0, b.q_end, f0);
                b.x = v3_lerp(b.x0, b.x_end, f1);  b.q = q_nlerp(b.q0, b.q_end, f1);
                continue;
            }
            if (!b.awake) continue;
            b.vp = b.v; b.wp = b.w; b.xp = b.x; b.qp = b.q;
            if (b.inv_mass.raw != 0) {
                b.v = b.v + (C.gravity * b.gravity_scale + b.force * b.inv_mass) * h;
                b.w = b.w + m3_mul(b.iw, b.torque) * h;
            }
            if (b.lin_damping.raw) b.v = b.v * fp_max(fp_zero, fp_one - b.lin_damping * h);
            if (b.ang_damping.raw) b.w = b.w * fp_max(fp_zero, fp_one - b.ang_damping * h);
            b.v = v3_cap(b.v, C.max_lin_speed);     // the velocity cap: whatever the caller set
            b.w = v3_cap(b.w, C.max_ang_speed);
            b.x = b.x + b.v * h;
            b.q = q_normalize(q_add_rot(b.q, b.w * h));
            b.iw = rb_world_inv_inertia(b);
        }
        // colliders that moved (their list, in collider order)
        for (u32 ci = 0; ci < nmc; ++ci) {
            RbCollider& c = W.cols[cf[ci]];
            const RbBody& b = bodies[c.body];
            c.world.p = b.x + q_rotate(b.q, c.local.p);
            c.world.q = q_is_identity(c.local.q) ? b.q : q_mul(b.q, c.local.q);
            rb_shape_aabb(c.shape, c.world, &c.lo, &c.hi);          // tight, this substep
        }
        // contacts
        nc = 0;
        const Vec3fp mv = { C.margin, C.margin, C.margin };
        for (u32 ka = 0; ka < nact; ++ka) {
            const u32 k = sort_key_index(S.order[ka]);
            RbScratch::Pair& p = S.pairs[k];
            const RbCollider& A = W.cols[p.a];
            const RbCollider& B = W.cols[p.b];
            if (s + 1 == N) p.touched = 0;
            // EXACT cull: bounds further apart than the margin cannot produce a point, so the
            // SAT is skipped without changing any answer
            const Vec3fp alo = A.lo - mv, ahi = A.hi + mv;
            if (ahi.x < B.lo.x || B.hi.x < alo.x || ahi.y < B.lo.y || B.hi.y < alo.y ||
                ahi.z < B.lo.z || B.hi.z < alo.z) continue;
            RbPoint pts[RB_MAX_POINTS];
            const u32 n = rb_collide(A.shape, A.world, B.shape, B.world, C.margin, pts);
            RbBody* ba = A.body >= 0 ? &bodies[A.body] : nullptr;
            RbBody* bb = B.body >= 0 ? &bodies[B.body] : nullptr;
            const fp fr = p.friction, re = p.restitution;
            for (u32 q = 0; q < n; ++q) {
                if (s + 1 == N && pts[q].depth >= -fp::from_raw(C.margin.raw >> 2)) {
                    if (!p.touched || pts[q].depth > p.deep.depth) p.deep = pts[q];
                    p.touched = 1;
                }
                if (nc >= S.contact_cap) { ++st.overflow; continue; }
                RbScratch::Contact& c = S.contacts[nc++];
                c.pair = k; c.ba = A.body; c.bb = B.body;
                c.ra = ba ? q_rotate(q_conjugate(ba->q), pts[q].pa - ba->x) : pts[q].pa;
                c.rb = bb ? q_rotate(q_conjugate(bb->q), pts[q].pb - bb->x) : pts[q].pb;
                c.n = pts[q].n;
                c.lambda_n = fp_zero;
                c.friction = fr; c.restitution = re;
                const Vec3fp va = ba ? ba->vp + fp_cross(ba->wp, pts[q].pa - ba->x) : V0;
                const Vec3fp vb = bb ? bb->vp + fp_cross(bb->wp, pts[q].pb - bb->x) : V0;
                c.vn0 = fp_dot(c.n, va - vb);
                // old overlap: how deep these two anchors were at the start of the substep. What
                // is past the slop and past depen_speed × h stays for the next substeps.
                c.keep = fp_zero;
                const bool slow_a = ba && (ba->sleep_ticks & RB_OVERLAP_SLOW), slow_b = bb && (bb->sleep_ticks & RB_OVERLAP_SLOW);
                if (depen_cap.raw > 0 && !((slow_a || slow_b) && depen_step.raw > 0)) {
                    // any body's old overlap: past the slop, no more than depen_max × h this substep
                    auto start = [](const RbBody* b, const Vec3fp& r) {
                        if (!b) return r;
                        return (movable(b) || b->kind == RB_KINEMATIC) ? b->xp + q_rotate(b->qp, r) : b->x + q_rotate(b->q, r);
                    };
                    const fp old = fp_dot(start(bb, c.rb) - start(ba, c.ra), c.n) - C.depen_slop - depen_cap;
                    if (old.raw > 0) c.keep = old;
                }
                if (depen_step.raw > 0 && (slow_a || slow_b)) {
                    // (a body that does not move this substep — asleep — is where it was)
                    auto start = [](const RbBody* b, const Vec3fp& r) {
                        if (!b) return r;
                        return (movable(b) || b->kind == RB_KINEMATIC) ? b->xp + q_rotate(b->qp, r) : b->x + q_rotate(b->q, r);
                    };
                    const Vec3fp pa0 = start(ba, c.ra), pb0 = start(bb, c.rb);
                    const fp past = fp_dot(pb0 - pa0, c.n) - C.depen_slop;
                    if (past.raw > 0 && s + 1 == N) {              // still in it as the tick ends
                        if (slow_a) ba->overlap_left = 1;
                        if (slow_b) bb->overlap_left = 1;
                    }
                    // jammed (RB_OVERLAP_KEPT): the overlap it started the substep with stays, all of it
                    const bool kept = (slow_a && (ba->sleep_ticks & RB_OVERLAP_KEPT)) || (slow_b && (bb->sleep_ticks & RB_OVERLAP_KEPT));
                    const fp old = kept ? past + C.depen_slop : past - depen_step;
                    if (old.raw > 0) c.keep = old;
                }
            }
        }
        // positions: joints and holds FIRST, so contacts have the last word each substep —
        // a hold dragged into a wall, or a door pushed past a jamb, never ends a substep inside it
        for (u32 k = 0; k < W.njoints; ++k) {
            RbJoint& j = W.joints[k];
            RbBody* A = j.a >= 0 ? &bodies[j.a] : nullptr;
            RbBody* B = j.b >= 0 ? &bodies[j.b] : nullptr;
            if (!movable(A) && !movable(B)) continue;
            const fp at = j.compliance.raw ? j.compliance / h2 : fp_zero;
            const Vec3fp a1 = axis_world(A, j.axa);
            if (j.kind == RBJ_HINGE) {
                solve_rot(A, B, fp_cross(a1, axis_world(B, j.axb)), at);
                if (j.limited) {
                    const Vec3fp n = axis_world(A, j.axa);
                    const Vec3fp b1 = axis_world(A, j.refa), b2 = axis_world(B, j.refb);
                    const fp phi = fp_atan2(fp_dot(fp_cross(b1, b2), n), fp_dot(b1, b2));
                    if (phi < j.lo || phi > j.hi) {
                        const fp tgt = phi < j.lo ? j.lo : j.hi;
                        const Vec3fp b1t = q_rotate(q_from_axis_angle(n, fp_rad_to_bam(tgt)), b1);
                        solve_rot(A, B, fp_cross(b1t, b2), at);
                    }
                }
            } else {
                // slider and fixed: lock the relative orientation to its rest value
                const Quatfp qa = A ? A->q : Quatfp::identity(), qb = B ? B->q : Quatfp::identity();
                Quatfp qe = q_mul(q_mul(qa, j.qrel), q_conjugate(qb));
                if (qe.w < fp_zero) qe = { -qe.x, -qe.y, -qe.z, -qe.w };
                solve_rot(A, B, v3_neg(Vec3fp{ qe.x, qe.y, qe.z } * fp::from_int(2)), at);
            }
            const Vec3fp pa = body_point(A, j.ra), pb = body_point(B, j.rb);
            Vec3fp corr = pb - pa;
            if (j.kind == RBJ_SLIDER) {
                const Vec3fp ax = axis_world(A, j.axa);
                const fp along = fp_dot(corr, ax);
                fp excess = fp_zero;
                if (j.limited) excess = along - fp_clamp(along, j.lo, j.hi);
                corr = corr - ax * along + ax * excess;
            }
            solve_pos(A, B, A ? pa - A->x : V0, B ? pb - B->x : V0, corr, at);
        }
        for (i32 bi = 0; bi < nmov; ++bi) {
            RbBody& b = bodies[blist[bi]];
            if (!b.hold || !movable(&b)) continue;
            const Vec3fp tp = v3_lerp(b.hold_p0, b.hold_p1, f1);
            const Vec3fp pw = b.x + q_rotate(b.q, b.hold_r);
            solve_pos(&b, nullptr, pw - b.x, V0, tp - pw,
                      b.hold_compliance.raw ? b.hold_compliance / h2 : fp_zero,
                      b.hold_max_force * h2);
            if (b.hold_rot) {
                const Quatfp tq = q_nlerp(b.hold_q0, b.hold_q1, f1);
                Quatfp qe = q_mul(tq, q_conjugate(b.q));
                if (qe.w < fp_zero) qe = { -qe.x, -qe.y, -qe.z, -qe.w };
                solve_rot(&b, nullptr, Vec3fp{ qe.x, qe.y, qe.z } * fp::from_int(2),
                          b.hold_ang_compliance.raw ? b.hold_ang_compliance / h2 : fp_zero);
            }
        }
        // positions: every contact's normal, THEN every contact's static friction (a friction
        // solved right after its own normal is undone by the next contact's normal, which turns
        // the body under it — a stack then creeps sideways a millimetre a tick), joints, holds
        for (u32 it = 0; it < (C.iterations ? C.iterations : 1); ++it) {
        // A pair's points are contiguous; each manifold is relaxed `manifold_iterations`
        // times on its own before the next. A corner of a thin box is mostly ROTATION (its
        // generalised inverse mass is ~14/m), so one pass over four corners pumps a rocking
        // mode that keeps a pile awake forever; a few local passes balance the corners.
        for (u32 k0 = 0; k0 < nc;) {
            u32 k1 = k0 + 1;
            while (k1 < nc && S.contacts[k1].pair == S.contacts[k0].pair) ++k1;
            const u32 inner = k1 - k0 > 1 ? (C.manifold_iterations ? C.manifold_iterations : 1) : 1;
            for (u32 in = 0; in < inner; ++in)
            for (u32 k = k0; k < k1; ++k) {
                RbScratch::Contact& c = S.contacts[k];
                RbBody* A = c.ba >= 0 ? &bodies[c.ba] : nullptr;
                RbBody* B = c.bb >= 0 ? &bodies[c.bb] : nullptr;
                const Vec3fp pa = body_point(A, c.ra), pb = body_point(B, c.rb);
                const fp depth = fp_dot(pb - pa, c.n) - c.keep;
                if (depth.raw <= 0) continue;
                const Vec3fp ra = A ? pa - A->x : V0, rb = B ? pb - B->x : V0;
                // RESTING STACKS: a near-vertical, slow contact between two moving bodies
                // treats the LOWER one as `stack_scale` times as mobile, so a pile's weight
                // does not squeeze each box into the one beneath (one pass otherwise carries
                // support up only a level a substep, and ten boxes high the pile folds).
                // Impacts keep their true masses: the scaling is for things that are resting.
                fp sa = fp_one, sb = fp_one;
                if (movable(A) && movable(B) && fp_abs(c.vn0) < stack_vel) {
                    const fp nu = fp_dot(c.n, up);
                    if (nu > stack_cos) sb = C.stack_scale;          // n from B to A: B below
                    else if (nu < -stack_cos) sa = C.stack_scale;
                }
                c.lambda_n += (sa == fp_one && sb == fp_one)
                    ? solve_pos(A, B, ra, rb, c.n * depth, fp_zero)
                    : solve_pos_scaled(A, B, ra, rb, c.n * depth, sa, sb);
            }
            k0 = k1;
        }
        for (u32 k = 0; k < nc; ++k) {
            // static friction: undo the contact points' tangential slide this substep while
            // the friction it would take stays inside the cone
            RbScratch::Contact& c = S.contacts[k];
            if (c.lambda_n.raw <= 0) continue;
            RbBody* A = c.ba >= 0 ? &bodies[c.ba] : nullptr;
            RbBody* B = c.bb >= 0 ? &bodies[c.bb] : nullptr;
            const Vec3fp pa = body_point(A, c.ra), pb = body_point(B, c.rb);
            const Vec3fp pa0 = A ? A->xp + q_rotate(A->qp, c.ra) : c.ra;
            const Vec3fp pb0 = B ? B->xp + q_rotate(B->qp, c.rb) : c.rb;
            const Vec3fp dp = (pa - pa0) - (pb - pb0);
            const Vec3fp dpt = dp - c.n * fp_dot(dp, c.n);
            fp lt;
            const Vec3fp t = v3_unit(dpt, &lt);
            if (lt.raw == 0) continue;
            const Vec3fp ra2 = A ? pa - A->x : V0, rb2 = B ? pb - B->x : V0;
            const fp wt = gim_pos(A, ra2, t) + gim_pos(B, rb2, t);
            if (wt.raw <= 0) continue;
            const fp dlt = lt / wt;
            if (dlt < c.friction * c.lambda_n) {
                const Vec3fp p = t * dlt;
                apply_pos(A, v3_neg(p), ra2);
                apply_pos(B, p, rb2);
            }
        }
        }
        // velocities from the change in pose
        for (i32 bi = 0; bi < nmov; ++bi) {
            RbBody& b = bodies[blist[bi]];
            if (!movable(&b)) continue;
            b.q = q_normalize(b.q);
            b.v = (b.x - b.xp) * inv_h;
            Quatfp dq = q_mul(b.q, q_conjugate(b.qp));
            if (dq.w < fp_zero) dq = { -dq.x, -dq.y, -dq.z, -dq.w };
            b.w = Vec3fp{ dq.x, dq.y, dq.z } * (fp::from_int(2) * inv_h);
            b.iw = rb_world_inv_inertia(b);
        }
        // velocity pass: dynamic friction and restitution, then joint and hold damping
        for (u32 k = 0; k < nc; ++k) {
            RbScratch::Contact& c = S.contacts[k];
            RbBody* A = c.ba >= 0 ? &bodies[c.ba] : nullptr;
            RbBody* B = c.bb >= 0 ? &bodies[c.bb] : nullptr;
            const Vec3fp pa = body_point(A, c.ra), pb = body_point(B, c.rb);
            // A contact the position pass did not push this substep (another point of the same
            // manifold lifted the body first) is still TOUCHING, and the spin that lift gave the
            // body drives this corner back down. Untreated, that rocking never stops and a pile
            // of boxes never sleeps; so a touching contact stops its approach (unilaterally —
            // it never pulls). Friction and restitution need a normal impulse, so only pushed
            // contacts get those.
            const bool pushed = c.lambda_n.raw > 0;
            if (!pushed && fp_dot(pb - pa, c.n) < -touch_slop) continue;
            const Vec3fp ra = A ? pa - A->x : V0, rb = B ? pb - B->x : V0;
            const Vec3fp vr = point_vel(A, ra) - point_vel(B, rb);
            const fp vn = fp_dot(c.n, vr);
            if (!pushed) {
                if (vn.raw >= 0) continue;
                const fp wn = gim_pos(A, ra, c.n) + gim_pos(B, rb, c.n);
                if (wn.raw <= 0) continue;
                const Vec3fp p = c.n * (-vn / wn);
                apply_vel(A, p, ra);
                apply_vel(B, v3_neg(p), rb);
                continue;
            }
            const Vec3fp vt = vr - c.n * vn;
            // DYNAMIC FRICTION is a Coulomb impulse: at most μ times this substep's normal
            // impulse (λn / h), and never more than stops the slide. (Clamping the velocity
            // change by μλn/h instead mixes units and, at a box corner where the generalised
            // inverse mass is ~8/m, leaves friction five times too weak.)
            fp lt;
            const Vec3fp tdir = v3_unit(vt, &lt);
            if (lt.raw) {
                const fp wt = gim_pos(A, ra, tdir) + gim_pos(B, rb, tdir);
                if (wt.raw > 0) {
                    const fp jt = fp_min(c.friction * c.lambda_n * inv_h, lt / wt);
                    const Vec3fp p = tdir * -jt;
                    apply_vel(A, p, ra);
                    apply_vel(B, v3_neg(p), rb);
                }
            }
            // RESTITUTION: the normal velocity becomes -e times what it was before the
            // substep (0 below the resting threshold), which also drains the speed the
            // position correction itself gave
            const fp e = fp_abs(vn) <= rest_thresh ? fp_zero : c.restitution;
            const fp dvn = -vn + fp_max(-e * c.vn0, fp_zero);
            const fp wn = gim_pos(A, ra, c.n) + gim_pos(B, rb, c.n);
            if (dvn.raw != 0 && wn.raw > 0) {
                const Vec3fp p = c.n * (dvn / wn);
                apply_vel(A, p, ra);
                apply_vel(B, v3_neg(p), rb);
            }
            S.pairs[c.pair].impulse += c.lambda_n * inv_h;
        }
        for (u32 k = 0; k < W.njoints; ++k) {
            const RbJoint& j = W.joints[k];
            if (!j.damping.raw) continue;
            RbBody* A = j.a >= 0 ? &bodies[j.a] : nullptr;
            RbBody* B = j.b >= 0 ? &bodies[j.b] : nullptr;
            if (!movable(A) && !movable(B)) continue;
            const fp kf = fp_min(j.damping * h, fp_one);
            const Vec3fp ax = axis_world(A, j.axa);
            if (j.kind == RBJ_HINGE) {
                const Vec3fp wa = A ? A->w : V0, wb = B ? B->w : V0;
                const fp rel = fp_dot(wb - wa, ax);
                const fp w = gim_rot(A, ax) + gim_rot(B, ax);
                if (w.raw <= 0 || rel.raw == 0) continue;
                const Vec3fp p = ax * (rel * kf / w);
                if (movable(A)) A->w = A->w + m3_mul(A->iw, p);
                if (movable(B)) B->w = B->w - m3_mul(B->iw, p);
            } else {
                const Vec3fp va = A ? A->v : V0, vb = B ? B->v : V0;
                const fp rel = fp_dot(vb - va, ax);
                const fp w = (movable(A) ? A->inv_mass : fp_zero) + (movable(B) ? B->inv_mass : fp_zero);
                if (w.raw <= 0 || rel.raw == 0) continue;
                const Vec3fp p = ax * (rel * kf / w);
                if (movable(A)) A->v = A->v + p * A->inv_mass;
                if (movable(B)) B->v = B->v - p * B->inv_mass;
            }
        }
        for (i32 bi = 0; bi < nmov; ++bi) {
            RbBody& b = bodies[blist[bi]];
            if (!b.hold || !movable(&b) || !b.hold_damping.raw) continue;
            const fp kf = fp_min(b.hold_damping * h, fp_one);
            const Vec3fp vt = (b.hold_p1 - b.hold_p0) * inv_dt;
            b.v = b.v + (vt - b.v) * kf;
            b.w = b.w * (fp_one - kf);
        }
        // the velocity cap again, on what the velocity pass gave (a contact or joint impulse on a
        // light, thin body): what the next substep integrates, and what the tick hands back
        for (i32 bi = 0; bi < nmov; ++bi) {
            RbBody& b = bodies[blist[bi]];
            if (!movable(&b)) continue;
            b.v = v3_cap(b.v, C.max_lin_speed);
            b.w = v3_cap(b.w, C.max_ang_speed);
        }
    }
    st.contacts_last = nc;

    // 4b. A sleeper an energetic body pushed this tick wakes now, to answer from the next tick.
    for (u32 k = 0; k < np; ++k) {
        const RbScratch::Pair& p = S.pairs[k];
        if (!(p.flags & PF_PROBE) || p.impulse.raw <= 0) continue;
        for (int sd = 0; sd < 2; ++sd) {
            const i32 bi = W.cols[sd ? p.b : p.a].body;
            if (bi < 0) continue;
            RbBody& b = bodies[bi];
            if (b.kind != RB_DYNAMIC || b.awake || b.deferred) continue;
            b.v = V0; b.w = V0;
            b.awake = 1; b.sleep_ticks = rest_count(b);
            ++st.woken;
        }
    }
    // 5. Sleep: an island whose every member has been still for sleep_ticks goes to sleep.
    //    Islands: awake dynamic bodies the broad phase paired (or a joint joins) — except a HELD
    //    body, which never sleeps while held and whose bounds are grown by the whole reach of the
    //    hand: in an island it would keep every crate it passed awake for as long as it is held.
    for (i32 i = 0; i < nb; ++i) uf[i] = i;
    for (u32 k = 0; k < np; ++k) {
        const RbScratch::Pair& p = S.pairs[k];
        if (p.flags & PF_TRIGGER) continue;
        const RbCollider& a = W.cols[p.a];
        const RbCollider& b = W.cols[p.b];
        if (is_dyn(a) && is_dyn(b) && bodies[a.body].awake && bodies[b.body].awake &&
            !bodies[a.body].hold && !bodies[b.body].hold) uf_union(uf, a.body, b.body);
    }
    for (u32 k = 0; k < W.njoints; ++k) {
        const RbJoint& j = W.joints[k];
        if (j.a >= 0 && j.b >= 0 && bodies[j.a].kind == RB_DYNAMIC && bodies[j.b].kind == RB_DYNAMIC)
            uf_union(uf, j.a, j.b);
    }
    for (i32 bi = 0; bi < nmov; ++bi) bodies[blist[bi]].island = uf_find(uf, blist[bi]);
    // UNDER THE SETTLE BUDGET (bodies were deferred this tick) an island still for a few solved
    // ticks may sleep: the half-second of stillness asked of one body settling alone would cost a
    // woken room of crates that many turns each. Unhurried, the rule is the usual one.
    const u32 need_still = (st.deferred && C.sleep_ticks > 3) ? 3u : C.sleep_ticks;
    for (i32 i = 0; i < nb; ++i) island_awake[i] = 1;          // reused: "may sleep"
    for (i32 bi = 0; bi < nmov; ++bi) {
        RbBody& b = bodies[blist[bi]];
        if (b.kind != RB_DYNAMIC || !b.awake) continue;
        // woken at rest: its first solved tick decides — still (turning under twice the usual
        // limit: a packed crate's faces settle a little when first solved) means asleep again now
        const bool rest_woken = (b.sleep_ticks & RB_REST_WOKEN) != 0;
        const u32 count = b.sleep_ticks & ~RB_SLEEP_FLAGS;
        const fp ang = rest_woken ? C.sleep_ang * fp::from_int(2) : C.sleep_ang;
        const bool still = !b.hold && fp_length(b.v) < C.sleep_lin && fp_length(b.w) < ang;
        const u32 next = rest_woken ? (still ? C.sleep_ticks : 0u) : (still ? count + 1 : 0u);
        // old overlap still being pushed out: the slow push goes on next tick, counted; still in
        // it after depen_ticks, it is jammed and keeps what it has (RB_OVERLAP_KEPT)
        const bool slow = (b.sleep_ticks & RB_OVERLAP_SLOW) && b.overlap_left;
        u32 flags = 0;
        if (slow) {
            u32 n = (b.sleep_ticks & RB_OVERLAP_TICKS) / RB_OVERLAP_TICK;
            if (n < 255) ++n;
            flags = RB_OVERLAP_SLOW | (n * RB_OVERLAP_TICK) |
                    (((b.sleep_ticks & RB_OVERLAP_KEPT) || n >= C.depen_ticks) ? RB_OVERLAP_KEPT : 0u);
        }
        b.sleep_ticks = next | flags;
        if (next < need_still) island_awake[b.island] = 0;
    }
    for (i32 bi = 0; bi < nmov; ++bi) {
        RbBody& b = bodies[blist[bi]];
        if (b.kind != RB_DYNAMIC || !b.awake || !island_awake[b.island]) continue;
        b.awake = 0; b.v = V0; b.w = V0;
        b.sleep_ticks &= ~(RB_OVERLAP_SLOW | RB_OVERLAP_KEPT | RB_OVERLAP_TICKS);   // asleep: the next wake decides afresh
    }

    // the settle budget's deferred bodies are awake again, a tick longer in the queue
    for (i32 i = 0; i < nb; ++i) {
        RbBody& b = bodies[i];
        if (b.deferred) { b.deferred = 0; b.awake = 1; ++b.wait; }
        else b.wait = 0;
    }

    // 6. What touched. Only colliders that moved need their pose again; a passive one has its
    //    pose from step 1, and its bounds lose the margin they were grown by (exact: raw add/sub).
    for (u32 i = 0; i < ncol; ++i) {
        RbCollider& c = W.cols[i];
        const bool moved = c.body >= 0 && (bodies[c.body].kind == RB_DYNAMIC ? bodies[c.body].awake != 0 : bodies[c.body].moving != 0);
        if (moved || c.swept) {
            if (c.body < 0) c.world = c.local;
            else {
                const RbBody& b = bodies[c.body];
                c.world.p = b.x + q_rotate(b.q, c.local.p);
                c.world.q = q_is_identity(c.local.q) ? b.q : q_mul(b.q, c.local.q);
            }
            rb_shape_aabb(c.shape, c.world, &c.lo, &c.hi);
        } else {
            const Vec3fp mv = { C.margin, C.margin, C.margin };
            c.lo = c.lo + mv; c.hi = c.hi - mv;
        }
    }
    W.ntouches = 0;
    for (u32 k = 0; k < np; ++k) {
        RbScratch::Pair& p = S.pairs[k];
        RbTouch t{};
        t.ca = p.a; t.cb = p.b;
        if (p.flags & PF_TRIGGER) {
            const RbCollider& A = W.cols[p.a];
            const RbCollider& B = W.cols[p.b];
            RbPoint pts[RB_MAX_POINTS];
            const u32 n = rb_collide(A.shape, A.world, B.shape, B.world, fp_zero, pts);
            u32 deep = RB_MAX_POINTS;
            for (u32 q = 0; q < n; ++q) if (pts[q].depth >= fp_zero && (deep == RB_MAX_POINTS || pts[q].depth > pts[deep].depth)) deep = q;
            if (deep == RB_MAX_POINTS) continue;
            t.trigger = 1; t.point = pts[deep].pb; t.normal = pts[deep].n;
        } else if (p.flags & PF_ACTIVE) {
            if (!p.touched && p.impulse.raw == 0) continue;
            t.impulse = p.impulse;
            t.point = p.deep.pb; t.normal = p.deep.n;
        } else {
            t.dormant = 1;
        }
        if (W.ntouches >= W.touch_cap) { ++st.overflow; continue; }
        W.touches[W.ntouches++] = t;
    }
    W.stats = st;
}

// ---- queries -----------------------------------------------------------------------------
namespace {
bool ray_aabb(const Vec3fp& lo, const Vec3fp& hi, const Vec3fp& o, const Vec3fp& d, fp max_t) {
    fp tmin = fp_zero, tmax = max_t;
    const fp eps = R(1, 10000);
    for (int k = 0; k < 3; ++k) {
        const fp ok = comp(o, k), dk = comp(d, k), l = comp(lo, k), h = comp(hi, k);
        if (fp_abs(dk) < eps) { if (ok < l || ok > h) return false; continue; }
        const fp inv = fp_one / dk;
        fp t1 = (l - ok) * inv, t2 = (h - ok) * inv;
        if (t1 > t2) { const fp t = t1; t1 = t2; t2 = t; }
        if (t1 > tmin) tmin = t1;
        if (t2 < tmax) tmax = t2;
        if (tmin > tmax) return false;
    }
    return true;
}
bool passes(const RbCollider& c, u32 mask, bool triggers, i32 ignore_body) {
    if (!(c.layer & mask)) return false;
    if (c.trigger && !triggers) return false;
    if (ignore_body >= 0 && c.body == ignore_body) return false;
    return true;
}
bool overlaps_any(const RbWorld& w, const RbShape& s, const RbPose& p, const Vec3fp& lo, const Vec3fp& hi,
                  u32 mask, i32 ignore_body, RbHit* hit, const i32* skip = nullptr, u32 nskip = 0) {
    bool found = false;
    fp best = fp_zero;
    for (u32 i = 0; i < w.ncols; ++i) {
        const RbCollider& c = w.cols[i];
        if (!passes(c, mask, false, ignore_body)) continue;
        bool skipped = false;
        for (u32 k = 0; k < nskip && !skipped; ++k) skipped = skip[k] == i32(i);
        if (skipped) continue;
        if (c.hi.x < lo.x || c.lo.x > hi.x || c.hi.y < lo.y || c.lo.y > hi.y || c.hi.z < lo.z || c.lo.z > hi.z) continue;
        RbPoint pts[RB_MAX_POINTS];
        const u32 n = rb_collide(s, p, c.shape, c.world, fp_zero, pts);
        for (u32 q = 0; q < n; ++q)
            if (pts[q].depth.raw > 0 && (!found || pts[q].depth > best)) {
                found = true; best = pts[q].depth;
                if (hit) { hit->collider = i32(i); hit->point = pts[q].pb; hit->normal = pts[q].n; }
            }
    }
    return found;
}
} // namespace

bool rb_raycast(const RbWorld& w, const Vec3fp& o, const Vec3fp& d, fp max_t, u32 mask,
                bool triggers, i32 ignore_body, RbHit* out) {
    bool hit = false;
    fp best = max_t;
    for (u32 i = 0; i < w.ncols; ++i) {
        const RbCollider& c = w.cols[i];
        if (!passes(c, mask, triggers, ignore_body)) continue;
        if (!ray_aabb(c.lo, c.hi, o, d, best)) continue;
        fp t; Vec3fp n;
        if (!rb_ray_shape(c.shape, c.world, o, d, best, &t, &n)) continue;
        if (hit && !(t < best)) continue;
        hit = true; best = t;
        if (out) { out->collider = i32(i); out->t = t; out->point = o + d * t; out->normal = n; }
    }
    return hit;
}

bool rb_sweep(const RbWorld& w, const RbShape& shape, const RbPose& from, const Vec3fp& to,
              u32 mask, i32 ignore_body, RbHit* out, bool leaving_free) {
    const Vec3fp D = to - from.p;
    const fp L = fp_length(D);
    fp thin = shape.radius;
    if (shape.kind == RB_BOX) thin = fp_min(shape.half.x, fp_min(shape.half.y, shape.half.z));
    if (shape.kind == RB_HULL && shape.hull) {
        const Vec3fp e = (shape.hull->hi - shape.hull->lo) * R(1, 2);
        thin = fp_min(e.x, fp_min(e.y, e.z));
    }
    thin = fp_max(thin, R(1, 1000));
    u32 n = u32((L / thin).to_int()) + 1;
    if (n > 512) n = 512;
    auto at = [&](fp t) { RbPose p = from; p.p = from.p + D * t; return p; };
    auto box_at = [&](const RbPose& p, Vec3fp* l, Vec3fp* h) { rb_shape_aabb(shape, p, l, h); };
    RbHit hit;
    Vec3fp l, h;
    box_at(from, &l, &h);
    // LEAVING FREE: the colliders it starts in, each judged by its deepest point's normal (which
    // points from the collider toward the shape): moved into (D . n < 0), a hit now; else passed over
    constexpr u32 SKIP_CAP = 16;
    i32 skip[SKIP_CAP];
    u32 nskip = 0;
    if (leaving_free) {
        for (u32 i = 0; i < w.ncols; ++i) {
            const RbCollider& c = w.cols[i];
            if (!passes(c, mask, false, ignore_body)) continue;
            if (c.hi.x < l.x || c.lo.x > h.x || c.hi.y < l.y || c.lo.y > h.y || c.hi.z < l.z || c.lo.z > h.z) continue;
            RbPoint pts[RB_MAX_POINTS];
            const u32 np = rb_collide(shape, from, c.shape, c.world, fp_zero, pts);
            i32 deep = -1;
            for (u32 q = 0; q < np; ++q) if (pts[q].depth.raw > 0 && (deep < 0 || pts[q].depth > pts[deep].depth)) deep = i32(q);
            if (deep < 0) continue;
            if (fp_dot(D, pts[deep].n).raw < 0 || nskip >= SKIP_CAP) {
                hit.collider = i32(i); hit.point = pts[deep].pb; hit.normal = pts[deep].n; hit.t = fp_zero;
                if (out) *out = hit;
                return true;
            }
            skip[nskip++] = i32(i);
        }
    } else if (overlaps_any(w, shape, from, l, h, mask, ignore_body, &hit)) {
        hit.t = fp_zero;
        if (out) *out = hit;
        return true;
    }
    fp prev = fp_zero;
    for (u32 k = 1; k <= n; ++k) {
        const fp t = fp::from_ratio(k, n);
        const RbPose p = at(t);
        box_at(p, &l, &h);
        if (!overlaps_any(w, shape, p, l, h, mask, ignore_body, &hit, skip, nskip)) { prev = t; continue; }
        fp a = prev, b = t;
        for (int it = 0; it < 16; ++it) {
            const fp m = fp::from_raw((a.raw + b.raw) >> 1);
            const RbPose pm = at(m);
            box_at(pm, &l, &h);
            RbHit hm;
            if (overlaps_any(w, shape, pm, l, h, mask, ignore_body, &hm, skip, nskip)) { b = m; hit = hm; }
            else a = m;
        }
        hit.t = a;
        if (out) *out = hit;
        return true;
    }
    return false;
}

u32 rb_overlap(const RbWorld& w, const RbShape& shape, const RbPose& pose, u32 mask,
               bool triggers, i32 ignore_body, i32* out, u32 cap) {
    Vec3fp lo, hi;
    rb_shape_aabb(shape, pose, &lo, &hi);
    u32 n = 0;
    for (u32 i = 0; i < w.ncols; ++i) {
        const RbCollider& c = w.cols[i];
        if (!passes(c, mask, triggers, ignore_body)) continue;
        if (c.hi.x < lo.x || c.lo.x > hi.x || c.hi.y < lo.y || c.lo.y > hi.y || c.hi.z < lo.z || c.lo.z > hi.z) continue;
        RbPoint pts[RB_MAX_POINTS];
        const u32 k = rb_collide(shape, pose, c.shape, c.world, fp_zero, pts);
        bool any = false;
        for (u32 q = 0; q < k; ++q) if (pts[q].depth.raw > 0) any = true;
        if (!any) continue;
        if (n < cap && out) out[n] = i32(i);
        ++n;
    }
    return n;
}

} // namespace bliss
