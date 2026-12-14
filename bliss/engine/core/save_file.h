// Bliss Engine — save_file: THE SAVE FILE a player keeps (2026-11-28).
//
// What world_save_* write and read (shell/save_slots.inc), and what a player exports and imports
// across browsers and machines. A container around the game's bytes (normally world_serialize's
// changes, but any bytes): it says what it is, which game wrote it and when, carries the game's
// own label for a load screen, packs the bytes (lz.h), and ends with a CRC-32 of everything
// before it, so a file cut short, a flipped bit or a foreign file is REFUSED, never half-read.
//
//   offset  size  field
//   0       4     magic "BSV1"
//   4       2     version (1) — a newer file than this build reads is refused, not guessed at
//   6       2     flags: bit 0 the body is packed (lz), else stored
//   8       8     saved_at: wall-clock ms since 1970 (presentation: a load screen's date)
//   16      4     raw_len: the game's bytes, unpacked
//   20      4     body_len
//   24      2+n   the game's id (the project's name: an import from another game is refused)
//   ..      2+n   the game's label ("Chapter 3 · 12 h 04 m"), UTF-8, <= 1024 bytes
//   ..      body_len   the body
//   end-4   4     CRC-32 (IEEE) of every byte before it
//
// All integers little-endian. Encoding is deterministic (the same input, the same file).
#pragma once

#include "bliss.h"
#include <string>
#include <vector>

namespace bliss {

constexpr u16 SAVE_FILE_VERSION = 1;
constexpr u32 SAVE_MAX_RAW = 64u * 1024u * 1024u;   // what a decoder will unpack, at most
constexpr u32 SAVE_MAX_LABEL = 1024;

enum SaveFileError : int {
    SAVEF_OK = 0,
    SAVEF_NOT_A_SAVE = 1,       // no magic: not a save file at all
    SAVEF_DAMAGED = 2,          // cut short, a bad checksum, a body that does not unpack
    SAVEF_NEWER = 3,            // written by a newer engine than this one
    SAVEF_TOO_LARGE = 4,        // claims more than SAVE_MAX_RAW
    SAVEF_OTHER_GAME = 5,       // (save_check_game) another game's save
};
const char* save_file_error_text(int e);

struct SaveFileInfo {
    u16 version = 0;
    bool packed = false;
    u64 saved_at_ms = 0;
    u32 raw_len = 0, body_len = 0;
    std::string game, label;
};

u32 crc32_ieee(const u8* p, usize n, u32 crc = 0);

// The file for these bytes (packed when that is smaller).
std::vector<u8> save_file_encode(const u8* payload, usize n, const char* game, const char* label, u64 saved_at_ms);
// Check a file and read its header; with `payload`, also unpack the game's bytes into it.
// SAVEF_OK or why not (nothing is filled on an error).
int save_file_decode(const u8* file, usize n, SaveFileInfo* info, std::vector<u8>* payload);
// SAVEF_OTHER_GAME when both ids are set and differ, else SAVEF_OK
int save_check_game(const SaveFileInfo& info, const char* game);

} // namespace bliss
