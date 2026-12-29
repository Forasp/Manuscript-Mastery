// Bliss Engine — the scene graph: one pool of plain objects.
//
// THE MODEL (the standard one):
//   * A scene IS its root. The root is implicit — it is never listed,
//     selected, serialized, or edited. Top-level objects are its children.
//   * Every object is the same thing: a parent, an ordered child list, a
//     Transform (local + composed world), an active flag, and a name.
//     There are NO object "kinds" — behavior comes entirely from attached
//     components (engine/scene/components.h).
//   * Hierarchy is free-form: any object may parent any other (no cycles),
//     reparenting is allowed, and objects are created/destroyed at runtime
//     from a free list with generation-stamped slots so stale references
//     can be detected.
//   * Active is hierarchical, Unity-style: an object is effectively active
//     only if it and every ancestor are active. update_world() composes
//     world transforms AND effective-active in one deterministic pass
//     (depth-first, children in insertion order).
//
// Determinism: creation/destruction happen only in tick/load order, the
// free list is LIFO, and traversal order is a pure function of the scene —
// so iteration is bit-identical across peers.
//
// THE PRESENTATION BAND: user interface objects are ordinary objects in
// this same pool and hierarchy — but they are PER-USER (never hashed, never
// replicated), so one peer opening a HUD panel must not shift the ids a
// later sim spawn will take on another peer. UI objects therefore allocate
// from a reserved band at the TOP of the pool, with its own watermark and
// free list. Sim ids are a pure function of the simulation; UI churn is
// invisible to them.
#pragma once

#include "../core/bliss.h"
#include "../fpmath/fp.h"
#include "../fpmath/quat.h"

namespace bliss {

struct Transform {
    Vec3fp pos = {};
    Quatfp rot = Quatfp::identity();
    fp scale = fp_one;
};

inline bool q_is_identity(const Quatfp& q) {
    return q.x.raw == 0 && q.y.raw == 0 && q.z.raw == 0 && q.w.raw == fp::ONE_RAW;
}

// world = parent_world ∘ local  (uniform scale, no shear — by design)
//
// THE IDENTITY CASES SKIP THEIR ARITHMETIC, BIT FOR BIT (2026-10-02). Most objects in a big scene
// sit unturned at scale one under an unturned parent (a prop in a room, a room in a building), and
// every fixed-point multiply here is a 128-bit product (a library call in WebAssembly). Each
// shortcut returns exactly what the full expression would: x * 1 is (x << 32) >> 32 = x, a
// product with a zero term adds zero, and rotating by the identity adds two zero cross products.
// Only the exact identity (0, 0, 0, +1) qualifies; (0, 0, 0, -1) would flip signs in q_mul.
inline Transform t_compose(const Transform& p, const Transform& l) {
    Transform w;
    const bool pid = q_is_identity(p.rot);
    const bool pone = p.scale.raw == fp::ONE_RAW;
    w.rot = pid ? l.rot : q_is_identity(l.rot) ? p.rot : q_mul(p.rot, l.rot);
    w.scale = pone ? l.scale : l.scale.raw == fp::ONE_RAW ? p.scale : p.scale * l.scale;
    const Vec3fp lp = pone ? l.pos : l.pos * p.scale;
    w.pos = p.pos + (pid ? lp : q_rotate(p.rot, lp));
    return w;
}

inline bool t_same(const Transform& a, const Transform& b) {
    return a.pos.x.raw == b.pos.x.raw && a.pos.y.raw == b.pos.y.raw && a.pos.z.raw == b.pos.z.raw &&
           a.rot.x.raw == b.rot.x.raw && a.rot.y.raw == b.rot.y.raw && a.rot.z.raw == b.rot.z.raw &&
           a.rot.w.raw == b.rot.w.raw && a.scale.raw == b.scale.raw;
}

inline constexpr i32 ENTITY_NONE = -1;

class EntityPool {
public:
    static constexpr i32 ROOT = 0;      // the scene itself; not an object

    struct Slot {
        u16 generation = 0;
        u8 alive = 0;
        u8 active = 1;                  // own flag; effective = world_active
        u8 world_active = 1;            // composed by update_world()
        u8 seen_active = 1;             // \ what `world` was last composed from (update_world):
        u8 composed = 0;                // /  0 = never (a fresh or restored slot)
        // THE WRITE BARRIER (update_world ▸ SEALED SUBTREES): written since the last compose; a
        // sealed subtree's root (set_sealed); and that root's "something under me was written"
        u8 marked = 0, sealed = 0, pending = 0;
        u32 wstamp = 0;                 // the compose that last changed `world` (world_stamp)
        i32 parent = ENTITY_NONE;
        i32 first_child = ENTITY_NONE, last_child = ENTITY_NONE;
        i32 prev_sibling = ENTITY_NONE, next_sibling = ENTITY_NONE;
        i32 next_free = ENTITY_NONE;
        u32 name_idx = 0;
        i32 seen_parent = ENTITY_NONE;  // (in the padding before the transforms)
        Transform local, world;
        Transform seen_local;           // the local transform `world` was composed from
        // SERIALIZATION (engine/scene/serialize.h): who this object IS across sessions and builds.
        //   uid     its stable id: a scene object's comes from its place in the scene (the path of
        //           names, scene_uids), a spawned one's from a counter or from the copy it is part
        //           of. What saved data names an object by. 0 = none (the presentation band).
        //   origin  for the ROOT of a copy (world_instantiate): the uid of what it was copied from,
        //           so a load can make the same copy again. 0 otherwise.
        //   base    what its placement (parent, transform, active, name) hashed to when its scene
        //           finished loading; 0 = it did not come from a scene (spawned). A placement that
        //           still hashes the same is the build's and is not written.
        //   cbase   the same without the parent (its own transform, flag, name as built): what a
        //           copy of it starts as, wherever the copy is put
        u64 uid = 0, origin = 0, base = 0, cbase = 0;
    };

    static usize storage_bytes(u32 capacity) {
        return (sizeof(Slot) + sizeof(i32)) * capacity;   // slots + DFS stack
    }

    void init(u8* region, u32 capacity, u32 ui_capacity = 0) {
        slots_ = reinterpret_cast<Slot*>(region);
        stack_ = reinterpret_cast<i32*>(region + sizeof(Slot) * capacity);
        cap_ = capacity;
        ui_base_ = ui_capacity < capacity ? capacity - ui_capacity : capacity;
        reset();
    }

    // Scene reload: everything gone, a fresh implicit root remains.
    void reset() {
        ++version_; ++names_;
        nmarks_ = 0; marks_all_ = true;   // everything is new: the next compose walks it all
        high_ = 1;
        ui_high_ = ui_base_;
        alive_count_ = 0;
        free_head_ = ENTITY_NONE;
        ui_free_head_ = ENTITY_NONE;
        slots_[ROOT] = Slot{};
        slots_[ROOT].alive = 1;
        slots_[ROOT].generation = 1;
    }

    // The presentation band: [ui_base, cap). Objects here are per-user UI.
    u32 ui_base() const { return ui_base_; }
    u32 ui_high_index() const { return ui_high_; }
    bool is_ui(i32 e) const { return e >= 0 && u32(e) >= ui_base_; }

    bool alive(i32 e) const {
        if (e < 0 || u32(e) >= cap_) return false;
        if (u32(e) >= ui_base_) return u32(e) < ui_high_ && slots_[e].alive;
        return u32(e) < high_ && slots_[e].alive;
    }
    bool is_object(i32 e) const { return alive(e) && e != ROOT; }
    u16 generation(i32 e) const { return alive(e) ? slots_[e].generation : 0; }
    u32 high_index() const { return high_; }             // iteration bound
    u32 object_count() const { return alive_count_; }    // excludes the root
    // Moves whenever the TREE changes — an object made, destroyed or reparented, a reset, a
    // restore — and never for a transform or an active flag. A cache of anything that depends
    // only on who is under whom (which objects a dormant Region holds) compares this instead of
    // walking the tree to find out it did not change. Not state: never hashed, never saved.
    u32 structure_version() const { return version_; }
    // Moves whenever an object TAKES A NAME -- renamed to a different one, restored, a reset -- and never
    // for a make (a new object is nameless until named), a destroy (a cache's hit is checked against
    // the live object anyway), a reparent, a transform or an active flag. A name -> object cache that
    // also watches high_index/object_count compares this, so a miss on a map built at the same
    // version is final (the game's find_object: a slot reused and renamed at the same counts moves it).
    // Not state: never hashed, never saved.
    u32 names_version() const { return names_; }

    i32 create(i32 parent) { return create_in(parent, false); }
    // Allocate from the presentation band (see the header note). UI objects
    // are ordinary objects in every other respect.
    i32 create_ui(i32 parent) { return create_in(parent, true); }

    i32 create_in(i32 parent, bool ui) {
        if (parent == ENTITY_NONE) parent = ROOT;        // "no parent" = the scene
        if (!alive(parent)) return ENTITY_NONE;
        i32 e;
        i32& head = ui ? ui_free_head_ : free_head_;
        if (head != ENTITY_NONE) {
            e = head;
            head = slots_[e].next_free;
        } else if (ui) {
            if (ui_high_ >= cap_) return ENTITY_NONE;
            e = i32(ui_high_++);
        } else {
            if (high_ >= ui_base_) return ENTITY_NONE;
            e = i32(high_++);
        }
        u16 gen = u16(slots_[e].generation + 1);
        slots_[e] = Slot{};
        slots_[e].generation = gen ? gen : 1;
        slots_[e].alive = 1;
        link_child(parent, e);           // (marks e)
        ++alive_count_;
        return e;
    }

    // Destroys the whole subtree. The root is indestructible.
    void destroy(i32 e) {
        if (!is_object(e)) return;
        // free children first (iterative, LIFO order — deterministic)
        u32 sp = 0;
        stack_[sp++] = e;
        unlink_child(e);
        while (sp) {
            i32 n = stack_[--sp];
            for (i32 c = slots_[n].first_child; c != ENTITY_NONE;) {
                i32 nx = slots_[c].next_sibling;
                stack_[sp++] = c;
                c = nx;
            }
            slots_[n].alive = 0;
            slots_[n].first_child = slots_[n].last_child = ENTITY_NONE;
            i32& head = is_ui(n) ? ui_free_head_ : free_head_;
            slots_[n].next_free = head;
            head = n;
            --alive_count_;
        }
    }

    // Moves e (and its subtree) to the END of new_parent's child list.
    // Rejects cycles (new_parent inside e's subtree) and the root.
    bool reparent(i32 e, i32 new_parent) { return reparent_at(e, new_parent, -1); }

    // Same, but inserts BEFORE the index-th existing child (index < 0 or past
    // the end appends). Sibling order is part of the scene — it drives
    // traversal, serialization and draw order — so an editor needs to place
    // an object exactly, and undoing a reparent has to put it back where it
    // was, not merely under the right parent.
    bool reparent_at(i32 e, i32 new_parent, i32 index) {
        if (new_parent == ENTITY_NONE) new_parent = ROOT;
        if (!is_object(e) || !alive(new_parent)) return false;
        for (i32 a = new_parent; a != ENTITY_NONE; a = slots_[a].parent)
            if (a == e) return false;                    // would create a cycle
        unlink_child(e);
        link_child_at(new_parent, e, index);
        return true;
    }

    // Position of e among its siblings, -1 if it has no parent.
    i32 child_index(i32 e) const {
        if (!is_object(e)) return -1;
        i32 n = 0;
        for (i32 c = slots_[slots_[e].parent].first_child; c != ENTITY_NONE;
             c = slots_[c].next_sibling, ++n)
            if (c == e) return n;
        return -1;
    }

    i32 parent(i32 e) const { return alive(e) ? slots_[e].parent : ENTITY_NONE; }
    i32 first_child(i32 e) const { return alive(e) ? slots_[e].first_child : ENTITY_NONE; }
    i32 next_sibling(i32 e) const { return alive(e) ? slots_[e].next_sibling : ENTITY_NONE; }

    // A WRITABLE local transform is a write (update_world ▸ SEALED SUBTREES): asking for one
    // marks the object, so a compose that skips a sleeping room still composes what moved in
    // it. Reads that must not mark (the walks over everything) take local_c().
    Transform& local(i32 e) { BLISS_ASSERT(alive(e)); mark(e); return slots_[e].local; }
    const Transform& local_c(i32 e) const { BLISS_ASSERT(alive(e)); return slots_[e].local; }
    const Transform& world(i32 e) const { BLISS_ASSERT(alive(e)); return slots_[e].world; }
    // the compose that last changed e's world (0 = never): a reader that keeps a copy of world
    // transforms (the render floats) refreshes only what changed since it last looked
    u32 world_stamp(i32 e) const { return alive(e) ? slots_[e].wstamp : 0; }
    u32 compose_count() const { return composes_; }
    // THE CHANGE LOG (web perf, 2026-11-28): every object whose world a compose changed, in the
    // order stamped, in a ring of CHANGE_LOG. A reader that keeps a copy of world transforms (the
    // entity view) remembers change_count() and revisits only what was logged since — unless it
    // fell more than CHANGE_LOG behind, or the tree's structure moved (a destroy is not logged),
    // when it walks everything as before. The 41k-object dense scene moves a few hundred a frame.
    static constexpr u32 CHANGE_LOG = 4096;   // a power of two
    u64 change_count() const { return nchanged_; }
    i32 changed_at(u64 k) const { return changed_[k & (CHANGE_LOG - 1)]; }

    void set_active(i32 e, bool on) { if (is_object(e)) { slots_[e].active = on ? 1 : 0; mark(e); } }

    // SEALED SUBTREES (2026-11-26, docs/scale.md). A subtree nothing simulates (a
    // dormant room, docs/regions.md) is the same every tick, and composing it was a walk over
    // every object in it: 20,000 shelved items in 31 sleeping rooms, three times a tick. A sealed
    // root's subtree is skipped by update_world unless the root itself changed, its parent's
    // world changed, or something under it was WRITTEN since the last compose — and every write
    // goes through here (local(), set_active, create, reparent, destroy, a restore), which marks
    // it. So a sealed subtree is skipped exactly when the full pass would recompose nothing in
    // it, and the result is the full pass's, bit for bit. Sealing is a hint, never a promise:
    // a stale seal on a room that woke still composes everything that moved.
    void set_sealed(i32 e, bool on) { if (is_object(e)) slots_[e].sealed = on ? 1 : 0; }
    bool sealed(i32 e) const { return is_object(e) && slots_[e].sealed; }
    // the last compose: objects composed, sealed subtrees skipped
    u32 last_composed() const { return last_composed_; }
    u32 last_skipped() const { return last_skipped_; }
    // the barrier's own check: true when every world transform equals what a full pass gives
    bool worlds_match_full() const {
        u32 sp = 0;
        for (i32 c = slots_[ROOT].last_child; c != ENTITY_NONE; c = slots_[c].prev_sibling) stack_[sp++] = c;
        while (sp) {
            const i32 e = stack_[--sp];
            const Slot& s = slots_[e];
            const Slot& p = slots_[s.parent];
            const Transform w = t_compose(p.world, s.local);
            if (!t_same(w, s.world) || s.world_active != u8(p.world_active && s.active)) return false;
            for (i32 c = s.last_child; c != ENTITY_NONE; c = slots_[c].prev_sibling) stack_[sp++] = c;
        }
        return true;
    }
    bool active_self(i32 e) const { return alive(e) && slots_[e].active; }
    bool active_world(i32 e) const { return alive(e) && slots_[e].world_active; }

    void set_name_idx(i32 e, u32 idx) { if (is_object(e) && slots_[e].name_idx != idx) { slots_[e].name_idx = idx; ++names_; } }

    u64 uid(i32 e) const { return is_object(e) ? slots_[e].uid : 0; }
    void set_uid(i32 e, u64 v) { if (is_object(e)) slots_[e].uid = v; }
    u64 origin(i32 e) const { return is_object(e) ? slots_[e].origin : 0; }
    void set_origin(i32 e, u64 v) { if (is_object(e)) slots_[e].origin = v; }
    u64 base(i32 e) const { return is_object(e) ? slots_[e].base : 0; }
    void set_base(i32 e, u64 v) { if (is_object(e)) slots_[e].base = v; }
    u64 cbase(i32 e) const { return is_object(e) ? slots_[e].cbase : 0; }
    void set_cbase(i32 e, u64 v) { if (is_object(e)) slots_[e].cbase = v; }
    u32 name_idx(i32 e) const { return is_object(e) ? slots_[e].name_idx : 0; }

    // One deterministic pass: world transforms + effective active, DFS from
    // the root, children in insertion order.
    //
    // ONLY WHAT CHANGED IS COMPOSED (2026-10-02, a large world's zoom-out performance). A scene
    // composes three times a sim tick and once more per displayed frame, and a large
    // scene is 8,500 objects of which a few hundred move: the pass was ~2.8 ms in the browser,
    // ~40% of a tick. Each slot remembers the local transform, parent and own active flag its
    // world was composed from; an object whose inputs are bit-identical to last time, under a
    // parent whose world did not change, already holds exactly the world this pass would compute
    // (t_compose is a pure function of those inputs), so it is skipped. A changed object
    // recomposes itself and its whole subtree. The walk itself is unchanged (DFS, insertion
    // order), so the result is the full pass's result, bit for bit — and the sim hash, which
    // reads local and world_active, cannot tell the difference.
    //
    // A stack entry carries "my parent's world changed" in bit 30 (entity ids are far below it).
    static constexpr i32 PARENT_CHANGED = 0x40000000;
    void update_world() {
        ++composes_;
        // what was written since the last compose: each mark tells the sealed subtree it is in
        // (the nearest sealed ancestor or itself) that it must be walked this time
        const bool all = marks_all_;
        if (!all)
            for (u32 k = 0; k < nmarks_; ++k) {
                const i32 m = marks_[k];
                for (i32 a = m; a > ROOT && u32(a) < cap_ && slots_[a].alive; a = slots_[a].parent)
                    if (slots_[a].sealed) slots_[a].pending = 1;   // and every sealed one above it
            }
        for (u32 k = 0; k < nmarks_; ++k) if (u32(marks_[k]) < cap_) slots_[marks_[k]].marked = 0;
        // past the list (an overflow, a load, a restore) the marks of what was not listed are
        // cleared here, every one: a mark left set would hide that object's next write
        if (all) {
            for (u32 i = 1; i < high_; ++i) slots_[i].marked = 0;
            for (u32 i = ui_base_; i < ui_high_; ++i) slots_[i].marked = 0;
        }
        nmarks_ = 0; marks_all_ = false;
        u32 composed = 0, skipped = 0;
        Slot& r = slots_[ROOT];
        const bool root_chg = !r.composed || !t_same(r.local, r.seen_local);
        r.world = r.local;
        r.world_active = 1;
        r.seen_local = r.local; r.composed = 1;
        u32 sp = 0;
        for (i32 c = r.last_child; c != ENTITY_NONE; c = slots_[c].prev_sibling)
            stack_[sp++] = root_chg ? (c | PARENT_CHANGED) : c;   // reversed → pop order = insertion order
        while (sp) {
            const i32 top = stack_[--sp];
            const i32 e = top & ~PARENT_CHANGED;
            Slot& s = slots_[e];
            const bool chg = (top & PARENT_CHANGED) || !s.composed || s.parent != s.seen_parent ||
                             s.active != s.seen_active || !t_same(s.local, s.seen_local);
            if (chg) {
                const Slot& p = slots_[s.parent];
                s.world = t_compose(p.world, s.local);
                s.world_active = u8(p.world_active && s.active);
                s.seen_local = s.local; s.seen_parent = s.parent; s.seen_active = s.active; s.composed = 1;
                s.wstamp = composes_;
                changed_[nchanged_++ & (CHANGE_LOG - 1)] = e;
            }
            ++composed;
            // a sealed subtree nothing wrote into, under an unchanged world: as composed as it was
            if (s.sealed && !chg && !s.pending && !all) { ++skipped; continue; }
            s.pending = 0;
            for (i32 c = s.last_child; c != ENTITY_NONE; c = slots_[c].prev_sibling)
                stack_[sp++] = chg ? (c | PARENT_CHANGED) : c;
        }
        last_composed_ = composed; last_skipped_ = skipped;
    }

    // The same pass for ONE subtree: `root`'s world transform from its parent
    // (already current), then its descendants. A game moving hundreds of
    // bodies a tick calls this per body instead of re-walking the whole scene.
    void update_world_subtree(i32 root) {
        if (!alive(root) || root == ROOT) { update_world(); return; }
        ++composes_;
        u32 sp = 0;
        stack_[sp++] = root;
        while (sp) {
            i32 e = stack_[--sp];
            Slot& s = slots_[e];
            const Slot& p = slots_[s.parent];
            s.world = t_compose(p.world, s.local);
            s.world_active = u8(p.world_active && s.active);
            s.seen_local = s.local; s.seen_parent = s.parent; s.seen_active = s.active; s.composed = 1;
            s.wstamp = composes_;
            changed_[nchanged_++ & (CHANGE_LOG - 1)] = e;
            for (i32 c = s.last_child; c != ENTITY_NONE; c = slots_[c].prev_sibling)
                stack_[sp++] = c;
        }
    }

    // DFS order (excluding the root) — THE serialization/iteration order.
    u32 traverse(i32* out, u32 cap) const {
        u32 n = 0, sp = 0;
        for (i32 c = slots_[ROOT].last_child; c != ENTITY_NONE; c = slots_[c].prev_sibling)
            stack_[sp++] = c;
        while (sp && n < cap) {
            i32 e = stack_[--sp];
            out[n++] = e;
            for (i32 c = slots_[e].last_child; c != ENTITY_NONE; c = slots_[c].prev_sibling)
                stack_[sp++] = c;
        }
        return n;
    }

    // ---- exact snapshot restore (save-game loader only) --------------------
    // Rebuilds the pool bit-for-bit: same indices, generations, sibling
    // order, free-list order and high-water mark — so a resumed game's
    // future allocations and iteration order match the uninterrupted run.
    void raw_begin(u32 high, u32 ui_high) {
        reset();
        high_ = high > ui_base_ ? ui_base_ : (high < 1 ? 1 : high);
        ui_high_ = ui_high > cap_ ? cap_ : (ui_high < ui_base_ ? ui_base_ : ui_high);
        for (u32 i = 1; i < high_; ++i) { slots_[i] = Slot{}; slots_[i].alive = 0; }
        for (u32 i = ui_base_; i < ui_high_; ++i) { slots_[i] = Slot{}; slots_[i].alive = 0; }
    }
    bool raw_place(i32 index, u16 gen, i32 parent, u8 active, u32 name_idx,
                   const Transform& local, u64 uid = 0, u64 origin = 0, u64 base = 0, u64 cbase = 0) {   // call in DFS order
        if (index <= 0) return false;
        if (u32(index) >= ui_base_ ? u32(index) >= ui_high_ : u32(index) >= high_)
            return false;
        if (parent != ROOT && !alive(parent)) return false;
        Slot& s = slots_[index];
        s = Slot{};
        marks_all_ = true;               // a restored world: the next compose walks it all
        s.generation = gen;
        s.alive = 1;
        s.active = active;
        s.name_idx = name_idx;
        s.local = local;
        s.uid = uid; s.origin = origin; s.base = base; s.cbase = cbase;
        link_child(parent, index);
        ++alive_count_;
        ++names_;
        return true;
    }
    void raw_free_chain(const i32* chain, u32 n, bool ui = false) {  // head-first
        i32& head = ui ? ui_free_head_ : free_head_;
        head = ENTITY_NONE;
        for (u32 i = n; i > 0; --i) {                  // rebuild LIFO links
            i32 e = chain[i - 1];
            if (e <= 0 || u32(e) >= cap_ || is_ui(e) != ui) continue;
            if (is_ui(e) ? u32(e) >= ui_high_ : u32(e) >= high_) continue;
            slots_[e].next_free = head;
            head = e;
        }
    }
    u32 free_count(bool ui = false) const {
        u32 n = 0;
        for (i32 f = ui ? ui_free_head_ : free_head_; f != ENTITY_NONE;
             f = slots_[f].next_free) ++n;
        return n;
    }
    i32 free_at(u32 k, bool ui = false) const {        // k-th from the head
        i32 f = ui ? ui_free_head_ : free_head_;
        while (k-- && f != ENTITY_NONE) f = slots_[f].next_free;
        return f;
    }

private:
    void mark(i32 e) {
        Slot& s = slots_[e];
        if (s.marked) return;
        s.marked = 1;
        if (nmarks_ < MAX_MARKS) marks_[nmarks_++] = e;
        else marks_all_ = true;          // more written than listed: the next compose walks it all
    }
    void link_child(i32 parent, i32 e) { link_child_at(parent, e, -1); }

    void link_child_at(i32 parent, i32 e, i32 index) {
        ++version_;
        mark(e);
        Slot& s = slots_[e];
        s.parent = parent;
        // find the sibling to insert BEFORE (null = append)
        i32 at = ENTITY_NONE;
        if (index >= 0) {
            at = slots_[parent].first_child;
            for (i32 n = 0; n < index && at != ENTITY_NONE; ++n)
                at = slots_[at].next_sibling;
        }
        if (at == ENTITY_NONE) {                         // append
            s.prev_sibling = slots_[parent].last_child;
            s.next_sibling = ENTITY_NONE;
            if (slots_[parent].last_child != ENTITY_NONE)
                slots_[slots_[parent].last_child].next_sibling = e;
            else
                slots_[parent].first_child = e;
            slots_[parent].last_child = e;
            return;
        }
        s.prev_sibling = slots_[at].prev_sibling;
        s.next_sibling = at;
        if (slots_[at].prev_sibling != ENTITY_NONE)
            slots_[slots_[at].prev_sibling].next_sibling = e;
        else
            slots_[parent].first_child = e;
        slots_[at].prev_sibling = e;
    }
    void unlink_child(i32 e) {
        Slot& s = slots_[e];
        i32 p = s.parent;
        if (p == ENTITY_NONE) return;
        ++version_;
        mark(p);                         // its old parent's subtree lost a child
        if (s.prev_sibling != ENTITY_NONE) slots_[s.prev_sibling].next_sibling = s.next_sibling;
        else slots_[p].first_child = s.next_sibling;
        if (s.next_sibling != ENTITY_NONE) slots_[s.next_sibling].prev_sibling = s.prev_sibling;
        else slots_[p].last_child = s.prev_sibling;
        s.parent = ENTITY_NONE;
        s.prev_sibling = s.next_sibling = ENTITY_NONE;
    }

    Slot* slots_ = nullptr;
    i32* stack_ = nullptr;              // scratch for DFS (mutable use OK)
    u32 version_ = 0;                   // structure_version()
    u32 names_ = 0;                     // names_version()
    u32 cap_ = 0, high_ = 1, alive_count_ = 0;
    u32 ui_base_ = 0, ui_high_ = 0;     // presentation band [ui_base_, cap_)
    i32 free_head_ = ENTITY_NONE;
    i32 ui_free_head_ = ENTITY_NONE;
    // the write barrier: what was written since the last compose (update_world ▸ SEALED SUBTREES)
    static constexpr u32 MAX_MARKS = 8192;
    i32 marks_[MAX_MARKS] = {};
    u32 nmarks_ = 0;
    bool marks_all_ = true;
    u32 composes_ = 0, last_composed_ = 0, last_skipped_ = 0;
    i32 changed_[CHANGE_LOG] = {};      // the change log (change_count)
    u64 nchanged_ = 0;
};

} // namespace bliss
