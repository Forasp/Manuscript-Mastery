// Bliss Engine — components: behavior and data you ATTACH to objects.
//
// The standard model: an object is nothing but a transform in a hierarchy
// until components are attached to it. A camera is an object with a Camera
// component; a prop is an object with a MeshRenderer and some game scripts;
// a rules object is an empty object with a game-mode script. The engine
// owns only the component MACHINERY — registration, pools, attachment,
// lifecycle, reflection, serialization hooks. What components exist for a
// given game is declared by engine built-ins and game code alike, through
// one registry.
//
// Instance state layout (THE reflection convention):
//   state = [ field_count × i32 ]  followed by  [ private runtime POD ]
// The leading i32 prefix IS the serialized/inspected property block —
// generic code reads and writes it directly (clamped by FieldDef ranges);
// everything after it belongs to the component's runtime. What a game keeps across
// sessions is marked member by member (SERIALIZED, engine/scene/serialize.h). Values are milli-quantized numbers, DataTable
// indices (FIELD_STRING), or entity ids (FIELD_ENTITY) — always i32.
//
// Lifecycle (called by the engine, deterministic order — type registration
// order, then instance attach order):
//   on_attach   → immediately when attached (state zeroed, defaults applied)
//   on_start    → before the instance's first sim tick
//   on_enable / on_disable → effective-active transitions (hierarchical)
//   on_tick     → every 10 Hz sim tick while effectively active
//   on_frame    → every DISPLAY frame while effectively active (presentation)
//   on_destroy  → detach or object destruction
//
// THE TWO RATES, AND WHICH ONE YOUR CODE BELONGS IN.
//
// This engine had FixedUpdate without Update. `on_tick` runs at 10 Hz because
// that is the rate the sim is deterministic and replicated at, and for a long
// time it was the only per-frame callback there was — so anything a script
// computed changed ten times a second, and UI nodes, which are not
// interpolated at all, moved in 100 ms steps. World transforms hid it (they
// interpolate through Engine::interp_alpha); everything a script drove did not.
//
// The rule, and it is short:
//
//   RULES AND ANYTHING HASHED GO IN on_tick.   ANYTHING YOU CAN SEE GOES IN
//   on_frame.
//
// on_tick is the simulation: fixed 10 Hz, fp fixed-point, folded into the tick
// hash, identical on every peer. on_frame is presentation: display rate, wall
// dt in milliseconds, float, and NEVER hashed and never on the wire. It runs
// after the frame's 0..n sim ticks and before the UI solve, so a frame's
// presentation reflects that frame's simulation.
//
// What on_frame must not do, in order of how much it will cost you:
//   * write sim_hashed state — that is the tick hash, and moving it from a
//     display-rate callback desynchronises every peer whose monitor differs.
//     Native debug builds VERIFY this (see frame_hash_violation below).
//   * write authored (serialized) fields — the i32 prefix is what a designer
//     typed and what gets saved. Presentation writes the RUNTIME half, exactly
//     the way MeshRenderer keeps `visible` (authored) apart from `shown`
//     (runtime); docs/decisions.md carries that split in full.
//   * submit commands or expect to be called a fixed number of times. A frame
//     may carry zero sim ticks or three, and a background tab carries none.
//
// Determinism: attach/detach happen only in load/tick order; instances
// iterate in attach order; sim_hashed component state folds into the tick
// hash byte-for-byte.
#pragma once

#include "../core/bliss.h"
#include "serialize.h"

// Verify, at runtime, that the display-rate pass never touches simulation
// state: hash every sim_hashed byte either side of frame_all and compare. On
// wherever NDEBUG is not — which is the native gates, built Debug, and the
// builds every change has to pass. Off in the Release web build, which must not
// pay to hash the world twice a frame for a rule the gates already enforce.
#ifndef BLISS_CHECK_FRAME_PURITY
#  ifdef NDEBUG
#    define BLISS_CHECK_FRAME_PURITY 0
#  else
#    define BLISS_CHECK_FRAME_PURITY 1
#  endif
#endif

namespace bliss {

enum FieldKind : u8 {
    FIELD_I32 = 0,        // milli-quantized number (the sim currency)
    FIELD_STRING = 1,     // index into the scene's DataTable
    FIELD_ENTITY = 2,     // entity id, stored inline
};

struct FieldDef {
    const char* name;
    i32 def = 0;                       // value applied at attach
    i32 min = 0, max = 0, step = 0;    // 0/0/0 = unbounded number
    u8 kind = FIELD_I32;
};

struct ComponentTypeDef {
    const char* name;
    const FieldDef* fields = nullptr;
    u32 field_count = 0;
    u32 state_size = 0;                // total bytes incl. the field prefix
    u32 capacity = 64;                 // max instances
    bool sim_hashed = false;           // engine folds state into the tick hash
    // ...but only once an instance exists. A type ADDED to the engine after games shipped
    // (RigidBody, Joint: the advanced physics model, 2026-11-25) must not move the tick hash
    // of a scene that never uses it — and mixing even an empty pool's count would. Types that
    // were always hashed keep hashing their (possibly zero) count, so no old hash moves either.
    bool hash_only_if_present = false;
    // HOW MUCH of a sim_hashed state the hash folds: 0 = all of it; N = only the leading N bytes.
    // For a component whose tail is PRESENTATION authored beside its simulation fields — a
    // camera's lens, which each client may set differently and on_frame may change. The bytes
    // past N are authored, inspected, saved and snapshotted like the rest; they never reach the
    // tick hash or the frame-purity guard. (2026-11-25, decisions.md ▸ Rendering ▸ CAMERAS.)
    u32 hashed_bytes = 0;
    // HASH IN WORDS (2026-11-26, large-world scale): fold the state eight bytes at a time instead of
    // byte by byte — eight times fewer mixes for a thousand RigidBody states a tick. Only for
    // types no pinned hash covers (an old type's hash would move); set_hash_words switches it.
    bool hash_words = false;
    // TRACKED STATE (2026-11-28, a dense scene at 35k bodies): the mutable accessors (state,
    // instance_state, set_field, attach, a lifecycle callback) stamp the instance's WRITE SERIAL,
    // and the tick hash folds one digest per instance — the hash of its state, kept from the last
    // tick that computed it and recomputed only when the instance was written since. A resting
    // instance then costs two mixes a tick, not a pass over its bytes. It CHANGES the type's hash
    // (entity and digest per instance instead of entity and words), so it is only for types no
    // pinned hash covers; set_track_writes switches it. Readers that only look take state_c /
    // instance_state_c, which stamp nothing. A mutable pointer must not be kept across the hash.
    bool track_writes = false;
    bool unique_per_scene = false;     // at most one instance (managers)
    // THE NAMES IT USED TO HAVE ("old, older"): a scene, a save or a tool that says one of them means this
    // type. Read only (find_type, the schema's "was"): what is written says `name`.
    const char* was = nullptr;
    // on_start is a GAME EVENT for this type, not a bookkeeping sync, so hold
    // it until the game really ticks — even for an engine component, which
    // otherwise carries on while an editor holds the scene.
    //
    // The distinction is what the callback DOES. MeshRenderer's startup work is
    // "make the runtime copy agree with the authored data", which an editor
    // needs done immediately or the viewport is wrong. AudioSource's is "play a
    // sound", which is a thing that HAPPENS, and a thing that happens while
    // somebody is merely looking at a scene is a bug — the rule in tick_all is
    // that an object looks exactly like its authored data until someone edits
    // it, and a background track starting unbidden breaks it audibly.
    //
    // Game types get this behaviour unconditionally (is_game_type); this is the
    // opt-in for the engine side of the line.
    bool start_needs_game = false;
    bool (*can_attach)(i32 entity) = nullptr;            // null = any object
    // lifecycle — all optional
    void (*on_attach)(i32 e, void* state) = nullptr;
    void (*on_start)(i32 e, void* state) = nullptr;
    void (*on_enable)(i32 e, void* state) = nullptr;
    void (*on_disable)(i32 e, void* state) = nullptr;
    void (*on_tick)(i32 e, void* state, u64 tick) = nullptr;
    // Display rate, presentation only. `dt_ms` is WALL time since the last
    // frame — a float, because nothing here is hashed and nothing here has to
    // agree with another machine. See the rule at the top of this file.
    void (*on_frame)(i32 e, void* state, float dt_ms) = nullptr;
    void (*on_destroy)(i32 e, void* state) = nullptr;
    // optional reaction to generic property writes (inspector/loader)
    void (*on_field_changed)(i32 e, void* state, u32 field) = nullptr;
    // SERIALIZATION: the state described member by member, which members are kept across
    // sessions (SERIALIZED), the version and the migration (serialize.h). Generated at build
    // time (tools/gen_serial_tables.py) and set with ComponentSystem::describe_serial.
    // Null = nothing of this type is serialized.
    const SerialDescription* serial = nullptr;
};

class EntityPool;
class BumpAllocator;

// FNV-1a offset basis. The seed every sim hash starts from — engine-side,
// because ComponentSystem::hash() is what consumes it.
inline constexpr u64 HASH_SEED = 1469598103934665603ULL;

class ComponentSystem {
public:
    // A BUILD property, not a project one: every game compiled into a build
    // registers its types at boot, whichever project is open. A build whose
    // games register more than the default raises it with the CMake cache variable
    // BLISS_MAX_COMPONENT_TYPES (engine/CMakeLists.txt; default in bliss.h).
    static constexpr u32 MAX_TYPES = BLISS_MAX_COMPONENT_TYPES;

    // A PROJECT'S POOL SIZES (project.json "caps": {"components": {"Name": n}}):
    // set before registration, a capacity override replaces the capacity the
    // type registers with — so a project that places a thousand of something
    // gets a pool of a thousand, and one that places ten does not pay for it.
    // Up to 64 overrides; by type name; 0 clears. Static: it must be set before
    // any ComponentSystem registers types (the shells do it before bliss_init).
    static bool set_capacity_override(const char* type_name, u32 capacity);
    static u32  capacity_override(const char* type_name);    // 0 = none

    void init(BumpAllocator* pool_heap, EntityPool* entities, u32 entity_cap);

    // Registration happens once at boot, before any scene exists.
    int register_type(const ComponentTypeDef& def);      // -1 on overflow

    // The line between ENGINE components and GAME components. Everything
    // registered before the mark is the engine's; everything after is the
    // game's. Registration order is already part of the serialized contract
    // (engine built-ins, then the game's, then scripts), so this needs no
    // per-type annotation and cannot drift out of step with it.
    void mark_engine_types() { engine_types_ = type_count_; }
    bool is_game_type(u32 t) const { return t >= engine_types_; }
    u64  hash_types(u64 h, u32 ntypes) const;   // the first ntypes types (registration order)
    // DESYNC FORENSICS: one type's state on its own (the bytes hash_types mixes for it, in the
    // same order), from `h`; `inst`, if given, gets each instance's own hash. 0 = the type is not
    // part of the tick hash (not sim_hashed, or absent and hash_only_if_present).
    u64  hash_type_part(u32 t, u64 h, void (*inst)(void* ctx, i32 entity, u64 h), void* ctx) const;

    // An EDITOR is not a running game. With this off, game components do not
    // tick — no AI, no scripts deciding an object wants to be somewhere
    // else — while engine components carry on, so the viewport stays
    // live and anything the renderer needs keeps updating.
    void set_game_ticks(bool on) { game_ticks_ = on; }
    bool game_ticks() const { return game_ticks_; }
    // FROZEN OBJECTS (2026-11-26, regions): objects the host says are out of the world for now —
    // inside a dormant Region — are passed over by tick_all and frame_all entirely: no start, no
    // enable or disable, no on_tick, no on_frame. Nothing about them changes, so when the test
    // says otherwise they carry on exactly where they stopped (an unstarted instance starts then).
    // The host keeps the test cheap and keeps it current before each pass; null = nothing frozen.
    void set_frozen_test(bool (*test)(i32 entity)) { frozen_ = test; }
    // ...and the HASH may pass over them too: state that cannot change is folded into the tick
    // hash once, by the host, as a digest it keeps in hashed state (a dormant Region's), instead
    // of byte by byte every tick. `prepare` runs once per hash and says whether anything is
    // skipped at all (false: the hash is exactly the plain one); `skip` then asks per instance.
    void set_hash_skip(bool (*prepare)(), bool (*skip)(i32 entity)) { hash_prepare_ = prepare; hash_skip_ = skip; }
    // AWAKE INSTANCE LISTS (2026-11-27, docs/scale.md). Asking the frozen test of every
    // instance, every pass, was a walk over every item in 31 sleeping rooms: three passes a tick
    // over 20,000 instances. The host says when its frozen set changes (a generation; 0 = nothing
    // frozen, current as of the call), and each type keeps the list of its instances the test
    // passes, in attach order, rebuilt only when that generation or the pools' layout (an attach,
    // a detach, a clear) changed. A pass over the list visits what the per-instance test would
    // have let through, in the same order: the same callbacks, the same hash, bit for bit.
    void set_frozen_version(u64 (*gen)()) { frozen_gen_ = gen; }
    // the instances of type t that are not frozen (LIVE_TICK: the frozen test) or not skipped by
    // the hash (LIVE_HASH), in attach order; null = no list (nothing is frozen, no test, or no
    // room for one): every instance passes, so iterate them all and ask the test yourself
    enum : int { LIVE_TICK = 0, LIVE_HASH = 1 };
    const u32* live_instances(u32 t, int which, u32* n) const;
    void set_hash_words(u32 t, bool on) { if (t < type_count_) defs_[t].hash_words = on; }
    // TRACKED STATE (ComponentTypeDef::track_writes): on, every digest is recomputed at the next hash
    void set_track_writes(u32 t, bool on);
    bool tracks_writes(u32 t) const { return t < type_count_ && defs_[t].track_writes && pools_[t].wser; }
    // the serial the last mutable access to this instance stamped (0: never since tracking began),
    // and the counter it is drawn from
    u32 instance_write_serial(u32 t, u32 i) const {
        return (t < type_count_ && i < pools_[t].count && pools_[t].wser) ? pools_[t].wser[i] : 0;
    }
    u32 write_serial() const { return write_serial_; }
    // every instance of t written (a reader that wrote a pool by other means than the accessors)
    void stamp_all(u32 t);
    // bumped by every attach, detach and clear: a host that keeps its own per-instance list
    // (the shell's render pass, mesh_live_instances) rebuilds it when this moved
    u32 layout_version() const { return layout_ver_; }
    // ONE TYPE'S LAYOUT (2026-12-03): bumped only by an attach, detach or clear of that type, so a
    // system that reads a few types (physics: Collider, RigidBody, ...) is not rebuilt by another's
    // churn (a held body's Attach coming and going)
    u32 type_layout_version(u32 t) const { return t < type_count_ ? pools_[t].layout : 0; }

    // PRESENTATION HOOKS. On by default; off is for a run with nothing to
    // present — a headless replay, a determinism check, a server that owns the
    // simulation and draws none of it. Turning them off must not change one bit
    // of the tick hash, which is precisely what test_frame_hook_determinism
    // asserts by running the same scenario off / on / off.
    void set_frame_hooks(bool on) { frame_hooks_ = on; }
    bool frame_hooks() const { return frame_hooks_; }
    int find_type(const char* name) const;               // by its name, or one it used to have; -1 unknown
    // describe a registered type's state to serialization (serialize.h); false when no such type
    bool describe_serial(const char* type_name, const SerialDescription* d);
    u32 type_count() const { return type_count_; }
    // MEMORY (2026-12-08, bliss_mem_report): what one type's pool took of the sim heap (its states,
    // the per-instance arrays, the entity map, the live lists and tracked-state arrays it made)
    usize pool_bytes(u32 t) const;
    const char* type_name(u32 t) const { return t < type_count_ ? defs_[t].name : ""; }
    u32 type_capacity(u32 t) const { return t < type_count_ ? defs_[t].capacity : 0; }
    u32 type_state_size(u32 t) const { return t < type_count_ ? defs_[t].state_size : 0; }
    const ComponentTypeDef& type(u32 t) const { return defs_[t]; }

    // ---- attachment ----
    int  attach(u32 t, i32 e);            // instance idx, -1 refused
    void detach(u32 t, i32 e);
    // PHYSICS RESIDENCY (docs/residency.md): a component taken out of its pool and put back exactly.
    // detach_stored: the instance leaves (swap-remove, as detach) with no lifecycle call: the object
    // is not destroyed or disabled, its room's physics is stored. attach_restored: the instance comes
    // back with its saved state bytes, lifecycle memos and serialization baseline, and no on_attach
    // (the bytes ARE what it was). Both bump layout_version. -1: refused (full, or already there).
    void detach_stored(u32 t, i32 e);
    int  attach_restored(u32 t, i32 e, const void* state, u8 started, u8 was_active, u64 base);
    // a state as attach would build it (zeroes, field defaults, on_attach), into `out` (state_size
    // bytes), with no pool touched: a stored room's components at scene load
    bool build_state(u32 t, i32 e, void* out) const;
    // ...and a field set into such a state as set_field sets it (its clamp, on_field_changed)
    void set_field_in(u32 t, i32 e, void* st, u32 f, i32 v) const;
    // the serialization baseline capture_bases would give this state (a stored room's, at scene load)
    u64 state_base(u32 t, const void* st) const;
    // a type's instances put in ENTITY order (physics residency's canonical order: a pool's order then depends
    // only on which instances are there, not on the history of stores, loads and attaches that put them there).
    // false: they were already. Bumps layout_version and the type's layout when it moves anything.
    bool sort_by_entity(u32 t);
    void detach_all(i32 e);               // object is going away
    bool has(u32 t, i32 e) const;
    void* state(u32 t, i32 e);            // null if absent
    i32 instance_index(u32 t, i32 e) const;   // e's instance of t (attach order), -1 if absent
    const void* state_c(u32 t, i32 e) const;

    // ---- instances (attach order) ----
    u32 instance_count(u32 t) const;
    i32 instance_entity(u32 t, u32 i) const;
    void* instance_state(u32 t, u32 i);
    const void* instance_state_c(u32 t, u32 i) const;   // a look: stamps nothing

    // find the first instance of a type anywhere in the scene (managers)
    i32 first_entity_with(u32 t) const;

    // ---- generic properties (the i32 field prefix) ----
    i32  get_field(u32 t, i32 e, u32 f) const;
    void set_field(u32 t, i32 e, u32 f, i32 v);          // clamped to FieldDef

    // ---- engine hooks ----
    void clear();                          // scene reload: drop every instance
    void tick_all(u64 tick);               // lifecycle pass (start/enable/tick)
    // Display-rate presentation pass. RETURNS HOW MANY CALLBACKS IT RAN, and
    // that number is load-bearing rather than diagnostic: a presentation hook
    // is the only thing in a frame that can move a transform outside a tick,
    // so the shell uses "did any run" to decide whether the scene's world
    // transforms need recomposing before this frame is drawn. Zero means
    // nothing presented and nothing can have moved, which is the common case
    // (a menu screen, and every scene with no frame hook at all) and is what
    // keeps that recompose off the general path.
    u32 frame_all(float dt_ms);
    u64  hash(u64 h) const;                // fold sim_hashed state
    // ...the ENGINE's types only: a build with a game compiled in hashes exactly as the bare
    // engine would, so long as the game's own types have no instances. What bliss_smoke's pinned
    // simple-model hashes are taken against (they were recorded on an engine with no game).
    u64  hash_engine_only(u64 h) const;

    // Did a presentation callback ever move the tick hash? Checked builds
    // (BLISS_CHECK_FRAME_PURITY, on by default whenever NDEBUG is not) hash
    // every sim_hashed byte either side of frame_all and latch the answer here,
    // so a component that writes simulation state from on_frame is caught by
    // any native debug run rather than by a desync on somebody's machine.
    // Release web builds do not pay for the check; the native gates do, and
    // they are the gates a change has to pass.
    bool frame_hash_violation() const { return frame_hash_violation_; }
    void clear_frame_hash_violation() { frame_hash_violation_ = false; }
    // WHICH CALLBACK (2026-12-20): after a violation, the next passes hash either side of each type's on_frame and name the first one
    // that moves the hash, and which hashed types it moved ("" while not found)
    const char* frame_hash_culprit() const { return frame_hash_culprit_; }
    void diagnose_frame_hash(bool on) { frame_hash_diagnose_ = on; }   // (from the first pass: a violation seen once)

    // schema for editors/agents/serializers
    const char* schema_json() const;

    // SERIALIZATION BASELINES: what an instance's serialized fields hashed to when the scene
    // that built it finished loading (serial_hash; 0 = none: attached since). An instance
    // whose fields still hash the same is what the build gives anyway and is not written.
    u64 instance_base(u32 t, u32 i) const {
        return (t < type_count_ && i < pools_[t].count) ? pools_[t].base[i] : 0;
    }
    void set_instance_base(u32 t, u32 i, u64 h) {
        if (t < type_count_ && i < pools_[t].count) pools_[t].base[i] = h;
    }
    // the baseline of every instance on these objects (a scene that just finished loading)
    void capture_bases(const i32* objects, u32 n);

    // exact snapshot support (bliss_snapshot_*): lifecycle memos travel with
    // the state bytes so a resumed run fires no spurious callbacks
    u8 instance_started(u32 t, u32 i) const {
        return (t < type_count_ && i < pools_[t].count) ? pools_[t].started[i] : 0;
    }
    u8 instance_was_active(u32 t, u32 i) const {
        return (t < type_count_ && i < pools_[t].count) ? pools_[t].was_active[i] : 0;
    }
    void raw_instance_flags(u32 t, u32 i, u8 started, u8 was_active) {
        if (t < type_count_ && i < pools_[t].count) {
            pools_[t].started[i] = started;
            pools_[t].was_active[i] = was_active;
        }
    }

private:
    void detach_impl(u32 t, i32 e, bool lifecycle);
    struct TypePool {
        u8* states = nullptr;              // capacity × state_size
        i32* entities = nullptr;           // instance → entity id
        u8* started = nullptr;             // lifecycle memo
        u8* was_active = nullptr;
        u64* base = nullptr;               // serialization baseline (instance_base)
        i32* by_entity = nullptr;          // entity id → instance idx, -1 (a DENSE map: entity_cap entries)
        // SPARSE MAP (2026-12-08, the web memory walk): a type whose capacity is a small share of the
        // object cap maps entity -> instance in an open-addressed table (keys, values; 2x its capacity
        // rounded up to a power of two, so at most half full) instead of entity_cap entries: 48 types
        // x 1 MB of dense maps were 48 MB of the sim heap at 262,144 objects. by_entity is null then.
        i32* skeys = nullptr;              // entity, or -1 empty
        i32* svals = nullptr;              // its instance
        u32 smask = 0, sshift = 0;
        u32 count = 0;
        u32 layout = 1;                    // this type's own layout version (type_layout_version)
        // live_instances: the list, its length, and what it was built against
        u32* live[2] = { nullptr, nullptr };
        u32 live_n[2] = { 0, 0 };
        u32 live_layout[2] = { 0, 0 };
        u64 live_gen[2] = { 0, 0 };
        bool live_failed[2] = { false, false };
        // TRACKED STATE: each instance's write serial, and its digest with the serial it was taken at
        u32* wser = nullptr;
        u64* digest = nullptr;
        u32* dser = nullptr;
    };
    // the entity -> instance map (components.cpp: dense array or sparse table)
    static inline i32 map_get(const TypePool& p, i32 e);
    static inline void map_set(TypePool& p, i32 e, i32 i);
    static inline void map_del(TypePool& p, i32 e);
    void stamp(u32 t, u32 i) { if (defs_[t].track_writes && pools_[t].wser) pools_[t].wser[i] = ++write_serial_; }
    u64 instance_digest(u32 t, u32 i) const;
    u32 write_serial_ = 0;
    ComponentTypeDef defs_[MAX_TYPES];
    mutable TypePool pools_[MAX_TYPES];    // mutable: live_instances caches its lists in them
    u32 type_count_ = 0;
    u32 engine_types_ = 0;        // types [0, engine_types_) are the engine's
    bool game_ticks_ = true;
    bool (*frozen_)(i32) = nullptr;  // set_frozen_test
    bool (*hash_prepare_)() = nullptr;   // set_hash_skip
    bool (*hash_skip_)(i32) = nullptr;
    u64 (*frozen_gen_)() = nullptr;      // set_frozen_version
    u32 layout_ver_ = 1;                 // bumped by every attach, detach and clear
    bool frame_hooks_ = true;
    bool has_frame_hooks_ = false;   // any registered type defines on_frame
    bool frame_hash_violation_ = false;
    bool frame_hash_diagnose_ = false;                 // a violation seen: hash per type until the culprit is named
    u32 frame_hash_diagnosed_ = 0;                      // passes diagnosed (it stops at 600)
    char frame_hash_culprit_[256] = {};
    u32 entity_cap_ = 0;
    EntityPool* entities_ = nullptr;
    BumpAllocator* heap_ = nullptr;
};

} // namespace bliss
