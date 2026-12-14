// Bliss Engine — DataTable: indexed variable-length data storage.
//
// Component properties stay fixed-size i32; anything variable or non-i32
// (strings, blobs) lives in a per-scene table and is referenced by INDEX.
// The serialized layout is the design specification, verbatim:
//
//   byte  0        file version (1)
//   bytes 1..3     entry count (little-endian, 24-bit)
//   bytes 4..7     byte offset of the pointer-lookup table
//   bytes 8..11    byte offset of the data region
//   bytes 12..19   reserved (zero)
//   lookup table   entry_count × 8 bytes, zero-based index:
//                    4 bytes = byte offset of the entry's raw data
//                    4 bytes = the data's length in bytes
//   data region    the raw bytes
//
// (Deliberately uncompacted 8/4 sizing for now, per the spec.)
//
// In memory the table lives in a caller-provided region (managed heaps, no
// malloc). add() deduplicates identical payloads — same bytes, same index —
// which keeps repeated strings cheap and serialization deterministic.
//
// THE DEDUP IS HASHED (2026-11-26): an open-addressed index of entry numbers,
// at least twice the entry cap, beside the lookup table. A linear scan made
// writing or loading a scene O(strings x references); one scene holding a
// whole game's rooms has thousands of both. The index only finds the entry the
// scan would have found (the lowest index with those bytes), so every index a
// scene stores, and every blob it writes, is unchanged. It is never serialized.
#pragma once

#include "bliss.h"

namespace bliss {

inline constexpr u32 DATATABLE_NO_ENTRY = 0xFFFFFFFFu;

// THE PRESENTATION SIDE TABLE (2026-11-28). The scene's table is SIMULATION: its indices live in
// hashed component state, so every peer must intern the same strings in the same order. A name
// that only one peer draws (its UI labels, a font, an animation clip, a socket, a sprite frame
// swapped from a frame hook) must not take the next index there. add_str_side() puts it in a
// SIDE table instead and hands back its index with DATATABLE_SIDE_BIT set. get() and get_str()
// read either, so every reader works unchanged. A name the table already holds comes back as
// that index, untagged: a presentation call naming an authored string changes nothing.
// The bit is 2^23 so that a tagged index is still exact in a float (render records carry string
// indices as floats); the table itself therefore never grows past DATATABLE_SIDE_BIT entries.
inline constexpr u32 DATATABLE_SIDE_BIT = 1u << 23;

// THE TABLE GROWS (2026-11-26, docs/scale.md). A level of 20,000 named items is 20,482
// strings, past the cap a project boots with; a full table refused every name after it. A table
// made growable (set_growable) takes more room when it is full instead of refusing, up to a hard
// limit. What it never does is MOVE a payload: get() and get_str() hand out pointers into the
// data, callers all over the engine keep them, and so the data lives in chunks that are never
// moved or freed (a clear() reuses them). Only the table's own arrays (offsets, lengths, the
// pointers and the dedup index) are reallocated, and nothing outside holds into those. Indices,
// dedup and the serialized blob are exactly what one big table would give: the same index for
// the same payload, the lowest one for a repeat, byte-identical blobs. Capacity is never
// serialized or hashed, so a table that grew writes and hashes what one booted that big would.
class DataTable {
public:
    // dedup index slots: a power of two, at least twice the entry cap (load <= 1/2)
    static constexpr u32 index_slots(u32 cap_entries) {
        u32 s = 16;
        while (s < cap_entries * 2u) s <<= 1;
        return s;
    }
    static constexpr usize storage_bytes(u32 cap_entries, u32 cap_bytes) {
        return sizeof(const u8*) * cap_entries + sizeof(u32) * 2 * cap_entries +
               sizeof(u32) * index_slots(cap_entries) + cap_bytes;
    }

    DataTable() = default;
    DataTable(const DataTable&) = delete;              // it owns what it grew into
    DataTable& operator=(const DataTable&) = delete;
    ~DataTable();
    void init(u8* region, u32 cap_entries, u32 cap_bytes);
    void clear();

    // Grow when full, up to max_entries entries and max_bytes payload bytes (0 = refuse when
    // full, the default: the region given to init() is all there is).
    void set_growable(u32 max_entries, usize max_bytes) {
        max_entries_ = max_entries < DATATABLE_SIDE_BIT ? max_entries : DATATABLE_SIDE_BIT - 1;
        max_bytes_ = max_bytes;
    }
    bool growable() const { return max_entries_ > 0; }

    u32 capacity() const { return cap_entries_; }
    u32 capacity_bytes() const { return u32(cap_bytes_ > 0xFFFFFFFFu ? 0xFFFFFFFFu : cap_bytes_); }
    u32 grown() const { return grows_; }           // times it took more room since init

    u32 count() const { return count_; }
    u32 bytes_used() const { return used_; }
    // adds refused for want of room since the last clear(): a full table answers
    // DATATABLE_NO_ENTRY, which a caller storing it as an index turns into "" or worse
    u32 refused() const { return refused_; }

    // Add a payload; identical bytes return the existing index (dedup).
    // Returns DATATABLE_NO_ENTRY on overflow.
    u32 add(const void* data, u32 len);
    // Convenience: stores the string INCLUDING its NUL so get_str is free.
    u32 add_str(const char* s);

    // Look a payload up without adding it: its index, or DATATABLE_NO_ENTRY.
    u32 find(const void* data, u32 len) const;
    u32 find_str(const char* s) const;

    // The presentation side table (see DATATABLE_SIDE_BIT). Without one, add_str_side is add_str.
    void set_side(DataTable* side) { side_ = side; }
    DataTable* side() const { return side_; }
    // A name only this peer draws: this table's index when it already holds it, else the side
    // table's, tagged. Never grows this table while a side table is set.
    u32 add_str_side(const char* s);
    static bool is_side(u32 index) { return index != DATATABLE_NO_ENTRY && (index & DATATABLE_SIDE_BIT); }

    const u8* get(u32 index, u32* len) const {
        if (is_side(index)) {
            if (side_) return side_->get(index & ~DATATABLE_SIDE_BIT, len);
            if (len) *len = 0;
            return nullptr;
        }
        if (index >= count_) { if (len) *len = 0; return nullptr; }
        if (len) *len = lengths_[index];
        return ptrs_[index];
    }
    const char* get_str(u32 index) const {   // "" for invalid indices
        u32 len = 0;
        const u8* p = get(index, &len);
        return (p && len && p[len - 1] == 0) ? reinterpret_cast<const char*>(p) : "";
    }

    // ---- serialization (the spec layout above) ----
    u32 blob_size() const { return 20 + 8 * count_ + used_; }
    u32 write_blob(u8* out, u32 cap) const;              // 0 on overflow
    bool read_blob(const u8* p, u32 len);                // replaces contents

private:
    // the slot holding entry `i`'s bytes, or the empty slot where they would go
    u32 find_slot(const void* data, u32 len, u32* found) const;
    bool room_for_entry();                 // room for one more entry (grows if it may)
    bool grow_entries();                   // twice the entry arrays and the index, if it may
    u8* room_for_bytes(u32 len);           // where `len` bytes go (a new chunk if it may), or null
    void rebuild_index();

    const u8** ptrs_ = nullptr;   // per entry: its bytes (in a chunk that never moves)
    u32* offsets_ = nullptr;      // per entry: its offset in the serialized data region
    u32* lengths_ = nullptr;
    u32* index_ = nullptr;        // slots_ entry numbers, DATATABLE_NO_ENTRY = empty
    u32 slots_ = 0;
    u32 cap_entries_ = 0;
    usize cap_bytes_ = 0;         // all chunks together
    u32 count_ = 0, used_ = 0;
    u32 refused_ = 0, grows_ = 0;
    u32 max_entries_ = 0;
    usize max_bytes_ = 0;
    DataTable* side_ = nullptr;   // the presentation side table (never serialized with this one)
    bool arrays_owned_ = false;   // the entry arrays were reallocated (freed by the next growth)
    // the payload chunks: [0] is the init() region's; the rest are taken as it grows and kept
    static constexpr u32 MAX_CHUNKS = 40;
    struct Chunk { u8* p; usize size; };
    Chunk chunks_[MAX_CHUNKS] = {};
    u32 nchunks_ = 0;
    u32 cur_ = 0;                 // the chunk being filled
    usize cur_used_ = 0;          // bytes of it in use
};

} // namespace bliss
