#include "heap.h"
#include <cstdlib>
#include <cstdio>

#ifndef BLISS_RELEASE
void bliss_assert_fail(const char* expr, const char* file, int line) {
    std::fprintf(stderr, "[bliss] ASSERT FAILED: %s  (%s:%d)\n", expr, file, line);
    std::abort();
}
#endif

namespace bliss {

// ---- BumpAllocator ----------------------------------------------------------
void BumpAllocator::init(const char* name, u8* base, usize size) {
    name_ = name; base_ = base; size_ = size; offset_ = 0; high_water_ = 0; count_ = 0;
}

void* BumpAllocator::alloc(usize size, usize alignment) {
    BLISS_ASSERT(base_ && size > 0);
    usize start = align_up(offset_, alignment);
    usize end = start + size;
    BLISS_ASSERT(end <= size_ && "heap budget exceeded — the budget is the contract");
    if (end > size_) return nullptr;
    offset_ = end;
    if (offset_ > high_water_) high_water_ = offset_;
    ++count_;
    return base_ + start;
}

void BumpAllocator::reset() { offset_ = 0; count_ = 0; }

HeapStats BumpAllocator::stats() const {
    return { name_, size_, offset_, high_water_, count_ };
}

// ---- FrameHeap --------------------------------------------------------------
void FrameHeap::init(u8* base_a, u8* base_b, usize size_each) {
    buffers_[0].init("frame", base_a, size_each);
    buffers_[1].init("frame", base_b, size_each);
    active_ = 0;
}

void* FrameHeap::alloc(usize size, usize alignment) {
    return buffers_[active_].alloc(size, alignment);
}

void FrameHeap::swap() {
    active_ ^= 1;
    buffers_[active_].reset();   // last frame's data survives one more frame
}

HeapStats FrameHeap::stats() const {
    HeapStats a = buffers_[0].stats(), b = buffers_[1].stats();
    HeapStats s = buffers_[active_].stats();
    s.high_water = a.high_water > b.high_water ? a.high_water : b.high_water;
    return s;
}

// ---- PoolAllocator ----------------------------------------------------------
void PoolAllocator::init(const char* name, u8* base, usize block_size, u32 block_count) {
    BLISS_ASSERT(block_size >= sizeof(u32));
    name_ = name; base_ = base;
    block_size_ = align_up(block_size, 16);
    block_count_ = block_count; live_ = 0; high_water_ = 0;
    // Build the free list in index order so first-alloc order is deterministic.
    free_head_ = 0;
    for (u32 i = 0; i < block_count; ++i) {
        u32 next = (i + 1 < block_count) ? i + 1 : 0xFFFFFFFF;
        *reinterpret_cast<u32*>(base_ + usize(i) * block_size_) = next;
    }
}

void* PoolAllocator::alloc() {
    if (free_head_ == 0xFFFFFFFF) { BLISS_ASSERT(!"pool exhausted"); return nullptr; }
    u8* p = base_ + usize(free_head_) * block_size_;
    free_head_ = *reinterpret_cast<u32*>(p);
    ++live_;
    if (live_ > high_water_) high_water_ = live_;
    return p;
}

void PoolAllocator::free(void* p) {
    BLISS_ASSERT(p >= base_ && p < base_ + usize(block_count_) * block_size_);
    u32 index = u32((static_cast<u8*>(p) - base_) / block_size_);
    *reinterpret_cast<u32*>(p) = free_head_;
    free_head_ = index;
    --live_;
}

HeapStats PoolAllocator::stats() const {
    return { name_, usize(block_count_) * block_size_,
             usize(live_) * block_size_, usize(high_water_) * block_size_, live_ };
}

// ---- FreeListAllocator ------------------------------------------------------
// Layout: every block (free or live) starts with a header. Free blocks are
// additionally linked into an address-ordered free list to enable coalescing.
struct FreeListAllocator::BlockHeader {
    usize size;              // payload size, header excluded
    u32 magic;               // live/free tag for double-free detection
    BlockHeader* next_free;  // valid only when free
};

namespace {
constexpr u32 MAGIC_LIVE = 0xB1155EAF;
constexpr u32 MAGIC_FREE = 0xF4EEF4EE;
constexpr usize HDR = sizeof(FreeListAllocator::BlockHeader);
}


void FreeListAllocator::init(const char* name, u8* base, usize size) {
    name_ = name; base_ = base; size_ = size; used_ = 0; high_water_ = 0; count_ = 0;
    free_head_ = reinterpret_cast<BlockHeader*>(base);
    free_head_->size = size - HDR;
    free_head_->magic = MAGIC_FREE;
    free_head_->next_free = nullptr;
}

void* FreeListAllocator::alloc(usize size, usize alignment) {
    BLISS_ASSERT(alignment <= 16 && "FreeListAllocator serves <=16-byte alignment");
    size = align_up(size < 16 ? 16 : size, 16);
    BlockHeader** link = &free_head_;
    for (BlockHeader* b = free_head_; b; link = &b->next_free, b = b->next_free) {
        if (b->size < size) continue;
        // Split if the remainder can hold a header plus a minimal payload.
        if (b->size >= size + HDR + 16) {
            u8* split_at = reinterpret_cast<u8*>(b) + HDR + size;
            BlockHeader* rest = reinterpret_cast<BlockHeader*>(split_at);
            rest->size = b->size - size - HDR;
            rest->magic = MAGIC_FREE;
            rest->next_free = b->next_free;
            b->size = size;
            *link = rest;
        } else {
            *link = b->next_free;
        }
        b->magic = MAGIC_LIVE;
        used_ += b->size + HDR;
        if (used_ > high_water_) high_water_ = used_;
        ++count_;
        return reinterpret_cast<u8*>(b) + HDR;
    }
    BLISS_ASSERT(!"heap budget exceeded — the budget is the contract");
    return nullptr;
}

void FreeListAllocator::free(void* p) {
    if (!p) return;
    BlockHeader* b = reinterpret_cast<BlockHeader*>(static_cast<u8*>(p) - HDR);
    BLISS_ASSERT(b->magic == MAGIC_LIVE && "bad free (double free or wild pointer)");
    b->magic = MAGIC_FREE;
    used_ -= b->size + HDR;
    --count_;
    // Insert address-ordered, then coalesce with neighbours.
    BlockHeader** link = &free_head_;
    while (*link && *link < b) link = &(*link)->next_free;
    b->next_free = *link;
    *link = b;
    // Coalesce forward.
    u8* b_end = reinterpret_cast<u8*>(b) + HDR + b->size;
    if (b->next_free && b_end == reinterpret_cast<u8*>(b->next_free)) {
        b->size += HDR + b->next_free->size;
        b->next_free = b->next_free->next_free;
    }
    // Coalesce backward.
    if (link != &free_head_) {
        BlockHeader* prev = reinterpret_cast<BlockHeader*>(
            reinterpret_cast<u8*>(link) - offsetof(BlockHeader, next_free));
        u8* prev_end = reinterpret_cast<u8*>(prev) + HDR + prev->size;
        if (prev_end == reinterpret_cast<u8*>(b)) {
            prev->size += HDR + b->size;
            prev->next_free = b->next_free;
        }
    }
}

HeapStats FreeListAllocator::stats() const {
    return { name_, size_, used_, high_water_, count_ };
}

// ---- HandleTable ------------------------------------------------------------
usize HandleTable::storage_bytes() { return sizeof(Slot) * (CAPACITY + 1); }

void HandleTable::init(u8* storage) {
    slots_ = reinterpret_cast<Slot*>(storage);
    for (u32 i = 0; i <= CAPACITY; ++i)
        slots_[i] = { nullptr, 1, u16(i + 1 <= CAPACITY ? i + 1 : 0) };
    free_head_ = 1;                       // slot 0 reserved as the null handle
}

Handle HandleTable::acquire(void* ptr) {
    BLISS_ASSERT(free_head_ != 0 && "handle table exhausted");
    u32 i = free_head_;
    free_head_ = slots_[i].next_free;
    slots_[i].ptr = ptr;
    return Handle::make(u16(i), slots_[i].gen);
}

void HandleTable::release(Handle h) {
    u32 i = h.index();
    BLISS_ASSERT(i != 0 && i <= CAPACITY && slots_[i].gen == h.gen());
    slots_[i].ptr = nullptr;
    slots_[i].gen = u16(slots_[i].gen + 1);
    if (slots_[i].gen == 0) slots_[i].gen = 1;   // gen 0 never valid
    slots_[i].next_free = u16(free_head_);
    free_head_ = i;
}

void* HandleTable::resolve(Handle h) const {
    u32 i = h.index();
    if (i == 0 || i > CAPACITY || slots_[i].gen != h.gen()) return nullptr;
    return slots_[i].ptr;
}

void HandleTable::relocate(Handle h, void* new_ptr) {
    u32 i = h.index();
    BLISS_ASSERT(i != 0 && i <= CAPACITY && slots_[i].gen == h.gen());
    slots_[i].ptr = new_ptr;
}

// ---- Heaps ------------------------------------------------------------------
bool Heaps::init(const HeapConfig& c) {
    arena_size_ = c.total();
    // The ONLY malloc in the engine. In WASM builds, linear-memory growth is
    // hard-capped at 2 GB by -sMAXIMUM_MEMORY (see CMakeLists), so this reserve
    // can never exceed the cap.
    arena_ = static_cast<u8*>(std::calloc(1, arena_size_));
    if (!arena_) return false;

    u8* p = arena_;
    persistent_.init("persistent", p, c.persistent_size); p += c.persistent_size;
    sim_.init("sim", p, c.sim_size);                      p += c.sim_size;
    asset_.init("asset", p, c.asset_size);                p += c.asset_size;
    u8* frame_a = p; p += c.frame_size;
    u8* frame_b = p; p += c.frame_size;
    frame_.init(frame_a, frame_b, c.frame_size);
    debug_.init("debug", p, c.debug_size);

    handles_.init(static_cast<u8*>(persistent_.alloc(HandleTable::storage_bytes())));
    return true;
}

void Heaps::shutdown() {
    std::free(arena_);
    arena_ = nullptr; arena_size_ = 0;
}

void Heaps::get_stats(HeapStats out[HEAP_COUNT]) const {
    out[0] = persistent_.stats();
    out[1] = sim_.stats();
    out[2] = asset_.stats();
    out[3] = frame_.stats();
    out[4] = debug_.stats();
}

} // namespace bliss
