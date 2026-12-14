// A small JSON reader for the game's data files (books, items, curses, rooms, puzzles).
//
// Integers only, on purpose: every number the data carries is read as an integer or as a
// MILLI value (12.5 -> 12500), never as a float, so loading data can never be a source of
// cross-platform drift. Values live in a caller-owned arena; nothing allocates.
#pragma once

#include <cstdint>

namespace mm {

enum JType : uint8_t { J_NULL = 0, J_BOOL, J_NUM, J_STR, J_ARR, J_OBJ };

struct JVal {
    JType type = J_NULL;
    bool b = false;
    int64_t milli = 0;        // numbers: value * 1000, truncated toward zero
    const char* s = nullptr;  // strings: NUL-terminated, in the arena; object keys too
    int32_t first = -1;       // arrays/objects: first child index
    int32_t next = -1;        // the next sibling
    int32_t count = 0;        // arrays/objects: number of children
    const char* key = nullptr;  // an object member's key
};

struct JDoc {
    JVal* vals = nullptr;
    int32_t cap = 0, count = 0;
    char* strs = nullptr;
    int32_t str_cap = 0, str_used = 0;
    char error[128] = {};
    int32_t root = -1;

    // ---- reading ----
    const JVal* at(int32_t i) const { return (i >= 0 && i < count) ? &vals[i] : nullptr; }
    const JVal* get(const JVal* obj, const char* key) const;          // member or nullptr
    const JVal* child(const JVal* arr, int32_t i) const;              // element or nullptr
    const JVal* next(const JVal* v) const { return v ? at(v->next) : nullptr; }
    const JVal* first(const JVal* v) const { return v ? at(v->first) : nullptr; }
    const char* str(const JVal* obj, const char* key, const char* fallback = "") const;
    int64_t num(const JVal* obj, const char* key, int64_t fallback = 0) const;        // integer part
    int64_t milli(const JVal* obj, const char* key, int64_t fallback = 0) const;
    bool flag(const JVal* obj, const char* key, bool fallback = false) const;
};

// Parse `text[0..len)` into `doc` (its arenas must be set). False on a syntax error or a full
// arena; doc.error says which and where.
bool json_parse(JDoc& doc, const char* text, int32_t len);

// WHAT A DOCUMENT NEEDS, by one quick scan (2026-11-28: a room file of 18k volumes is megabytes,
// and fixed arenas sized for the first data files overflowed at ~650 KB). Upper bounds that hold
// for any text json_parse accepts: `vals` values (the root, plus at most one per ',' and one per
// '{' or '['), `str_bytes` bytes of strings and keys (a string never decodes longer than its
// source, and its closing quote pays for its NUL). A caller sizes the arenas from these.
void json_measure(const char* text, int32_t len, int32_t* vals, int32_t* str_bytes);

inline int64_t jint(const JVal* v, int64_t fallback = 0) {
    return (v && v->type == J_NUM) ? v->milli / 1000 : fallback;
}

} // namespace mm
