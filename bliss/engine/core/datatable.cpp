#include "datatable.h"

#include <cstdlib>
#include <cstring>

namespace bliss {

void DataTable::init(u8* region, u32 cap_entries, u32 cap_bytes) {
    // a table re-initialised gives back what it grew into before
    if (arrays_owned_) { std::free(ptrs_); arrays_owned_ = false; }
    for (u32 c = 1; c < nchunks_; ++c) std::free(chunks_[c].p);
    ptrs_ = reinterpret_cast<const u8**>(region);
    offsets_ = reinterpret_cast<u32*>(region + sizeof(const u8*) * cap_entries);
    lengths_ = offsets_ + cap_entries;
    index_ = lengths_ + cap_entries;
    slots_ = index_slots(cap_entries);
    cap_entries_ = cap_entries;
    chunks_[0] = { reinterpret_cast<u8*>(index_ + slots_), cap_bytes };
    nchunks_ = 1;
    cap_bytes_ = cap_bytes;
    grows_ = 0;
    clear();
}

DataTable::~DataTable() {
    if (arrays_owned_) std::free(ptrs_);
    for (u32 c = 1; c < nchunks_; ++c) std::free(chunks_[c].p);
}

void DataTable::clear() {
    count_ = 0; used_ = 0; refused_ = 0;
    cur_ = 0; cur_used_ = 0;              // the chunks are kept, and refilled from the first
    if (index_) std::memset(index_, 0xFF, sizeof(u32) * slots_);
}

// FNV-1a over the payload; the index is never serialized, so the function is free
u32 DataTable::find_slot(const void* data, u32 len, u32* found) const {
    const u8* p = static_cast<const u8*>(data);
    u32 h = 0x811C9DC5u;
    for (u32 b = 0; b < len; ++b) { h ^= p[b]; h *= 0x01000193u; }
    const u32 mask = slots_ - 1;
    for (u32 s = h & mask;; s = (s + 1) & mask) {
        const u32 i = index_[s];
        if (i == DATATABLE_NO_ENTRY) { *found = DATATABLE_NO_ENTRY; return s; }
        if (lengths_[i] == len && std::memcmp(ptrs_[i], data, len) == 0) { *found = i; return s; }
    }
}

// every entry back into a fresh index, lowest first: a repeated payload keeps its first entry
void DataTable::rebuild_index() {
    std::memset(index_, 0xFF, sizeof(u32) * slots_);
    for (u32 i = 0; i < count_; ++i) {
        u32 found = DATATABLE_NO_ENTRY;
        const u32 slot = find_slot(ptrs_[i], lengths_[i], &found);
        if (found == DATATABLE_NO_ENTRY) index_[slot] = i;
    }
}

bool DataTable::room_for_entry() { return count_ < cap_entries_ || grow_entries(); }

// twice the entries (up to the limit): the arrays and the index reallocated, the payloads untouched
bool DataTable::grow_entries() {
    if (!growable() || cap_entries_ >= max_entries_) return false;
    u32 cap = cap_entries_ * 2;
    if (cap > max_entries_) cap = max_entries_;
    const u32 slots = index_slots(cap);
    const usize bytes = sizeof(const u8*) * cap + sizeof(u32) * (2 * usize(cap) + slots);
    u8* m = static_cast<u8*>(std::malloc(bytes));
    if (!m) return false;
    const u8** ptrs = reinterpret_cast<const u8**>(m);
    u32* offsets = reinterpret_cast<u32*>(m + sizeof(const u8*) * cap);
    u32* lengths = offsets + cap;
    u32* index = lengths + cap;
    std::memcpy(ptrs, ptrs_, sizeof(const u8*) * count_);
    std::memcpy(offsets, offsets_, sizeof(u32) * count_);
    std::memcpy(lengths, lengths_, sizeof(u32) * count_);
    if (arrays_owned_) std::free(ptrs_);
    ptrs_ = ptrs; offsets_ = offsets; lengths_ = lengths; index_ = index;
    slots_ = slots; cap_entries_ = cap;
    arrays_owned_ = true;
    ++grows_;
    rebuild_index();
    return true;
}

u8* DataTable::room_for_bytes(u32 len) {
    // the chunk being filled, then any kept from before a clear(), then a new one
    while (true) {
        Chunk& c = chunks_[cur_];
        if (c.size - cur_used_ >= len) return c.p + cur_used_;
        if (cur_ + 1 >= nchunks_) break;
        ++cur_; cur_used_ = 0;                // the tail left behind is never handed out
    }
    if (!growable() || nchunks_ >= MAX_CHUNKS || cap_bytes_ >= max_bytes_) return nullptr;
    usize size = chunks_[nchunks_ - 1].size * 2;
    if (size < len) size = len;
    if (cap_bytes_ + size > max_bytes_) size = max_bytes_ - cap_bytes_;
    if (size < len) return nullptr;
    u8* p = static_cast<u8*>(std::malloc(size));
    if (!p) return nullptr;
    chunks_[nchunks_++] = { p, size };
    cap_bytes_ += size;
    ++grows_;
    cur_ = nchunks_ - 1; cur_used_ = 0;
    return p;
}

u32 DataTable::add(const void* data, u32 len) {
    // dedup: identical payload → same index (deterministic, keeps repeated
    // strings from bloating scenes)
    u32 found = DATATABLE_NO_ENTRY;
    u32 slot = find_slot(data, len, &found);
    if (found != DATATABLE_NO_ENTRY) return found;
    if (u64(used_) + len > 0xFFFFFFFFull) { ++refused_; return DATATABLE_NO_ENTRY; }
    const u32 had = cap_entries_;
    u8* at = (count_ < cap_entries_ || room_for_entry()) ? room_for_bytes(len) : nullptr;
    if (!at) { ++refused_; return DATATABLE_NO_ENTRY; }
    if (cap_entries_ != had) slot = find_slot(data, len, &found);   // the index was rebuilt bigger
    std::memcpy(at, data, len);
    cur_used_ += len;
    ptrs_[count_] = at;
    offsets_[count_] = used_;
    lengths_[count_] = len;
    used_ += len;
    index_[slot] = count_;
    return count_++;
}

u32 DataTable::add_str(const char* s) {
    if (!s) s = "";
    return add(s, u32(std::strlen(s)) + 1);
}

u32 DataTable::find(const void* data, u32 len) const {
    if (!index_ || !slots_) return DATATABLE_NO_ENTRY;
    u32 found = DATATABLE_NO_ENTRY;
    find_slot(data, len, &found);
    return found;
}

u32 DataTable::find_str(const char* s) const {
    if (!s) s = "";
    return find(s, u32(std::strlen(s)) + 1);
}

u32 DataTable::add_str_side(const char* s) {
    if (!s) s = "";
    if (!side_) return add_str(s);
    const u32 here = find_str(s);
    if (here != DATATABLE_NO_ENTRY) return here;
    const u32 k = side_->add_str(s);
    if (k == DATATABLE_NO_ENTRY || k >= DATATABLE_SIDE_BIT) return DATATABLE_NO_ENTRY;
    return k | DATATABLE_SIDE_BIT;
}

static void w32le(u8* p, u32 v) {
    p[0] = u8(v); p[1] = u8(v >> 8); p[2] = u8(v >> 16); p[3] = u8(v >> 24);
}
static u32 r32le(const u8* p) {
    return u32(p[0]) | (u32(p[1]) << 8) | (u32(p[2]) << 16) | (u32(p[3]) << 24);
}

u32 DataTable::write_blob(u8* out, u32 cap) const {
    const u32 total = blob_size();
    if (cap < total || count_ > 0xFFFFFF) return 0;
    const u32 lut_off = 20;
    const u32 data_off = lut_off + 8 * count_;
    out[0] = 1;                                          // version
    out[1] = u8(count_); out[2] = u8(count_ >> 8); out[3] = u8(count_ >> 16);
    w32le(out + 4, lut_off);
    w32le(out + 8, data_off);
    std::memset(out + 12, 0, 8);                         // reserved
    for (u32 i = 0; i < count_; ++i) {
        // offsets in the file are absolute from the start of the blob
        w32le(out + lut_off + i * 8, data_off + offsets_[i]);
        w32le(out + lut_off + i * 8 + 4, lengths_[i]);
        std::memcpy(out + data_off + offsets_[i], ptrs_[i], lengths_[i]);   // the data region, in order
    }
    return total;
}

bool DataTable::read_blob(const u8* p, u32 len) {
    clear();
    if (len < 20 || p[0] != 1) return false;
    const u32 n = u32(p[1]) | (u32(p[2]) << 8) | (u32(p[3]) << 16);
    const u32 lut_off = r32le(p + 4);
    if (u64(lut_off) + u64(n) * 8 > len) return false;
    while (n > cap_entries_) if (!grow_entries()) return false;
    for (u32 i = 0; i < n; ++i) {
        const u32 off = r32le(p + lut_off + i * 8);
        const u32 l = r32le(p + lut_off + i * 8 + 4);
        if (u64(off) + l > len) { clear(); return false; }
        u8* at = room_for_bytes(l);
        if (!at) { clear(); return false; }
        std::memcpy(at, p + off, l);
        cur_used_ += l;
        ptrs_[i] = at;
        offsets_[i] = used_;
        lengths_[i] = l;
        used_ += l;
        count_ = i + 1;                                  // find_slot reads entries below count
        // index it; a repeated payload keeps the FIRST entry (what a scan finds)
        u32 found = DATATABLE_NO_ENTRY;
        const u32 slot = find_slot(at, l, &found);
        if (found == DATATABLE_NO_ENTRY) index_[slot] = i;
    }
    count_ = n;
    return true;
}

} // namespace bliss
