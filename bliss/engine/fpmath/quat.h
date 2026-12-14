// Bliss Engine — deterministic fixed-point quaternions.
//
// ROTATION POLICY (docs/math-conventions.md): quaternions are the native
// rotation representation everywhere — sim state, scene binaries, network
// commands. Euler angles exist ONLY as an editor-UI convenience, converted
// at the editor boundary and never stored or passed into engine code.
// Scalar angles use bam32 (binary angles, 2^32 = full turn).
#pragma once

#include "fp.h"

namespace bliss {

struct Quatfp {
    fp x, y, z, w;

    static constexpr Quatfp identity() {
        return { fp_zero, fp_zero, fp_zero, fp_one };
    }
};

// Hamilton product: apply b, then a (a ∘ b).
inline constexpr Quatfp q_mul(const Quatfp& a, const Quatfp& b) {
    return {
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
    };
}

inline constexpr Quatfp q_conjugate(const Quatfp& q) {
    return { -q.x, -q.y, -q.z, q.w };
}

// axis MUST be unit length; angle is a bam32 (2^32 = full turn).
// The >>1 half-angle maps the turn onto [0, half-turn) — the quaternion
// double cover makes the lost bit irrelevant.
inline Quatfp q_from_axis_angle(const Vec3fp& axis, bam32 angle) {
    bam32 half = angle >> 1;
    fp s = fp_sin(half), c = fp_cos(half);
    return { axis.x * s, axis.y * s, axis.z * s, c };
}

inline fp q_length_sq(const Quatfp& q) {
    return q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
}

// Renormalization: fixed-point drift is bounded and deterministic, but drift
// is still drift — renormalize after long composition chains (policy: every
// 64 accumulated q_mul steps, see math-conventions.md).
inline Quatfp q_normalize(const Quatfp& q) {
    fp len = fp_sqrt(q_length_sq(q));
    if (len.raw == 0) return Quatfp::identity();
    return { q.x / len, q.y / len, q.z / len, q.w / len };
}

// Rotate a vector: v' = v + 2w(u×v) + 2(u×(u×v)), u = (x,y,z).
// 15 multiplies — cheaper than building a matrix for one vector.
inline Vec3fp q_rotate(const Quatfp& q, const Vec3fp& v) {
    Vec3fp u = { q.x, q.y, q.z };
    Vec3fp t = fp_cross(u, v) * fp::from_int(2);
    return v + t * q.w + fp_cross(u, t);
}

// Orientation that aligns local forward (0,0,-1) with a UNIT direction.
// Shortest-arc construction: q = normalize(cross(f, dir), 1 + f·dir).
// A mover faces its velocity with this — no atan2, no Euler, ever.
inline Quatfp q_from_forward(const Vec3fp& dir) {
    const Vec3fp f = { fp_zero, fp_zero, fp::from_int(-1) };
    fp d = fp_dot(f, dir);
    // dir ≈ +Z (opposite of forward): 180° about Y, exactly.
    if ((fp_one + d).raw < fp::from_ratio(1, 1000).raw)
        return { fp_zero, fp_one, fp_zero, fp_zero };
    Vec3fp c = fp_cross(f, dir);
    return q_normalize({ c.x, c.y, c.z, fp_one + d });
}

// Normalized lerp — presentation-grade interpolation (visual smoothing,
// editor gizmos). Good enough below ~30° steps; slerp lands only if a
// concrete need shows up (YAGNI).
inline Quatfp q_nlerp(const Quatfp& a, const Quatfp& b, fp t) {
    // Take the short arc: flip b if the dot is negative.
    fp d = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w;
    fp sign = d.raw < 0 ? fp::from_int(-1) : fp_one;
    Quatfp r = {
        fp_lerp(a.x, b.x * sign, t),
        fp_lerp(a.y, b.y * sign, t),
        fp_lerp(a.z, b.z * sign, t),
        fp_lerp(a.w, b.w * sign, t),
    };
    return q_normalize(r);
}

} // namespace bliss
