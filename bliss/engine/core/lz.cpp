// Bliss Engine — lz (see lz.h for the format).
#include "lz.h"

#include <cstring>
#include <vector>

namespace bliss {

namespace {
constexpr u32 MIN_MATCH = 4;
constexpr u32 MAX_OFFSET = 65535;
constexpr u32 HASH_BITS = 16;

inline u32 read32(const u8* p) { u32 v; std::memcpy(&v, p, 4); return v; }
inline u32 hash4(u32 v) { return (v * 2654435761u) >> (32 - HASH_BITS); }

// a length past 15 in its nibble: bytes of 255, ended by one below
inline bool put_ext(u8*& o, const u8* end, usize len) {
    while (len >= 255) { if (o >= end) return false; *o++ = 255; len -= 255; }
    if (o >= end) return false;
    *o++ = u8(len);
    return true;
}
}  // namespace

usize lz_compress(const u8* in, usize n, u8* out, usize cap) {
    u8* o = out;
    const u8* const oend = out + cap;
    // positions + 1 (0 = empty), so a fresh table needs no fill pass
    std::vector<u32> table(usize(1) << HASH_BITS, 0);
    usize anchor = 0, i = 0;
    auto emit = [&](usize lit_from, usize lit_len, usize off, usize mlen) -> bool {
        if (o >= oend) return false;
        u8* tok = o++;
        const u8 lit_nib = u8(lit_len >= 15 ? 15 : lit_len);
        const usize mrest = mlen ? mlen - MIN_MATCH : 0;
        const u8 m_nib = u8(mlen ? (mrest >= 15 ? 15 : mrest) : 0);
        *tok = u8((lit_nib << 4) | m_nib);
        if (lit_len >= 15 && !put_ext(o, oend, lit_len - 15)) return false;
        if (usize(oend - o) < lit_len) return false;
        std::memcpy(o, in + lit_from, lit_len);
        o += lit_len;
        if (!mlen) return true;
        if (oend - o < 2) return false;
        *o++ = u8(off); *o++ = u8(off >> 8);
        if (mrest >= 15 && !put_ext(o, oend, mrest - 15)) return false;
        return true;
    };
    if (n >= MIN_MATCH) {
        const usize last = n - MIN_MATCH;           // the last position a 4-byte read may start
        while (i <= last) {
            const u32 v = read32(in + i);
            const u32 h = hash4(v);
            const usize cand = table[h];
            table[h] = u32(i + 1);
            if (cand && i - (cand - 1) <= MAX_OFFSET && read32(in + cand - 1) == v) {
                const usize ref = cand - 1;
                usize len = MIN_MATCH;
                while (i + len < n && in[ref + len] == in[i + len]) ++len;
                if (!emit(anchor, i - anchor, i - ref, len)) return 0;
                // index a few positions inside the match, so the next repeat finds it
                const usize stop = i + len;
                for (usize k = i + 1; k < stop && k <= last; k += (len > 64 ? 16 : 1))
                    table[hash4(read32(in + k))] = u32(k + 1);
                i = stop;
                anchor = i;
            } else {
                ++i;
            }
        }
    }
    // the tail: literals to the end, no match (an empty one when a match ended the input)
    if (!emit(anchor, n - anchor, 0, 0)) return 0;
    return usize(o - out);
}

bool lz_decompress(const u8* in, usize n, u8* out, usize out_len) {
    const u8* ip = in;
    const u8* const iend = in + n;
    usize w = 0;
    auto get_ext = [&](usize& len) -> bool {
        for (;;) {
            if (ip >= iend) return false;
            const u8 b = *ip++;
            len += b;
            if (len > out_len) return false;            // no length can exceed what is expected
            if (b != 255) return true;
        }
    };
    for (;;) {
        if (ip >= iend) return false;                   // every stream ends in a literal sequence
        const u8 tok = *ip++;
        usize lit = tok >> 4;
        if (lit == 15 && !get_ext(lit)) return false;
        if (usize(iend - ip) < lit || out_len - w < lit) return false;
        std::memcpy(out + w, ip, lit);
        ip += lit; w += lit;
        if (ip == iend) return w == out_len;            // the stream's last sequence
        if (iend - ip < 2) return false;
        const usize off = usize(ip[0]) | (usize(ip[1]) << 8);
        ip += 2;
        usize mlen = (tok & 15);
        if (mlen == 15 && !get_ext(mlen)) return false;
        mlen += MIN_MATCH;
        if (off == 0 || off > w || out_len - w < mlen) return false;
        // byte by byte: a match may overlap what it is writing (offset 1 repeats one byte)
        const usize from = w - off;
        if (off >= mlen) std::memcpy(out + w, out + from, mlen);
        else for (usize k = 0; k < mlen; ++k) out[w + k] = out[from + k];
        w += mlen;
    }
}

}  // namespace bliss
