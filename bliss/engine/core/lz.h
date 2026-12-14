// Bliss Engine — lz: a small exact byte compressor for what the engine SENDS.
//
// A late joiner's package and a resync carry the whole world snapshot. A level of 20,000
// resting items is a 19 MB snapshot, 70% zero bytes, and records that repeat every few hundred
// bytes (2026-11-26, bliss_smoke --library-stress). This packs it, losslessly, before it goes on
// the wire. It is TRANSPORT, never state: nothing hashed or simulated ever sees the packed form,
// and the bytes that come out are the bytes that went in.
//
// The format is LZ4-shaped and our own (no dependency, both builds):
//   sequence := token [literal-length extension] literals [offset u16 LE] [match-length extension]
//   token    := high nibble literal length (15 = more follows), low nibble match length - 4
//               (15 = more follows); an extension is bytes of 255 ended by one below 255.
//   A sequence whose literals reach the end of the input has no match: the stream ends there.
//   offset   := 1..65535 bytes back into what has been written (it may overlap: offset 1 is a run).
//
// The decoder is for bytes from the network: every length and offset is checked against both
// buffers, and a stream that does not produce EXACTLY the expected number of bytes is refused.
#pragma once

#include "bliss.h"

namespace bliss {

// The most a compressed stream of n bytes can take (incompressible input grows slightly).
constexpr usize lz_bound(usize n) { return n + n / 255 + 16; }

// Packs in[0..n) into out (capacity cap >= lz_bound(n) always suffices). Returns the packed
// length, or 0 when out is too small. Deterministic: the same input packs to the same bytes.
usize lz_compress(const u8* in, usize n, u8* out, usize cap);

// Unpacks exactly out_len bytes. false: the stream is malformed, truncated, points outside what
// has been written, or does not come to exactly out_len bytes (out may then hold anything).
bool lz_decompress(const u8* in, usize n, u8* out, usize out_len);

}  // namespace bliss
