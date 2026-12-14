// Bliss Engine — the one sort the engine owns.
//
// WHY IT EXISTS AND WHY IT IS SHAPED LIKE THIS. Draw order needs a sort that is
// (a) STABLE, so two sprites with the same order keep a fixed sequence rather
// than one that depends on which was attached first on this run, and (b)
// DETERMINISTIC to the byte on every machine, because two peers looking at the
// same scene must composite it identically or a screenshot test is a coin flip.
//
// Both fall out of sorting a single u64 KEY per element: pack the sort value in
// the high 32 bits and the element's ORIGINAL INDEX in the low 32. No two keys
// can then be equal, so "stable" and "total order" become the same statement
// and no comparator can be got subtly wrong. It also means the algorithm below
// need not itself be stable — which is why it can be a plain merge and needs no
// special care about equal runs.
//
// std::sort would do this correctly and is banned here for the reason the
// architecture doc gives: introsort's pivot choice is a libstdc++/libc++
// implementation detail, so equal-key order is a property of whoever compiled
// the binary. Unique keys would hide that, but the ban is cheaper to keep than
// to reason about each time.
//
// The caller supplies the scratch buffer. Nothing here allocates — the engine
// has five heaps and none of them is reachable from a render pass.
#pragma once

#include "bliss.h"

namespace bliss {

// Pack a signed sort value and an index into one totally-ordered key.
// The bias turns i32's two's-complement order into unsigned order, so a
// NEGATIVE sort value really does come first.
inline u64 sort_key(i32 value, u32 index) {
    return (u64(u32(value) ^ 0x80000000u) << 32) | u64(index);
}
inline u32 sort_key_index(u64 key) { return u32(key & 0xFFFFFFFFu); }

inline bool sorted_u64(const u64* keys, u32 n) {
    for (u32 i = 1; i < n; ++i) if (keys[i] < keys[i - 1]) return false;
    return true;
}

// Bottom-up merge sort. O(n log n) with no recursion and no allocation;
// `scratch` must hold n elements. Leaves `keys` sorted ascending.
inline void sort_u64(u64* keys, u32 n, u64* scratch) {
    if (n < 2 || !keys || !scratch) return;
    u64* src = keys;
    u64* dst = scratch;
    for (u32 width = 1; width < n; width *= 2) {
        for (u32 lo = 0; lo < n; lo += width * 2) {
            u32 mid = lo + width; if (mid > n) mid = n;
            u32 hi  = mid + width; if (hi > n) hi = n;
            u32 i = lo, j = mid, k = lo;
            while (i < mid && j < hi) dst[k++] = src[i] <= src[j] ? src[i++] : src[j++];
            while (i < mid) dst[k++] = src[i++];
            while (j < hi)  dst[k++] = src[j++];
        }
        u64* t = src; src = dst; dst = t;
    }
    // An odd number of passes leaves the result in the scratch buffer.
    if (src != keys) for (u32 i = 0; i < n; ++i) keys[i] = src[i];
}

} // namespace bliss
