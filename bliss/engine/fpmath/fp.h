// Bliss Engine — deterministic fixed-point math (fp32.32).
//
// THE RULE (architecture doc §4.1): every sim-visible quantity uses fp.
// Floats are allowed only in the presentation layer. This library must produce
// bit-identical results on every machine — no libm, no floats, LUT + integer
// algorithms only. Cross-platform bit-exactness is enforced by unit tests.
#pragma once

#include "../core/bliss.h"
#include "sin_lut.h"

namespace bliss {

// Angles are 32-bit binary angles (BAM): 2^32 == one full turn.
// Wraparound is free and exact — no fmod, no drift.
using bam32 = u32;

struct fp {
    i64 raw = 0;                                  // value * 2^32

    static constexpr i64 ONE_RAW = i64(1) << 32;

    constexpr fp() = default;
    static constexpr fp from_raw(i64 r) { fp v; v.raw = r; return v; }
    // Multiply rather than shift: a left shift of a NEGATIVE value is not a
    // constant expression on every compiler this builds with (GCC on the CI
    // runner rejects it), and the product is the same number.
    static constexpr fp from_int(i32 i) { return from_raw(i64(i) * ONE_RAW); }
    // e.g. from_ratio(1, 3) — the deterministic way to write fractions.
    static constexpr fp from_ratio(i64 num, i64 den) {
        return from_raw((__int128(num) * ONE_RAW) / den);
    }

    constexpr i32 to_int() const { return i32(raw >> 32); }       // floor
    // Presentation-only bridge. Never feed the result back into the sim.
    float to_float_presentation_only() const { return float(double(raw) / double(ONE_RAW)); }

    constexpr fp operator-() const { return from_raw(-raw); }
    constexpr fp operator+(fp o) const { return from_raw(raw + o.raw); }
    constexpr fp operator-(fp o) const { return from_raw(raw - o.raw); }
    constexpr fp operator*(fp o) const {
        return from_raw(i64((__int128(raw) * o.raw) >> 32));
    }
    constexpr fp operator/(fp o) const {
        BLISS_ASSERT(o.raw != 0);
        return from_raw(i64((__int128(raw) << 32) / o.raw));
    }
    fp& operator+=(fp o) { raw += o.raw; return *this; }
    fp& operator-=(fp o) { raw -= o.raw; return *this; }
    fp& operator*=(fp o) { *this = *this * o; return *this; }
    fp& operator/=(fp o) { *this = *this / o; return *this; }

    constexpr bool operator==(fp o) const { return raw == o.raw; }
    constexpr bool operator!=(fp o) const { return raw != o.raw; }
    constexpr bool operator<(fp o)  const { return raw < o.raw; }
    constexpr bool operator<=(fp o) const { return raw <= o.raw; }
    constexpr bool operator>(fp o)  const { return raw > o.raw; }
    constexpr bool operator>=(fp o) const { return raw >= o.raw; }
};

inline constexpr fp fp_zero = fp::from_int(0);   // lowercase: FP_ZERO/FP_NAN etc. are <cmath> macros
inline constexpr fp fp_one  = fp::from_int(1);

inline constexpr fp fp_abs(fp v) { return v.raw < 0 ? -v : v; }
inline constexpr fp fp_min(fp a, fp b) { return a < b ? a : b; }
inline constexpr fp fp_max(fp a, fp b) { return a > b ? a : b; }
inline constexpr fp fp_clamp(fp v, fp lo, fp hi) { return fp_min(fp_max(v, lo), hi); }
inline constexpr fp fp_lerp(fp a, fp b, fp t) { return a + (b - a) * t; }

// Integer square root of an unsigned 128-bit value (bit-by-bit; exact floor).
inline u64 isqrt128(unsigned __int128 n) {
    unsigned __int128 x = n, res = 0;
    unsigned __int128 bit = (unsigned __int128)1 << 126;
    while (bit > x) bit >>= 2;
    while (bit) {
        if (x >= res + bit) { x -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return u64(res);
}

// sqrt(v) for v >= 0: sqrt(raw * 2^32) == floor-exact fp32.32 result.
inline fp fp_sqrt(fp v) {
    BLISS_ASSERT(v.raw >= 0);
    return fp::from_raw(i64(isqrt128((unsigned __int128)(u64)v.raw << 32)));
}

// Sine/cosine via the checked-in LUT, linear interpolation between entries.
inline fp fp_sin(bam32 angle) {
    using namespace fpmath_detail;
    constexpr int SHIFT = 32 - SIN_LUT_BITS;          // 20
    u32 idx  = angle >> SHIFT;
    u32 frac = angle & ((1u << SHIFT) - 1);           // 20-bit fraction
    i64 a = SIN_LUT[idx], b = SIN_LUT[idx + 1];
    return fp::from_raw(a + (((b - a) * i64(frac)) >> SHIFT));
}
inline fp fp_cos(bam32 angle) { return fp_sin(angle + 0x40000000u); }

// ---- Vectors ----------------------------------------------------------------
struct Vec3fp {
    fp x, y, z;
    constexpr Vec3fp operator+(const Vec3fp& o) const { return { x + o.x, y + o.y, z + o.z }; }
    constexpr Vec3fp operator-(const Vec3fp& o) const { return { x - o.x, y - o.y, z - o.z }; }
    constexpr Vec3fp operator*(fp s) const { return { x * s, y * s, z * s }; }
    constexpr bool operator==(const Vec3fp& o) const { return x == o.x && y == o.y && z == o.z; }
};

inline constexpr fp fp_dot(const Vec3fp& a, const Vec3fp& b) {
    return a.x * b.x + a.y * b.y + a.z * b.z;
}
inline constexpr Vec3fp fp_cross(const Vec3fp& a, const Vec3fp& b) {
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}
// |v|. The squares are summed in 128 bits, each floored exactly as fp's multiply floors it, so
// the result is bit-identical to fp_sqrt(fp_dot(v, v)) wherever that dot fits fp32.32 — and
// still right where it does not: fp_dot overflows once |v| passes 46,340 units (its square
// leaves the 31-bit integer part), which a world tens of kilometres across reaches between
// two far points (2026-10-02).
inline fp fp_length(const Vec3fp& v) {
    const __int128 s = ((__int128(v.x.raw) * v.x.raw) >> 32) + ((__int128(v.y.raw) * v.y.raw) >> 32)
                     + ((__int128(v.z.raw) * v.z.raw) >> 32);
    return fp::from_raw(i64(isqrt128((unsigned __int128)s << 32)));
}
inline Vec3fp fp_normalize(const Vec3fp& v) {
    fp len = fp_length(v);
    if (len.raw == 0) return { fp_zero, fp_zero, fp_zero };
    return { v.x / len, v.y / len, v.z / len };
}

// ---- PCG32 — seeded, streamed PRNG ------------------------------------------
// One stream per sim subsystem (§4.1): adding a combat roll must never perturb
// pathfinding. Streams are selected by `seq`.
struct Pcg32 {
    u64 state = 0, inc = 0;

    void seed(u64 initstate, u64 seq) {
        state = 0; inc = (seq << 1) | 1;
        next(); state += initstate; next();
    }
    u32 next() {
        u64 old = state;
        state = old * 6364136223846793005ULL + inc;
        u32 xorshifted = u32(((old >> 18) ^ old) >> 27);
        u32 rot = u32(old >> 59);
        return (xorshifted >> rot) | (xorshifted << ((32 - rot) & 31));
    }
    // Unbiased bounded integer in [0, bound).
    u32 next_bounded(u32 bound) {
        u32 threshold = (0u - bound) % bound;
        for (;;) { u32 r = next(); if (r >= threshold) return r % bound; }
    }
    // fp in [0, 1).
    fp next_fp01() { return fp::from_raw(i64(u64(next()))); }
};

} // namespace bliss
