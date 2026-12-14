// Bliss Engine — data_pack: A GAME'S DATA FILES, shipped beside the wasm (2026-11-28;
// docs/shipping.md ▸ The data pack).
//
// A game whose catalogue is data (JSON, text) used to compile it into the wasm as byte arrays:
// one game's was 11.4 MB of a 12.5 MB wasm, compiled into every build, shipped in the
// one file the browser must download whole before anything runs. A data pack carries the same
// files beside the wasm instead: fetched at boot (in the static export it is a boot member of
// the packs, gzipped, Range-readable), handed to the engine BEFORE bliss_init, read by the game
// through world_data_file_* exactly where it read its embedded table (same names, same order,
// each text NUL-terminated).
//
// The file is a save_file container (engine/core/save_file.h: magic, version, CRC-32, the body
// LZ-packed or stored) labelled "bliss data pack", around this payload:
//   "BDP1"  u32 count
//   count x { u16 name_len, name bytes, u32 len }      the index, in the game's order
//   count x { len bytes, 0 }                           the bodies, each NUL-terminated
// tools/data_pack.py writes it (stored: the export gzips it, and a dev server serves it locally).
#pragma once

#include "bliss.h"
#include <string>
#include <utility>
#include <vector>

namespace bliss {

struct DataPackEntry { std::string name; u32 offset = 0, len = 0; };

// The payload for these files, in this order.
std::vector<u8> data_pack_payload(const std::vector<std::pair<std::string, std::vector<u8>>>& files);
// Read a payload's index; the entries point into `payload` (offsets of NUL-terminated bodies).
// false, with a reason, when it is not a well-formed BDP1 payload.
bool data_pack_parse(const std::vector<u8>& payload, std::vector<DataPackEntry>& out, std::string& err);
// A whole .bdp file (the save_file container) -> its payload, checked. false with a reason.
bool data_pack_open(const u8* file, usize n, std::vector<u8>& payload, std::string& err);

} // namespace bliss
