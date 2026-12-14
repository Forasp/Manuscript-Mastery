// Bliss Engine — managed heaps.
//
// All engine allocations go through one of five named heaps carved from a
// single arena whose total size is hard-capped (2 GB in release WASM builds).
// Raw malloc in engine code is banned outside this file.
//
//   Persistent — linear bump, never freed (singletons, registries, tables)
//   Sim        — pool allocators, deterministic order (entities/components)
//   Asset      — free-list w/ coalescing + handle table (mesh/texture/scene data)
//   Frame      — double-buffered bump, wholesale reset every frame
//   Debug      — general free-list, size 0 in release
//
// Every heap tracks current use and high-water mark; exceeding a budget is a
// loud assert in dev builds. The budget is the contract.
#pragma once

#include "bliss.h"

namespace bliss {

// ---- Configuration ----------------------------------------------------------
struct HeapConfig {
    usize persistent_size;
    usize sim_size;
    usize asset_size;
    usize frame_size;      // per buffer; two are reserved
    usize debug_size;

    // Full release budgets from the architecture doc (§3.2): 1984 MB total.
    static HeapConfig release_default() {
        return { 64 * MB, 512 * MB, 1024 * MB, 128 * MB / 2, 256 * MB };
    }
    // Small config for Phase 0 boot pages and unit tests.
    static HeapConfig dev_small() {
        // sim 16 -> 20 MB (2026-10-02): each scene-graph slot keeps the local transform its world
        // was composed from (64 bytes x the pool), so an unmoved object is not recomposed.
        // sim 20 -> 32 MB (2026-11-25): the ADVANCED physics model's solver buffers (6.4 MB at the
        // editor's caps: 4096 bodies and colliders) come from the sim heap on the first advanced
        // tick, and the editor, the dev game page and a built page with no project "heaps" all
        // boot on this — at 20 MB the editor's pools left 5.5 MB and Play aborted. 32 leaves a
        // game's own component pools ~11 MB beside them.
        return { 4 * MB, 32 * MB, 32 * MB, 2 * MB, 8 * MB };
    }
    usize total() const {
        return persistent_size + sim_size + asset_size + 2 * frame_size + debug_size;
    }
};

// ---- Stats ------------------------------------------------------------------
struct HeapStats {
    const char* name;
    usize capacity;
    usize used;
    usize high_water;
    u32   alloc_count;   // live allocations (bump heaps: total made)
};

// ---- Allocators -------------------------------------------------------------

// Linear bump allocator. Persistent heap; also the base of FrameHeap.
class BumpAllocator {
public:
    void init(const char* name, u8* base, usize size);
    void* alloc(usize size, usize alignment = 16);
    void  reset();                       // frame heap only; persistent never calls
    HeapStats stats() const;
    // Bytes still free: a caller with several allocations to make can ask whether they FIT
    // before making any, rather than meet the budget assert halfway through.
    usize remaining() const { return size_ > offset_ ? size_ - offset_ : 0; }
private:
    const char* name_ = "?";
    u8* base_ = nullptr;
    usize size_ = 0, offset_ = 0, high_water_ = 0;
    u32 count_ = 0;
};

// Double-buffered frame allocator: alloc from the active buffer; swap() flips
// buffers and resets the new active one. Data allocated last frame stays valid
// for exactly one more frame (handy for interpolation and deferred events).
class FrameHeap {
public:
    void init(u8* base_a, u8* base_b, usize size_each);
    void* alloc(usize size, usize alignment = 16);
    void  swap();
    HeapStats stats() const;
private:
    BumpAllocator buffers_[2];
    u32 active_ = 0;
};

// Fixed-block pool. Sim heap building block: O(1) alloc/free, deterministic
// storage order, zero fragmentation. One pool per component type (Phase 2).
class PoolAllocator {
public:
    // Carves its storage from a parent bump region.
    void init(const char* name, u8* base, usize block_size, u32 block_count);
    void* alloc();
    void  free(void* p);
    u32   capacity() const { return block_count_; }
    u32   live()     const { return live_; }
    HeapStats stats() const;
private:
    const char* name_ = "?";
    u8* base_ = nullptr;
    usize block_size_ = 0;
    u32 block_count_ = 0, live_ = 0, high_water_ = 0;
    u32 free_head_ = 0xFFFFFFFF;         // index-linked free list
};

// First-fit free list with coalescing. Asset + Debug heaps.
// NOTE: deliberately simple; slot reserved to swap in TLSF if fragmentation
// or alloc cost ever shows up in the overlay. Interface will not change.
class FreeListAllocator {
public:
    void init(const char* name, u8* base, usize size);
    void* alloc(usize size, usize alignment = 16);
    void  free(void* p);
    HeapStats stats() const;

    struct BlockHeader;                  // defined in heap.cpp (impl detail)
private:
    const char* name_ = "?";
    u8* base_ = nullptr;
    usize size_ = 0, used_ = 0, high_water_ = 0;
    u32 count_ = 0;
    BlockHeader* free_head_ = nullptr;
};

// ---- Handle table (Asset heap companion) ------------------------------------
// Maps 32-bit generational handles to raw pointers so asset memory can be
// moved/evicted without breaking references. Stale handles resolve to null.
class HandleTable {
public:
    static constexpr u32 CAPACITY = 65535;   // index 0 reserved as null
    void init(u8* storage);                  // needs storage_bytes() from parent
    static usize storage_bytes();
    Handle acquire(void* ptr);
    void   release(Handle h);
    void*  resolve(Handle h) const;          // null if stale/invalid
    void   relocate(Handle h, void* new_ptr);
private:
    struct Slot { void* ptr; u16 gen; u16 next_free; };
    Slot* slots_ = nullptr;
    u32 free_head_ = 0;
};

// ---- The engine's heap set --------------------------------------------------
class Heaps {
public:
    // Reserves one arena of config.total() bytes (the only malloc in the engine)
    // and carves all heaps from it. Returns false if the reserve fails.
    bool init(const HeapConfig& config);
    void shutdown();

    BumpAllocator&     persistent() { return persistent_; }
    BumpAllocator&     sim()        { return sim_; }        // pools carve from this
    FreeListAllocator& asset()      { return asset_; }
    FrameHeap&         frame()      { return frame_; }
    FreeListAllocator& debug()      { return debug_; }
    HandleTable&       handles()    { return handles_; }

    void end_frame() { frame_.swap(); }

    static constexpr int HEAP_COUNT = 5;
    void get_stats(HeapStats out[HEAP_COUNT]) const;
    usize arena_total() const { return arena_size_; }

private:
    u8* arena_ = nullptr;
    usize arena_size_ = 0;
    BumpAllocator persistent_, sim_;
    FreeListAllocator asset_, debug_;
    FrameHeap frame_;
    HandleTable handles_;
};

} // namespace bliss
