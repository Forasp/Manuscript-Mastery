// Bliss Engine — delta (engine/core/delta.h).
#include "delta.h"
#include <cstring>

namespace bliss {

namespace {

constexpr usize BLOCK = 32;            // the rolling hash's window; the baseline is indexed every BLOCK bytes
constexpr usize RESUME = 8;            // an in-place copy resumes on this many equal bytes

inline void put_varint(std::vector<u8>& o, u64 v) {
    while (v >= 0x80) { o.push_back(u8(v | 0x80)); v >>= 7; }
    o.push_back(u8(v));
}
inline bool get_varint(const u8* p, usize n, usize& i, u64& v) {
    v = 0;
    for (u32 shift = 0; shift < 64; shift += 7) {
        if (i >= n) return false;
        const u8 b = p[i++];
        v |= u64(b & 0x7f) << shift;
        if (!(b & 0x80)) return true;
    }
    return false;
}
inline u64 zigzag(i64 v) { return (u64(v) << 1) ^ u64(v >> 63); }
inline i64 unzigzag(u64 v) { return i64(v >> 1) ^ -i64(v & 1); }

// rolling hash over BLOCK bytes: h = sum b[k] * M^(BLOCK-1-k) (mod 2^32)
constexpr u32 M = 0x01000193u;
inline u32 power_block() { u32 p = 1; for (usize k = 0; k + 1 < BLOCK; ++k) p *= M; return p; }
inline u32 hash_block(const u8* p) { u32 h = 0; for (usize k = 0; k < BLOCK; ++k) h = h * M + p[k]; return h; }
inline u64 load64(const u8* p) { u64 v; std::memcpy(&v, p, 8); return v; }

}  // namespace

u64 delta_hash(const u8* p, usize n) {
    u64 h = 1469598103934665603ULL;
    for (usize i = 0; i < n; ++i) h = (h ^ p[i]) * 1099511628211ULL;
    return h;
}

void delta_encode(const u8* base, usize bn, const u8* target, usize tn, std::vector<u8>& out) {
    // the baseline's aligned blocks, by rolling hash (open addressing; the first block of a hash wins)
    const usize nblocks = bn / BLOCK;
    usize cap = 1;
    while (cap < nblocks * 2 + 16) cap <<= 1;
    std::vector<u32> key(cap, 0), at(cap, 0xffffffffu);
    for (usize b = 0; b < nblocks; ++b) {
        const u32 h = hash_block(base + b * BLOCK);
        for (usize s = (h * 2654435761u) & (cap - 1);; s = (s + 1) & (cap - 1)) {
            if (at[s] == 0xffffffffu) { key[s] = h; at[s] = u32(b * BLOCK); break; }
            if (key[s] == h) break;
        }
    }
    auto lookup = [&](u32 h) -> i64 {
        for (usize s = (h * 2654435761u) & (cap - 1);; s = (s + 1) & (cap - 1)) {
            if (at[s] == 0xffffffffu) return -1;
            if (key[s] == h) return i64(at[s]);
        }
    };
    const u32 PB = power_block();
    usize lit = 0;                     // the pending literal starts here
    usize expect = 0;                  // where the last copy ended in the baseline
    usize i = 0;
    u32 roll = 0;
    bool roll_ok = false;
    auto emit_literal = [&](usize from, usize to) {
        if (to <= from) return;
        put_varint(out, u64(to - from) << 1);
        out.insert(out.end(), target + from, target + to);
    };
    auto emit_copy = [&](usize from_base, usize len) {
        put_varint(out, (u64(len) << 1) | 1);
        put_varint(out, zigzag(i64(from_base) - i64(expect)));
        expect = from_base + len;
    };
    while (i < tn) {
        // where a copy carrying on in place would be: the baseline as far past the last copy as
        // this position is past the start of the literal
        i64 cand = -1;
        const usize d = expect + (i - lit);
        if (d + RESUME <= bn && i + RESUME <= tn && load64(base + d) == load64(target + i)) cand = i64(d);
        else if (i + BLOCK <= tn) {
            if (!roll_ok) { roll = hash_block(target + i); roll_ok = true; }
            const i64 c = lookup(roll);
            if (c >= 0 && usize(c) + BLOCK <= bn && std::memcmp(base + c, target + i, BLOCK) == 0) cand = c;
        }
        if (cand < 0) {                // no copy here: one more literal byte
            if (roll_ok && i + BLOCK < tn) roll = (roll - target[i] * PB) * M + target[i + BLOCK];
            else roll_ok = false;
            ++i;
            continue;
        }
        usize c = usize(cand), s = i;
        while (s > lit && c > 0 && target[s - 1] == base[c - 1]) { --s; --c; }   // into the literal, backwards
        usize len = i - s;
        while (s + len + 8 <= tn && c + len + 8 <= bn && load64(target + s + len) == load64(base + c + len)) len += 8;
        while (s + len < tn && c + len < bn && target[s + len] == base[c + len]) ++len;
        emit_literal(lit, s);
        emit_copy(c, len);
        i = lit = s + len;
        roll_ok = false;
    }
    emit_literal(lit, tn);
}

bool delta_decode(const u8* base, usize bn, const u8* ops, usize on, u8* out, usize out_len) {
    usize i = 0, o = 0, expect = 0;
    while (i < on) {
        u64 v;
        if (!get_varint(ops, on, i, v)) return false;
        const u64 len = v >> 1;
        if (len > out_len - o) return false;
        if (v & 1) {
            u64 z;
            if (!get_varint(ops, on, i, z)) return false;
            const i64 at = i64(expect) + unzigzag(z);
            if (at < 0 || u64(at) > bn || len > bn - u64(at)) return false;
            std::memcpy(out + o, base + at, usize(len));
            expect = usize(at) + usize(len);
        } else {
            if (len > on - i) return false;
            std::memcpy(out + o, ops + i, usize(len));
            i += usize(len);
        }
        o += usize(len);
    }
    return o == out_len;
}

}  // namespace bliss
