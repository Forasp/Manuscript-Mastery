// Bliss Engine — delta: a world snapshot as the bytes that differ from one every peer already has.
//
// A late joiner has loaded the same published scene as the host (it boots the start scene, then
// drops in). The host's world snapshot is mostly THAT scene, as built: the same objects in the
// same order with the same state, except for what play changed. So a join package can carry the
// snapshot as a DELTA against the snapshot of the scene as built — the BASELINE, which each peer
// takes when it builds the scene (docs/networking.md ▸ The package ▸ Delta).
//
// The delta is an op stream, rsync-shaped, our own (no dependency, both builds):
//   op      := varint(len << 1 | 0) literal bytes[len]          (bytes the baseline does not have)
//            | varint(len << 1 | 1) zigzag-varint(at - expect)   (len bytes copied from baseline[at])
//   expect  := where the previous copy ended in the baseline (0 at first), so a copy that carries on
//              in place — the usual case: the same layout with a few fields changed — costs 2 bytes.
// Copies are found two ways: in place (the baseline at the same distance from the last copy), and
// anywhere, by a rolling hash of BLOCK bytes against the baseline's aligned blocks (an object added
// or removed shifts everything after it). The op stream is then packed with lz (engine/core/lz.h).
//
// The decoder is for bytes from the network: every length and offset is checked, and a stream that
// does not produce EXACTLY the expected number of bytes is refused. The caller also compares a hash
// of the result with the host's (a peer whose baseline is not the host's gets garbage, not a world).
// It is TRANSPORT, never state.
#pragma once

#include "bliss.h"
#include <vector>

namespace bliss {

// The ops that turn base[0..bn) into target[0..tn). Deterministic. Appends to out.
void delta_encode(const u8* base, usize bn, const u8* target, usize tn, std::vector<u8>& out);

// Rebuilds exactly out_len bytes from base and the ops. false: malformed, truncated, a copy outside
// the baseline, or not exactly out_len bytes.
bool delta_decode(const u8* base, usize bn, const u8* ops, usize on, u8* out, usize out_len);

// FNV-1a 64 of a buffer: the baseline's identity, and a check on what a delta rebuilt.
u64 delta_hash(const u8* p, usize n);

}  // namespace bliss
