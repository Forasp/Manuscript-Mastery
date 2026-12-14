// Bliss Engine — SERIALIZATION: the data a game keeps across sessions.
//
// A component's state is ordinary C++ variables. The ones that must outlive the session — what
// a player or a game system changes and nothing else can rebuild — carry a MARKER:
//
//   struct ShipState {
//       i32 max_speed = 14000;              // build data: the scene says it, every session
//       SERIALIZED i32 hull = 100000;       // changes in play: kept
//       SERIALIZED_REF i32 pilot = -1;      // an object id: kept as that object's stable id
//       SERIALIZED_STR i32 decal = 0;       // a string-table index: kept as the string
//       SERIALIZED SERIALIZED_WAS(fuel) i32 charge = 0;   // renamed: older data said "fuel"
//       i32 thrust = 0;                     // this tick's intent: not kept
//   };
//
// The markers compile to nothing; the variables are plain variables. tools/gen_serial_tables.py
// reads them at build time and generates each type's DESCRIPTION — every member in order, with
// the marked ones flagged — and the build regenerates it whenever a struct changes (a table that
// no longer covers its struct fails to compile, see BLISS_SERIAL_COVERS).
//
// What the engine does with the descriptions is SERIALIZE and DESERIALIZE a world
// (game/world_api.h, world_serialize): the changes a session made to the world its scenes built —
// marked fields that differ, objects spawned, moved or removed — written by name, so a later
// build reads them:
//   - a marked field the data has and the build has: copied (an array that grew keeps the saved
//     part; one that shrank keeps what fits);
//   - a field the build has and the data does not (new, or newly marked): whatever the rebuilt
//     world holds — the build's own value, the safe default;
//   - a field the data has and the build does not (removed or unmarked): dropped;
//   - renamed: SERIALIZED_WAS(old, older) lists the names it had.
// A type's VERSION (the generator's config) says when a field's MEANING changed; `migrate` then
// runs after the whole world is back, with the old data in hand.
//
// Nothing unmarked is written. A save is not a copy of the world: the world is rebuilt from the
// build and the save is laid over it. (The engine's whole-world SNAPSHOT, bliss_snapshot_write,
// is a different thing — an exact copy of one running process, for debugging and tests.)
#pragma once

#include "../core/bliss.h"
#include <cstddef>

// ---- the markers: read by tools/gen_serial_tables.py, nothing to the compiler ----
#define SERIALIZED
#define SERIALIZED_REF
#define SERIALIZED_STR
#define SERIALIZED_WAS(...)

namespace bliss {

enum : u8 {
    SER_KEEP = 1,     // marked: serialized
    SER_REF = 2,      // an i32 object id (or an array of them): written as the object's stable id
    SER_STR = 4,      // an i32 string-table index (or an array): written as the string
};

struct SerialField {
    const char* name;
    u32 offset;
    u32 size;
    u32 align;
    u8 flags;                       // SER_*; 0 = an unmarked member (the description covers every byte)
    const char* was;                // earlier names, comma-separated, or nullptr
};

#define BLISS_SERIAL_ROW(T, f, flags, was) \
    ::bliss::SerialField{ #f, ::bliss::u32(offsetof(T, f)), ::bliss::u32(sizeof(((T*)nullptr)->f)), \
                          ::bliss::u32(alignof(decltype(T::f))), ::bliss::u8(flags), was }

// Every byte of the struct is a described member or the padding the next member's alignment
// (or the struct's) requires. Members in declaration order.
#define BLISS_SERIAL_COVERS(T, FIELDS) ::bliss::serial_fields_cover(FIELDS, ::bliss::u32(sizeof(T)), ::bliss::u32(alignof(T)))
template <u32 N>
constexpr bool serial_fields_cover(const SerialField (&f)[N], u32 struct_size, u32 struct_align = 8) {
    u32 end = 0;
    for (u32 i = 0; i < N; ++i) {
        const u32 a = f[i].align ? f[i].align : 1;
        const u32 aligned = (end + a - 1) / a * a;
        if (f[i].offset != aligned) return false;           // a gap: a member nobody described
        end = f[i].offset + f[i].size;
    }
    u32 sa = 1;
    for (u32 i = 0; i < N; ++i) if (f[i].align > sa) sa = f[i].align;
    if (sa > struct_align) sa = struct_align;
    return (end + sa - 1) / sa * sa == struct_size;
}

// A marked field's size in the PACKED form: plain bytes as they are, an object id as a u64
// stable id, a string as a u32 index into the data's string list.
inline u32 serial_packed_size(const SerialField& f) {
    return (f.flags & SER_REF) ? f.size / 4 * 8 : f.size;
}

// A marked field as the data described it (name, packed size, kind) and where its bytes sit in
// one instance's packed record.
struct SavedField { char name[48]; u32 size; u8 flags; u32 at; };

// One instance's data as written, for migrate.
struct SavedState {
    u32 version = 0;
    const u8* bytes = nullptr;      // the packed record
    u32 size = 0;
    const SavedField* fields = nullptr;
    u32 field_count = 0;
    // the packed bytes of field `name` (nullptr when the data did not have it)
    const u8* field(const char* name, u32* size_out = nullptr) const;
    // a plain i32 field's value, or `fallback`
    i32 i32_or(const char* name, i32 fallback) const;
};

struct SerialDescription {
    const SerialField* fields = nullptr;     // every member, in order
    u32 field_count = 0;
    u32 version = 1;
    void (*migrate)(i32 e, void* state, const SavedState& old) = nullptr;
    // derived once: the marked members and their packed size
    u32 kept_count() const { u32 n = 0; for (u32 i = 0; i < field_count; ++i) if (fields[i].flags & SER_KEEP) ++n; return n; }
    u32 packed_size() const { u32 n = 0; for (u32 i = 0; i < field_count; ++i) if (fields[i].flags & SER_KEEP) n += serial_packed_size(fields[i]); return n; }
};

// What packing and unpacking need from the world: object ids <-> stable ids, string-table
// indices <-> the data's string list.
struct SerialLinks {
    u64 (*uid_of)(i32 entity, void* ctx) = nullptr;           // 0 = none
    i32 (*entity_of)(u64 uid, void* ctx) = nullptr;           // -1 = none
    u32 (*str_out)(i32 table_idx, void* ctx) = nullptr;       // the string's index in the data's list
    i32 (*str_in)(u32 list_idx, void* ctx) = nullptr;         // its string-table index now
    void* ctx = nullptr;
};

// The marked fields of `state` into `out` (desc.packed_size() bytes).
void serial_pack(u8* out, const u8* state, const SerialDescription& desc, const SerialLinks& links);
// A packed record onto `dst`, field by field BY NAME (and SERIALIZED_WAS names) under the rules
// at the top of this file. Fields the record lacks keep what `dst` holds.
void serial_unpack(u8* dst, const SerialDescription& desc, const u8* rec, u32 rec_size,
                   const SavedField* saved, u32 nsaved, const SerialLinks& links);
// FNV-1a over the marked fields' bytes as they sit in `state` (has this instance changed?)
u64 serial_hash(const u8* state, const SerialDescription& desc);

} // namespace bliss
