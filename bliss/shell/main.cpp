// Bliss Engine — WASM boot shim.
//
// THE SCENE MODEL: one pool of plain objects. A scene IS its root (implicit,
// never listed or edited); every object is a transform in a free-form
// hierarchy plus attached COMPONENTS. There are no object kinds — a camera
// is an object with a Camera component, a prop is an object with a
// MeshRenderer + game scripts. Engine built-ins registered here: MeshRenderer,
// SpriteRenderer, Camera, Collider, audio, UI. Game components register from
// game code and enter scenes only by being attached to objects there.
//
// Command pipeline (the lockstep shape, unchanged):
//   input → quantized command → pending queue → applied at the NEXT tick
//   boundary → movement step → component lifecycle → state hash.
//
// Serialization:
//   .bsb v6 — portable scene object: data table (strings), then objects in
//     depth-first order (parent serial, active flag, band flag, name,
//     transform, attached components with length-prefixed payloads).
//     Compact ids; entity references resolve in a second pass. Interface
//     objects need no special case — they are objects carrying UI
//     components.
//   snapshot — an EXACT copy of the running world for debugging and tests:
//     pool slots verbatim (indices, generations, sibling order, both band
//     watermarks and free lists), full component instance states, tick.
//     Resuming reproduces the uninterrupted hash sequence bit-for-bit. The
//     same build only; NOT a save system.
//   serialized world (world_serial.inc) — what a game keeps across sessions:
//     the changes a session made to the world its scenes built, the members
//     marked SERIALIZED by name (engine/scene/serialize.h). Later builds read it.
#include "../engine/core/engine.h"
#include "../engine/core/no_dialogs.h"   // native: an abort prints and exits, never a dialog (Windows)
#include "../engine/core/prof.h"
#include "../engine/core/datatable.h"
#include "../engine/core/lz.h"
#include "../engine/core/delta.h"
#include "../engine/net/lockstep.h"
#include "../engine/fpmath/fp.h"
#include "../engine/fpmath/quat.h"
#include "../engine/scene/entity.h"
#include "../engine/scene/components.h"
#include "../engine/sim/collision.h"
#include "../engine/sim/rigid.h"
#include "../engine/scene/region.h"
#include "../engine/scene/raycast.h"
#include "../engine/core/sort.h"
#include "../engine/ui/ui.h"
#include "../engine/ui/ui_nav.h"
#include "../engine/core/save_file.h"
#include "../engine/core/data_pack.h"
#include <chrono>
#include <map>
#include "../game/game_actions.h"
#include "../game/game_registry.h"
#include "../game/player.h"
#include "../game/world_api.h"

#include <cmath>     // sqrtf, for the world→screen sprite size. Presentation
                     // only: nothing the sim hashes goes near a float here.
#include <cstdarg>
#include <cstddef>   // offsetof: where the Camera lens begins (hashed_bytes)
#include <cstdio>
#include <cstdlib>   // calloc: the boot-time buffers the project caps size (alloc_cap_buffers)
#include <cstring>
#include <vector>
#include <deque>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <set>
#include <string>
#include <ctime>     // world_today: the player's calendar, never the sim's

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#include <malloc.h>  // mallinfo: the allocator's own figures for the memory accounting (bliss_mem_stats)
#include <unistd.h>  // sbrk(0): the top of the malloc heap
// RICH TEXT MEASURING (engine/ui/rich_text.h): the engine has no font, so a layout asks the
// page: Module.blissMeasureText, which both shells define with the canvas that also DRAWS the
// text, so what is measured is what is drawn. Under node (the headless tools) there is no such
// function and -1 says "use the approximation".
EM_JS(double, bliss_js_measure, (const char* family, double size, int weight, int italic, const char* text, int len, double spacing), {
    if (!Module.blissMeasureText) return -1;
    return Module.blissMeasureText(UTF8ToString(family), size, weight, italic, UTF8ToString(text, len), spacing);
});
static float rich_js_measure(const bliss::RichFont& f, const char* s, int len, void*) {
    return float(bliss_js_measure(f.family ? f.family : "", double(f.size), f.weight, f.italic ? 1 : 0, s, len, double(f.spacing)));
}
#define BLISS_EXPORT extern "C" EMSCRIPTEN_KEEPALIVE
#else
#define BLISS_EXPORT extern "C"
#endif
// THE PUBLIC RUNTIME (2026-12-14; CMakeLists BLISS_PUBLIC, docs/shipping.md > The public build): the
// exports that write state from the page are BLISS_DEV_EXPORT. A public runtime (BLISS_PUBLIC) leaves
// them out of the wasm; every other build exports them as before. tools/check_public_exports.js
// keeps the list (and fails a public wasm that has any of them).
#if defined(__EMSCRIPTEN__) && defined(BLISS_PUBLIC)
#define BLISS_DEV_EXPORT extern "C"
#else
#define BLISS_DEV_EXPORT BLISS_EXPORT
#endif
// 1 in the public runtime: the shells leave out what it does not offer (shell/game.html: ?host / ?join)
BLISS_EXPORT int bliss_public_build() {
#ifdef BLISS_PUBLIC
    return 1;
#else
    return 0;
#endif
}

using namespace bliss;

static Engine g_engine;
// bliss_stats_json's text. The profiler keeps up to MAX_ZONES zones (192 with a game's 64
// component types), about 100 bytes each: 4096 held a few dozen, and a long list once ran off
// the end (2026-11-28). Zones are appended only whole, so the JSON always parses.
static char g_stats_json[32768];

// ---- caps -------------------------------------------------------------------
// THE CAPS ARE THE PROJECT'S (project.json "caps"; the shells call bliss_set_cap
// for each before bliss_init). A world of thousands of objects and a board game
// of forty do not pay for the same pools: every buffer sized by these is
// allocated once at boot (alloc_cap_buffers) from the values in force then.
// The defaults are the engine's own; a project raises what it needs.
static u32 ENTITY_CAP = 8192;
// The top of the pool is the PRESENTATION BAND: per-user UI objects live
// there so their churn can never shift the ids sim spawns take (entity.h).
static u32 UI_ENTITY_CAP = UiSystem::DEFAULT_MAX_NODES;   // = the UI node cap
// THE SCENE STRING TABLE (caps "strings", "strings_kb"; 2026-11-26): every name, component
// type name and string field of every loaded scene. One scene holding a whole game's rooms
// needs thousands. The defaults are the old compile-time sizes, so a game that sets neither
// boots exactly as before (the table's capacity is never serialized or hashed).
static u32 TABLE_ENTRIES = 4096;
static u32 TABLE_BYTES = 256 * KB;
// ...and what it may GROW to (2026-11-26, docs/scale.md): "strings" / "strings_kb" are
// what it boots with; past them it takes more room (engine/core/datatable.h ▸ THE TABLE GROWS)
// instead of refusing every string after. "strings_max" / "strings_max_kb" bound that.
static u32 TABLE_MAX_ENTRIES = 1u << 22;
static usize TABLE_MAX_BYTES = usize(256) * 1024 * KB;
static void table_full_note(const char* what);   // says which caps to raise (below)
static u32 RENDER_CAP = 5000;          // drawable instances (MeshRenderer, SpriteRenderer pools)
static u32 COLLIDER_CAP = 1024;
static u32 COLLIDER_PAIR_CAP = 2048;
// THE ADVANCED MODEL'S AWAKE BUDGET (2026-11-26). Its solver buffers were sized by the pools
// above: every RigidBody, every Collider, every pair the whole scene could hold. Only what is
// AWAKE is ever gathered (a dormant room is skipped whole, docs/regions.md), so a level of 32
// rooms paid for 32 rooms of physics to step one: 94 MB of the sim heap at 32,768 colliders. These
// size the solver for what can be in the world at once. 0 = the pool's size (the old sizing, so a
// project that sets none boots byte for byte as before). Past a budget the gather stops, in attach
// order, on every peer alike, and the console says which budget to raise.
static u32 PHYS_BODY_CAP = 0;          // "physics_bodies": bodies stepped at once (<= the RigidBody pool)
static u32 PHYS_COLLIDER_CAP = 0;      // "physics_colliders": colliders in the world at once (<= colliders)
static u32 PHYS_PAIR_CAP = 0;          // "physics_pairs": the solver's pairs (its buffers hold 2x, contacts 4x)
static u32 PHYS_SOLVER_COL_CAP = 0;    // "physics_solver_colliders": colliders stepped at once (<= physics_colliders)
static int SCENE_ROOTS_MAX = 256;      // root objects one loaded scene may have
static u32 g_bsb_cap = 2u << 20;       // the scene-object (.bsb) buffer, bytes
static u32 g_bsav_cap = 4u << 20;      // the snapshot buffer, bytes
static bool g_caps_frozen = false;     // set by bliss_init: caps size buffers once
static float* g_ui_draw = nullptr;     // the UI draw list: ui node cap * UI_DRAW_FLOATS
// THE PLAYER'S REDUCED MOTION (accessibility.inc): read by the light flicker and the particles
static bool g_reduced_motion = false;

// ---- the world --------------------------------------------------------------
static EntityPool g_entities;
static ComponentSystem g_comps;
static DataTable g_table;
// THE PRESENTATION SIDE TABLE (2026-11-28, engine/core/datatable.h ▸ DATATABLE_SIDE_BIT): names
// only this peer draws (UI labels, fonts, images, animation clips, sockets, sprite and material
// swaps). Never hashed; a snapshot carries it after the sim table; scene_new clears both.
static DataTable g_ptable;
static u8* g_ptable_region = nullptr;
static constexpr u32 PTABLE_ENTRIES = 512, PTABLE_BYTES = 32 * KB;
static char g_scene_name[32] = "Untitled";
static u32 g_speed_milli = 1000;
static u64 g_state_hash = 0;
static u32 g_view_epoch = 1;        // another world (a load, a restore): world_view_ready judges afresh
static u64 g_frames_run = 0;        // bliss_frame calls (render_stream.inc composes its lists once a frame)
// Collider pairs touching at the end of the last tick (diagnostic export).
static u32 g_contact_pairs = 0;
// The advanced model's solver world matches the scene (gathered by this tick's pass). Cleared at
// the start of every tick and by every scene change; a physics query gathers when it is false.
static bool g_phys_fresh = false;
// bliss_smoke's simple-model pins compare against hashes recorded on an engine with no game; with
// a game compiled in, they are taken over the engine's own types (ComponentSystem::hash_engine_only).
// Off everywhere else: a real session hashes everything.
static bool g_hash_engine_only = false;
static u32 g_hull_n = 0;                // parsed convex hulls in the cache (physics_gather ▸ hull_for)
static std::vector<u32> g_hull_index;        // (str, scale) → 1 + its entry; 0 empty (a power of two)
static u32 g_hull_index_mask = 0;
static void hull_cache_clear();               // (physics_gather ▸ the hull cache)

// Whether a FIELD_STRING value names something: its TEXT, not its index. A scene loaded from a
// compiled .bsb replaces the string table with the file's compacted one, where "" need not be
// index 0 (index 0 is then the first object's name), so `idx ? … : …` misreads both ways there
// (docs/animation.md ▸ Notes; the table itself is a follow-up).
static bool str_named(i32 idx);
// engine built-in component type ids
static int T_MESH = -1, T_SPRITE = -1, T_AUDIO = -1, T_LISTENER = -1,
           T_COLLIDER = -1, T_RIGIDBODY = -1, T_JOINT = -1, T_CAMERA = -1, T_CONVEXHULL = -1, T_COLLIDEROFFSET = -1,
           T_REGION = -1, T_OCCUPANT = -1,
           T_PORTAL = -1, T_REVERB = -1, T_FOLLOWER = -1;   // portals.inc

// BlissUI — per-user presentation, never sim state (engine/ui/ui.h)
static UiSystem g_uisys;
static UiNav g_uinav;                  // spatial navigation over it (ui_nav.h)
static float g_ui_vw = 1280, g_ui_vh = 720;

// ---- engine built-in components ---------------------------------------------
// AUTHORED prefix, then RUNTIME tail — the convention every component follows.
// `visible` is level data: what the object does when the scene opens, saved in
// the .bscene, editable by hand and through the op protocol. `shown` is what
// the renderer actually reads, and is never serialized as authored data.
//
// Unity draws the same line (activeSelf is serialized, activeInHierarchy is
// computed) and for the same reason: one field cannot be both the designer's
// intent and a value a script rewrites ten times a second. It was one field
// here, and a scene saved while playing would have persisted whatever LOD had
// most recently decided.
struct MeshRendererState {
    i32 mesh_idx = 0;        // FIELD_STRING: data-table index of the mesh name
    i32 tint_r = 1000, tint_g = 1000, tint_b = 1000;
    i32 vis_scale = 1000;    // ×1000 draw scale (on top of the object's own scale)
    i32 visible = 1000;      // 0/1000 AUTHORED: does it start drawn?
    // APPENDED 2026-11-25 (docs/decisions.md ▸ Materials). FIELD_STRING: a material
    // asset's name (<name>.bmat in the project's assets). Empty = the mesh's own: the
    // material imported with it (<mesh>.bmat) if there is one, else its embedded texture.
    i32 material = 0;
    i32 cast_shadows = 1000; // 0/1000: drawn into shadow maps (advanced lighting model)
    // Which of the material's base_maps this object draws with: one prop mesh + one
    // material holding many tiles, a tile per prop, one draw bucket. MILLI like every
    // other field (1000 = variant 1), so the op protocol's `variant: 2` and the inspector's
    // "2" mean tile 2. 0 = the first (or only) base map. Appended 2026-11-25;
    // docs/lighting.md ▸ Variants.
    i32 variant = 0;
    // PER-AXIS DRAW SCALE (2026-11-27, docs/lighting.md ▸ Per-axis scale): ×1000 along the
    // mesh's own x, y and z, on top of vis_scale. One mesh drawn at many proportions (a ghost
    // marker the shape of whichever item is held: its height, depth and thickness), each an
    // instance of the same draw. Presentation only: the Transform's scale stays uniform (the
    // sim, the hash and physics are untouched), and a collider sizes itself (half_x/y/z).
    // Appended 2026-11-27: a .bsb written before it loads with 1000s.
    i32 scale_x = 1000, scale_y = 1000, scale_z = 1000;
    // MATERIAL REGIONS (2026-11-28, docs/lighting.md ▸ Material regions): the variant each of the
    // material's two regions draws with (a face whose U is in [1, 2) is region 1, [2, 3) region 2).
    // MILLI like `variant`; -1000 (none, the default) keeps the body's look on those faces.
    // Appended 2026-11-28: a .bsb written before it loads with none.
    i32 variant2 = -1000, variant3 = -1000;
    // ---- runtime: the INSTANCED copy ----
    // Unity's split again: `renderer.material` hands a script its own copy and
    // leaves `sharedMaterial` — the asset — alone. A script tinting an object
    // at runtime must not edit the level data that says what colour it IS.
    // NOT SERIALIZED: presentation. A game drives these from its own state every frame (level
    // of detail, a walk cycle, a flash), so a save keeps that state and the look follows it.
    i32 shown = 1000;        // what the renderer reads; game code writes this
    i32 rt_r = 1000, rt_g = 1000, rt_b = 1000;
    i32 rt_material = 0;     // the material the renderer reads (a script swaps this, not `material`)
};

// A world-anchored 2D sprite. Engine-generic on purpose: it knows a sprite
// NAME, a tint and a size, exactly as MeshRenderer knows a mesh name — and
// nothing about what the sprite MEANS. Deciding when an object shows its mesh
// and when it shows a sprite, and which colour that sprite is, is game logic
// and lives in game code.
struct SpriteRendererState {
    i32 sprite_idx = 0;      // FIELD_STRING: data-table index of the sprite name
    i32 tint_r = 1000, tint_g = 1000, tint_b = 1000;
    i32 size = 14000;        // milli SCREEN px at draw time
    i32 visible = 0;         // 0/1000 AUTHORED: does it start drawn?
    // Milli WORLD units. Zero (the default) means "measure me in screen pixels"
    // and `size` is used, which is what every scene written before this field
    // existed says — so this is additive and changes nothing that already ran.
    //
    // WHY IT EXISTS. A screen-sized sprite is the same number of pixels at
    // every camera distance and every window size, which is right for a
    // tactical glyph and wrong for a thing that is part of the world: a board
    // laid out in world units grows its tile spacing when the canvas widens
    // while the sprites on it do not, and the board gains gaps. There was no
    // runtime escape either, because `size` is authored and, unlike tint, has
    // no rt_ twin for a script to write.
    //
    // "Would a platformer want this?" — a crate that is one metre wide should
    // be one metre wide when you zoom. That is a statement about rendering
    // with no opinion about what is being rendered, so it belongs here.
    i32 world_size = 0;
    // DRAW ORDER (BE-58). Lower draws first, i.e. UNDERNEATH. Ties keep a
    // stable, attach-ordered sequence — see build_sprite_list().
    //
    // WHY THE ENGINE NEEDED THIS. Sprites were emitted in component-instance
    // order, which is attach order, which means anything a script instantiates
    // draws over everything the scene authored. A board game could not author
    // its pieces at all: they would have been painted UNDER a board built at
    // runtime, so every piece had to become a runtime template to get the order
    // right. A game rearranging its scene to work around the renderer is the
    // renderer's bug.
    //
    // THE REFERENCES: Unity's SpriteRenderer has sortingLayerID + sortingOrder;
    // Godot's CanvasItem has z_index (plus y_sort_enabled). Bliss takes the one
    // integer and not the layer, because a layer is a NAMED bucket and names
    // are a project-configuration asset this engine has no home for; a signed
    // integer already expresses "behind everything" and "in front of
    // everything", which is what a layer is usually standing in for.
    //
    // APPENDED, after world_size, so every scene written before it reads back
    // as 0 — and 0 for everything reproduces attach order exactly. It is the
    // last AUTHORED field; the runtime block stays behind it.
    i32 order = 0;
    // TILED AND ROUND (2026-10-01). A ground is not one picture stretched over a
    // kilometre: it is a small seamless texture REPEATED, and a round body seen
    // from above is a DISC of it. Both are statements about how pixels are laid
    // down, with no opinion about what is drawn, so they live here.
    //   tile   milli WORLD units per texture repeat. 0 (the default) draws the
    //          image once at `world_size`, which is every sprite written before.
    //          > 0 fills the sprite's area with the image repeated, anchored to
    //          the object (it slides with it and turns with it).
    //   disc   0/1000: clip the sprite to the circle of diameter `world_size`
    //          (a round body from far off; continuous ground up close).
    //   rim    milli world units: a soft glow band inside the disc's edge and
    //          a fainter halo outside it, in rim_r/g/b.
    // All APPENDED after `order`, default 0, so nothing authored before moves.
    i32 tile = 0;
    i32 disc = 0;
    i32 rim = 0;
    i32 rim_r = 0, rim_g = 0, rim_b = 0;
    // ASPECT (2026-10-01, building roofs and town squares): milli height / width to draw
    // the sprite at. 0 (the default, and every sprite written before) keeps the art's own
    // aspect. A roof drawn over a 12 x 9 m footprint, or a tiled paving RECTANGLE, is one
    // sprite with this set instead of an image per proportion. Appended; 0 = off.
    i32 aspect = 0;
    // ---- runtime: the INSTANCED copy ---- (see MeshRendererState)
    // NOT SERIALIZED, like MeshRenderer's: presentation the game derives from its own state
    i32 shown = 0;           // what the renderer reads; game code writes this
    i32 rt_r = 1000, rt_g = 1000, rt_b = 1000;
    // The art drawn RIGHT NOW (data-table index), the runtime twin of
    // sprite_idx exactly as rt_r is of tint_r. A walk cycle is a script
    // swapping this per frame (Unity: an Animator writing SpriteRenderer.sprite);
    // writing the authored field instead would save the frame that happened to
    // be showing into the level.
    i32 rt_sprite = 0;
};
// AUDIO — engine components, exactly as generic as MeshRenderer. The engine
// knows how to play a named clip on a bus at a volume. WHEN a sound plays is
// game logic, the same way WHEN a mesh hides is.
//
// Determinism: audio is presentation. Neither type is sim_hashed and nothing
// here reaches the lockstep wire. The play queue below is drained per FRAME by
// the shell, never per tick, so a sound can never feed back into the sim.
struct AudioSourceState {
    i32 clip_idx = 0;        // FIELD_STRING: data-table index of the clip name
    i32 volume = 1000;       // milli, 0..1000
    i32 pitch = 1000;        // milli, 250..4000
    i32 loop = 0;            // 0/1000
    i32 bus = 0;             // milli: 0 sfx, 1000 music, 2000 ui, 3000 voice, 4000 ambience
    i32 play_on_start = 0;   // 0/1000 — fires from on_start, and only when the
                             // game is actually ticking (see audio_on_start)
    // LOOP POINTS (ms): a looping voice plays from 0, then repeats [loop_start, loop_end] —
    // an intro, then the loop. loop_end 0 = the end of the clip. Ignored on a one-shot.
    i32 loop_start = 0;
    i32 loop_end = 0;
    // WHERE IT IS HEARD FROM. spatial 1000: positioned at this object (a PannerNode against
    // the AudioListener's position AND facing); 0: everywhere at once. Music and ui buses are
    // never positioned. Distances in milli world units; rolloff 0 = no distance falloff (the
    // default, so a scene authored before falloff existed sounds as loud as it did).
    i32 spatial = 1000;
    i32 ref_distance = 1000;
    i32 max_distance = 100000000;
    i32 rolloff = 0;
    // ---- runtime ----
    i32 playing = 0;         // engine-owned: is a voice live for this source
    // world_audio_set_volume's value, STORED +1: 0 means "the authored volume". Zero has to be
    // the unset value, because attach zero-fills a component's runtime members and writes only
    // the authored fields' defaults — a -1 marker came out of every attach as 0, and every
    // authored source played at gain 0 (found by the audio pass, measuring bus output).
    i32 live_volume = 0;
};

struct AudioListenerState {
    i32 enabled = 1000;      // the ears. First enabled one wins.
};

struct CameraCompState {
    i32 enabled = 0;
    i32 player = 0;          // milli (0..3000)
    i32 dist = 26000;
    i32 height = 6000;
    // ---- THE LENS (appended 2026-11-25): PRESENTATION, outside the tick hash (hashed_bytes).
    // 0 = inherit: the player layer's 50 degrees, the project's clip planes.
    i32 fov = 0;             // milli-degrees, vertical
    i32 near_clip = 0;       // milli world units
    i32 far_clip = 0;        // milli world units
};

// COLLIDER — the engine's one physics component. A sphere, a flag, and the
// bookkeeping the response needs. Spheres ALONE on purpose: the maths in
// engine/sim/collision.h is exact and the tests pin every branch of it, which
// is worth more than boxes and capsules that nobody has proved.
//
// "Would a platformer want this?" — yes, obviously, which is why colliders are
// engine and a game's movement code is not. What the engine must not own is a
// particular game's movement FEEL; collision response is not a feel, it is arithmetic.
//
// The authored/runtime split (decisions.md ▸ "Authored data vs runtime state"):
// `radius` and `allow_overlap` are the level data an inspector edits and a
// .bscene stores. Everything after them is runtime — the contact set and the
// previous world position — and is never serialized as authored data. A snapshot
// memcpys the lot, which is correct: a save game resumes mid-contact.
static constexpr u32 COLLIDER_MAX_CONTACTS = 16;

struct ColliderState {
    // ---- AUTHORED ----
    i32 radius = 1000;         // milli world units, scaled by the object's scale
    // SERIALIZED: a game may make a solid a trigger in play (a crate picked up)
    SERIALIZED i32 allow_overlap = 0;     // 0/1000 — a trigger volume rather than a solid
    // Appended 2026-09-05: shape 0 = sphere (radius), 1000 = box (half
    // extents, milli, in the object's local axes, scaled by its world scale).
    // Appended AFTER allow_overlap so every scene written before them reads
    // back 0, a sphere, and reproduces the old behaviour exactly.
    i32 shape = 0;
    i32 half_x = 1000, half_y = 1000, half_z = 1000;
    // Appended 2026-09-25 (a playtest): a COLLISION GROUP. Two colliders in the
    // same nonzero group never push each other apart (people in a corridor), and
    // still meet everything else (walls, vehicles) as before. 0 = no group, which is
    // what every scene written before it reads back.
    i32 group = 0;
    // ---- RUNTIME ----
    // Who this collider was touching at the END of last tick. Symmetric: both
    // sides record the pair, so an EXIT still fires when one side is destroyed.
    // Lives here rather than in a module-level table so it snapshots with the
    // save and folds into the tick hash for free — the two things that make
    // contact state a lockstep participant rather than a local guess.
    // SAVE DATA too (2026-11-26): the advanced model keeps a resting pair's contact without
    // re-testing it, so a game loaded from a save must come back with the contacts it had.
    SERIALIZED i32 contact_count = 0;
    SERIALIZED_REF i32 contacts[COLLIDER_MAX_CONTACTS];
    i32 has_prev = 0;          // 0 on the first tick: no trajectory yet
    i32 pad_group_ = 0;        // keeps the struct 8-byte aligned now that `group` is in
    // fp raw, PARENT-LOCAL position at the end of last tick (2026-09-05).
    // Local, not world: the trajectory a body is charged with is its own motion
    // in its parent's frame, so a rider on a moving grid is not charged with the
    // grid's motion and the grid's walls are not charged with it either. For a
    // root object local is world and nothing changed.
    i64 prev_x = 0, prev_y = 0, prev_z = 0;
};
// The whole struct is hashed and memcpy'd byte-for-byte, so it may not contain
// compiler padding whose contents nobody controls. 24 i32 lands on an 8-byte
// boundary already; this asserts it stays that way if a field is ever added.
static_assert(sizeof(ColliderState) == 26 * sizeof(i32) + 3 * sizeof(i64),
              "ColliderState must have no implicit padding");

// Range chosen by LOOKING at the inspector, not by picking a round number: the
// editor renders any bounded field as a slider across [min, max], so a 1000-unit
// ceiling pins every practical radius against the left stop and the slider is
// decoration. 100 units is generous — a person is ~0.3, a room ~5, a
// building 30 — and leaves the control usable.
static const FieldDef COLLIDER_FIELDS[] = {
    { "radius", 1000, 1, 100000, 100 },
    { "allow_overlap", 0, 0, 1000, 1000 },
    // 0 sphere / 1000 box / 2000 CAPSULE (radius + half_y, the half segment along local Y) /
    // 3000 CONVEX HULL (a ConvexHull component on the same object carries it; half_x/y/z are its
    // box, for the simple model and the gizmo). Capsule and hull are the advanced model's
    // (2026-11-25); the simple model has always read anything above 500 as a box, and still does,
    // so nothing authored before them changes.
    { "shape", 0, 0, 3000, 1000 },
    { "half_x", 1000, 1, 100000, 100 },
    { "half_y", 1000, 1, 100000, 100 },
    { "half_z", 1000, 1, 100000, 100 },
    { "group", 0, 0, 1000, 1 },               // same nonzero group: no push between them
};

// ---- THE ADVANCED PHYSICS MODEL (2026-11-25, the design ruling) -----------------------------------
// project.json "physics_model": "advanced" turns the engine/sim/rigid.h solver on; "simple" (the
// default) keeps the positional pass above, byte-identical. Unity's split: a Collider is a SHAPE;
// a RigidBody makes the object (and every collider below it, down to the next RigidBody — a
// compound) one simulated body. A collider with no RigidBody above it is part of the world.
//
// RIGIDBODY. The authored half is what a designer sets; everything after is the body's motion,
// in fp raw, and is what a save keeps: pose lives in the transform, and these carry the rest.
static constexpr u32 RB_TOUCH_MAX = 16;
struct RigidBodyState {
    // ---- AUTHORED ----
    i32 mass = 1000;               // milli kg, the whole body (spread over its colliders by volume); 0 = immovable
    SERIALIZED i32 kinematic = 0;  // 0/1000: moved by its transform, pushes things, is never pushed
    i32 friction = 500;            // milli; a pair meets at the geometric mean
    i32 restitution = 0;           // milli; a pair bounces at the larger
    i32 lin_damping = 50;          // milli per second
    i32 ang_damping = 100;         // milli per second
    i32 gravity = 1000;            // milli: how much of the world's gravity it feels
    i32 layer = 0;                 // 0..31: the one layer it is on
    i32 mask = -1;                 // bit set: the layers it meets (-1 = all)
    i32 start_asleep = 0;          // 0/1000: placed at rest, costs nothing until touched
    // ---- RUNTIME ----
    SERIALIZED i32 awake = 1;
    SERIALIZED i32 sleep_ticks = 0;
    SERIALIZED i32 has_last = 0;   // last_* is valid (0 on the first tick, and when inactive)
    SERIALIZED i32 wake = 0;       // the game disturbed it (a force, a teleport): wake its island
    SERIALIZED i32 hold_on = 0;    // the hold spring is on
    SERIALIZED i32 hold_rot = 0;   // ...and drives orientation too
    // WHAT IT IS TOUCHING: the colliders (entities) its colliders touched at the end of the last
    // pass. An asleep pair is not re-tested, so this is how the pass knows it is still in contact
    // — and it is kept HERE, saved with the body, so a game loaded from a save makes exactly the
    // choices the uninterrupted run made. (-1 = an empty slot.)
    SERIALIZED i32 touch_count = 0;
    SERIALIZED_REF i32 touching[RB_TOUCH_MAX] = { -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1, -1 };
    // ticks the settle budget has deferred it in a row (RbConfig::awake_budget): the queue order,
    // kept with the body so a snapshot, a save and a late joiner pick the same next islands
    SERIALIZED i32 settle_wait = 0;
    // fp raw from here
    SERIALIZED i64 vx = 0, vy = 0, vz = 0;            // linear velocity, world, m/s
    SERIALIZED i64 wx = 0, wy = 0, wz = 0;            // angular velocity, world, rad/s
    SERIALIZED i64 fx = 0, fy = 0, fz = 0;            // force for the next pass, N (cleared after)
    SERIALIZED i64 tx = 0, ty = 0, tz = 0;            // torque for the next pass, N m
    SERIALIZED i64 jx = 0, jy = 0, jz = 0;            // impulse for the next pass, N s
    SERIALIZED i64 kx = 0, ky = 0, kz = 0;            // angular impulse for the next pass, N m s
    // the LOCAL pose the pass last wrote: a transform that no longer matches was moved by
    // someone else (game code, an editor op) — a dynamic body wakes, a kinematic one moves
    SERIALIZED i64 lpx = 0, lpy = 0, lpz = 0;
    SERIALIZED i64 lqx = 0, lqy = 0, lqz = 0, lqw = 0;
    // the hold: grab point (object frame), the target now and at the last pass, the spring
    SERIALIZED i64 hrx = 0, hry = 0, hrz = 0;
    SERIALIZED i64 htx = 0, hty = 0, htz = 0;
    SERIALIZED i64 hpx = 0, hpy = 0, hpz = 0;
    SERIALIZED i64 hqx = 0, hqy = 0, hqz = 0, hqw = 0;
    SERIALIZED i64 hpqx = 0, hpqy = 0, hpqz = 0, hpqw = 0;
    SERIALIZED i64 h_compliance = 0, h_ang_compliance = 0, h_damping = 0, h_max_force = 0;
};
static_assert(sizeof(RigidBodyState) == 34 * sizeof(i32) + 46 * sizeof(i64),
              "RigidBodyState must have no implicit padding");
static const FieldDef RIGIDBODY_FIELDS[] = {
    { "mass", 1000, 0, 10000000, 100 },
    { "kinematic", 0, 0, 1000, 1000 },
    { "friction", 500, 0, 2000, 10 },
    { "restitution", 0, 0, 1000, 10 },
    { "lin_damping", 50, 0, 10000, 10 },
    { "ang_damping", 100, 0, 10000, 10 },
    { "gravity", 1000, -4000, 4000, 100 },
    { "layer", 0, 0, 31, 1 },
    { "mask", -1, 0, 0, 0 },                    // a bit set: unbounded
    { "start_asleep", 0, 0, 1000, 1000 },
};

// JOINT. Placed on an object, it joins the body that object belongs to (its nearest RigidBody,
// itself included) to `connected`'s body (-1: the world), at the object's own position and about
// one of its own axes, as they are when the joint first runs — so a door is authored shut, its
// hinge object sat on the hinge line, and its limits count from there.
struct JointState {
    // ---- AUTHORED ----
    i32 kind = 0;                  // 0 hinge (doors, lids), 1000 slider (drawers), 2000 fixed
    i32 connected = -1;            // FIELD_ENTITY: the other body; -1 = the world
    i32 axis = 0;                  // 0 / 1000 / 2000: the joint object's local X / Y / Z
    i32 limited = 0;               // 0/1000
    i32 lo = 0, hi = 0;            // hinge: milli DEGREES from the authored pose; slider: milli units
    i32 compliance = 0;            // micrometres per newton (0 rigid)
    i32 damping = 0;               // milli per second
    SERIALIZED i32 enabled = 1000; // 0/1000: a game may break a joint (a lock forced)
    // ---- RUNTIME ----
    SERIALIZED i32 bound = 0;      // the frames below are fixed (the first tick it ran)
    // fp raw: the anchor, axis and zero-angle reference in each body's OBJECT frame (world for -1):
    // ra*/aa*/fa* in `connected`'s (the solver's A), rb*/ab*/fb* in the joint's own body's (B)
    SERIALIZED i64 rax = 0, ray = 0, raz = 0, rbx = 0, rby = 0, rbz = 0;
    SERIALIZED i64 aax = 0, aay = 0, aaz = 0, abx = 0, aby = 0, abz = 0;
    SERIALIZED i64 fax = 0, fay = 0, faz = 0, fbx = 0, fby = 0, fbz = 0;
    SERIALIZED i64 qrx = 0, qry = 0, qrz = 0, qrw = 0;   // rest q_a⁻¹ q_b
};
static_assert(sizeof(JointState) == 10 * sizeof(i32) + 22 * sizeof(i64),
              "JointState must have no implicit padding");
static const FieldDef JOINT_FIELDS[] = {
    { "kind", 0, 0, 2000, 1000 },
    { "connected", -1, 0, 0, 0, FIELD_ENTITY },
    { "axis", 0, 0, 2000, 1000 },
    { "limited", 0, 0, 1000, 1000 },
    { "lo", 0, -360000, 360000, 1000 },
    { "hi", 0, -360000, 360000, 1000 },
    { "compliance", 0, 0, 1000000, 10 },
    { "damping", 0, 0, 100000, 100 },
    { "enabled", 1000, 0, 1000, 1000 },
};
// Attach zeroes the state and writes the field defaults; the runtime half starts here.
static void rigidbody_on_attach(i32, void* st) {
    auto* r = static_cast<RigidBodyState*>(st);
    r->awake = r->start_asleep > 500 ? 0 : 1;
    r->touch_count = 0;
    for (u32 i = 0; i < RB_TOUCH_MAX; ++i) r->touching[i] = -1;
}
static void joint_on_attach(i32, void* st) { static_cast<JointState*>(st)->enabled = 1000; }

// CONVEX HULL (design ruling, 2026-11-25). The shape of a Collider whose `shape` is 3000, on the same object:
// its vertices and faces, as TEXT in one string field so a scene, an op and an inspector carry it
// like any other string — integer MICROMETRES in the collider's own frame, then '|', then the face
// loops as vertex indices, ',' between faces:  "x y z x y z ... | 0 1 2 3, 4 5 6 7, ...".
// tools/mesh_compiler.py writes it from a model's convex COL_* proxies; collider.from_mesh puts it
// here. Parsed once per scene (and per world scale) into the solver's RbHull.
struct ConvexHullState {
    i32 points = 0;                // FIELD_STRING
};
static const FieldDef CONVEXHULL_FIELDS[] = {
    { "points", 0, 0, 0, 0, FIELD_STRING },
};
// COLLIDER OFFSET (2026-11-28): the Collider on the same object sits this far from the object's
// origin, in the object's own frame (milli units, scaled with it) — a body whose origin is its base,
// standing on a rack, with its box centred half its height up, on the body itself rather than on a
// child object. The advanced model and every physics query honour it; the simple model's collision
// pass does not (as with capsules and hulls).
struct ColliderOffsetState {
    i32 offset_x = 0, offset_y = 0, offset_z = 0;
};
static const FieldDef COLLIDEROFFSET_FIELDS[] = {
    { "offset_x", 0, -100000, 100000, 10 },
    { "offset_y", 0, -100000, 100000, 10 },
    { "offset_z", 0, -100000, 100000, 10 },
};
static void q_edit_hook(i32, void*, u32);   // shell ▸ THE QUERY WORLD, KEPT
static void rigidbody_field_changed(i32, void* st, u32 field) {
    auto* r = static_cast<RigidBodyState*>(st);
    if (field == 9) r->awake = r->start_asleep > 500 ? 0 : 1;   // start_asleep re-authored
}

// ---- REGIONS (2026-11-26, the design ruling: rooms are big, distant and joined by portals; ONLY
// OCCUPIED ROOMS SIMULATE AND RENDER). engine/scene/region.h is the model, docs/regions.md the
// reference. A Region marks its object's subtree as one room; everything under a DORMANT one is
// out of the world until it wakes — not simulated, not drawn, not heard — and keeps every bit.
struct RegionState {
    // ---- AUTHORED ----
    SERIALIZED i32 control = 0;    // 0 auto (awake while an occupant is inside), 1000 held awake,
                                   // 2000 held dormant (world_region_set_control: saved)
    i32 cx = 0, cy = 0, cz = 0;    // milli: the occupancy box's centre, in the region's own frame
    i32 hx = 10000, hy = 5000, hz = 10000;   // milli: its half extents (a 20 x 10 x 20 m room)
    // ---- RUNTIME (the region boundary writes these, once a tick) ----
    SERIALIZED i32 awake = 1;      // 0/1
    SERIALIZED i32 occupants = 0;  // occupants inside at the last boundary
    i32 digest_pad_ = 0;
    // WHAT FROZE, as one number: the region's contents hashed at the boundary it went dormant
    // (0 while awake). The tick hash folds this — the Region is hashed state — instead of the
    // frozen contents byte by byte every tick, which cannot change while it sleeps.
    SERIALIZED i64 digest = 0;
};
static_assert(sizeof(RegionState) == 10 * sizeof(i32) + sizeof(i64), "RegionState must have no implicit padding");
static const FieldDef REGION_FIELDS[] = {
    { "control", 0, 0, 2000, 1000 },
    { "center_x", 0, -10000000, 10000000, 100 },
    { "center_y", 0, -10000000, 10000000, 100 },
    { "center_z", 0, -10000000, 10000000, 100 },
    { "half_x", 10000, 0, 10000000, 100 },
    { "half_y", 5000, 0, 10000000, 100 },
    { "half_z", 10000, 0, 10000000, 100 },
};
// An OCCUPANT keeps an auto region awake while it is inside: inside the box, or anywhere under
// the region in the hierarchy. A player's avatar, a companion, a ghost that must keep haunting.
struct RegionOccupantState {
    SERIALIZED i32 enabled = 1000; // 0/1000 (world_region_set_occupant: saved)
};
static const FieldDef OCCUPANT_FIELDS[] = {
    { "enabled", 1000, 0, 1000, 1000 },
};
static void region_gate_dirty();
static void region_on_attach(i32, void* st) { static_cast<RegionState*>(st)->awake = 1; region_gate_dirty(); }

static const FieldDef MESH_FIELDS[] = {
    { "mesh", 0, 0, 0, 0, FIELD_STRING },
    { "tint_r", 1000, 0, 2000, 10 }, { "tint_g", 1000, 0, 2000, 10 },
    { "tint_b", 1000, 0, 2000, 10 },
    { "vis_scale", 1000, 100, 60000, 100 },
    { "visible", 1000, 0, 1000, 1000 },
    // Appended 2026-11-25: every scene written before reads back "" (the mesh's own
    // material) and 1000, which is exactly what it always drew.
    { "material", 0, 0, 0, 0, FIELD_STRING },
    { "cast_shadows", 1000, 0, 1000, 1000 },
    { "variant", 0, 0, 4095000, 1000 },
    { "scale_x", 1000, 10, 100000, 10 }, { "scale_y", 1000, 10, 100000, 10 },   // per-axis draw scale
    { "scale_z", 1000, 10, 100000, 10 },
    // material regions (appended 2026-11-28): -1 none
    { "variant2", -1000, -1000, 4094000, 1000 }, { "variant3", -1000, -1000, 4094000, 1000 },
};
static const FieldDef AUDIO_SOURCE_FIELDS[] = {
    { "clip", 0, 0, 0, 0, FIELD_STRING },
    { "volume", 1000, 0, 1000, 10 },
    { "pitch", 1000, 250, 4000, 10 },
    { "loop", 0, 0, 1000, 1000 },
    { "bus", 0, 0, 4000, 1000 },      // 0 sfx, 1 music, 2 ui, 3 voice, 4 ambience
    { "play_on_start", 0, 0, 1000, 1000 },
    // appended (a .bsb written before them loads with these defaults)
    { "loop_start", 0, 0, 3600000, 1 },
    { "loop_end", 0, 0, 3600000, 1 },
    { "spatial", 1000, 0, 1000, 1000 },
    { "ref_distance", 1000, 1, 100000000, 100 },
    { "max_distance", 100000000, 1, 100000000, 1000 },
    { "rolloff", 0, 0, 10000, 100 },
};
static constexpr u32 AUDIO_SOURCE_FIELD_COUNT = sizeof(AUDIO_SOURCE_FIELDS) / sizeof(AUDIO_SOURCE_FIELDS[0]);
static const FieldDef AUDIO_LISTENER_FIELDS[] = {
    { "enabled", 1000, 0, 1000, 1000 },
};

static const FieldDef SPRITE_FIELDS[] = {
    { "sprite", 0, 0, 0, 0, FIELD_STRING },
    { "tint_r", 1000, 0, 1000, 10 }, { "tint_g", 1000, 0, 1000, 10 },
    { "tint_b", 1000, 0, 1000, 10 },
    { "size", 14000, 1000, 200000, 1000 },
    { "visible", 0, 0, 1000, 1000 },
    // 0 = measure me in screen pixels (use `size`). APPENDED, so every scene
    // written before it reads back as 0 and behaves exactly as it always did.
    // A world-measured sprite may be kilometres wide: 200 m was the old cap.
    { "world_size", 0, 0, 8000000, 100 },
    // DRAW ORDER. A COUNT, not a milli value — the step is 1 and 3 means 3.
    // The range is Godot's z_index range (+/-4096) rather than an i32's, for
    // the reason the collider's radius range gives: the editor draws a bounded
    // field as a slider across [min, max], and a slider across two billion is
    // decoration. Appended; default 0 is today's behaviour.
    { "order", 0, -4096, 4096, 1 },
    // Tiling and the disc (see SpriteRendererState). Appended; 0 = off.
    { "tile", 0, 0, 1000000, 100 },
    { "disc", 0, 0, 1000, 1000 },
    { "rim", 0, 0, 1000000, 100 },
    { "rim_r", 0, 0, 1000, 10 }, { "rim_g", 0, 0, 1000, 10 }, { "rim_b", 0, 0, 1000, 10 },
    // height / width to draw at (see SpriteRendererState::aspect). Appended; 0 = the art's own.
    { "aspect", 0, 0, 20000, 10 },
};
static const FieldDef CAM_FIELDS[] = {
    { "enabled", 0, 0, 1000, 1000 },
    { "player", 0, 0, 3000, 1000 },
    { "dist", 26000, 0, 400000, 1000 },
    { "height", 6000, -100000, 100000, 1000 },
    // APPENDED: the lens (0 = inherit), presentation — see CameraCompState
    { "fov", 0, 0, 170000, 1000 },
    { "near", 0, 0, 10000000, 10 },
    { "far", 0, 0, 2000000000, 1000 },
};

// Mirror the authored flag into the runtime one. Hooked to attach and to any
// write of the authored field, so loading a scene, typing in the inspector and
// an MCP/REST component.set all land the same way.
static void mesh_sync_shown(i32, void* st) {
    auto* m = static_cast<MeshRendererState*>(st);
    m->shown = m->visible;
    m->rt_r = m->tint_r; m->rt_g = m->tint_g; m->rt_b = m->tint_b;
    m->rt_material = m->material;
}
// NOTE, since the thing that used to be here was a good idea and is simply no
// longer needed: a `field_index_of` looked "visible" up in each FieldDef table
// and cached its index, on the principle that a field index must never be a
// literal — a second copy of a layout is how the icon buffer got scrambled. The
// change hooks below stopped asking WHICH field moved and now re-sync from the
// authored values whatever changed, so the two cached indices were written once
// and never read again. Removed rather than silenced; if a hook ever needs to
// discriminate on a field again, resolve it from the table then, the same way.

static void mesh_field_changed(i32 e, void* st, u32) {
    mesh_sync_shown(e, st);   // re-instance from the authored values
}
static void sprite_sync_shown(i32, void* st) {
    auto* sp = static_cast<SpriteRendererState*>(st);
    sp->shown = sp->visible;
    sp->rt_r = sp->tint_r; sp->rt_g = sp->tint_g; sp->rt_b = sp->tint_b;
    sp->rt_sprite = sp->sprite_idx;
}
static void sprite_field_changed(i32 e, void* st, u32) {
    sprite_sync_shown(e, st);
}

// Voice requests the shell picks up next frame. A ring, not a growing list:
// audio is presentation and dropping the oldest request under a flood is the
// right failure, not unbounded memory.
//
// An event carries an OP in its last float, because "stop that entity's voice"
// has to travel the same road as "start one". Before this the queue could only
// say start: world_audio_stop() set the component's `playing` flag and nothing
// downstream ever heard about it, so a LOOPING source could be started and
// never silenced. A one-shot ends by itself and never noticed; a looping one
// plays until the tab closes, and two scenes in a row each starting their own
// music would stack them forever. The op is last so that appending it did not
// move any existing offset, and the shells read the stride from
// bliss_audio_event_stride() rather than a literal, so nothing had to be
// renumbered.
// FADE (float 9, seconds) was appended for music that crossfades: a play with a
// fade starts silent and ramps to its volume, a stop with a fade ramps down and
// then stops. 0 is the old behaviour, so a shell that reads only nine floats
// (the stride is exported) still plays and stops correctly, just without ramps.
// RECORD v3 (2026-11, the audio gaps): appended again, never moved —
//   0 entity  1 clip  2 vol  3 pitch  4 bus  5 loop  6 x  7 z  8 op  9 fade(s)
//  10 y  11 loop_start(s)  12 loop_end(s)  13 group  14 spatial  15 ref  16 max  17 rolloff
// Ops: PLAY, STOP, VOLUME (a live voice's gain → vol over `fade`), CLIP (a fire-and-forget
// one-shot NAMED in bliss_audio_event_name — no object, no AudioSource, nothing in the sim),
// DUCK (bus `bus`'s game gain → vol over `fade`: ducking, never saved). A PLAY with a group
// id > 0 belongs to a start group: the shell starts every member at one instant, once all
// their clips are decoded (stems that must not drift).
// RECORD v4 (2026-11-26, rooms): 18 region — the room (Region entity) the sound is IN, -1 none.
// The shell hears a room's voices only while that room is awake and (when the listener is in a
// room) only in the listener's room; a voice with an object re-asks each frame (it may be carried
// through a portal). docs/portals.md.
// LOOPING CLIPS (2026-11-28): a CLIP with loop (5) set and entity (0) <= -2 is a looping clip
// with a HANDLE (world_audio_loop_clip): the shell files it under that key (-1 - handle), so a
// STOP, a VOLUME or a MOVE naming the key reaches it. MOVE (op 5) carries 6/10/7 x y z and 18 room.
static constexpr u32 AUDIO_EVENT_FLOATS = 19;
static constexpr u32 AUDIO_EVENT_CAP = 128;
static constexpr float AUDIO_OP_PLAY = 0.f;
static constexpr float AUDIO_OP_STOP = 1.f;
static constexpr float AUDIO_OP_VOLUME = 2.f;
static constexpr float AUDIO_OP_CLIP = 3.f;
static constexpr float AUDIO_OP_DUCK = 4.f;
static constexpr float AUDIO_OP_MOVE = 5.f;
static constexpr float AUDIO_OP_SHOT = 6.f;      // one long sound held by its handle (world_audio_shot_2d): named, key in 0
static constexpr float AUDIO_OP_PAUSE = 7.f;     // ...held where it is, over `fade`
static constexpr float AUDIO_OP_RESUME = 8.f;    // ...on again, from loop_start (11) seconds, or where it was (-1)
static float g_audio_events[AUDIO_EVENT_CAP * AUDIO_EVENT_FLOATS];
static u32 g_audio_event_count = 0;
// A one-shot's clip NAME, per event slot. Not the data table: interning a presentation
// string there would shift the index the next SIM string gets, and string-table indices
// live in hashed component state — one peer's footstep would desync the session.
static constexpr u32 AUDIO_NAME_MAX = 64;
static char g_audio_event_names[AUDIO_EVENT_CAP][AUDIO_NAME_MAX];
static u32 g_audio_group_next = 0;       // start groups: a presentation counter
// LOOPING CLIPS WITH A HANDLE (world_audio_loop_clip): every loop the game has asked for and not
// stopped, as the record that starts it. Presentation, like the queue: never hashed, never saved,
// never on the wire. Kept so a loop asked for while the browser's autoplay gate was shut is asked
// again (bliss_audio_replay_loops); forgotten when the world is rebuilt (scene_new).
static constexpr u32 AUDIO_CLIP_LOOP_CAP = 64;
struct AudioClipLoop {
    i32 handle;
    float rec[AUDIO_EVENT_FLOATS];
    char name[AUDIO_NAME_MAX];
};
static AudioClipLoop g_audio_clip_loops[AUDIO_CLIP_LOOP_CAP];
static u32 g_audio_clip_loop_count = 0;
static i32 g_audio_clip_next = 0;        // handles: a presentation counter, never reset

// LONG SOUNDS HELD BY A HANDLE (world_audio_shot_2d): what the game asked for and what the shell last said of each
// (bliss_audio_shot_note). Presentation, like the loops above; their handles come from the same counter.
static constexpr u32 AUDIO_SHOT_CAP = 8;
struct AudioShot { i32 handle = 0, state = 0, ms = 0; bool paused = false; };
static AudioShot g_audio_shots[AUDIO_SHOT_CAP];

// Muted is ENGINE state, persisted by the shell. It lives here rather than
// purely in JavaScript because game code has to be able to read and toggle it:
// a mute button is a game's UI, and its label has to agree with the setting. It
// is presentation, so like everything else in this block it is not hashed and
// never reaches the wire. Two peers may disagree about it forever.
static i32 g_audio_muted = 0;

static u32 g_audio_replay_skipped = 0;   // one-shots not queued during catch-up (diagnostics, tests)
static float* audio_slot() {
    if (g_audio_event_count >= AUDIO_EVENT_CAP) return nullptr;
    float* o = g_audio_events + g_audio_event_count * AUDIO_EVENT_FLOATS;
    for (u32 i = 0; i < AUDIO_EVENT_FLOATS; ++i) o[i] = 0.f;
    o[18] = -1.f;                        // no room
    g_audio_event_names[g_audio_event_count][0] = 0;
    return o;
}
// A PEER CATCHING UP (a late joiner replaying the host's stream, a resynced member) runs up
// to 48 ticks a frame. Every one-shot those ticks asked for is the PAST — a door that closed
// seconds ago, forty footsteps at once — and played in one frame it is a burst that also
// overflows the queue. So while the session is behind, one-shots asked from inside a tick
// are not queued. Loops are: they are state ("the music is on"), and a loop started during
// the replay must be sounding when it ends. Stops, volumes and ducks always pass. Audio is
// presentation, so dropping a sound never touches the sim.
static bool audio_replaying();
// ROOMS. A DORMANT ROOM is not heard (regions: its loops stop and resume with it, its one-shots
// are dropped), and every sound carries the room it is IN (record field 18; portals.inc) so the shell
// hears a room only from inside it.
static bool region_gate();                // regions (below): a dormant room is not heard
static void parked_clear();               // regions (below): residency's parked objects
static void residency_clear();            // residency.inc
static u64 residency_region_digest(i32 region);   // residency.inc: a stored room's record digest (0: resident)
static int T_ANIMATOR = -1;                     // render_anim.inc (skeletal animation)
// SKELETAL ANIMATION (render_anim.inc, docs/animation.md): the Animator, its display clock,
// the per-frame list the shell poses from, and its part in the shadow cache
static void anim_register();
static void anim_frame(double dt_ms);
static void anim_begin_list();
static void anim_pack(u32 slot, i32 e);
static void anim_mix_hashes(u64* inst_hash, u32 ninst);
// ATTACHING (render_attach.inc, docs/animation.md ▸ Attaching): an object drawn at another's
// joint or socket; presentation, placed while the instance list is built
static void attach_register();
// SPELL AND MAGIC EFFECTS (render_fx.inc): flashes, gutters, directed bursts, heat shimmer
static void fx_register();
// A REGION'S GRADE (render_region_grade.inc): grades the day's ambient, exposure and fog in one room
static void region_grade_register();
static void attach_begin_list();
static void attach_note_slot(i32 e, u32 slot);
static void attach_place_all();
static void attach_mix_hashes(u64* inst_hash, u32 ninst);
static bool region_frozen(i32 e);
static i32 region_containing(i32 e);
static i32 region_at_point(const Vec3fp& p);
static bool region_awake(i32 r);
static u32 g_audio_dormant_skipped = 0;
static void audio_emit(i32 e, const AudioSourceState* a, float fade_s = 0.f, u32 group = 0) {
    if (a->loop <= 500 && audio_replaying()) { ++g_audio_replay_skipped; return; }
    if (region_gate() && region_frozen(e)) {   // a loop resumes when its region wakes
        if (a->loop <= 500) ++g_audio_dormant_skipped;
        return;
    }
    const i32 region = region_containing(e);
    float* o = audio_slot();
    if (!o) return;
    o[18] = float(region);
    const Transform& w = g_entities.world(e);
    o[0] = float(e);
    o[1] = float(a->clip_idx);
    o[2] = float(a->live_volume > 0 ? a->live_volume - 1 : a->volume) / 1000.f;
    o[3] = float(a->pitch) / 1000.f;
    // BUS IS MILLI LIKE EVERY OTHER FIELD HERE, and was the one that forgot to
    // say so. Its FieldDef is { "bus", 0, 0, 2000, 1000 }: three legal values,
    // 0 / 1000 / 2000, meaning sfx / music / ui — the same milli convention as
    // volume and pitch, which both divide on the way out. This did not, so it
    // shipped 1000 for "music", and the shell clamps the index to 0..2, so
    // music arrived on bus 2 and ui on bus 2 as well. Only sfx, which is zero,
    // came out where it was sent.
    //
    // Invisible until now for the reason such things usually are: all three
    // buses default to gain 1, so the wrong bus sounds exactly like the right
    // one. It becomes audible the moment anybody uses a bus for what buses are
    // for — ducking music under a cue, muting UI.
    o[4] = float(a->bus) / 1000.f;
    o[5] = a->loop > 500 ? 1.f : 0.f;
    o[6] = w.pos.x.to_float_presentation_only();
    o[7] = w.pos.z.to_float_presentation_only();
    o[8] = AUDIO_OP_PLAY;
    o[9] = fade_s;
    o[10] = w.pos.y.to_float_presentation_only();
    o[11] = float(a->loop_start) / 1000.f;
    o[12] = float(a->loop_end) / 1000.f;
    o[13] = float(group);
    o[14] = a->spatial > 500 ? 1.f : 0.f;
    o[15] = float(a->ref_distance) / 1000.f;
    o[16] = float(a->max_distance) / 1000.f;
    o[17] = float(a->rolloff) / 1000.f;
    ++g_audio_event_count;
}

static void audio_emit_stop(i32 e, float fade_s = 0.f) {
    float* o = audio_slot();
    if (!o) return;
    o[0] = float(e);
    o[8] = AUDIO_OP_STOP;
    o[9] = fade_s;
    ++g_audio_event_count;
}

static void audio_on_start(i32 e, void* st) {
    auto* a = static_cast<AudioSourceState*>(st);
    if (a->play_on_start <= 500) return;
    a->playing = 1000;
    audio_emit(e, a);
    // Whether this may run at all while an editor holds the scene is decided by
    // `start_needs_game` at registration, not here — see the note there and in
    // ComponentSystem::tick_all. Deciding it here does not work, because the
    // pool has already marked the instance started by the time this is called.
}

static void portals_register();   // portals.inc: Portal, AudioReverb, Follower
static void register_engine_components() {
    ComponentTypeDef mesh{};
    mesh.name = "MeshRenderer";
    mesh.fields = MESH_FIELDS; mesh.field_count = sizeof(MESH_FIELDS) / sizeof(MESH_FIELDS[0]);
    mesh.state_size = sizeof(MeshRendererState);
    mesh.capacity = RENDER_CAP;
    mesh.on_attach = &mesh_sync_shown;
    mesh.on_field_changed = &mesh_field_changed;
    T_MESH = g_comps.register_type(mesh);

    // NOT sim_hashed: a sprite is presentation. Its visibility depends on where
    // each player's camera is, so folding it into the tick hash would make two
    // peers looking at different things disagree about the sim.
    ComponentTypeDef sprite{};
    sprite.name = "SpriteRenderer";
    sprite.fields = SPRITE_FIELDS; sprite.field_count = 15;
    sprite.state_size = sizeof(SpriteRendererState);
    sprite.capacity = RENDER_CAP;
    sprite.on_attach = &sprite_sync_shown;
    sprite.on_field_changed = &sprite_field_changed;
    T_SPRITE = g_comps.register_type(sprite);

    ComponentTypeDef aud{};
    aud.name = "AudioSource";
    aud.fields = AUDIO_SOURCE_FIELDS; aud.field_count = AUDIO_SOURCE_FIELD_COUNT;
    aud.state_size = sizeof(AudioSourceState);
    aud.capacity = 512;
    aud.on_start = &audio_on_start;
    // The line that used to be here said "never runs in an editor: see
    // tick_all", which was a premise stated as a fact about the world — the
    // same shape of mistake as the tint comment in §5b of the port status.
    // tick_all skips `!game_ticks_ && is_game_type(t)`, and AudioSource is an
    // ENGINE type, so its on_start ran on every scene load in the editor. The
    // sentence read as true only for as long as nothing authored
    // play_on_start on an engine component — which nothing did until a scene
    // started carrying its own music, and then opening a level in the editor
    // began playing it unbidden. This flag is what makes the sentence true.
    aud.start_needs_game = true;
    T_AUDIO = g_comps.register_type(aud);

    ComponentTypeDef lis{};
    lis.name = "AudioListener";
    lis.fields = AUDIO_LISTENER_FIELDS; lis.field_count = 1;
    lis.state_size = sizeof(AudioListenerState);
    lis.capacity = 8;
    T_LISTENER = g_comps.register_type(lis);

    ComponentTypeDef cam{};
    cam.name = "Camera";
    cam.fields = CAM_FIELDS; cam.field_count = 7;
    cam.state_size = sizeof(CameraCompState);
    cam.capacity = 16;
    cam.sim_hashed = true;
    // the lens is presentation: each client may set its own, and on_frame may change it
    cam.hashed_bytes = u32(offsetof(CameraCompState, fov));
    T_CAMERA = g_comps.register_type(cam);

    // Registered LAST of the engine's types, immediately before the mark. New
    // engine components APPEND: registration order is part of the serialized
    // contract (a snapshot restores instances type-by-type in this order and checks
    // the names line up), and inserting one in the middle would renumber every
    // type after it. sim_hashed, because collision moves objects — a peer that
    // disagreed about a contact would silently be playing a different game.
    ComponentTypeDef col{};
    col.name = "Collider";
    col.fields = COLLIDER_FIELDS; col.field_count = 7;
    col.state_size = sizeof(ColliderState);
    col.capacity = COLLIDER_CAP;
    col.sim_hashed = true;
    T_COLLIDER = g_comps.register_type(col);

    // THE ADVANCED MODEL'S TWO (2026-11-25), APPENDED after Collider for the reason Collider was:
    // registration order is serialized contract. Hashed only once an instance exists, so a scene
    // that never uses them — every scene before them — hashes exactly as it always did.
    ComponentTypeDef rb{};
    rb.name = "RigidBody";
    rb.fields = RIGIDBODY_FIELDS; rb.field_count = 10;
    rb.state_size = sizeof(RigidBodyState);
    rb.capacity = COLLIDER_CAP;
    rb.sim_hashed = true;
    rb.hash_only_if_present = true;
    rb.hash_words = true;                   // a level of them hashes every tick (2026-11-26)
    rb.on_attach = &rigidbody_on_attach;
    rb.on_field_changed = &rigidbody_field_changed;
    T_RIGIDBODY = g_comps.register_type(rb);

    ComponentTypeDef jt{};
    jt.name = "Joint";
    jt.fields = JOINT_FIELDS; jt.field_count = 9;
    jt.state_size = sizeof(JointState);
    jt.capacity = 256;
    jt.sim_hashed = true;
    jt.hash_only_if_present = true;
    jt.hash_words = true;
    jt.on_attach = &joint_on_attach;
    T_JOINT = g_comps.register_type(jt);

    ComponentTypeDef ch{};
    ch.name = "ConvexHull";
    ch.fields = CONVEXHULL_FIELDS; ch.field_count = 1;
    ch.state_size = sizeof(ConvexHullState);
    ch.capacity = COLLIDER_CAP;
    ch.sim_hashed = true;
    ch.hash_only_if_present = true;
    ch.on_field_changed = &q_edit_hook;       // the query world rebuilds (THE QUERY WORLD, KEPT)
    T_CONVEXHULL = g_comps.register_type(ch);

    // REGIONS (2026-11-26), appended for the same reason. Which rooms are awake is simulation.
    ComponentTypeDef rg{};
    rg.name = "Region";
    rg.fields = REGION_FIELDS; rg.field_count = sizeof(REGION_FIELDS) / sizeof(REGION_FIELDS[0]);
    rg.state_size = sizeof(RegionState);
    rg.capacity = 256;
    rg.sim_hashed = true;
    rg.hash_only_if_present = true;
    rg.on_attach = &region_on_attach;
    T_REGION = g_comps.register_type(rg);

    ComponentTypeDef oc{};
    oc.name = "RegionOccupant";
    oc.fields = OCCUPANT_FIELDS; oc.field_count = 1;
    oc.state_size = sizeof(RegionOccupantState);
    oc.capacity = 64;
    oc.sim_hashed = true;
    oc.hash_only_if_present = true;
    T_OCCUPANT = g_comps.register_type(oc);

    // ROOMS (2026-11-26, portals.inc): Portal and AudioReverb, appended after the regions.
    portals_register();
    // ANIMATION (2026-11-26, render_anim.inc): Animator, appended after the rooms. Presentation.
    anim_register();
    // ATTACH (2026-11-26, render_attach.inc): drawn at another object's socket. Presentation.
    attach_register();
    // HEAT SHIMMER (2026-11-28, render_fx.inc): presentation
    fx_register();
    // REGION GRADE (2026-11-28, render_region_grade.inc): a room's grade of the day's light. Presentation.
    region_grade_register();
    // COLLIDER OFFSET (2026-11-28), appended last: an empty pool hashes nothing (hash_only_if_present),
    // so every world without one keeps its hashes
    ComponentTypeDef co{};
    co.name = "ColliderOffset";
    co.fields = COLLIDEROFFSET_FIELDS; co.field_count = 3;
    co.state_size = sizeof(ColliderOffsetState);
    co.capacity = COLLIDER_CAP;
    co.sim_hashed = true;
    co.hash_only_if_present = true;
    co.on_field_changed = &q_edit_hook;
    T_COLLIDEROFFSET = g_comps.register_type(co);
}

// ---- pending command queue --------------------------------------------------
// type 0 move, 1 stop, 2 camera pose, 3 direct flight, 4 GAME command,
// 5 NET membership (engine: op = LockstepSession::MEMBER_JOIN/LEAVE, entity = the slot;
//   honoured only from the host's blob — docs/networking.md ▸ Drop-in sessions)
static constexpr u8 CMD_NET_MEMBER = 5;
// 6 PORTAL (portals.inc): entity = the body going through, x = the portal, y z qx qy qz qw = up to
//   six objects it carries (-1 = none). Laid out on the wire exactly like a game command.
static constexpr u8 CMD_PORTAL = 6;
struct PendingCmd { i32 entity; i32 x, y, z; i32 qx, qy, qz, qw; u8 type; u8 op; };
static PendingCmd g_pending[2048];
static u32 g_pending_count = 0;

static LockstepSession g_net;
static bool g_in_sim_ticks_fwd();
// REPLAYING: from a join or resync package, or any frame that ran extra catch-up ticks,
// until the first frame that did not. A hysteresis rather than `behind()` asked per tick:
// each replay frame catches up to what has been fed so far, so its LAST ticks are never
// "behind", and a per-tick test still played one sound per frame across the whole backlog.
static bool g_net_replaying = false;
static bool audio_replaying() {
    // checked only for a one-shot asked from inside the sim
    return g_net_replaying && g_net.active() && g_in_sim_ticks_fwd();
}
static u64 g_hash_ring_tick[64], g_hash_ring_val[64];
// THE WORLD CAME FROM ANOTHER PEER. Set when a join package replaced this process's world;
// cleared by anything that builds a world of its own (scene_new — but not the restore inside
// the package load, which sets it after). While set the file store refuses writes: the world
// running here is the HOST's, and a joiner's autosave would otherwise write the host's game
// over the joiner's own save. world_net_foreign_world / world_net_allow_joiner_files.
static bool g_world_foreign = false;
static bool g_joiner_files_allowed = false;
// SCENE REQUESTS INSIDE A SESSION (additive load / unload: "one scene, many rooms").
// A request is performed by the SHELL, which may have to fetch bytes, so on its own it
// would land at whatever tick the bytes happened to arrive — a different tick on every
// peer. So in a session a request made while a tick executes HOLDS this peer's next tick
// until the shell says the batch is performed (bliss_scene_requests_settled). Every peer
// made the same request at the same tick, so every peer applies it between the same two
// ticks, however long its own fetch took; lockstep gating keeps the others in step.
static bool g_in_sim_ticks = false;   // between the first tick of a frame and the end of its ticks
static bool g_in_sim_ticks_fwd() { return g_in_sim_ticks; }
static bool g_scene_hold = false;
// the input delay a session opened here uses (project.json net_input_delay_ticks)
static int g_net_delay_default = 2;
// SESSION RULES (docs/networking.md ▸ Session rules). Why each slot last left (0 goodbye, 1 its
// connection was lost), set at the leave's tick from the command, so it is the same on every peer
// inside the peer hook; and whether the session's HOST holds its sim (the shell's word on a
// joiner: bliss_net_shell_host_paused), for a "paused by the host" banner.
static u8 g_net_leave_reason[4] = { 0, 0, 0, 0 };
static bool g_net_host_paused = false;
// PAUSE ONLY ALONE (the design ruling, 2026-11-29: "hosts pause menu pauses no-one, everything
// continues while the host's pause menu is up if there are other players. Only pause the game
// properly if the player is alone"). A joiner is never alone (the host is there, even before its
// own admission). A host has others when the roster has more than itself, a membership is pending,
// or its shell is bringing a joiner in (bliss_net_shell_arriving: from the package on, before the
// engine's roster knows).
static int g_net_shell_arriving = 0;
static bool g_sim_held = false;   // world_set_sim_paused: frames run, ticks do not
static bool net_others_present() {
    if (!g_net.active()) return false;
    if (!g_net.is_host()) return true;
    return g_net.member_count() > 1 || g_net.pending_membership() || g_net_shell_arriving > 0;
}
static void net_release_hold_if_shared() {
    if (!g_sim_held || !net_others_present()) return;
    g_sim_held = false;
    std::printf("[bliss] sim hold released: another player is here (a pause holds only alone)\n");
}

// A COMMAND ON THE WIRE: [type u8][entity i32][...]. The entity was 16 bits until 2026-11-30: a
// world past 65,535 objects (the re-cut dense scene, 172k) sent every command for a body above that to a
// truncated id, in sessions only (solo commands are not serialized), so nothing a player did took
// effect while anyone else was in, and every peer agreed on it. 32 bits, so -1 survives too.
static constexpr u32 CMD_HEAD = 5;
static u32 cmd_serialize(const PendingCmd& c, u8* out) {
    auto wi = [](u8* p, i32 v) {
        p[0] = u8(v); p[1] = u8(v >> 8); p[2] = u8(v >> 16); p[3] = u8(v >> 24);
    };
    out[0] = c.type;
    wi(out + 1, c.entity);
    u32 n = CMD_HEAD;
    if (c.type == 4 || c.type == CMD_PORTAL) {
        // op + a full pose payload. Wide enough that every game verb fits down
        // this one channel, so the engine needs no verbs of its own.
        out[n++] = c.op;
        wi(out + n, c.x);      wi(out + n + 4, c.y);
        wi(out + n + 8, c.z);  wi(out + n + 12, c.qx);
        wi(out + n + 16, c.qy); wi(out + n + 20, c.qz);
        wi(out + n + 24, c.qw);
        return n + 28;
    }
    if (c.type == CMD_NET_MEMBER) { out[n++] = c.op; return n; }
    if (c.type == 2) {                     // camera pose: engine's own verb
        wi(out + n, c.x); wi(out + n + 4, c.y); wi(out + n + 8, c.z); n += 12;
        wi(out + n, c.qx); wi(out + n + 4, c.qy);
        wi(out + n + 8, c.qz); wi(out + n + 12, c.qw); n += 16;
    }
    return n;
}
static bool cmd_deserialize(const u8* p, u32 avail, PendingCmd& c, u32* used) {
    auto ri = [](const u8* q) {
        return i32(u32(q[0]) | (u32(q[1]) << 8) | (u32(q[2]) << 16) | (u32(q[3]) << 24));
    };
    if (avail < CMD_HEAD) return false;
    c = PendingCmd{};
    c.type = p[0];
    c.entity = ri(p + 1);
    c.qw = 1000;
    u32 n = CMD_HEAD;
    if (c.type == 4 || c.type == CMD_PORTAL) {
        if (avail < n + 29) return false;
        c.op = p[n++];
        c.x  = ri(p + n);      c.y  = ri(p + n + 4);
        c.z  = ri(p + n + 8);  c.qx = ri(p + n + 12);
        c.qy = ri(p + n + 16); c.qz = ri(p + n + 20);
        c.qw = ri(p + n + 24);
        *used = n + 28;
        return true;
    }
    if (c.type == CMD_NET_MEMBER) {
        if (avail < n + 1) return false;
        c.op = p[n++];
        *used = n;
        return true;
    }
    if (c.type != 2) return false;         // camera pose + membership are the engine's verbs
    {
        if (avail < n + 12) return false;
        c.x = ri(p + n); c.y = ri(p + n + 4); c.z = ri(p + n + 8); n += 12;
    }
    {
        if (avail < n + 16) return false;
        c.qx = ri(p + n); c.qy = ri(p + n + 4);
        c.qz = ri(p + n + 8); c.qw = ri(p + n + 12); n += 16;
    }
    *used = n;
    return true;
}

static void submit_cmd(const PendingCmd& c) {
    if (g_net.active()) {
        u8 buf[64];   // widest is a game command: 5 (type, entity) + op + 7 ints
        u32 n = cmd_serialize(c, buf);
        g_net.queue_local(buf, n);
        return;
    }
    if (g_pending_count >= 2048) return;
    g_pending[g_pending_count++] = c;
}

// ---- helpers ----------------------------------------------------------------
static i32 fp_to_milli(fp v) {
    return i32((__int128(v.raw) * 1000 + (i64(1) << 31)) >> 32);
}
static Vec3fp world_to_parent_local(i32 parent, const Vec3fp& w) {
    const Transform& p = g_entities.world(parent);
    Vec3fp v = q_rotate(q_conjugate(p.rot), w - p.pos);
    if (!(p.scale == fp_one) && p.scale.raw != 0)
        v = { v.x / p.scale, v.y / p.scale, v.z / p.scale };
    return v;
}

// ---- SPRITE interpolation (presentation) -------------------------------------
// Sprites used to be drawn at the raw sim pose: 30 Hz steps on a 60 or 144 Hz display,
// uneven frame to frame, and a follow camera placed on the same raw pose stepped with
// them — everything on screen judders ("the player's ring is jittery"). Each sprite's
// world pose is cached at the END of every sim tick (after the game has moved things),
// keyed by entity, and drawn blended between the last two by the frame's interp alpha.
// A pose that changed OUTSIDE a tick (an editor drag, a scene load, a teleport by a
// shell) no longer matches its cache and is drawn raw, so nothing ever lags an edit.
// The cache is rolled on the first FRAME after a sim tick (world transforms are only
// all current by then), not inside the tick.
static u64 g_spr_seen_tick = ~u64(0);
static void ensure_sprite_cache();
static float (*g_spr_prev)[7] = nullptr;   // ENTITY_CAP rows (alloc_cap_buffers)
static float (*g_spr_curr)[7] = nullptr;
static u64* g_spr_stamp = nullptr;
static u64 g_spr_tick = 0;

static void pose_floats(const Transform& w, float* c) {
    c[0] = w.pos.x.to_float_presentation_only(); c[1] = w.pos.y.to_float_presentation_only();
    c[2] = w.pos.z.to_float_presentation_only();
    c[3] = w.rot.x.to_float_presentation_only(); c[4] = w.rot.y.to_float_presentation_only();
    c[5] = w.rot.z.to_float_presentation_only(); c[6] = w.rot.w.to_float_presentation_only();
}
static void cache_sprite_poses();
// The pose to draw entity `e` at this frame: blended when its cache is this tick's and
// still describes where it is; otherwise the raw pose. Returns false for "raw".
static bool sprite_render_pose(i32 e, float* out) {
    if (e < 0 || u32(e) >= ENTITY_CAP || g_spr_stamp[e] != g_spr_tick || g_spr_tick == 0) return false;
    float now[7]; pose_floats(g_entities.world(e), now);
    const float* b = g_spr_curr[e];
    for (int k = 0; k < 7; ++k) if (now[k] != b[k]) return false;   // moved since the tick: draw it where it is
    const float* a = g_spr_prev[e];
    float alpha = float(g_engine.interp_alpha());
    if (alpha < 0.f) alpha = 0.f;
    if (alpha > 1.f) alpha = 1.f;
    for (int k = 0; k < 3; ++k) out[k] = a[k] + (b[k] - a[k]) * alpha;
    const float dot = a[3] * b[3] + a[4] * b[4] + a[5] * b[5] + a[6] * b[6];
    const float sign = dot < 0 ? -1.f : 1.f;
    float ql = 0;
    for (int k = 3; k < 7; ++k) { out[k] = a[k] + (b[k] * sign - a[k]) * alpha; ql += out[k] * out[k]; }
    ql = ql > 0 ? 1.f / std::sqrt(ql) : 0.f;
    for (int k = 3; k < 7; ++k) out[k] *= ql;
    return true;
}

// THE PRE-2026-11-28 PATHS, for bliss_smoke --web-perf: true makes every "only what changed"
// shortcut below (the gate's memo, the entity view and render floats from the change log, the
// partial roll, the awake-mesh list) take the full walk it replaced, so the test can hold the two
// to the same bytes and the same tick hashes. Never set outside that test.
static bool g_full_walks = false;

// ---- interpolation caches (presentation) ------------------------------------
// keyed by MeshRenderer instance index; pos3 + quat4 world floats per tick
static float (*g_world_prev)[7] = nullptr;  // RENDER_CAP rows (alloc_cap_buffers)
static float (*g_world_curr)[7] = nullptr;
// what each row was last filled from: the object, and the compose that last changed its world
// (EntityPool::world_stamp). A row whose object's world has not changed since is left alone.
static i32* g_world_row_ent = nullptr;       // RENDER_CAP
static u32* g_world_row_stamp = nullptr;     // RENDER_CAP
// WHAT A FRAME MOVED IS DRAWN WHERE IT IS (2026-12-16), as sprites and tracked objects already were. These rows are
// filled in the tick, so a mesh a frame hook moves (what hangs at a first-person eye) was drawn between its places at
// the last two ticks: ~95 mm behind at a walk, by an amount that changed with every frame's length (bliss_smoke
// --frame-moved). A world composed after the tick's last compose was moved by a frame: it is drawn raw. The row
// remembers the object (g_world_row_framed), and the next tick's roll starts its blend where it stands, so an object
// that stops does not slide back to an older tick's place.
static i32* g_world_row_framed = nullptr;    // RENDER_CAP; the entity, or 0
static u32 g_tick_composed = 0;              // EntityPool::compose_count after the tick's last compose
static bool frame_moved(u32 row, i32 e) {
    if (i32(g_entities.world_stamp(e) - g_tick_composed) <= 0) return false;
    g_world_row_framed[row] = e;
    return true;
}
// ONLY WHAT MOVED (web perf, 2026-11-28). The tick's roll (prev = curr) was a copy of every row
// and the refresh a walk over every MeshRenderer: 41k rows, each twice a tick, to find the few
// hundred that moved. Now:
//  - the refresh visits the objects the EntityPool's CHANGE LOG names since it last looked (their
//    rows by instance index), and walks everything as before whenever that cannot be trusted — a
//    first pass, init_prev, a teleport snap, the tree's structure, the pools' layout or the
//    MeshRenderer count moved, or the log overran;
//  - every row whose curr it writes is listed, and the roll copies only those (and rows past the
//    count it last rolled), or every row when the list overran. The result is the full pass's.
static constexpr u32 ROWS_MOVED_MAX = 8192;
static u32* g_rows_moved = nullptr;          // ROWS_MOVED_MAX (alloc_cap_buffers' neighbour: malloc)
static u32 g_rows_moved_n = 0, g_rows_rolled_n = 0;
static bool g_rows_moved_all = true;         // the list overran (or nothing rolled yet): copy all
static u64 g_cw_log = 0;                     // the change log position the refresh caught up to
static u32 g_cw_ver = 0, g_cw_layout = 0, g_cw_count = 0;
static bool g_cw_primed = false;
static u64 g_cw_walks = 0, g_cw_logged = 0, g_roll_full = 0, g_roll_rows = 0;
static void rows_moved_note(u32 i) {
    if (g_rows_moved_all) return;
    if (!g_rows_moved) g_rows_moved = static_cast<u32*>(std::malloc(sizeof(u32) * ROWS_MOVED_MAX));
    if (!g_rows_moved || g_rows_moved_n >= ROWS_MOVED_MAX) { g_rows_moved_all = true; return; }
    g_rows_moved[g_rows_moved_n++] = i;
}
// the tick's roll: prev = curr for every row below the MeshRenderer count
static void rows_roll() {
    const u32 n = g_comps.instance_count(u32(T_MESH));
    if (g_rows_moved_all || g_full_walks) {
        std::memcpy(g_world_prev, g_world_curr, sizeof(float) * 7 * n);
        ++g_roll_full;
    } else {
        for (u32 k = 0; k < g_rows_moved_n; ++k) {
            const u32 i = g_rows_moved[k];
            if (i < n) std::memcpy(g_world_prev[i], g_world_curr[i], sizeof(float) * 7);
        }
        if (n > g_rows_rolled_n)               // rows the last roll did not reach
            std::memcpy(g_world_prev[g_rows_rolled_n], g_world_curr[g_rows_rolled_n], sizeof(float) * 7 * (n - g_rows_rolled_n));
        g_roll_rows += g_rows_moved_n;
    }
    g_rows_moved_n = 0; g_rows_moved_all = false; g_rows_rolled_n = n;
}

// A LEAP, NOT A MOVE (the pose caches below): an object that covered more in one tick than anything travels (a jump
// drive, a respawn, a portal) starts its blend where it landed, instead of streaking there. A SPEED, so it means
// the same at any tick rate (it was metres a tick: the same jump blended at 60 Hz and not at 30).
static constexpr float LEAP_SPRITE_MPS = 400.f;    // sprites, lights, emitters, decals: 40 m a tick at 10 Hz
static constexpr float LEAP_TRACKED_MPS = 90.f;    // what world_render_pos tracks (a body, a camera): 3 m a tick at 30 Hz
static bool pose_leapt(const float* from, const float* to, float mps) {
    const float most = mps * float(g_engine.sim_dt_ms()) / 1000.f;
    const float dx = to[0] - from[0], dy = to[1] - from[1], dz = to[2] - from[2];
    return dx * dx + dy * dy + dz * dz > most * most;
}
static void ensure_sprite_cache() {
    if (g_engine.current_tick() == g_spr_seen_tick) return;    // rolled already for this tick
    BLISS_PROF_SCOPE("render.cache_sprites");
    g_spr_seen_tick = g_engine.current_tick();
    cache_sprite_poses();
}
static void light_cache_carriers();   // shell/render_lights.inc
namespace game { static void track_roll(); }   // world_render_pos's own cache (below, beside it, in namespace game)
static void cache_sprite_poses() {
    ++g_spr_tick;
    const u32 n = g_comps.instance_count(u32(T_SPRITE));
    for (u32 i = 0; i < n; ++i) {
        const i32 e = g_comps.instance_entity(u32(T_SPRITE), i);
        if (e < 0 || u32(e) >= ENTITY_CAP) continue;
        float c[7]; pose_floats(g_entities.world(e), c);
        float* cur = g_spr_curr[e]; float* prv = g_spr_prev[e];
        // fresh (not cached last tick) or a leap (a jump drive, a respawn): no blend from where it was
        const bool fresh = g_spr_stamp[e] != g_spr_tick - 1 || pose_leapt(cur, c, LEAP_SPRITE_MPS);
        for (int k = 0; k < 7; ++k) { prv[k] = fresh ? c[k] : cur[k]; cur[k] = c[k]; }
        g_spr_stamp[e] = g_spr_tick;
    }
    light_cache_carriers();           // lights blend between ticks exactly as sprites do
    game::track_roll();               // ...and what world_render_pos was asked about that draws nothing
}

// LOCAL PREDICTION (game code predicts its own player; docs/networking.md ▸ Local prediction): the project's
// switch (project.json "predict_local", default on) and the per-frame draw nudge (world_render_nudge)
static bool g_predict_local = true;
static constexpr u32 NUDGE_MAX = 8;
static i32 g_nudge_e[NUDGE_MAX];
static float g_nudge_d[NUDGE_MAX][3];
static u32 g_nudge_n = 0;
// the nudge for entity e (its own, or an ancestor's within 8 levels), or false
static bool nudge_of(i32 e, float* d) {
    if (!g_nudge_n) return false;
    for (i32 x = e, depth = 0; x > 0 && depth < 8 && g_entities.alive(x); x = g_entities.parent(x), ++depth)
        for (u32 k = 0; k < g_nudge_n; ++k) if (g_nudge_e[k] == x) { d[0] = g_nudge_d[k][0]; d[1] = g_nudge_d[k][1]; d[2] = g_nudge_d[k][2]; return true; }
    return false;
}
BLISS_DEV_EXPORT void bliss_set_predict_local(int on) { g_predict_local = on != 0; }
BLISS_EXPORT int bliss_predict_local() { return g_predict_local ? 1 : 0; }

// TELEPORTED THIS TICK (world_teleport): meshes at or under these arrive — their blend starts
// where they landed, not across the world from where they left. Presentation only; emptied by
// the cache roll that honours it. A ROOT entry means "everything" (more than 32 in one tick).
static i32 g_snap_roots[32];
static u32 g_snap_n = 0;
static bool snap_wanted(i32 e) {
    for (u32 s = 0; s < g_snap_n; ++s) {
        if (g_snap_roots[s] == 0) return true;
        for (i32 x = e; x > 0 && g_entities.alive(x); x = g_entities.parent(x)) if (x == g_snap_roots[s]) return true;
    }
    return false;
}

static void cache_world_row(u32 i, bool init_prev);
static void cache_world_floats(bool init_prev) {
    const u32 n = g_comps.instance_count(u32(T_MESH));
    const u64 nc = g_entities.change_count();
    if (!g_full_walks && !init_prev && !g_snap_n && g_cw_primed && g_entities.structure_version() == g_cw_ver &&
        g_comps.layout_version() == g_cw_layout && n == g_cw_count && nc - g_cw_log <= EntityPool::CHANGE_LOG) {
        // the objects whose world changed since the last refresh: their rows (the row's own
        // stamp check makes an object logged twice cost one compare)
        for (u64 k = g_cw_log; k < nc; ++k) {
            const i32 idx = g_comps.instance_index(u32(T_MESH), g_entities.changed_at(k));
            if (idx >= 0) cache_world_row(u32(idx), false);
        }
        ++g_cw_logged;
    } else {
        for (u32 i = 0; i < n; ++i) cache_world_row(i, init_prev);
        ++g_cw_walks;
    }
    g_cw_log = nc; g_cw_ver = g_entities.structure_version(); g_cw_layout = g_comps.layout_version();
    g_cw_count = n; g_cw_primed = true;
    if (init_prev) { g_rows_moved_n = 0; g_rows_moved_all = false; g_rows_rolled_n = n; g_tick_composed = g_entities.compose_count(); }   // prev = curr everywhere
    g_snap_n = 0;
}
BLISS_EXPORT double bliss_cache_world_stat(int which) {
    return double(which == 0 ? g_cw_logged : which == 1 ? g_cw_walks : which == 2 ? g_roll_full : g_roll_rows);
}
static void cache_world_row(u32 i, bool init_prev) {
    {
        i32 e = g_comps.instance_entity(u32(T_MESH), i);
        // the same object, its world unchanged since the row was filled: the row already holds
        // what this would write (a sleeping level's props are most of the rows)
        const u32 stamp = g_entities.world_stamp(e);
        if (!init_prev && stamp && g_world_row_ent[i] == e && g_world_row_stamp[i] == stamp) {
            if (g_snap_n && snap_wanted(e))
                for (int k = 0; k < 7; ++k) g_world_prev[i][k] = g_world_curr[i][k];
            return;
        }
        g_world_row_ent[i] = e;
        g_world_row_stamp[i] = stamp;
        const Transform& w = g_entities.world(e);
        float* c = g_world_curr[i];
        c[0] = w.pos.x.to_float_presentation_only();
        c[1] = w.pos.y.to_float_presentation_only();
        c[2] = w.pos.z.to_float_presentation_only();
        c[3] = w.rot.x.to_float_presentation_only();
        c[4] = w.rot.y.to_float_presentation_only();
        c[5] = w.rot.z.to_float_presentation_only();
        c[6] = w.rot.w.to_float_presentation_only();
        const bool framed = g_world_row_framed[i] == e;      // a frame put it there: drawn there since, so it starts there
        g_world_row_framed[i] = 0;
        if (init_prev || framed || (g_snap_n && snap_wanted(e)))
            for (int k = 0; k < 7; ++k) g_world_prev[i][k] = c[k];
        else rows_moved_note(i);             // prev differs from curr until the next roll
    }
}

// A SCENE LOAD MUST NOT LEAVE THE OLD SCENE'S RENDER LIST BEHIND. Defined with
// the render buffers below; declared here because scene_new needs it and sits
// above them. See render_lists_clear for what went wrong without it.
static void render_lists_clear();
static void audio_dormant_clear();   // render_stream.inc: the dormant AudioSources (world_audio_set_dormant)
static void prefetch_rooms_clear();  // ...and the rooms a game named (world_render_prefetch_region)

// ---- WHICH SCENES ARE LOADED ------------------------------------------------
// THE REGISTRY THAT MAKES ADDITIVE LOADING POSSIBLE. Until now the world WAS a
// scene: bliss_bsb_load replaced everything, so "what is loaded" needed no
// answer beyond g_scene_name. Loading a second scene on top of the first means
// the engine has to know which objects came from which file, because an unload
// has to remove exactly those and leave everything else standing.
//
// Unity's model, and the one every engine with this feature converges on:
// scenes are a SET, one of them may be marked as the one new objects belong to,
// and unloading is by scene rather than by object. This is the smallest thing
// that provides it.
//
// WHY ROOTS AND NOT A TAG PER ENTITY. An entity could carry a scene id, which
// is what Unity does; that costs two bytes on every entity in a pool sized for
// 8192 of them, and it has to be serialized into .bsb and snapshots, and it has to
// be maintained through every reparent. Recording each loaded scene's ROOT
// objects costs a fixed array and needs no format change, because a .bsb's
// objects form a forest whose roots are exactly the entries with parent serial
// 0. Destroying a root destroys its subtree, so the two are the same set.
//
// THE ONE THING THAT DOES NOT FOLLOW: an object REPARENTED across scenes at
// runtime moves with its new parent, so it is unloaded with the OTHER scene.
// That is the same answer Unity gives (SceneManager.MoveGameObjectToScene
// exists precisely because reparenting does not do it), and it is written down
// here rather than defended: cross-scene parenting is a thing a game does on
// purpose, and this is what it means.
static constexpr int SCENE_SLOTS = 8;
static constexpr int SCENE_ID_MAX = 64;
// SCENE_ROOTS_MAX is a project cap (above): a large scene keeps its regions at the root.
// `roots` points into a per-slot buffer that outlives every reset of the record.
struct LoadedScene {
    char id[SCENE_ID_MAX] = {};
    i32* roots = nullptr;
    i32 root_count = 0;
};
static i32* g_loaded_roots[SCENE_SLOTS];     // SCENE_ROOTS_MAX each (alloc_cap_buffers)
static void loaded_reset(int slot);
static LoadedScene g_loaded[SCENE_SLOTS];
static int g_loaded_count = 0;
static void loaded_reset(int slot) {
    g_loaded[slot] = LoadedScene{};
    g_loaded[slot].roots = g_loaded_roots[slot];
}

static int loaded_find(const char* id) {
    if (!id || !id[0]) return -1;
    for (int i = 0; i < g_loaded_count; ++i)
        if (std::strncmp(g_loaded[i].id, id, SCENE_ID_MAX - 1) == 0) return i;
    return -1;
}

// ---- scene lifecycle --------------------------------------------------------
static u8* g_table_region = nullptr;   // DataTable::storage_bytes(TABLE_ENTRIES, TABLE_BYTES), at boot

// A WORLD THAT HAS RUN since it was built (world_deserialize refuses to lay a save over one: see
// deserialize_pending). Cleared by every new world, set by every sim tick.
static bool g_world_ran = false;
static void outline_reset();             // render_outline.inc
static void scene_new(const char* name) {
    g_world_ran = false;
    g_phys_fresh = false;
    g_hull_n = 0;                       // the string table starts again: so do the hulls
    hull_cache_clear();
    game::game_on_scene_new();          // game-side pools reset first
    g_world_foreign = false;            // a world built here is this peer's own again
    // A fresh world holds no scenes. bsb_load_impl re-registers the one it is
    // about to build; every other caller (New Scene, the snapshot restore, boot)
    // genuinely is starting from nothing, and leaving a stale registry behind
    // would leave ids that unload objects belonging to somebody else.
    g_loaded_count = 0;
    ++g_view_epoch;
    render_lists_clear();
    outline_reset();                    // a new world has nothing outlined
    audio_dormant_clear();
    prefetch_rooms_clear();
    g_entities.reset();
    g_comps.clear();
    parked_clear();                     // a new world: residency parks again from its records
    residency_clear();                  // ...and has none yet
    region_gate_dirty();
    g_table.clear();
    g_table.add_str("");        // invariant: index 0 is the empty string
    g_ptable.clear();
    g_uisys.clear();
    g_audio_clip_loop_count = 0;        // a looping clip's handle dies with the world it was asked in
    for (AudioShot& s : g_audio_shots) s = AudioShot{};   // ...and so does a long sound's
    g_pending_count = 0;
    g_contact_pairs = 0;
    g_speed_milli = 1000;
    std::strncpy(g_scene_name, name && name[0] ? name : "Scene", sizeof(g_scene_name) - 1);
    g_scene_name[sizeof(g_scene_name) - 1] = 0;
}

static void serial_world_built();             // world_serial.inc
static void serial_scene_built(const i32* roots, i32 nroots, const char* scene_id);
static void serial_copy_made(i32 root, i32 src, u64 forced_uid);
static void serial_object_made(i32 e);
static void rb_stamp_built();           // shell ▸ the advanced model (below rigidbody_of)
static void rb_stamp_state(i32 e, void* st);   // ...one body's state (a stored room's, at staging: residency.inc)
static u64 ser_state_hash(u32 t, i32 e, const void* st);   // a save's baseline hash of an instance (world_serial.inc)
// THE START SCENE'S LOAD, BY PART (the game's boot line, 2026-12-11: "the longest gap 2268 ms (before a motion pass)" is
// this load after scene_new, then whatever runs before the first tick). One "[bliss] scene load:" line per replacing
// load of 200 ms or more: each part's wall time and the rest unaccounted, then one "[bliss] scene load -> first motion pass:" line with
// the time from the load's end to the first game motion call. A log, not state.
static double init_now_ms();
static struct LoadLaps {
    bool on = false, await_motion = false;
    double t0 = 0, t = 0, t_end = 0;
    int n = 0;
    const char* nm[24] = {};
    double ms[24] = {};
} g_ll;
static void ll_begin() { g_ll = LoadLaps{}; g_ll.on = true; g_ll.t0 = g_ll.t = init_now_ms(); }
static void ll_lap(const char* name) {
    if (!g_ll.on) return;
    const double t = init_now_ms();
    int i = 0;
    while (i < g_ll.n && std::strcmp(g_ll.nm[i], name)) ++i;
    if (i == g_ll.n && g_ll.n < 24) { g_ll.nm[i] = name; g_ll.ms[i] = 0; ++g_ll.n; }
    if (i < g_ll.n) g_ll.ms[i] += t - g_ll.t;
    g_ll.t = t;
}
static void ll_end(const char* scene) {
    if (!g_ll.on) return;
    ll_lap("rest");
    g_ll.on = false;
    g_ll.t_end = init_now_ms();
    if (g_ll.t_end - g_ll.t0 < 200) return;   // (a small load says nothing: tests load hundreds)
    g_ll.await_motion = true;
    char line[1024];
    int len = std::snprintf(line, sizeof(line), "[bliss] scene load: \"%s\" %.0f ms after scene_new --", scene, g_ll.t_end - g_ll.t0);
    for (int i = 0; i < g_ll.n && len < int(sizeof(line)) - 48; ++i)
        len += std::snprintf(line + len, sizeof(line) - size_t(len), " %s %.0f", g_ll.nm[i], g_ll.ms[i]);
    std::printf("%s\n", line);
}
static void ll_motion() {
    if (!g_ll.await_motion) return;
    g_ll.await_motion = false;
    std::printf("[bliss] scene load -> first motion pass: %.0f ms (outside the load: the page, the first frame)\n", init_now_ms() - g_ll.t_end);
}
static void scene_finish() {
    // EVERY WORLD CONTAINS AT LEAST ONE SCENE, however it was built. A .bsb
    // load registers itself before it starts (bsb_load_impl); a scene built
    // through the op protocol — the editor's XML path, tools/scene_api.js, a
    // test fixture — has no file and no id, and would otherwise leave the
    // registry empty. That would make "what is loaded" answer nothing for the
    // most common case in the editor, and an additive scene loaded on top of
    // it would be the only one listed, which is worse than not listing at all.
    // So the scene names itself, and its roots are whatever is at the top of
    // the pool right now.
    if (g_loaded_count == 0) {
        LoadedScene& rec = g_loaded[0];
        loaded_reset(0);
        std::strncpy(rec.id, g_scene_name, SCENE_ID_MAX - 1);
        rec.id[SCENE_ID_MAX - 1] = 0;
        for (i32 c = g_entities.first_child(EntityPool::ROOT); c != ENTITY_NONE;
             c = g_entities.next_sibling(c))
            if (rec.root_count < SCENE_ROOTS_MAX) rec.roots[rec.root_count++] = c;
        g_loaded_count = 1;
    }
    region_gate_dirty();                // the states a load wrote after attaching its Regions
    g_entities.update_world();
    ll_lap("update_world");
    cache_world_floats(true);
    ll_lap("cache_world");
    game::player_select_clear();
    game::game_on_scene_finish();
    ll_lap("game_finish");
    rb_stamp_built();                   // (the advanced model: every body as built is its own last pose)
    ll_lap("rb_stamp");
    // SERIALIZATION: every object the scene built gets its stable id, and what it built is the
    // baseline a later world_serialize compares against (after the game's own setup, which a
    // load repeats exactly)
    serial_world_built();
    ll_lap("serial.rigid");
    g_state_hash = 0;
}

// ---- collision: the engine's one physics pass -------------------------------
// Runs between "the game has finished moving things" and "components tick", on
// freshly composed world transforms. The maths is engine/sim/collision.h; this
// is the plumbing that turns Collider instances into bodies, contacts into
// events, and corrections back into local transforms.
//
// Everything here iterates in ONE order: component attach order, which is the
// engine's existing deterministic instance order and survives swap-remove
// because pairs are recorded by entity id, not by index. There is no hash map
// anywhere in this pass; an unordered container iterated by bucket order is a
// desync that only shows up on someone else's machine.
// COLLIDER_CAP / COLLIDER_PAIR_CAP are project caps (above); boot allocates these.
static ColliderBody* g_bodies = nullptr;
static u32* g_body_inst = nullptr;               // body idx → collider instance
static ContactPair* g_body_pairs = nullptr;
struct EntityPairRec { i32 a, b; };              // entity ids, a < b
static EntityPairRec* g_pairs_now = nullptr;
static EntityPairRec* g_pairs_was = nullptr;

// ---- REGIONS: the frozen set and the region boundary (engine/scene/region.h) ---------------
// g_frozen[e] is 1 when e is at or under a DORMANT Region. It is a pure function of the tree and
// of which Regions are dormant, so it is rebuilt only when one of those changed — region_gate()
// compares a signature (the tree's structure_version and the dormant set) and is called at the
// top of every pass that honours regions; asking about one object is then a byte read. A scene
// with no dormant region never touches the bitmap, and nothing is frozen while an editor holds
// the scene (authoring shows every room). A CACHE, not state: nothing here is hashed or saved.
static u8* g_frozen = nullptr;            // ENTITY_CAP (alloc_cap_buffers)
// PARKED (2026-11-30, for per-room residency): an object whose room is STORED (its components out
// of the pools, its id kept) is parked by residency on every peer at the same tick. A parked id reads
// FROZEN everywhere physics asks (region_frozen: 3 in g_frozen), so a contact or a touch across into
// a stored room is suspended, not ended, and a joint with a stored end waits, never re-bound to the
// world; the tick hash passes over it as over a frozen object (the stored room's record is hashed in
// its place). Physics' interface points with residency (region-residency.md): 1 and 4 hold through this.
static u8* g_parked = nullptr;            // ENTITY_CAP
static u32 g_parked_n = 0, g_parked_hi = 0;
static u64 g_parked_ver = 0;
static i32* g_frozen_stack = nullptr;     // ENTITY_CAP: the walk
static bool g_frozen_any = false;
static u64 g_frozen_sig = 0;
// a new number every time the frozen set is rebuilt or emptied: the component system keeps its
// awake-instance lists against it (ComponentSystem::set_frozen_version; 0 = nothing frozen)
static u64 g_frozen_gen = 0;
static u64 frozen_generation() { return g_frozen_any ? g_frozen_gen : 0; }
// the dormant Regions' objects, SEALED for the compose (EntityPool ▸ SEALED SUBTREES): a hint
// that their subtrees are as composed as they were unless something in them was written
static std::vector<i32> g_sealed;
static void reseal(bool any) {
    for (i32 e : g_sealed) g_entities.set_sealed(e, false);
    g_sealed.clear();
    if (!any || T_REGION < 0) return;
    const u32 T = u32(T_REGION), n = g_comps.instance_count(T);
    for (u32 i = 0; i < n; ++i) {
        if (static_cast<const RegionState*>(g_comps.instance_state_c(T, i))->awake) continue;
        const i32 root = g_comps.instance_entity(T, i);
        if (!g_entities.is_object(root)) continue;
        g_entities.set_sealed(root, true);
        g_sealed.push_back(root);
    }
}
static u32 g_frozen_hi = 0;               // the bitmap is all zero from here up

// THE GATE'S MEMO (web perf, 2026-11-28). region_gate() is asked per object by game code (its
// in_world, through world_region_frozen) — thousands of times a frame in a furnished room — and
// each call walked every Region's state to sign the dormant set. Its answer only moves when a
// Region's `awake` is written, so it is kept until something that could write one has happened:
// the region boundary flipping one, a Region attached, a world cleared, built or restored
// (region_gate_dirty() at each), a new frame or tick, a change to the tree's structure, the
// Region count or whether game code ticks at all. A memo of a cache: nothing here is hashed.
static u64 g_gate_epoch = 1;              // bumped by region_gate_dirty()
static u64 g_gate_key[5] = {};            // what the memo was taken against (0 epoch = none)
static bool g_gate_result = false;
static void region_gate_dirty() { ++g_gate_epoch; }
static u64 g_gate_hits = 0, g_gate_walks = 0;   // bliss_region_gate_stats: memo hits / signatures walked

static bool region_gate_walk();
static bool region_gate() {
    const u64 key[5] = { g_gate_epoch, u64(g_entities.structure_version()),
                         T_REGION >= 0 ? u64(g_comps.instance_count(u32(T_REGION))) : ~0ull,
                         g_engine.current_tick(), u64(g_comps.game_ticks() ? 1 : 0) };
    if (!g_full_walks && key[0] == g_gate_key[0] && key[1] == g_gate_key[1] && key[2] == g_gate_key[2] &&
        key[3] == g_gate_key[3] && key[4] == g_gate_key[4]) { ++g_gate_hits; return g_gate_result; }
    ++g_gate_walks;
    g_gate_result = region_gate_walk();
    for (int k = 0; k < 5; ++k) g_gate_key[k] = key[k];
    return g_gate_result;
}
static bool region_gate_walk() {
    u64 sig = 0xcbf29ce484222325ull;
    bool any = false;
    if (g_parked_n) { any = true; sig = (sig ^ (g_parked_ver | (1ull << 63))) * 1099511628211ULL; }
    if (T_REGION >= 0 && g_comps.game_ticks()) {
        const u32 T = u32(T_REGION), n = g_comps.instance_count(T);
        auto mix = [&sig](u64 v) { sig = (sig ^ v) * 1099511628211ULL; };
        for (u32 i = 0; i < n; ++i) {
            if (static_cast<const RegionState*>(g_comps.instance_state_c(T, i))->awake) continue;
            if (!any || g_parked_n) mix(g_entities.structure_version());
            any = true;
            mix(u64(u32(g_comps.instance_entity(T, i))));
        }
    }
    if (!any) {
        if (g_frozen_any || !g_sealed.empty()) { ++g_frozen_gen; reseal(false); }
        if (g_frozen_hi) std::memset(g_frozen, 0, g_frozen_hi);
        g_frozen_hi = 0; g_frozen_any = false; g_frozen_sig = 0;
        return false;
    }
    if (g_frozen_any && sig == g_frozen_sig) return true;
    if (g_frozen_hi) std::memset(g_frozen, 0, g_frozen_hi);
    g_frozen_hi = 0;
    for (u32 e = 0; e < g_parked_hi; ++e)                // stored objects first: a walk never unmarks one
        if (g_parked[e]) { g_frozen[e] = 3; if (e >= g_frozen_hi) g_frozen_hi = e + 1; }
    const u32 T = T_REGION >= 0 ? u32(T_REGION) : 0, n = T_REGION >= 0 && g_comps.game_ticks() ? g_comps.instance_count(T) : 0;
    for (u32 i = 0; i < n; ++i) {
        if (static_cast<const RegionState*>(g_comps.instance_state_c(T, i))->awake) continue;
        const i32 root = g_comps.instance_entity(T, i);
        if (!g_entities.is_object(root)) continue;
        u32 sp = 0;
        g_frozen_stack[sp++] = root;
        while (sp) {
            const i32 e = g_frozen_stack[--sp];
            // a STORED object keeps its mark, and what is under it is walked all the same (2026-12-16: the mesh parts of a
            // stored body, objects with no physics of their own, were left out: drawn and ticked in a sleeping room)
            if (g_frozen[e] != 3) {
                if (g_frozen[e]) continue;  // a dormant region inside a dormant one: walked already
                g_frozen[e] = g_comps.has(u32(T_REGION), e) ? 2 : 1;   // 2: a Region, still hashed
                if (u32(e) >= g_frozen_hi) g_frozen_hi = u32(e) + 1;
            }
            for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c))
                if (sp < ENTITY_CAP) g_frozen_stack[sp++] = c;
        }
    }
    g_frozen_any = true;
    g_frozen_sig = sig;
    ++g_frozen_gen;
    reseal(true);
    return true;
}
// Current as of the last region_gate().
static bool region_frozen(i32 e) {
    return g_frozen_any && e >= 0 && u32(e) < g_frozen_hi && g_frozen[e];
}
// The TICK HASH passes over frozen objects (ComponentSystem::set_hash_skip, and the transforms
// sim_tick_hook mixes): what froze was folded into the dormant Region's `digest` at the boundary
// it went to sleep, and the Region itself — marked 2, not 1 — is hashed every tick as always.
static bool region_hash_skip(i32 e) {
    return g_frozen_any && e >= 0 && u32(e) < g_frozen_hi && (g_frozen[e] == 1 || g_frozen[e] == 3);
}
// park or unpark one object (residency, at its store and load ticks)
static bool entity_park(i32 e, bool on) {
    if (!g_parked || e <= 0 || u32(e) >= ENTITY_CAP) return false;
    if ((g_parked[e] != 0) == on) return true;
    g_parked[e] = on ? 1 : 0;
    if (on) { ++g_parked_n; if (u32(e) >= g_parked_hi) g_parked_hi = u32(e) + 1; }
    else --g_parked_n;
    if (!g_parked_n && g_parked_hi) { std::memset(g_parked, 0, g_parked_hi); g_parked_hi = 0; }
    ++g_parked_ver;
    region_gate_dirty();
    return true;
}
static void parked_clear() {
    if (g_parked && g_parked_hi) std::memset(g_parked, 0, g_parked_hi);
    g_parked_hi = 0;
    if (g_parked_n) { g_parked_n = 0; ++g_parked_ver; }
}
static u64 region_digest(i32 root) {
    u64 h = HASH_SEED;
    auto mix = [&h](u64 v) { h = (h ^ v) * 1099511628211ULL; };
    u32 sp = 0;
    g_frozen_stack[sp++] = root;
    while (sp) {
        const i32 e = g_frozen_stack[--sp];
        mix(u64(u32(e)));
        mix(g_entities.active_world(e) ? 1 : 0);
        const Transform& t = g_entities.local(e);
        const i64 raw[8] = { t.pos.x.raw, t.pos.y.raw, t.pos.z.raw, t.rot.x.raw, t.rot.y.raw, t.rot.z.raw,
                             t.rot.w.raw, t.scale.raw };
        for (i64 v : raw) mix(u64(v));
        for (u32 ty = 0; ty < g_comps.type_count(); ++ty) {
            const ComponentTypeDef& d = g_comps.type(ty);
            if (!d.sim_hashed || int(ty) == T_REGION) continue;
            const u8* st = static_cast<const u8*>(g_comps.state(ty, e));
            if (!st) continue;
            mix(ty);
            const u32 n = (d.hashed_bytes && d.hashed_bytes < d.state_size) ? d.hashed_bytes : d.state_size;
            for (u32 b = 0; b < n; ++b) mix(st[b]);
        }
        for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c))
            if (sp < ENTITY_CAP) g_frozen_stack[sp++] = c;
    }
    if (const u64 rd = residency_region_digest(root)) mix(rd);   // the physics of a STORED room: its record's digest
    return h;
}
// The nearest Region at or above `e` (the room it is in), or -1.
static i32 region_of(i32 e) {
    if (T_REGION < 0) return -1;
    for (; e > 0 && g_entities.alive(e); e = g_entities.parent(e))
        if (g_comps.has(u32(T_REGION), e)) return e;
    return -1;
}
static bool entity_under(i32 e, i32 root) {
    for (; e > 0 && g_entities.alive(e); e = g_entities.parent(e)) if (e == root) return true;
    return false;
}

// A region's LOOPING sounds follow it: stopped (faded) when it goes dormant, started again when
// it wakes. Presentation: the queue the shells read, never the sim. One-shots are moments; a
// moment in a room nobody is in is simply not heard (audio_emit drops it).
static void region_audio(i32 region, bool awake) {
    if (T_AUDIO < 0) return;
    region_gate();
    const u32 T = u32(T_AUDIO), n = g_comps.instance_count(T);
    for (u32 i = 0; i < n; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        auto* a = static_cast<AudioSourceState*>(g_comps.instance_state(T, i));
        if (a->playing <= 500 || a->loop <= 500 || !g_entities.active_world(e) || !entity_under(e, region)) continue;
        if (awake) audio_emit(e, a, 0.3f);
        else audio_emit_stop(e, 0.3f);
    }
}

// THE REGION BOUNDARY: once a tick, after game motion has moved everyone (so an occupant who just
// stepped through a portal counts where it arrived) and before physics, every Region decides —
// in attach order — whether it is awake this tick. Held awake / held dormant say so; auto is
// awake while any enabled, active RegionOccupant is inside its box or under it in the tree. A
// change is written to the Region (hashed, saved), published on CH_REGION, and takes effect for
// everything after it in this tick: physics, components, the hash, the frame drawn.
static void region_boundary(u64 tick) {
    if (T_REGION < 0) return;
    const u32 T = u32(T_REGION), n = g_comps.instance_count(T);
    if (!n) return;
    BLISS_PROF_SCOPE("sim.regions");
    const u32 TO = T_OCCUPANT >= 0 ? u32(T_OCCUPANT) : 0;
    const u32 no = T_OCCUPANT >= 0 ? g_comps.instance_count(TO) : 0;
    for (u32 i = 0; i < n; ++i) {
        const i32 re = g_comps.instance_entity(T, i);
        auto* R = static_cast<RegionState*>(g_comps.instance_state(T, i));
        i32 occ = 0;
        if (no) {
            const Transform& rw = g_entities.world(re);
            const Vec3fp c = { fp::from_ratio(R->cx, 1000), fp::from_ratio(R->cy, 1000), fp::from_ratio(R->cz, 1000) };
            const Vec3fp h = { fp::from_ratio(R->hx, 1000), fp::from_ratio(R->hy, 1000), fp::from_ratio(R->hz, 1000) };
            for (u32 k = 0; k < no; ++k) {
                const i32 oe = g_comps.instance_entity(TO, k);
                if (static_cast<const RegionOccupantState*>(g_comps.instance_state_c(TO, k))->enabled <= 500 ||
                    !g_entities.active_world(oe)) continue;
                if (entity_under(oe, re) || region_box_contains(rw, c, h, g_entities.world(oe).pos)) ++occ;
            }
        }
        const i32 awake = R->control > 1500 ? 0 : R->control > 500 ? 1 : (occ > 0 ? 1 : 0);
        R->occupants = occ;
        if (awake == R->awake) continue;
        R->awake = awake;
        region_gate_dirty();
        R->digest = awake ? 0 : i64(region_digest(re));   // what froze, before anything else runs
        RegionEvent ev{};
        ev.region = re; ev.awake = awake; ev.occupants = occ; ev.tick = tick;
        g_engine.sim_bus().publish(CH_REGION, ev);
        region_audio(re, awake != 0);
    }
}

// PHYSICS RESIDENCY (docs/residency.md): only occupied rooms keep their physics in the pools
#include "residency.inc"

static ColliderState* collider_of(i32 e) {
    return static_cast<ColliderState*>(g_comps.state(u32(T_COLLIDER), e));
}
static const ColliderState* collider_c(i32 e) {
    return static_cast<const ColliderState*>(g_comps.state_c(u32(T_COLLIDER), e));
}
static bool collider_lists(const ColliderState* c, i32 other) {
    for (i32 k = 0; k < c->contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k)
        if (c->contacts[k] == other) return true;
    return false;
}
// The contact list's reset when some region is dormant: a frozen collider's list is untouched,
// and an awake one keeps only what it touches across into a frozen one — the pair is suspended
// on both sides, as the dormant side is, and resolves (stays or ends) once both are in the world.
// The pass then adds this tick's contacts, which only ever involve awake colliders.
static void collider_keep_frozen(i32 e, ColliderState* c) {
    if (region_frozen(e)) return;
    i32 kept = 0;
    for (i32 k = 0; k < c->contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k)
        if (region_frozen(c->contacts[k])) c->contacts[kept++] = c->contacts[k];
    for (i32 k = kept; k < i32(COLLIDER_MAX_CONTACTS); ++k) c->contacts[k] = 0;
    c->contact_count = kept;
}

static void collision_tick() {
    if (T_COLLIDER < 0) return;
    const u32 T = u32(T_COLLIDER);
    const u32 n_inst = g_comps.instance_count(T);

    // 1. Gather the ACTIVE colliders. An object that is not effectively active
    //    is not in the world: it collides with nothing, and it forgets its
    //    previous position so that re-enabling it counts as stationary rather
    //    than as having teleported in from wherever it was switched off.
    //    A collider in a DORMANT region is not in the world either, but unlike an inactive one it
    //    forgets nothing: time has stopped in there (engine/scene/region.h).
    const bool regions = region_gate();
    u32 nb = 0;
    for (u32 i = 0; i < n_inst && nb < COLLIDER_CAP; ++i) {
        i32 e = g_comps.instance_entity(T, i);
        auto* c = static_cast<ColliderState*>(g_comps.instance_state(T, i));
        if (regions && region_frozen(e)) continue;
        if (!g_entities.active_world(e)) { c->has_prev = 0; continue; }
        const Transform& w = g_entities.world(e);
        ColliderBody& b = g_bodies[nb];
        b.pos = w.pos;
        // THE TRAJECTORY IS THE BODY'S OWN MOTION IN ITS PARENT'S FRAME. `prev`
        // is last tick's LOCAL position carried into world by the parent's
        // transform as it is NOW, so a rider standing still on a deck that
        // moved has pos == prev, and the deck's walls, which also moved with
        // it, are charged with nothing. Only motion relative to the parent is
        // ever rewound. (See collision.h.)
        //
        // Computed as the LOCAL displacement carried into world, not as two
        // composed points subtracted: composing prev_local through the parent
        // and subtracting from the composed current position would leave a few
        // raw units of fixed-point noise on a body that did not move at all,
        // and a nonzero trajectory is a share of every push. A body whose local
        // position is unchanged gets a trajectory of EXACTLY zero.
        if (c->has_prev) {
            const Vec3fp lp = { fp::from_raw(c->prev_x), fp::from_raw(c->prev_y),
                                fp::from_raw(c->prev_z) };
            const Vec3fp dl = g_entities.local(e).pos - lp;
            if (dl == Vec3fp{}) {
                b.prev = w.pos;
            } else {
                const i32 par = g_entities.parent(e);
                b.prev = par == EntityPool::ROOT
                    ? w.pos - dl
                    : w.pos - q_rotate(g_entities.world(par).rot,
                                       dl * g_entities.world(par).scale);
            }
        } else {
            b.prev = w.pos;                // first tick: no trajectory
        }
        // Radius follows the object's (uniform) world scale, the way Unity's
        // colliders do. A collider that ignored scale would silently stop
        // matching the mesh the moment anyone resized the object.
        b.radius = fp::from_ratio(c->radius, 1000) * w.scale;
        b.allow_overlap = c->allow_overlap > 500;
        b.group = c->group;
        b.shape = c->shape > 500 ? SHAPE_BOX : SHAPE_SPHERE;
        b.half = { fp::from_ratio(c->half_x, 1000) * w.scale,
                   fp::from_ratio(c->half_y, 1000) * w.scale,
                   fp::from_ratio(c->half_z, 1000) * w.scale };
        b.rot = w.rot;
        g_body_inst[nb] = i;
        ++nb;
    }

    // 2. What was touching at the end of last tick, rebuilt from the symmetric
    //    contact lists. Emit each pair once — from the low-id side normally,
    //    and from whichever side still holds the record when the other is gone
    //    (destroyed, detached, deactivated), so an EXIT is never lost.
    u32 n_was = 0;
    for (u32 i = 0; i < n_inst; ++i) {
        i32 e = g_comps.instance_entity(T, i);
        const auto* c = static_cast<const ColliderState*>(g_comps.instance_state_c(T, i));
        for (i32 k = 0; k < c->contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k) {
            i32 o = c->contacts[k];
            if (regions && (region_frozen(e) || region_frozen(o))) continue;   // kept, not ended
            const ColliderState* oc = collider_c(o);
            bool mirrored = oc && collider_lists(oc, e);
            if (mirrored && o < e) continue;             // the other side emits it
            if (n_was >= COLLIDER_PAIR_CAP) break;
            g_pairs_was[n_was++] = { e < o ? e : o, e < o ? o : e };
        }
    }

    // 3. Detect. Naive O(n²) — see collision.h for why that is the right
    //    trade here and not merely the easy one.
    const u32 np = collide_detect(g_bodies, nb, g_body_pairs, COLLIDER_PAIR_CAP);
    for (u32 k = 0; k < np; ++k) {
        i32 ea = g_comps.instance_entity(T, g_body_inst[g_body_pairs[k].a]);
        i32 eb = g_comps.instance_entity(T, g_body_inst[g_body_pairs[k].b]);
        g_pairs_now[k] = { ea < eb ? ea : eb, ea < eb ? eb : ea };
    }
    g_contact_pairs = np;

    auto contains = [](const EntityPairRec* list, u32 n, const EntityPairRec& p) {
        for (u32 k = 0; k < n; ++k)
            if (list[k].a == p.a && list[k].b == p.b) return true;
        return false;
    };

    // 4. Report. ENTER/STAY in detection order, then EXIT in last tick's order.
    //    The engine does not ask whether anyone subscribed — "events may be
    //    subscribed to by the object, by a manager, or by nothing at all".
    for (u32 k = 0; k < np; ++k) {
        const ColliderBody& ba = g_bodies[g_body_pairs[k].a];
        const ColliderBody& bb = g_bodies[g_body_pairs[k].b];
        CollisionEvent ev{};
        ev.a = g_pairs_now[k].a;
        ev.b = g_pairs_now[k].b;
        ev.phase = contains(g_pairs_was, n_was, g_pairs_now[k]) ? CONTACT_STAY
                                                               : CONTACT_ENTER;
        ev.resolved = collide_resolves(ba, bb) ? 1 : 0;
        g_engine.sim_bus().publish(CH_COLLISION, ev);
    }
    for (u32 k = 0; k < n_was; ++k) {
        if (contains(g_pairs_now, np, g_pairs_was[k])) continue;
        CollisionEvent ev{};
        ev.a = g_pairs_was[k].a; ev.b = g_pairs_was[k].b;
        ev.phase = CONTACT_EXIT;
        g_engine.sim_bus().publish(CH_COLLISION, ev);
    }

    // 5. Resolve, in the same detection order. Sequential: a later pair can
    //    reintroduce a little overlap into an earlier one, which is what a
    //    single relaxation pass means and is deliberately not iterated to
    //    convergence — an iteration count is a tuning knob, and a tuning knob
    //    is a number two peers can be built with differently.
    for (u32 k = 0; k < np; ++k) {
        ColliderBody& ba = g_bodies[g_body_pairs[k].a];
        ColliderBody& bb = g_bodies[g_body_pairs[k].b];
        if (collide_resolves(ba, bb)) collide_resolve(ba, bb);
    }

    // 6. Write back: corrected positions into local transforms, this tick's
    //    final world position as next tick's `prev`, and the new contact sets.
    for (u32 i = 0; i < n_inst; ++i) {          // clear ALL, including inactive
        auto* c = static_cast<ColliderState*>(g_comps.instance_state(T, i));
        if (regions) { collider_keep_frozen(g_comps.instance_entity(T, i), c); continue; }
        c->contact_count = 0;
        std::memset(c->contacts, 0, sizeof(c->contacts));
    }
    auto add_contact = [&](u32 body, i32 other) {
        auto* c = static_cast<ColliderState*>(
            g_comps.instance_state(T, g_body_inst[body]));
        if (c->contact_count < i32(COLLIDER_MAX_CONTACTS))
            c->contacts[c->contact_count++] = other;
    };
    for (u32 k = 0; k < np; ++k) {
        i32 ea = g_comps.instance_entity(T, g_body_inst[g_body_pairs[k].a]);
        i32 eb = g_comps.instance_entity(T, g_body_inst[g_body_pairs[k].b]);
        add_contact(g_body_pairs[k].a, eb);
        add_contact(g_body_pairs[k].b, ea);
    }

    bool moved = false;
    for (u32 k = 0; k < nb; ++k) {
        const u32 inst = g_body_inst[k];
        i32 e = g_comps.instance_entity(T, inst);
        auto* c = static_cast<ColliderState*>(g_comps.instance_state(T, inst));
        if (!(g_bodies[k].pos == g_entities.world(e).pos)) {
            i32 par = g_entities.parent(e);
            g_entities.local(e).pos = par == EntityPool::ROOT
                ? g_bodies[k].pos
                : world_to_parent_local(par, g_bodies[k].pos);
            moved = true;
        }
        // next tick's `prev`: this tick's final LOCAL position, read back from
        // the transform so an unmoved body compares equal next tick
        const Vec3fp pl = g_entities.local(e).pos;
        c->prev_x = pl.x.raw;
        c->prev_y = pl.y.raw;
        c->prev_z = pl.z.raw;
        c->has_prev = 1;
    }
    if (moved) g_entities.update_world();
}

// ---- the ADVANCED physics pass (engine/sim/rigid.h) ---------------------------------------
// The simple pass above runs unless project.json says "physics_model": "advanced"; then this
// runs in its place, at the same point of the tick (after game motion, on composed transforms,
// before components tick), gated with the game the same way.
//
// Each tick it GATHERS the scene into the solver's flat arrays — RigidBody instances in attach
// order are the bodies, Collider instances in attach order are the shapes, each owned by its
// nearest RigidBody (itself included) or by the world — steps it, WRITES BACK the poses and
// motion, and reports contacts. Nothing of the solver's survives the tick: what must, lives in
// the components (RigidBodyState, JointState, Collider's contact list), which is what makes a
// snapshot resume hash-exact and keeps two peers in lockstep.
static int g_physics_model = 0;              // 0 simple, 1 advanced (bliss_set_physics_model)
static u32 g_physics_substeps = 0;           // 0: automatic, about 200 substeps a second
// THE SETTLE BUDGET (RbConfig::awake_budget): awake bodies solved per tick, the rest taking turns.
// 120 keeps a whole woken room of 1000 resting bodies inside a 30 Hz tick in the browser with room to spare on a
// busy machine (docs/physics.md ▸ Waking a room); project.json "physics_awake_budget" sets it,
// 0 = no limit.
static u32 g_physics_awake_budget = 120;
static Vec3fp g_phys_gravity = { fp_zero, fp::from_ratio(-981, 100), fp_zero };
static RbWorld g_rbw;
static RbConfig g_rbc;
static bool g_rb_ready = false;
static u32 g_rb_body_cap = 0, g_rb_col_cap = 0, g_rb_joint_cap = 0, g_rb_pair_budget = 0;
// the awake budget in force (PHYS_* above; 0 = the pool's own size)
static u32 phys_body_budget() {
    const u32 pool = T_RIGIDBODY >= 0 ? g_comps.type(u32(T_RIGIDBODY)).capacity : 0;
    return PHYS_BODY_CAP && PHYS_BODY_CAP < pool ? PHYS_BODY_CAP : pool;
}
static u32 phys_collider_budget() { return PHYS_COLLIDER_CAP && PHYS_COLLIDER_CAP < COLLIDER_CAP ? PHYS_COLLIDER_CAP : COLLIDER_CAP; }
static u32 phys_pair_budget() { return PHYS_PAIR_CAP ? PHYS_PAIR_CAP : COLLIDER_PAIR_CAP; }
// THE SOLVER'S COLLIDERS, APART (2026-11-30): physics_colliders sizes the query world, which holds every
// live collider (the queries read them all); the solver steps only what moves and what it reaches, so its
// collider buffers have their own budget. 0 = physics_colliders (the sizing before).
static u32 phys_solver_collider_budget() {
    const u32 q = phys_collider_budget();
    return PHYS_SOLVER_COL_CAP && PHYS_SOLVER_COL_CAP < q ? PHYS_SOLVER_COL_CAP : q;
}
// a budget the awake world outgrew, said once per budget (bit 0 bodies, 1 colliders, 2 the solver's colliders)
static u32 g_rb_budget_hit = 0, g_rb_budget_said = 0;
// ...and how many it left out (bodies, live colliders, the solver's colliders), so the console can say
// what the scene wanted, not only that it wanted more (2026-11-30: residency sizes the pools for 4 rooms)
static u32 g_rb_over[3] = {};
static i32* g_rb_of_entity = nullptr;        // entity → body index this tick (-1)
static i32* g_rb_ent = nullptr;              // body index → entity
static u32* g_rb_inst = nullptr;             // body index → RigidBody instance
static Vec3fp* g_rb_com = nullptr;           // body index → COM in its object frame
static u32* g_rbc_inst = nullptr;            // collider index → Collider instance
static i32* g_rbc_ent = nullptr;             // collider index → its entity
static i32* g_rbj_inst = nullptr;            // joint index → Joint instance
static RbPart* g_rb_parts = nullptr;         // colliders grouped by body (mass properties)
static u32* g_rb_part_at = nullptr;          // body index → first part; [nbodies] = end
static u32* g_rb_touch_pairs = nullptr;      // this pass's touching solver pairs (ca, cb)
// PASSIVE colliders this pass (RbCollider::swept == 0: the world, asleep bodies, still kinematic
// ones), by entity: a contact between two of them was not re-tested — nothing in it moved — so
// it is kept exactly as it was, events and all (no STAY, no EXIT). Set and cleared every pass.
static u8* g_passive = nullptr;              // ENTITY_CAP
// Parsed hulls, keyed by (string-table index, world scale): a pure function of the scene's data,
// so a cache, not state. Emptied whenever the string table is (a new scene). HOW MANY (2026-11-30):
// it held 64, and a hull past the 64th distinct one read as its box. A large scene reached 64 when every
// stair, spiral tread, chair and desk had its hull: its stairs became blocks again. Now
// project.json "caps": {"physics_hulls": ...} (default 1024, about 4.9 KB each), found through a hash
// index rather than a walk of the list. GROWN, NOT RESERVED (2026-11-30): reserving 1024 on the sim
// heap took 5 MB from every project and left bliss_smoke --scene-capacity's solver without room; a
// cache holds no state, so it lives on the ordinary heap and takes only the hulls a scene has (a deque:
// an entry's address is kept as it grows, and the query world holds them).
static u32 HULL_CACHE = 1024;
struct HullEntry { u32 str; i64 scale; bool ok; };
static std::deque<RbHull> g_hulls;
static std::vector<HullEntry> g_hull_keys;
static bool g_hull_full_warned = false;
static void hull_cache_clear() {
    g_hull_n = 0;
    g_hulls.clear(); g_hull_keys.clear();
    g_hull_index.assign(64, 0u); g_hull_index_mask = 63;
}
static u32 hull_slot(u32 str, i64 scale) {
    u64 h = (u64(str) * 0x9E3779B97F4A7C15ULL) ^ (u64(scale) * 0xC2B2AE3D27D4EB4FULL);
    h ^= h >> 31;
    return u32(h) & g_hull_index_mask;
}
static u32 g_rb_touch_n = 0;

// THE QUERY WORLD AND THE SOLVER'S (2026-11-28, the dense scene at 35k bodies). The pass gathers two
// worlds. The QUERY world is every live collider, posed exactly as the solver poses it (the body's
// COM, then the collider about it): the physics queries read it, in attach order, so they answer
// as they always did. The SOLVER world (g_rbw) is only what can change this tick: the bodies that
// are active (awake, disturbed, held, pushed, moved, a kinematic given a move), the ones that must
// be stepped for their state to be written (jointed, nested, not yet at rest in their own state),
// and every passive collider an active one's grown bounds reach (with a second ring round a body a
// kinematic or a joint can wake at once), in attach order. A sleeping body nothing reaches is not
// in it: the pass would leave its state exactly as it is (rb_step does not touch a passive body
// that pairs with nothing; its write-back is the identity, which is what "at rest in its own state"
// checks), so leaving it out changes no bit. So the solver costs what moves, not what sleeps, and
// physics_bodies / _pairs size it for that. g_rb_full_gather puts everything in the solver, as the
// pass did before: the A/B the tests compare against (bliss_set_physics_full_gather).
static RbWorld g_rbq;                        // the query world: cols only
static i32* g_q_ent = nullptr;               // query collider → its entity
static i32* g_q_sel = nullptr;               // query collider → solver collider (-1: not in it)
static u32 g_qb_n = 0;                       // live bodies (attach order)
static i32* g_qb_ent = nullptr;              // live body → entity
static u32* g_qb_inst = nullptr;             // live body → RigidBody instance
static Vec3fp* g_qb_com = nullptr;           // live body → COM in its object frame
static i32* g_qb_sel = nullptr;              // live body → solver body (-1)
static u16* g_qb_flag = nullptr;             // live body → QB_* below
static u32* g_qb_part_at = nullptr;          // live body → first of its colliders in g_qb_parts; [n] = end
static RbPart* g_qb_parts = nullptr;         // the query world's colliders grouped by live body
static i32* g_qb_of_entity = nullptr;        // entity → live body (-1); ENTITY_CAP
static u8* g_q_active = nullptr;             // entity → 1: an ACTIVE collider this pass (ENTITY_CAP)
static Vec3fp* g_q_box = nullptr;            // scratch: grown bounds (lo, hi) of the rings' sources
static u32* g_q_order = nullptr;             // scratch: query collider order by body (counting sort)
static u32 g_q_cap = 0, g_qb_cap = 0;
static bool g_rb_full_gather = false;
static u32 g_rb_solver_bodies = 0, g_rb_solver_cols = 0;   // what the last pass stepped (stats 15, 16)
// HIGH-WATER MARKS (2026-11-30): the most the solver and the query world have held at once since the
// engine started or bliss_physics_peaks_reset (kept across loads and restores), what a project sizes
// physics_bodies / _colliders / _pairs from (stats 23-27)
static u32 g_rb_peak_bodies = 0, g_rb_peak_cols = 0, g_rb_peak_pairs = 0, g_rb_peak_live_cols = 0, g_rb_peak_live_bodies = 0;
enum : u16 { QB_ACTIVE = 1, QB_FORCED = 2, QB_IN = 4, QB_KIN_MOVING = 8, QB_RING2 = 16, QB_NESTED = 32, QB_SETTLE = 64, QB_KIN = 128,
             QB_CARRY = 256, QB_DIRTY = 512 };
static i32* g_q_of_entity = nullptr;         // entity → its query collider (-1); ENTITY_CAP
static u32* g_qb_cols = nullptr;             // the query colliders grouped by body (g_qb_part_at)
static u8* g_q_mark = nullptr;               // scratch: a query collider listed this update
static std::vector<u32> g_q_ring_order;      // scratch: the rings' sources by low x
static u32* g_q_inst = nullptr;              // query collider → its Collider instance
static u8* g_q_lok = nullptr;                // query collider → 1: its local pose is filled (the cache skips it)
static u32* g_qb_col = nullptr;              // live body → one of its query colliders (THE one, when it has one)
// THE POSE CACHE: a resting collider's world pose and bounds (and its body's COM), kept from the tick
// that computed them while every input is the same — its world transform and its body's, its shape,
// the body's mass and kind, the pools' layout. Compared, not trusted: a hit is a pure function of
// what it compares, so it holds across a restore, a load, a joiner's fresh process. Direct-mapped by
// Collider instance (a clash is a miss). Hulls, kinematic, nested and several-part bodies are posed
// afresh every tick. g_qpose_check recomputes every hit and counts any difference (stat 18).
struct QPose {
    i32 inst = -1, e = -1, be = -1; u32 layout = 0;
    Transform cw, bw;
    i32 shape = 0, hx = 0, hy = 0, hz = 0, rad = 0, mass = 0, kin = 0;
    RbPose world; Vec3fp lo, hi, com;
    u32 posed = 0;
};
static QPose* g_qpose = nullptr;
static u32 g_qpose_mask = 0;
static bool g_qpose_check = false;
static u32 g_qpose_hits = 0, g_qpose_bad = 0;

static RigidBodyState* rigidbody_of(i32 e) {
    return T_RIGIDBODY >= 0 ? static_cast<RigidBodyState*>(g_comps.state(u32(T_RIGIDBODY), e)) : nullptr;
}
// a look (TRACKED STATE: stamps nothing)
static const RigidBodyState* rigidbody_c(i32 e) {
    return T_RIGIDBODY >= 0 ? static_cast<const RigidBodyState*>(g_comps.state_c(u32(T_RIGIDBODY), e)) : nullptr;
}
// A BODY AS BUILT IS ITS OWN LAST POSE (2026-12-04, a save carried every body the
// solver had ever looked at, 29,580 records differing from the build only in has_last and the last pose).
// At the scene's finish, after the game's own setup, every dynamic body not yet written back gets what its
// first settle write-back (the pass's 4e) would give it: has_last set, the last pose its pose. So a body at
// rest matches the build and a save can predict its last pose from its transform, waking a room writes
// nothing back, and "moved by someone else: wake" holds from the first tick (a never-stepped sleeper moved
// by a direct transform write used to read unmoved). The advanced model only (the simple model keeps no
// last pose: its pins are untouched); kinematic bodies are left as they are (a move of one before the pass
// first saw it is still a teleport, not a sweep). Every peer and joiner builds the same scene: deterministic.
static void rb_stamp_built() {
    if (g_physics_model != 1 || T_RIGIDBODY < 0) return;
    const u32 T = u32(T_RIGIDBODY);
    for (u32 i = 0, n = g_comps.instance_count(T); i < n; ++i) {
        const auto* rc = static_cast<const RigidBodyState*>(g_comps.instance_state_c(T, i));
        if (rc->has_last || rc->kinematic > 500) continue;
        rb_stamp_state(g_comps.instance_entity(T, i), g_comps.instance_state(T, i));
    }
}
// one body's: its last pose its local pose (PHYSICS RESIDENCY: a stored room's bodies are staged into its
// record at the build, never in the pools; residency_stage_finish stamps them there, before their baselines
// are taken, so a stored body as built matches a pooled one byte for byte)
// A SAVE PREDICTS A RESTING BODY'S LAST POSE (physics' spec 2026-12-04, (b)): a body that moved and came to
// rest has has_last set and its last pose (lp*, lq*) equal to its local pose; the save has its transform
// anyway, so the last pose carries nothing a load cannot rebuild. Its baseline hash, and the hash a save
// compares with it, are taken with the last pose zeroed when it is the body's own local pose (the build's
// is: rb_stamp_built); a body that differs from the build in nothing else writes no record, and a load sets
// the last pose of every body it wrote none for from its pose (deserialize_world).
static bool rb_last_is_pose(i32 e, const RigidBodyState* r) {
    if (!r->has_last || !g_entities.is_object(e)) return false;
    const Transform& lt = g_entities.local_c(e);
    return r->lpx == lt.pos.x.raw && r->lpy == lt.pos.y.raw && r->lpz == lt.pos.z.raw &&
           r->lqx == lt.rot.x.raw && r->lqy == lt.rot.y.raw && r->lqz == lt.rot.z.raw && r->lqw == lt.rot.w.raw;
}
static u64 ser_state_hash(u32 t, i32 e, const void* st) {
    if (T_RIGIDBODY < 0 || t != u32(T_RIGIDBODY) || !st) return g_comps.state_base(t, st);
    const auto* r = static_cast<const RigidBodyState*>(st);
    if (!rb_last_is_pose(e, r)) return g_comps.state_base(t, st);
    RigidBodyState c;
    std::memcpy(&c, st, sizeof c);
    c.lpx = c.lpy = c.lpz = 0; c.lqx = c.lqy = c.lqz = c.lqw = 0;
    return g_comps.state_base(t, &c);
}
// ...and a load's side: a body the save wrote no record for, its last pose from its pose (exact: a moved
// body's was its pose, or the save would have written it). false: nothing to change
static bool rb_last_from_pose(i32 e, RigidBodyState* r) {
    if (!r->has_last || rb_last_is_pose(e, r)) return false;
    const Transform& lt = g_entities.local_c(e);
    r->lpx = lt.pos.x.raw; r->lpy = lt.pos.y.raw; r->lpz = lt.pos.z.raw;
    r->lqx = lt.rot.x.raw; r->lqy = lt.rot.y.raw; r->lqz = lt.rot.z.raw; r->lqw = lt.rot.w.raw;
    return true;
}
static void rb_stamp_state(i32 e, void* st) {
    auto* r = static_cast<RigidBodyState*>(st);
    if (g_physics_model != 1 || r->has_last || r->kinematic > 500) return;
    const Transform& lt = g_entities.local_c(e);
    r->lpx = lt.pos.x.raw; r->lpy = lt.pos.y.raw; r->lpz = lt.pos.z.raw;
    r->lqx = lt.rot.x.raw; r->lqy = lt.rot.y.raw; r->lqz = lt.rot.z.raw; r->lqw = lt.rot.w.raw;
    r->has_last = 1;
}
static inline Vec3fp v3raw(i64 x, i64 y, i64 z) { return { fp::from_raw(x), fp::from_raw(y), fp::from_raw(z) }; }
static inline Quatfp qraw(i64 x, i64 y, i64 z, i64 w) {
    return { fp::from_raw(x), fp::from_raw(y), fp::from_raw(z), fp::from_raw(w) };
}

// The solver's buffers, from the SIM heap, the first time a project asks for the advanced model
// (or a physics query): a simple-model game never pays for them.
static bool g_rb_no_room = false;             // the buffers did not fit: said so once, stays off
static usize g_rb_bytes = 0;                  // what they take (bliss_physics_heap_bytes)
static bool physics_alloc() {
    if (g_rb_ready) return true;
    if (g_rb_no_room) return false;
    BumpAllocator& h = g_engine.heaps().sim();
    g_rb_body_cap = phys_body_budget();
    g_rb_col_cap = phys_solver_collider_budget();
    g_rb_joint_cap = T_JOINT >= 0 ? g_comps.type(u32(T_JOINT)).capacity : 0;
    g_rb_pair_budget = phys_pair_budget();
    const u32 pair_cap = g_rb_pair_budget * 2, contact_cap = g_rb_pair_budget * 4;
    // TWO PASSES: add up what the buffers take, and only allocate when all of it fits. The sim
    // heap's budget is an assert (heap.cpp), so meeting it halfway through is an abort in every
    // build with assertions on — which is every dev and editor build.
    bool commit = false;
    usize need = 0;
    // what each part takes (the line below names them: what a project sizes its caps by)
    enum { G_BODY, G_SCOL, G_PAIR, G_QCOL, G_QBODY, G_OBJ, G_N };
    usize part[G_N] = {};
    int grp = G_OBJ;
    auto take = [&](usize bytes) -> void* {
        bytes = (bytes ? bytes : 16);
        if (!commit) { const usize a = (bytes + 15) & ~usize(15); need += a; part[grp] += a; return reinterpret_cast<void*>(16); }
        return h.alloc(bytes, 16);
    };
    for (int pass = 0; pass < 2; ++pass) {
    commit = pass == 1;
    if (commit) {
        std::printf("[bliss] physics: the advanced model's buffers %.1f MB: the solver %u bodies %.1f MB, %u colliders %.1f MB, "
                    "%u pairs %.1f MB; the query world %u colliders %.1f MB, %u bodies %.1f MB; per object %.1f MB\n",
                    double(need) / MB, g_rb_body_cap, double(part[G_BODY]) / MB, g_rb_col_cap, double(part[G_SCOL]) / MB,
                    g_rb_pair_budget, double(part[G_PAIR]) / MB, phys_collider_budget(), double(part[G_QCOL]) / MB,
                    T_RIGIDBODY >= 0 ? g_comps.type(u32(T_RIGIDBODY)).capacity : 0u, double(part[G_QBODY]) / MB, double(part[G_OBJ]) / MB);
    }
    if (commit && need + 16 > h.remaining()) {
        std::printf("[bliss] physics: the ADVANCED model needs %.1f MB of the sim heap and %.1f MB is free "
                    "(caps: %u bodies, %u colliders, %u pairs; the line above says what each takes) — raise project.json \"heaps\": {\"sim\": ...}, or size "
                    "the solver for what is awake at once (caps \"physics_bodies\", \"physics_colliders\", "
                    "\"physics_pairs\"); physics stays OFF\n", double(need) / MB, double(h.remaining()) / MB,
                    g_rb_body_cap, g_rb_col_cap, g_rb_pair_budget);
        g_rb_no_room = true;
        return false;
    }
    g_rbw.bodies = static_cast<RbBody*>((grp = G_BODY, take(sizeof(RbBody) * g_rb_body_cap)));
    g_rbw.cols = static_cast<RbCollider*>((grp = G_SCOL, take(sizeof(RbCollider) * g_rb_col_cap)));
    g_rbw.joints = static_cast<RbJoint*>((grp = G_BODY, take(sizeof(RbJoint) * g_rb_joint_cap)));
    g_rbw.scratch.keys = static_cast<u64*>((grp = G_SCOL, take(sizeof(u64) * g_rb_col_cap)));
    g_rbw.scratch.keys2 = static_cast<u64*>((grp = G_SCOL, take(sizeof(u64) * g_rb_col_cap)));
    g_rbw.scratch.pairs = static_cast<RbScratch::Pair*>((grp = G_PAIR, take(sizeof(RbScratch::Pair) * pair_cap)));
    g_rbw.scratch.pair_cap = pair_cap;
    g_rbw.scratch.order = static_cast<u64*>((grp = G_PAIR, take(sizeof(u64) * pair_cap)));
    g_rbw.scratch.order2 = static_cast<u64*>((grp = G_PAIR, take(sizeof(u64) * pair_cap)));
    g_rbw.scratch.contacts = static_cast<RbScratch::Contact*>((grp = G_PAIR, take(sizeof(RbScratch::Contact) * contact_cap)));
    g_rbw.scratch.contact_cap = contact_cap;
    g_rbw.scratch.uf = static_cast<i32*>((grp = G_BODY, take(sizeof(i32) * 2 * (g_rb_body_cap + 1))));
    g_rbw.scratch.aux = static_cast<u32*>((grp = G_SCOL, take(sizeof(u32) * (3 * g_rb_col_cap + 1))));
    g_rbw.scratch.blist = static_cast<i32*>((grp = G_BODY, take(sizeof(i32) * (g_rb_body_cap + 1))));
    g_rbw.scratch.bkeys = static_cast<u64*>((grp = G_BODY, take(sizeof(u64) * 2 * (g_rb_body_cap + 1))));
    g_passive = static_cast<u8*>((grp = G_OBJ, take(ENTITY_CAP)));
    g_rbw.touches = static_cast<RbTouch*>((grp = G_PAIR, take(sizeof(RbTouch) * pair_cap)));
    g_rbw.touch_cap = pair_cap;
    g_rb_of_entity = static_cast<i32*>((grp = G_OBJ, take(sizeof(i32) * ENTITY_CAP)));
    g_rb_ent = static_cast<i32*>((grp = G_BODY, take(sizeof(i32) * (g_rb_body_cap + 1))));
    g_rb_inst = static_cast<u32*>((grp = G_BODY, take(sizeof(u32) * (g_rb_body_cap + 1))));
    g_rb_com = static_cast<Vec3fp*>((grp = G_BODY, take(sizeof(Vec3fp) * (g_rb_body_cap + 1))));
    g_rbc_inst = static_cast<u32*>((grp = G_SCOL, take(sizeof(u32) * g_rb_col_cap)));
    g_rbc_ent = static_cast<i32*>((grp = G_SCOL, take(sizeof(i32) * g_rb_col_cap)));
    g_rbj_inst = static_cast<i32*>((grp = G_BODY, take(sizeof(i32) * (g_rb_joint_cap + 1))));
    g_rb_parts = static_cast<RbPart*>((grp = G_SCOL, take(sizeof(RbPart) * g_rb_col_cap)));
    g_rb_part_at = static_cast<u32*>((grp = G_BODY, take(sizeof(u32) * (g_rb_body_cap + 2))));
    g_rb_touch_pairs = static_cast<u32*>((grp = G_PAIR, take(sizeof(u32) * 2 * g_rb_pair_budget)));
    // the query world: every live collider (physics_colliders), every live body (the RigidBody pool)
    g_q_cap = phys_collider_budget();
    g_qb_cap = T_RIGIDBODY >= 0 ? g_comps.type(u32(T_RIGIDBODY)).capacity : 0;
    g_rbq.cols = static_cast<RbCollider*>((grp = G_QCOL, take(sizeof(RbCollider) * g_q_cap)));
    g_q_ent = static_cast<i32*>((grp = G_QCOL, take(sizeof(i32) * g_q_cap)));
    g_q_sel = static_cast<i32*>((grp = G_QCOL, take(sizeof(i32) * g_q_cap)));
    g_q_order = static_cast<u32*>((grp = G_QCOL, take(sizeof(u32) * g_q_cap)));
    g_q_inst = static_cast<u32*>((grp = G_QCOL, take(sizeof(u32) * g_q_cap)));
    g_q_lok = static_cast<u8*>((grp = G_QCOL, take(g_q_cap)));
    g_qpose_mask = 1;
    while (g_qpose_mask < g_q_cap) g_qpose_mask <<= 1;
    g_qpose = static_cast<QPose*>((grp = G_QCOL, take(sizeof(QPose) * g_qpose_mask)));
    --g_qpose_mask;
    g_q_box = static_cast<Vec3fp*>((grp = G_QCOL, take(sizeof(Vec3fp) * 2 * (g_q_cap + 1))));
    g_qb_parts = static_cast<RbPart*>((grp = G_QCOL, take(sizeof(RbPart) * g_q_cap)));
    g_qb_ent = static_cast<i32*>((grp = G_QBODY, take(sizeof(i32) * (g_qb_cap + 1))));
    g_qb_inst = static_cast<u32*>((grp = G_QBODY, take(sizeof(u32) * (g_qb_cap + 1))));
    g_qb_com = static_cast<Vec3fp*>((grp = G_QBODY, take(sizeof(Vec3fp) * (g_qb_cap + 1))));
    g_qb_sel = static_cast<i32*>((grp = G_QBODY, take(sizeof(i32) * (g_qb_cap + 1))));
    g_qb_flag = static_cast<u16*>((grp = G_QBODY, take(sizeof(u16) * (g_qb_cap + 1))));
    g_q_of_entity = static_cast<i32*>((grp = G_OBJ, take(sizeof(i32) * ENTITY_CAP)));
    g_qb_cols = static_cast<u32*>((grp = G_QCOL, take(sizeof(u32) * g_q_cap)));
    g_q_mark = static_cast<u8*>((grp = G_QCOL, take(g_q_cap)));
    g_qb_part_at = static_cast<u32*>((grp = G_QBODY, take(sizeof(u32) * (g_qb_cap + 2))));
    g_qb_col = static_cast<u32*>((grp = G_QBODY, take(sizeof(u32) * (g_qb_cap + 1))));
    g_qb_of_entity = static_cast<i32*>((grp = G_OBJ, take(sizeof(i32) * ENTITY_CAP)));
    g_q_active = static_cast<u8*>((grp = G_OBJ, take(ENTITY_CAP)));
    }
    g_rb_bytes = need;
    if (!g_rbw.bodies || !g_rbw.cols || !g_rbw.joints || !g_rbw.scratch.contacts || !g_rbw.scratch.aux || !g_rbw.scratch.blist || !g_rbw.scratch.bkeys || !g_passive || !g_rb_of_entity ||
        !g_rb_parts || !g_rb_part_at || !g_rbw.touches || !g_rb_touch_pairs || !g_rbq.cols || !g_q_ent || !g_q_sel ||
        !g_q_order || !g_q_box || !g_qb_parts || !g_qb_ent || !g_qb_inst || !g_qb_com || !g_qb_sel || !g_qb_flag || !g_qb_part_at ||
        !g_qb_of_entity || !g_q_active || !g_q_inst || !g_q_lok || !g_qpose || !g_qb_col || !g_q_of_entity || !g_qb_cols || !g_q_mark) {
        std::printf("[bliss] physics: the advanced model's buffers did not fit the sim heap\n");
        return false;
    }
    for (u32 i = 0; i < ENTITY_CAP; ++i) g_rb_of_entity[i] = -1;
    for (u32 i = 0; i < ENTITY_CAP; ++i) g_qb_of_entity[i] = -1;
    for (u32 i = 0; i < ENTITY_CAP; ++i) g_q_of_entity[i] = -1;
    std::memset(g_q_mark, 0, g_q_cap);
    hull_cache_clear();
    std::memset(g_q_active, 0, ENTITY_CAP);
    g_rbq.nbodies = g_rbq.ncols = 0;
    g_qb_n = 0;
    for (u32 i = 0; i <= g_qpose_mask; ++i) g_qpose[i] = QPose{};
    std::memset(g_passive, 0, ENTITY_CAP);
    g_rbw.nbodies = g_rbw.ncols = g_rbw.njoints = 0;
    g_rb_ready = true;
    return true;
}

// The hull a ConvexHull string describes, at a world scale: parsed once and kept. Null when the
// text does not make a hull (the collider then reads as its box).
static const RbHull* hull_for(u32 str, fp scale) {
    if (g_hull_index.empty()) hull_cache_clear();
    u32 s = hull_slot(str, scale.raw);
    for (; g_hull_index[s]; s = (s + 1) & g_hull_index_mask) {
        const u32 i = g_hull_index[s] - 1;
        if (g_hull_keys[i].str == str && g_hull_keys[i].scale == scale.raw)
            return g_hull_keys[i].ok ? &g_hulls[i] : nullptr;
    }
    if (g_hull_n >= HULL_CACHE) {
        if (!g_hull_full_warned) std::printf("[bliss] physics: more than %u distinct hulls in one scene — the rest read as boxes; "
                                             "raise project.json \"caps\": {\"physics_hulls\": ...}\n", HULL_CACHE);
        g_hull_full_warned = true;
        return nullptr;
    }
    const char* t = g_table.get_str(str);
    Vec3fp v[RB_HULL_V];
    u8 loops[RB_HULL_I];
    u32 nv = 0, nl = 0, ncoord = 0;
    i64 xyz[3] = { 0, 0, 0 };
    bool faces = false, ok = true;
    for (const char* p = t; *p && ok;) {
        if (*p == '|') { faces = true; ++p; continue; }
        if (*p == ',') { if (nl < RB_HULL_I) loops[nl++] = 255; else ok = false; ++p; continue; }
        if (*p == '-' || (*p >= '0' && *p <= '9')) {
            bool neg = *p == '-'; if (neg) ++p;
            i64 n = 0;
            while (*p >= '0' && *p <= '9') { n = n * 10 + (*p - '0'); if (n > (i64(1) << 40)) ok = false; ++p; }
            if (neg) n = -n;
            if (!faces) {
                xyz[ncoord++] = n;
                if (ncoord == 3) {
                    if (nv >= RB_HULL_V) { ok = false; break; }
                    // micrometres → fp, then the object's world scale
                    v[nv++] = Vec3fp{ fp::from_ratio(xyz[0], 1000000), fp::from_ratio(xyz[1], 1000000),
                                      fp::from_ratio(xyz[2], 1000000) } * scale;
                    ncoord = 0;
                }
            } else {
                if (n < 0 || n >= i64(nv) || nl >= RB_HULL_I) ok = false; else loops[nl++] = u8(n);
            }
            continue;
        }
        ++p;
    }
    if (nl && loops[nl - 1] != 255 && nl < RB_HULL_I) loops[nl++] = 255;
    const u32 i = g_hull_n++;
    g_hulls.emplace_back();
    g_hull_keys.push_back({ str, scale.raw, ok && rb_hull_build(g_hulls[i], v, nv, loops, nl) });
    g_hull_index[s] = i + 1;
    if (2 * g_hull_n > g_hull_index_mask) {                      // over half full: twice the slots, refilled
        g_hull_index.assign(2 * usize(g_hull_index_mask + 1), 0u);
        g_hull_index_mask = u32(g_hull_index.size() - 1);
        for (u32 j = 0; j < g_hull_n; ++j) {
            u32 t = hull_slot(g_hull_keys[j].str, g_hull_keys[j].scale);
            while (g_hull_index[t]) t = (t + 1) & g_hull_index_mask;
            g_hull_index[t] = j + 1;
        }
    }
    return g_hull_keys[i].ok ? &g_hulls[i] : nullptr;
}

// The nearest RigidBody at or above `e` the SOLVER steps this tick (its index there), or -1.
static i32 owner_body(i32 e) {
    while (e >= 0 && e != EntityPool::ROOT && g_entities.alive(e)) {
        if (u32(e) < ENTITY_CAP && g_rb_of_entity[e] >= 0) return g_rb_of_entity[e];
        e = g_entities.parent(e);
    }
    return -1;
}

// A live body's state, by its instance (no entity lookup).
static const RigidBodyState* rb_live(u32 b) {
    return static_cast<const RigidBodyState*>(g_comps.instance_state_c(u32(T_RIGIDBODY), g_qb_inst[b]));
}
static RigidBodyState* rb_live_w(u32 b) {
    return static_cast<RigidBodyState*>(g_comps.instance_state(u32(T_RIGIDBODY), g_qb_inst[b]));
}
// The live body at or above `e` (index into the query world's bodies), or -1.
static i32 owner_live(i32 e) {
    while (e >= 0 && e != EntityPool::ROOT && g_entities.alive(e)) {
        if (u32(e) < ENTITY_CAP && g_qb_of_entity[e] >= 0) return g_qb_of_entity[e];
        e = g_entities.parent(e);
    }
    return -1;
}

// A collider's own world pose: its object's, moved by its ColliderOffset (composed as a child's
// local position is, so an offset and a child object at that offset pose the box alike).
static Transform collider_pose(i32 e) {
    const Transform& w = g_entities.world(e);
    if (T_COLLIDEROFFSET < 0 || g_comps.instance_count(u32(T_COLLIDEROFFSET)) == 0) return w;
    const auto* o = static_cast<const ColliderOffsetState*>(g_comps.state_c(u32(T_COLLIDEROFFSET), e));
    if (!o || (!o->offset_x && !o->offset_y && !o->offset_z)) return w;
    Transform t = w;
    const Vec3fp off = { fp::from_ratio(o->offset_x, 1000), fp::from_ratio(o->offset_y, 1000), fp::from_ratio(o->offset_z, 1000) };
    t.pos = w.pos + q_rotate(w.rot, off * w.scale);
    return t;
}

// A query collider's pose in its owner's frame (the object frame; the COM comes off later), when the
// pose cache left it unfilled.
static void q_local_fill(u32 k) {
    if (g_q_lok[k]) return;
    RbCollider& c = g_rbq.cols[k];
    const i32 e = g_q_ent[k];
    const Transform cw = collider_pose(e);
    if (c.body < 0) {
        c.local.p = cw.pos; c.local.q = cw.rot;
    } else {
        const i32 be = g_qb_ent[c.body];
        const Transform& bw = g_entities.world(be);
        const Quatfp ib = q_conjugate(bw.rot);
        c.local.p = q_rotate(ib, cw.pos - bw.pos);
        c.local.q = be == e ? Quatfp::identity() : q_normalize(q_mul(ib, cw.rot));
    }
    g_q_lok[k] = 1;
}

// ---- THE QUERY WORLD, KEPT (2026-11-28: bounded by what changed) ----------------------------
// The query world is no longer rebuilt every gather. It is kept from the last one and brought up to
// date with what changed since:
//   * a Collider or RigidBody instance written since (ComponentSystem's TRACKED STATE: every
//     mutable access stamps a write serial);
//   * an object whose world a compose changed (EntityPool's CHANGE LOG).
// A body whose state nobody wrote and whose transform did not move is exactly as it was: its
// colliders' poses, its COM, its flags. Anything that can change WHICH colliders are live — a
// layout change (attach, detach, a restore), the tree's structure, the frozen set, an object turned
// on or off, the change log overrun, a ConvexHull or ColliderOffset edited, the model — rebuilds it
// whole, as before. g_full_walks (bliss_set_full_walks) rebuilds every gather: the A/B that
// bliss_smoke --dense-physics holds this to, bit for bit.
static bool g_q_primed = false, g_q_bodies = false, g_q_pass_owed = false, g_q_full_now = true, g_q_dirty_all = false;
// THE PHYSICS LAYOUT (2026-12-03): the layout versions of the types the query world is made of, folded.
// Another type's attach or detach (a held body's Attach, a light, a sound) no longer rebuilds it whole.
static u32 phys_layout() {
    u64 h = 1469598103934665603ULL;
    for (i32 t : { T_COLLIDER, T_RIGIDBODY, T_CONVEXHULL, T_COLLIDEROFFSET, T_JOINT })
        h = (h ^ (t >= 0 ? u64(g_comps.type_layout_version(u32(t))) : 0)) * 1099511628211ULL;
    return u32(h ^ (h >> 32)) | 1;
}
static u32 g_q_layout_now = 0;               // phys_layout() as this gather took it
static u32 g_q_layout = 0, g_q_struct = 0, g_q_hi = 0, g_q_wser = 0;
static u64 g_q_frozen = 0, g_q_log = 0;
static fp g_q_widest;                        // the widest NARROW query collider in x (only grows between rebuilds)
static std::vector<u32> g_q_wide;            // the query colliders wider than Q_WIDE in x (floors, walls)
static const fp Q_WIDE = fp::from_int(2);
static std::vector<u32> g_q_trig;            // the triggers (query colliders)
static std::vector<u32> g_q_sx;              // every query collider, by low x (kept sorted: membership only)
static std::vector<u32> g_qb_cand;           // the bodies looked at this pass
static bool g_qb_cand_owed = false;          // a query's q_update listed them: the pass has not looked yet
static std::vector<u32> g_qb_prev;           // the bodies flagged last pass (their per-pass flags to clear)
static std::vector<u32> g_q_list;            // scratch: query colliders
static u64 g_q_stat_full = 0, g_q_stat_inc = 0, g_q_stat_dirty = 0;
static void q_edit_hook(i32, void*, u32) { g_q_dirty_all = true; }   // a ConvexHull or ColliderOffset edited

// shape, flags, owner, cache key and (when the cache has no pose for it) local pose of query
// collider k, from Collider instance i on object e
static void q_entry(u32 k, u32 i, i32 e) {
    RbCollider& qk = g_rbq.cols[k];
    const auto* c = static_cast<const ColliderState*>(g_comps.instance_state_c(u32(T_COLLIDER), i));
    const Transform cw = collider_pose(e);                 // its object's, with its ColliderOffset
    qk = RbCollider{};
    const fp sc = cw.scale;
    const ConvexHullState* chs = (c->shape > 2500 && T_CONVEXHULL >= 0)
        ? static_cast<const ConvexHullState*>(g_comps.state_c(u32(T_CONVEXHULL), e)) : nullptr;
    const RbHull* hull = chs && chs->points > 0 ? hull_for(u32(chs->points), sc) : nullptr;
    if (c->shape > 2500 && !hull) {                          // a hull collider read as its box: said once
        static bool said = false;
        if (!said) {
            said = true;
            std::printf("[bliss] physics: \"%s\" is a convex-hull Collider (shape 3000) %s — it reads as its box "
                        "(and so does every other like it); a ConvexHull pool that was full when the scene was built "
                        "leaves this\n", g_table.get_str(g_entities.name_idx(e)),
                        !chs ? "with no ConvexHull" : g_hull_full_warned ? "past the hull cache (caps physics_hulls)" : "whose ConvexHull text makes no hull");
        }
    }
    if (hull) {
        qk.shape.kind = RB_HULL;
        qk.shape.hull = hull;
        qk.shape.half = { fp::from_ratio(c->half_x, 1000) * sc, fp::from_ratio(c->half_y, 1000) * sc,
                          fp::from_ratio(c->half_z, 1000) * sc };
    } else if (c->shape > 1500 && c->shape <= 2500) {
        qk.shape.kind = RB_CAPSULE;
        qk.shape.radius = fp::from_ratio(c->radius, 1000) * sc;
        qk.shape.half = { fp_zero, fp::from_ratio(c->half_y, 1000) * sc, fp_zero };
    } else if (c->shape > 500) {
        qk.shape.kind = RB_BOX;
        qk.shape.half = { fp::from_ratio(c->half_x, 1000) * sc, fp::from_ratio(c->half_y, 1000) * sc,
                          fp::from_ratio(c->half_z, 1000) * sc };
    } else {
        qk.shape.kind = RB_SPHERE;
        qk.shape.radius = fp::from_ratio(c->radius, 1000) * sc;
    }
    qk.trigger = c->allow_overlap > 500 ? 1 : 0;
    qk.group = c->group;
    qk.body = owner_live(e);
    const i32 be = qk.body >= 0 ? g_qb_ent[qk.body] : -1;
    const RigidBodyState* rb = be >= 0 ? rb_live(u32(qk.body)) : nullptr;
    QPose* qp = (g_qpose && !hull) ? &g_qpose[i & g_qpose_mask] : nullptr;
    const bool keyed = qp && qp->inst == i32(i) && qp->e == e && qp->be == be &&
                       qp->layout == g_q_layout_now && t_same(qp->cw, cw) &&
                       (be < 0 || be == e || t_same(qp->bw, g_entities.world(be))) && qp->shape == c->shape &&
                       qp->hx == c->half_x && qp->hy == c->half_y && qp->hz == c->half_z && qp->rad == c->radius &&
                       (!rb || (qp->mass == rb->mass && qp->kin == rb->kinematic));
    if (qp && !keyed) {
        qp->inst = i32(i); qp->e = e; qp->be = be; qp->layout = g_q_layout_now;
        qp->cw = cw; if (be >= 0) qp->bw = g_entities.world(be);
        qp->shape = c->shape; qp->hx = c->half_x; qp->hy = c->half_y; qp->hz = c->half_z; qp->rad = c->radius;
        qp->mass = rb ? rb->mass : 0; qp->kin = rb ? rb->kinematic : 0;
        qp->posed = 0;
    }
    g_q_inst[k] = i;
    g_q_lok[k] = 0;
    g_q_ent[k] = e;
    if (qk.body >= 0) {
        if (!keyed || !qp->posed || g_qpose_check) {
            const Transform& bw = g_entities.world(be);
            const Quatfp ib = q_conjugate(bw.rot);
            qk.local.p = q_rotate(ib, cw.pos - bw.pos);          // object frame; COM taken off below
            qk.local.q = be == e ? Quatfp::identity() : q_normalize(q_mul(ib, cw.rot));
            g_q_lok[k] = 1;
        }
        qk.friction = fp::from_ratio(rb->friction, 1000);
        qk.restitution = fp::from_ratio(rb->restitution, 1000);
        qk.layer = 1u << (rb->layer & 31);
        qk.mask = u32(rb->mask);
    } else {
        qk.local.p = cw.pos; qk.local.q = cw.rot;
        g_q_lok[k] = 1;
    }
}
static bool q_kin(u32 b) { return (g_qb_flag[b] & QB_KIN) != 0; }
static u32 q_parts(u32 b) { return g_qb_part_at[b + 1] - g_qb_part_at[b]; }
static QPose* q_cached(u32 k) {
    if (!g_qpose || g_rbq.cols[k].shape.kind == RB_HULL) return nullptr;
    QPose* qp = &g_qpose[g_q_inst[k] & g_qpose_mask];
    return (qp->inst == i32(g_q_inst[k]) && qp->e == g_q_ent[k]) ? qp : nullptr;
}
// posed from the cache: a static, or a body of one part that is not kinematic or nested
static bool q_posable(u32 k) { const i32 b = g_rbq.cols[k].body; return b < 0 || (q_parts(u32(b)) == 1 && !q_kin(u32(b))); }
// a live body's kind (kinematic, or riding another body)
static void q_body_kind(u32 b) {
    const RigidBodyState* r = rb_live(b);
    if (r->kinematic > 500 || r->mass <= 0 || (g_qb_flag[b] & QB_NESTED)) g_qb_flag[b] |= QB_KIN;
    else g_qb_flag[b] &= u16(~QB_KIN);
}
// a live body's COM, from its colliders (exactly the solver's mass properties)
static void q_body_com(u32 b) {
    const RigidBodyState* r = rb_live(b);
    const u32 np0 = g_qb_part_at[b], npn = q_parts(b);
    Vec3fp com = {};
    if (!q_kin(b)) {
        if (npn == 1) {
            const u32 k1 = g_qb_cols[np0];
            const QPose* qp = q_cached(k1);
            if (qp && qp->posed && !g_qpose_check) {
                com = qp->com;
            } else {
                q_local_fill(k1);
                const RbCollider& c = g_rbq.cols[k1];
                if (!(c.local.p == Vec3fp{} && q_is_identity(c.local.q))) {
                    RbPart part; part.shape = c.shape; part.pose = c.local;
                    com = rb_mass_properties(fp::from_ratio(r->mass, 1000), &part, 1).com;
                }
            }
        } else if (npn > 1) {
            for (u32 j = 0; j < npn; ++j) {
                const u32 kj = g_qb_cols[np0 + j];
                q_local_fill(kj);
                g_qb_parts[np0 + j].shape = g_rbq.cols[kj].shape; g_qb_parts[np0 + j].pose = g_rbq.cols[kj].local;
            }
            com = rb_mass_properties(fp::from_ratio(r->mass, 1000), g_qb_parts + np0, npn).com;
        }
    }
    g_qb_com[b] = com;
}
// a query collider's world pose and bounds, exactly as the solver poses it (rb_refresh_colliders:
// the body's COM, then the collider about it), from THE POSE CACHE where nothing it depends on changed
static void q_pose(u32 k) {
    RbCollider& c = g_rbq.cols[k];
    QPose* qp = q_posable(k) ? q_cached(k) : nullptr;
    auto fresh = [&]() {
        if (c.body < 0) {
            c.world = c.local;
        } else {
            const i32 e = g_qb_ent[c.body];
            const Transform& ow = g_entities.world(e);
            const Vec3fp com = g_qb_com[c.body];
            Vec3fp bx = ow.pos + q_rotate(ow.rot, com);
            Quatfp bq = ow.rot;
            // a kinematic body moved since the pass last left it stands, to the solver, where it was
            // until the pass moves it (the old gather's pose; queries before the pass see it there)
            const RigidBodyState* r = rb_live(u32(c.body));
            if (q_kin(u32(c.body)) && r->has_last) {
                const Transform& lt = g_entities.local(e);
                const bool moved = !(lt.pos == v3raw(r->lpx, r->lpy, r->lpz) && lt.rot.x.raw == r->lqx &&
                                     lt.rot.y.raw == r->lqy && lt.rot.z.raw == r->lqz && lt.rot.w.raw == r->lqw);
                if (moved) {
                    const i32 par = g_entities.parent(e);
                    Vec3fp p0 = v3raw(r->lpx, r->lpy, r->lpz);
                    Quatfp q0 = qraw(r->lqx, r->lqy, r->lqz, r->lqw);
                    if (par != EntityPool::ROOT) {
                        const Transform& pw = g_entities.world(par);
                        p0 = pw.pos + q_rotate(pw.rot, p0 * pw.scale);
                        q0 = q_normalize(q_mul(pw.rot, q0));
                    }
                    bx = p0 + q_rotate(q0, com); bq = q0;
                }
            }
            q_local_fill(k);
            c.world.p = bx + q_rotate(bq, c.local.p - com);
            c.world.q = q_is_identity(c.local.q) ? bq : q_mul(bq, c.local.q);
        }
        rb_shape_aabb(c.shape, c.world, &c.lo, &c.hi);
    };
    if (qp && qp->posed) {
        ++g_qpose_hits;
        if (g_qpose_check) {
            fresh();
            if (!(c.world.p == qp->world.p) || c.world.q.x != qp->world.q.x || c.world.q.y != qp->world.q.y ||
                c.world.q.z != qp->world.q.z || c.world.q.w != qp->world.q.w || !(c.lo == qp->lo) || !(c.hi == qp->hi) ||
                (c.body >= 0 && !(g_qb_com[c.body] == qp->com)))
                ++g_qpose_bad;
        }
        c.world = qp->world; c.lo = qp->lo; c.hi = qp->hi;
        return;
    }
    fresh();
    if (qp) {
        qp->world = c.world; qp->lo = c.lo; qp->hi = c.hi;
        qp->com = c.body >= 0 ? g_qb_com[c.body] : Vec3fp{};
        qp->posed = 1;
    }
}
// the colliders grouped by body (counting sort, attach order kept), the triggers, the x order
static void q_index_all() {
    RbWorld& Q = g_rbq;
    const u32 nq = g_qb_n;
    for (u32 b = 0; b <= nq; ++b) g_qb_part_at[b] = 0;
    for (u32 k = 0; k < Q.ncols; ++k) if (Q.cols[k].body >= 0) ++g_qb_part_at[Q.cols[k].body + 1];
    for (u32 b = 0; b < nq; ++b) g_qb_part_at[b + 1] += g_qb_part_at[b];
    u32* cursor = g_q_order;                                // free until the selection
    for (u32 b = 0; b < nq; ++b) cursor[b] = g_qb_part_at[b];
    for (u32 k = 0; k < Q.ncols; ++k) if (Q.cols[k].body >= 0) g_qb_cols[cursor[Q.cols[k].body]++] = k;
    g_q_trig.clear();
    for (u32 k = 0; k < Q.ncols; ++k) if (Q.cols[k].trigger) g_q_trig.push_back(k);
}
static void q_sort_x() {                                    // nearly sorted: an insertion sort
    RbWorld& Q = g_rbq;
    std::vector<u32>& s = g_q_sx;
    for (usize a = 1; a < s.size(); ++a) {
        const u32 v = s[a];
        const fp x = Q.cols[v].lo.x;
        usize j = a;
        while (j > 0 && Q.cols[s[j - 1]].lo.x > x) { s[j] = s[j - 1]; --j; }
        s[j] = v;
    }
}

// THE WHOLE QUERY WORLD, built afresh
static void q_build_full(bool bodies, bool pass, bool regions) {
    RbWorld& Q = g_rbq;
    for (u32 b = 0; b < g_qb_n; ++b)
        if (u32(g_qb_ent[b]) < ENTITY_CAP) g_qb_of_entity[g_qb_ent[b]] = -1;
    for (u32 k = 0; k < Q.ncols; ++k) {
        if (u32(g_q_ent[k]) < ENTITY_CAP) g_q_of_entity[g_q_ent[k]] = -1;
        g_q_mark[k] = 0;                                    // (a q_update that gave up part way left some set)
    }
    Q.nbodies = Q.ncols = 0;
    g_qb_n = 0;
    g_rb_over[1] = 0;
    // 1. the live bodies, in RigidBody attach order
    // (the instances not frozen, in attach order, when anything is: ComponentSystem::live_instances)
    if (bodies && T_RIGIDBODY >= 0) {
        const u32 T = u32(T_RIGIDBODY);
        u32 nlive = 0;
        const u32* live = regions ? g_comps.live_instances(T, ComponentSystem::LIVE_TICK, &nlive) : nullptr;
        const u32 nrun = live ? nlive : g_comps.instance_count(T);
        for (u32 k = 0; k < nrun && g_qb_n < g_qb_cap; ++k) {
            const u32 i = live ? live[k] : k;
            const i32 e = g_comps.instance_entity(T, i);
            const auto* r = static_cast<const RigidBodyState*>(g_comps.instance_state_c(T, i));
            if (!live && regions && region_frozen(e)) continue;
            if (!g_entities.active_world(e)) {
                if (pass && r->has_last) static_cast<RigidBodyState*>(g_comps.instance_state(T, i))->has_last = 0;
                continue;
            }
            g_qb_of_entity[e] = i32(g_qb_n);
            g_qb_ent[g_qb_n] = e;
            g_qb_inst[g_qb_n] = i;
            g_qb_flag[g_qb_n] = 0;
            g_qb_sel[g_qb_n] = -1;
            ++g_qb_n;
        }
    }
    // 2. the live colliders, in Collider attach order, each with its owner and its pose in the
    //    owner's frame (the COM comes off below)
    if (T_COLLIDER >= 0) {
        const u32 T = u32(T_COLLIDER);
        u32 nlive = 0;
        const u32* live = regions ? g_comps.live_instances(T, ComponentSystem::LIVE_TICK, &nlive) : nullptr;
        const u32 nrun = live ? nlive : g_comps.instance_count(T);
        for (u32 q = 0; q < nrun; ++q) {
            const u32 i = live ? live[q] : q;
            const i32 e = g_comps.instance_entity(T, i);
            if (!g_entities.active_world(e) || (!live && regions && region_frozen(e))) continue;
            if (Q.ncols >= g_q_cap) { g_rb_budget_hit |= 2; ++g_rb_over[1]; continue; }   // physics_colliders: counted, left out
            q_entry(Q.ncols, i, e);
            g_q_sel[Q.ncols] = -1;
            if (u32(e) < ENTITY_CAP) g_q_of_entity[e] = i32(Q.ncols);
            ++Q.ncols;
        }
    }
    // 3. each live body's kind, parts and COM, and every collider's pose
    const u32 nq = g_qb_n;
    for (u32 b = 0; b < nq; ++b) {                          // a RigidBody under another rides it
        const i32 e = g_qb_ent[b];
        for (i32 p = g_entities.parent(e); p >= 0 && p != EntityPool::ROOT; p = g_entities.parent(p))
            if (u32(p) < ENTITY_CAP && g_qb_of_entity[p] >= 0) {
                g_qb_flag[g_qb_of_entity[p]] |= QB_CARRY;         // it carries a body: both are stepped
                g_qb_flag[b] |= QB_CARRY | QB_NESTED;
                break;
            }
    }
    for (u32 b = 0; b < nq; ++b) q_body_kind(b);
    q_index_all();
    for (u32 b = 0; b < nq; ++b) q_body_com(b);
    for (u32 k = 0; k < Q.ncols; ++k) q_pose(k);
    g_q_sx.resize(Q.ncols);
    for (u32 k = 0; k < Q.ncols; ++k) g_q_sx[k] = k;
    std::sort(g_q_sx.begin(), g_q_sx.end(), [&](u32 a, u32 b) { return Q.cols[a].lo.x < Q.cols[b].lo.x || (Q.cols[a].lo.x == Q.cols[b].lo.x && a < b); });
    g_q_widest = fp_zero;
    g_q_wide.clear();
    for (u32 k = 0; k < Q.ncols; ++k) {
        const fp w = Q.cols[k].hi.x - Q.cols[k].lo.x;
        if (w > Q_WIDE) g_q_wide.push_back(k); else if (w > g_q_widest) g_q_widest = w;
    }
    g_qb_cand.clear();
    for (u32 b = 0; b < nq; ++b) g_qb_cand.push_back(b);   // every body is looked at
    g_qb_prev.clear();
    g_q_full_now = true;
    ++g_q_stat_full;
}

// WHAT CHANGED SINCE THE LAST GATHER, brought up to date. False: something changed that a rebuild
// must answer (an object turned on or off, a collider joining or leaving the world). A MARK LEFT
// BEHIND (2026-11-30): giving up part way used to leave the colliders it had marked so far marked,
// and q_build_full did not clear them; a marked collider is never listed again, so from then on it
// kept its pose as it was when it was marked while its body moved on (a settling body's collider a
// few raw units behind it, a static moved again not moved at all) until the next rebuild. Both now
// clear what they marked.
static bool q_update(bool regions) {
    RbWorld& Q = g_rbq;
    const u32 nq = g_qb_n;
    g_q_full_now = false;
    // A QUERY'S LIST IS THE PASS'S (2026-11-30): a query between a write and the pass (a ray the game
    // casts after it wakes a body) brings the world up to date and moves the serial on; the bodies it
    // found written are still the pass's to look at, so they are kept until a pass has. They used to be
    // dropped: the woken body was never looked at, so never stepped, and sat with its wake set until a
    // rebuild stepped it (a joiner's first tick is one: the packed-room curse checks' desync).
    if (!g_qb_cand_owed) g_qb_cand.clear();
    else for (u32 b : g_qb_cand) g_qb_flag[b] |= QB_DIRTY;
    g_q_list.clear();
    const u32 since = g_q_wser;
    // the bodies written since
    if (T_RIGIDBODY >= 0 && g_comps.tracks_writes(u32(T_RIGIDBODY)))
        for (u32 b = 0; b < nq; ++b)
            if (g_comps.instance_write_serial(u32(T_RIGIDBODY), g_qb_inst[b]) > since && !(g_qb_flag[b] & QB_DIRTY)) {
                g_qb_flag[b] |= QB_DIRTY; g_qb_cand.push_back(b);
            }
    // the colliders written since
    if (T_COLLIDER >= 0 && g_comps.tracks_writes(u32(T_COLLIDER))) {
        for (u32 k = 0; k < Q.ncols; ++k)
            if (g_comps.instance_write_serial(u32(T_COLLIDER), g_q_inst[k]) > since && !g_q_mark[k]) { g_q_mark[k] = 1; g_q_list.push_back(k); }
    } else {
        for (u32 k = 0; k < Q.ncols; ++k) if (!g_q_mark[k]) { g_q_mark[k] = 1; g_q_list.push_back(k); }   // not tracked: all
    }
    // the objects a compose moved since (or turned on or off)
    const u64 nc = g_entities.change_count();
    auto give_up = [&]() {                                                // what was marked so far, unmarked
        for (u32 k : g_q_list) g_q_mark[k] = 0;
        for (u32 b : g_qb_cand) g_qb_flag[b] &= u16(~QB_DIRTY);
        g_q_list.clear(); g_qb_cand.clear();
        return false;
    };
    for (u64 l = g_q_log; l < nc; ++l) {
        const i32 e = g_entities.changed_at(l);
        if (e <= 0 || u32(e) >= ENTITY_CAP || !g_entities.alive(e)) continue;
        const i32 qk = g_q_of_entity[e], qb = g_qb_of_entity[e];
        const bool on = g_entities.active_world(e) && !(regions && region_frozen(e));
        if (qk >= 0 && !on) return give_up();                             // a collider left the world
        if (qk < 0 && on && T_COLLIDER >= 0 && g_comps.has(u32(T_COLLIDER), e)) return give_up();   // one joined it
        if (qb >= 0 && !on) return give_up();
        if (qb < 0 && on && T_RIGIDBODY >= 0 && g_comps.has(u32(T_RIGIDBODY), e) && g_q_bodies) return give_up();
        if (qk >= 0 && !g_q_mark[qk]) { g_q_mark[qk] = 1; g_q_list.push_back(u32(qk)); }
        if (qb >= 0 && !(g_qb_flag[qb] & QB_DIRTY)) { g_qb_flag[qb] |= QB_DIRTY; g_qb_cand.push_back(u32(qb)); }
    }
    // a changed body's colliders change with it
    for (u32 b : g_qb_cand)
        for (u32 j = g_qb_part_at[b]; j < g_qb_part_at[b + 1]; ++j) {
            const u32 k = g_qb_cols[j];
            if (!g_q_mark[k]) { g_q_mark[k] = 1; g_q_list.push_back(k); }
        }
    // ...and a changed collider's body (its COM, its kind)
    for (u32 k : g_q_list) {
        const i32 b = Q.cols[k].body;
        if (b >= 0 && !(g_qb_flag[b] & QB_DIRTY)) {
            g_qb_flag[b] |= QB_DIRTY; g_qb_cand.push_back(u32(b));
            for (u32 j = g_qb_part_at[b]; j < g_qb_part_at[b + 1]; ++j) {
                const u32 kj = g_qb_cols[j];
                if (!g_q_mark[kj]) { g_q_mark[kj] = 1; g_q_list.push_back(kj); }
            }
        }
    }
    // re-entered, re-posed
    bool trig_changed = false;
    for (u32 k : g_q_list) {
        const u8 was_trig = Q.cols[k].trigger;
        q_entry(k, g_q_inst[k], g_q_ent[k]);
        if (Q.cols[k].trigger != was_trig) trig_changed = true;
    }
    for (u32 b : g_qb_cand) { q_body_kind(b); q_body_com(b); }
    for (u32 k : g_q_list) {
        q_pose(k);
        const fp w = Q.cols[k].hi.x - Q.cols[k].lo.x;
        if (w > Q_WIDE) { if (std::find(g_q_wide.begin(), g_q_wide.end(), k) == g_q_wide.end()) g_q_wide.push_back(k); }
        else if (w > g_q_widest) g_q_widest = w;
        g_q_mark[k] = 0;
    }
    for (u32 b : g_qb_cand) g_qb_flag[b] &= u16(~QB_DIRTY);
    if (trig_changed) { g_q_trig.clear(); for (u32 k = 0; k < Q.ncols; ++k) if (Q.cols[k].trigger) g_q_trig.push_back(k); }
    if (!g_q_list.empty()) q_sort_x();
    g_q_stat_dirty += g_q_list.size();
    ++g_q_stat_inc;
    return true;
}

// Scene → the query world and the solver's. `bodies` false gathers every collider as part of the
// world (the simple model answering a physics query). Only the pass itself (`pass`) may touch
// component state — a query can run from presentation, where writing sim state is forbidden — so
// only it binds joints, and only it builds the solver world (a query needs only the colliders).
static void physics_gather(bool bodies, bool pass) {
    RbWorld& W = g_rbw;
    RbWorld& Q = g_rbq;
    for (u32 b = 0; b < W.nbodies; ++b)                    // forget last tick's map
        if (u32(g_rb_ent[b]) < ENTITY_CAP) g_rb_of_entity[g_rb_ent[b]] = -1;
    for (u32 k = 0; k < W.ncols; ++k)                      // ...and which query colliders it stepped
        if (g_rbc_inst[k] < Q.ncols) g_q_sel[g_rbc_inst[k]] = -1;
    W.nbodies = W.ncols = W.njoints = 0;
    g_rb_budget_hit = 0;
    residency_peek_tick();                                 // stored-record unpacks: this tick's become last tick's
    g_rb_over[0] = g_rb_over[2] = 0;                       // (the live colliders' count is the rebuild's)
    // A DORMANT REGION is skipped whole (engine/scene/region.h): its bodies, colliders and joints
    // are not gathered, so nothing in there is integrated, paired or touched — and, unlike an
    // inactive object, nothing in there is forgotten either.
    const bool regions = region_gate();
    const u64 nc = g_entities.change_count();
    g_q_layout_now = phys_layout();
    const bool keep = !g_full_walks && !g_rb_full_gather && g_q_primed && !g_q_dirty_all && bodies == g_q_bodies &&
                      !(pass && g_q_pass_owed) && g_q_layout == g_q_layout_now &&
                      g_q_struct == g_entities.structure_version() && g_q_hi == g_entities.high_index() &&
                      g_q_frozen == frozen_generation() && nc - g_q_log <= EntityPool::CHANGE_LOG;
    if (!keep || !q_update(regions)) {
        q_build_full(bodies, pass, regions);
        g_q_pass_owed = !pass;                              // the pass's own write (has_last) is still owed
    }
    g_q_primed = true; g_q_bodies = bodies; g_q_dirty_all = false;
    g_q_layout = g_q_layout_now; g_q_struct = g_entities.structure_version();
    g_q_hi = g_entities.high_index(); g_q_frozen = frozen_generation(); g_q_log = nc;
    g_q_wser = g_comps.write_serial();
    if (!(bodies && pass)) {                                // a query: the colliders are all it reads
        g_qb_cand_owed = !g_q_full_now;                     // (a rebuild is followed by one: g_q_pass_owed)
        if (g_rb_budget_hit & ~g_rb_budget_said & 2) {
            g_rb_budget_said |= 2;
            std::printf("[bliss] physics: %u colliders are live at once and physics_colliders holds %u — %u are left out "
                        "of the world; raise project.json \"caps\": {\"physics_colliders\": ...} to at least %u\n",
                        g_q_cap + g_rb_over[1], g_q_cap, g_rb_over[1], g_q_cap + g_rb_over[1]);
        }
        return;
    }

    // 4. WHAT THE SOLVER STEPS
    const u32 nq = g_qb_n;
    const int hz = g_engine.sim_hz() > 0 ? g_engine.sim_hz() : 10;
    const fp dt = fp::from_ratio(1, hz);
    const fp margin = g_rbc.margin, slack = fp::from_ratio(5, 100);
    const fp glen = fp_length(g_phys_gravity);
    // last pass's per-pass flags and picks, cleared (what a body was then is looked at again below
    // only when it was written or moved: one that was not is as it was, resting and unreached)
    const u16 PER_PASS = QB_ACTIVE | QB_FORCED | QB_IN | QB_KIN_MOVING | QB_RING2 | QB_SETTLE;
    if (!g_q_full_now) {                                    // the bodies looked at: written or moved since,
        for (u32 b : g_qb_cand) g_qb_flag[b] |= QB_DIRTY;   // and every one flagged last pass (one the
        for (u32 b : g_qb_prev)                             // budget left out was not written)
            if (b < nq && !(g_qb_flag[b] & QB_DIRTY)) { g_qb_flag[b] |= QB_DIRTY; g_qb_cand.push_back(b); }
        for (u32 b : g_qb_cand) g_qb_flag[b] &= u16(~QB_DIRTY);
    }
    g_qb_cand_owed = false;
    for (u32 b : g_qb_prev) if (b < nq) { g_qb_flag[b] &= u16(~PER_PASS); g_qb_sel[b] = -1; }
    if (g_q_full_now) for (u32 b = 0; b < nq; ++b) { g_qb_flag[b] &= u16(~PER_PASS); g_qb_sel[b] = -1; }
    g_qb_prev.clear();
    auto flag = [&](u32 b, u16 f) {
        if (!(g_qb_flag[b] & PER_PASS)) g_qb_prev.push_back(b);
        g_qb_flag[b] |= f;
    };
    // 4a. each body looked at: ACTIVE (rb_step will sweep it: awake, disturbed, held, pushed, moved, a
    //     kinematic given a move) or FORCED (stepped anyway: its pass write-back would change its
    //     state, it is jointed, nested, or carries a body)
    for (u32 b : g_qb_cand) {
        const i32 e = g_qb_ent[b];
        const RigidBodyState* r = rb_live(b);
        const Transform& lt = g_entities.local(e);
        const bool kin = (g_qb_flag[b] & QB_KIN) != 0;
        const bool moved = r->has_last && !(lt.pos == v3raw(r->lpx, r->lpy, r->lpz) &&
                                            lt.rot.x.raw == r->lqx && lt.rot.y.raw == r->lqy &&
                                            lt.rot.z.raw == r->lqz && lt.rot.w.raw == r->lqw);
        const bool pushed = r->jx || r->jy || r->jz || r->kx || r->ky || r->kz;
        const bool forced = r->fx || r->fy || r->fz || r->tx || r->ty || r->tz;
        const bool active = kin ? moved : (r->awake || r->wake || r->hold_on || moved || pushed || forced);
        if (active) flag(b, QB_ACTIVE);
        if (kin && moved) flag(b, QB_KIN_MOVING);
        // AT REST IN ITS OWN STATE: the pass's write-back would leave every field as it is
        const bool hold_still = r->hpx == r->htx && r->hpy == r->hty && r->hpz == r->htz && r->hpqx == r->hqx &&
                                r->hpqy == r->hqy && r->hpqz == r->hqz && r->hpqw == r->hqw;
        const bool rest = r->has_last && !moved && !r->wake && r->settle_wait == 0 && hold_still &&
                          (!kin || (r->awake && !r->vx && !r->vy && !r->vz && !r->wx && !r->wy && !r->wz));
        // not at rest in its own state, and nothing will move it: the write-back it is due is done in
        // place below (unless a ring reaches it, and it is stepped after all)
        if (!rest && !active) flag(b, QB_SETTLE);
        else if (!rest) flag(b, QB_FORCED);
        if (g_rb_full_gather) flag(b, QB_FORCED);
    }
    // ...the bodies always stepped: nested, carrying a body (structure: kept between rebuilds), and
    // a joint's two ends (a joint to an awake body wakes a sleeper at once)
    // (2026-11-30: on the rebuild's own pass the list was made and not flagged, so a tray and its rider
    // were not stepped together that tick: a ring that reached the rider stepped it alone, with nothing
    // under it, and it fell into the tray)
    static std::vector<u32> carry;                          // (a carried body not looked at: kept from the rebuild)
    if (g_q_full_now) { carry.clear(); for (u32 b = 0; b < nq; ++b) if (g_qb_flag[b] & QB_CARRY) carry.push_back(b); }
    for (u32 b : carry) if (b < nq) flag(b, QB_FORCED);
    if (T_JOINT >= 0) {
        const u32 T = u32(T_JOINT);
        for (u32 i = 0; i < g_comps.instance_count(T); ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            const auto* js = static_cast<const JointState*>(g_comps.instance_state_c(T, i));
            if (!g_entities.active_world(e) || js->enabled <= 500) continue;
            const i32 a = owner_live(e);
            const i32 o = js->connected;
            const i32 bo = (o >= 0 && g_entities.is_object(o) && g_entities.active_world(o)) ? owner_live(o) : -1;
            if (a >= 0) flag(u32(a), QB_FORCED | QB_RING2);
            if (bo >= 0) flag(u32(bo), QB_FORCED | QB_RING2);
        }
    }
    auto in_now = [&](i32 b) { return b >= 0 && (g_qb_flag[b] & (QB_ACTIVE | QB_FORCED | QB_IN)); };
    // 4b. the active colliders (and triggers), and their bounds grown by all this tick can move them
    //     (rb_step ▸ 1, made larger, never smaller: an extra passive collider changes nothing)
    u32 nsrc = 0;
    u32* src = g_q_order;
    Vec3fp* box = g_q_box;
    g_q_list.clear();
    for (u32 b : g_qb_prev)
        if (g_qb_flag[b] & QB_ACTIVE)
            for (u32 j = g_qb_part_at[b]; j < g_qb_part_at[b + 1]; ++j) g_q_list.push_back(g_qb_cols[j]);
    for (u32 k : g_q_trig) if (Q.cols[k].body < 0 || !(g_qb_flag[Q.cols[k].body] & QB_ACTIVE)) g_q_list.push_back(k);
    std::sort(g_q_list.begin(), g_q_list.end());
    bool lists_full = false;                                // a contact list at its cap: the touching rule walks all
    for (u32 k : g_q_list) {
        const RbCollider& c = Q.cols[k];
        const i32 b = c.body;
        q_local_fill(k);
        if (u32(g_q_ent[k]) < ENTITY_CAP) g_q_active[g_q_ent[k]] = 1;
        if (const ColliderState* cs = collider_c(g_q_ent[k])) if (cs->contact_count >= i32(COLLIDER_MAX_CONTACTS)) lists_full = true;
        fp ex = margin + slack;
        if (b >= 0) {
            const RigidBodyState* r = rb_live(u32(b));
            const fp reach = fp_length(c.local.p - g_qb_com[b]) + rb_shape_bound(c.shape);
            if (g_qb_flag[b] & QB_KIN_MOVING) {
                const Transform& ow = g_entities.world(g_qb_ent[b]);
                ex += fp_length(c.world.p - (ow.pos + q_rotate(ow.rot, c.local.p - g_qb_com[b]))) + reach * fp::from_int(2);
            } else {
                const fp im = r->mass > 0 ? fp::from_ratio(1000, r->mass) : fp_zero;
                ex += (fp_length(v3raw(r->vx, r->vy, r->vz)) + fp_length(v3raw(r->jx, r->jy, r->jz)) * im) * dt;
                ex += glen * fp_abs(fp::from_ratio(r->gravity, 1000)) * dt * dt;
                ex += fp_length(v3raw(r->wx, r->wy, r->wz)) * dt * reach;
                ex += fp_length(v3raw(r->fx, r->fy, r->fz)) * im * dt * dt;
                if (r->kx || r->ky || r->kz || r->tx || r->ty || r->tz) ex += reach * fp::from_int(2);
                if (r->hold_on) {
                    const Transform& ow = g_entities.world(g_qb_ent[b]);
                    const Vec3fp grab = ow.pos + q_rotate(ow.rot, v3raw(r->hrx, r->hry, r->hrz));
                    ex += fp_length(v3raw(r->htx, r->hty, r->htz) - grab) + reach + slack;
                }
            }
        }
        const Vec3fp ev = { ex, ex, ex };
        box[2 * nsrc] = c.lo - ev; box[2 * nsrc + 1] = c.hi + ev;
        src[nsrc++] = (b >= 0 && (g_qb_flag[b] & QB_KIN_MOVING)) ? (k | 0x80000000u) : k;
    }
    // 4c. THE RINGS: every passive collider the sources' bounds reach (its own grown by the margin)
    //     joins, with its body; round a body a kinematic move can wake at once, and a jointed one,
    //     the colliders it reaches join too (rb_step ▸ 2b sweeps a body woken at once against them).
    //     Each source stabs the query world's x order (membership only: no order comes out of it).
    static std::vector<u32> statics_in;
    statics_in.clear();
    const Vec3fp mv = { margin, margin, margin };
    // a passive collider a source's bounds reach joins (an extra one changes nothing: the rule is a superset)
    auto reached = [&](u32 k, bool kin_src) {
        const RbCollider& c = Q.cols[k];
        const i32 b = c.body;
        if (c.trigger) return;
        if (b >= 0) {
            if (in_now(b)) { if (kin_src && (g_qb_flag[b] & QB_IN) && !(g_qb_flag[b] & (QB_ACTIVE | QB_FORCED))) flag(u32(b), QB_RING2); return; }
            flag(u32(b), u16(QB_IN | (kin_src ? QB_RING2 : 0)));
        } else if (g_q_sel[k] != -2) {
            g_q_sel[k] = -2; statics_in.push_back(k);                        // a static in reach
        }
    };
    auto overlap = [&](const RbCollider& c, const Vec3fp& sl, const Vec3fp& sh) {
        return !(c.hi.x < sl.x || c.lo.x > sh.x || c.hi.y < sl.y || c.lo.y > sh.y || c.hi.z < sl.z || c.lo.z > sh.z);
    };
    auto ring = [&](u32 n, bool second) {
        if (!n) return;
        if (u64(n) * 16 > Q.ncols) {
            // MANY SOURCES (a room woken at once): every collider asks the sources, sorted by low x
            std::vector<u32>& o = g_q_ring_order;
            o.resize(n);
            for (u32 s = 0; s < n; ++s) o[s] = s;
            std::sort(o.begin(), o.end(), [&](u32 a, u32 b2) { return box[2 * a].x < box[2 * b2].x || (box[2 * a].x == box[2 * b2].x && a < b2); });
            fp widest = fp_zero;
            for (u32 s = 0; s < n; ++s) { const fp w = box[2 * s + 1].x - box[2 * s].x; if (w > widest) widest = w; }
            for (u32 k = 0; k < Q.ncols; ++k) {
                const RbCollider& c = Q.cols[k];
                if (c.trigger || (c.body >= 0 && in_now(c.body) && !(g_qb_flag[c.body] & QB_IN)) || g_q_sel[k] == -2) continue;
                const Vec3fp lo = c.lo - mv, hi = c.hi + mv;
                u32 a0 = 0, a1 = n;
                while (a0 < a1) { const u32 m = (a0 + a1) / 2; if (box[2 * o[m]].x < lo.x - widest) a0 = m + 1; else a1 = m; }
                bool hit = false, kin_hit = false;
                for (u32 s = a0; s < n && box[2 * o[s]].x <= hi.x; ++s) {
                    const Vec3fp& sl = box[2 * o[s]]; const Vec3fp& sh = box[2 * o[s] + 1];
                    if (sh.x < lo.x || sh.y < lo.y || sl.y > hi.y || sh.z < lo.z || sl.z > hi.z) continue;
                    hit = true;
                    if (!second && (src[o[s]] & 0x80000000u)) kin_hit = true;
                    if (second || kin_hit) break;
                }
                if (hit) reached(k, kin_hit);
            }
            return;
        }
        // FEW SOURCES (a body in the hand): each source stabs the query world's x order, and the wide
        // colliders (floors, walls) are asked one by one
        for (u32 s = 0; s < n; ++s) {
            const Vec3fp sl = box[2 * s] - mv, sh = box[2 * s + 1] + mv;
            const bool kin_src = !second && (src[s] & 0x80000000u);
            const fp from = sl.x - g_q_widest;                               // low x in [sl.x - widest, sh.x]
            usize a0 = 0, a1 = g_q_sx.size();
            while (a0 < a1) { const usize m = (a0 + a1) / 2; if (Q.cols[g_q_sx[m]].lo.x < from) a0 = m + 1; else a1 = m; }
            for (usize j = a0; j < g_q_sx.size(); ++j) {
                const u32 k = g_q_sx[j];
                const RbCollider& c = Q.cols[k];
                if (c.lo.x > sh.x) break;
                if (overlap(c, sl, sh)) reached(k, kin_src);
            }
            for (u32 k : g_q_wide) if (overlap(Q.cols[k], sl, sh)) reached(k, kin_src);
        }
    };
    if (!g_rb_full_gather) {
        ring(nsrc, false);
        // the second ring's sources: the colliders of the bodies a kinematic reached, and the jointed
        u32 n2 = 0;
        for (u32 b : g_qb_prev) {
            if (!(g_qb_flag[b] & QB_RING2)) continue;
            for (u32 j = g_qb_part_at[b]; j < g_qb_part_at[b + 1]; ++j) {
                const RbCollider& c = Q.cols[g_qb_cols[j]];
                const Vec3fp ev = { margin + slack, margin + slack, margin + slack };
                box[2 * n2] = c.lo - ev; box[2 * n2 + 1] = c.hi + ev;
                src[n2++] = g_qb_cols[j];
            }
        }
        ring(n2, true);
        // 4d. A SLEEPER THAT REMEMBERS TOUCHING AN ACTIVE COLLIDER is stepped, so its memory is
        //     updated as the pass always did (RigidBodyState::touching; the colliders' own lists are
        //     kept for every collider, in the solver or not). Its collider is in the active one's
        //     contact list (they are symmetric) unless that list is full: then every body is asked.
        auto touches_active = [&](u32 b) {
            const RigidBodyState* r = rb_live(b);
            for (i32 t = 0; t < r->touch_count && t < i32(RB_TOUCH_MAX); ++t) {
                const i32 o = r->touching[t];
                if (o >= 0 && u32(o) < ENTITY_CAP && g_q_active[o]) return true;
            }
            return false;
        };
        if (nsrc && (lists_full || g_q_full_now)) {
            for (u32 b = 0; b < nq; ++b) if (!in_now(i32(b)) && touches_active(b)) flag(b, QB_IN);
        } else if (nsrc) {
            for (u32 s = 0; s < nsrc; ++s) {
                const ColliderState* cs = collider_c(g_q_ent[src[s] & 0x7fffffffu]);
                if (!cs) continue;
                for (i32 k = 0; k < cs->contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k) {
                    const i32 o = cs->contacts[k];
                    const i32 qo = (o >= 0 && u32(o) < ENTITY_CAP) ? g_q_of_entity[o] : -1;
                    const i32 b = qo >= 0 ? Q.cols[qo].body : -1;
                    if (b >= 0 && !in_now(b) && touches_active(u32(b))) flag(u32(b), QB_IN);
                }
            }
        }
    }
    for (u32 s = 0; s < nsrc; ++s) { const i32 e = g_q_ent[src[s] & 0x7fffffffu]; if (u32(e) < ENTITY_CAP) g_q_active[e] = 0; }
    // 4e. SETTLED IN PLACE: a body that is due its first write-back (a room just woken, a scene just
    //     built: has_last unset), or that kept a turn or a hold target, and that nothing reaches, has
    //     exactly what the pass would write written here — rb_step does not touch a passive body that
    //     pairs with nothing (a kinematic one it calls awake and still), and the write-back is then
    //     all bookkeeping. So waking a region of 10,000 bodies steps none of them.
    for (u32 b : g_qb_prev) {
        if (!(g_qb_flag[b] & QB_SETTLE) || in_now(i32(b))) continue;
        const i32 e = g_qb_ent[b];
        RigidBodyState* r = rb_live_w(b);
        const Transform& lt = g_entities.local(e);
        if (g_qb_flag[b] & QB_KIN) {
            r->vx = r->vy = r->vz = r->wx = r->wy = r->wz = 0;
            r->awake = 1;
        }
        r->settle_wait = 0;
        r->wake = 0;
        r->fx = r->fy = r->fz = r->tx = r->ty = r->tz = 0;
        r->jx = r->jy = r->jz = r->kx = r->ky = r->kz = 0;
        r->lpx = lt.pos.x.raw; r->lpy = lt.pos.y.raw; r->lpz = lt.pos.z.raw;
        r->lqx = lt.rot.x.raw; r->lqy = lt.rot.y.raw; r->lqz = lt.rot.z.raw; r->lqw = lt.rot.w.raw;
        r->has_last = 1;
        r->hpx = r->htx; r->hpy = r->hty; r->hpz = r->htz;
        r->hpqx = r->hqx; r->hpqy = r->hqy; r->hpqz = r->hqz; r->hpqw = r->hqw;
    }
    // 4f. the solver's bodies, in attach order (physics_bodies is their budget now: what moves)
    std::sort(g_qb_prev.begin(), g_qb_prev.end());
    // MORE THAN physics_bodies TO STEP (2026-12-06, a pushed body kept 3.35 m/s and
    // moved 0.00 m, never asleep): the budget went in attach order, so the same last bodies were left out
    // every tick, for good — not stepped, not written, their velocity kept. Over the budget, the bodies the
    // game touched this tick (held, woken, pushed, forced) go first, then the ones left out longest (their
    // settle_wait counts the ticks), then attach order; the solver still takes them in attach order.
    auto qb_key = [&](u32 b) {
        const RigidBodyState* r = rb_live(b);
        const bool touched = r->hold_on || r->wake || r->jx || r->jy || r->jz || r->kx || r->ky || r->kz ||
                             r->fx || r->fy || r->fz || r->tx || r->ty || r->tz;
        const u32 wait = r->settle_wait > 0 ? u32(r->settle_wait) : 0u;
        return (u64(touched ? 0u : 1u) << 63) | (u64(0x7fffffffu - (wait < 0x7fffffffu ? wait : 0x7fffffffu)) << 32) | b;
    };
    u64 cut = ~0ull;                                       // over the budget: the last key taken
    if (g_rb_body_cap) {
        u32 want = 0;
        for (u32 b : g_qb_prev) if (in_now(i32(b))) ++want;
        if (want > g_rb_body_cap) {
            std::vector<u64> keys;
            keys.reserve(want);
            for (u32 b : g_qb_prev) if (in_now(i32(b))) keys.push_back(qb_key(b));
            std::nth_element(keys.begin(), keys.begin() + (g_rb_body_cap - 1), keys.end());
            cut = keys[g_rb_body_cap - 1];
        }
    }
    for (u32 b : g_qb_prev) {
        if (!in_now(i32(b))) continue;
        if (W.nbodies >= g_rb_body_cap || (cut != ~0ull && qb_key(b) > cut)) {
            g_rb_budget_hit |= 1; ++g_rb_over[0];
            if (cut != ~0ull) { RigidBodyState* r = rb_live_w(b); if (r->settle_wait < 0x7fffffff) ++r->settle_wait; }
            continue;
        }
        const i32 e = g_qb_ent[b];
        g_qb_sel[b] = i32(W.nbodies);
        g_rb_of_entity[e] = i32(W.nbodies);
        g_rb_ent[W.nbodies] = e;
        g_rb_inst[W.nbodies] = g_qb_inst[b];
        ++W.nbodies;
    }
    // ...and its colliders, in attach order: every one of those bodies', the statics in reach, the triggers
    g_q_list.clear();
    for (u32 b : g_qb_prev)
        if (g_qb_sel[b] >= 0)
            for (u32 j = g_qb_part_at[b]; j < g_qb_part_at[b + 1]; ++j) g_q_list.push_back(g_qb_cols[j]);
    for (u32 k : statics_in) g_q_list.push_back(k);
    for (u32 k : g_q_trig) if (Q.cols[k].body < 0 && g_q_sel[k] != -2) g_q_list.push_back(k);
    if (g_rb_full_gather) for (u32 k = 0; k < Q.ncols; ++k) if (Q.cols[k].body < 0 && g_q_sel[k] != -2 && !Q.cols[k].trigger) g_q_list.push_back(k);
    std::sort(g_q_list.begin(), g_q_list.end());
    g_q_list.erase(std::unique(g_q_list.begin(), g_q_list.end()), g_q_list.end());
    for (u32 k : g_q_list) {
        const RbCollider& c = Q.cols[k];
        if (W.ncols >= g_rb_col_cap) { g_rb_budget_hit |= 4; ++g_rb_over[2]; continue; }
        q_local_fill(k);
        RbCollider& w = W.cols[W.ncols];
        w = c;
        w.body = c.body >= 0 ? g_qb_sel[c.body] : -1;
        g_rbc_inst[W.ncols] = k;                             // its query collider
        g_rbc_ent[W.ncols] = g_q_ent[k];
        g_q_sel[k] = i32(W.ncols);
        ++W.ncols;
    }
    for (u32 k : statics_in) if (g_q_sel[k] == -2) g_q_sel[k] = -1;   // (a static the budget left out)
    g_rb_solver_bodies = W.nbodies; g_rb_solver_cols = W.ncols;
    // a budget the awake world outgrew: said once, with the cap to raise
    if (g_rb_budget_hit & ~g_rb_budget_said) {
        const u32 now = g_rb_budget_hit & ~g_rb_budget_said;
        g_rb_budget_said |= now;
        if (now & 1) std::printf("[bliss] physics: %u bodies are to be stepped at once and physics_bodies holds %u — %u are not "
                                 "simulated; raise project.json \"caps\": {\"physics_bodies\": ...} to at least %u\n",
                                 g_rb_body_cap + g_rb_over[0], g_rb_body_cap, g_rb_over[0], g_rb_body_cap + g_rb_over[0]);
        if (now & 2) std::printf("[bliss] physics: %u colliders are live at once and physics_colliders holds %u — %u are left out "
                                 "of the world; raise project.json \"caps\": {\"physics_colliders\": ...} to at least %u\n",
                                 g_q_cap + g_rb_over[1], g_q_cap, g_rb_over[1], g_q_cap + g_rb_over[1]);
        if (now & 4) std::printf("[bliss] physics: %u colliders are to be stepped at once and physics_solver_colliders holds %u — "
                                 "%u are not simulated; raise project.json \"caps\": {\"physics_solver_colliders\": ...} to at least %u\n",
                                 g_rb_col_cap + g_rb_over[2], g_rb_col_cap, g_rb_over[2], g_rb_col_cap + g_rb_over[2]);
    }
    // 5. mass properties: the solver's colliders grouped by body (counting sort, attach order kept)
    const u32 nb = W.nbodies;
    for (u32 b = 0; b <= nb; ++b) g_rb_part_at[b] = 0;
    for (u32 k = 0; k < W.ncols; ++k) if (W.cols[k].body >= 0) ++g_rb_part_at[W.cols[k].body + 1];
    for (u32 b = 0; b < nb; ++b) g_rb_part_at[b + 1] += g_rb_part_at[b];
    {
        // a running cursor per body (the union-find scratch, free until rb_step)
        u32* cursor = reinterpret_cast<u32*>(g_rbw.scratch.uf);
        for (u32 b = 0; b < nb; ++b) cursor[b] = g_rb_part_at[b];
        for (u32 k = 0; k < W.ncols; ++k) {
            const RbCollider& c = W.cols[k];
            if (c.body < 0) continue;
            RbPart& p = g_rb_parts[cursor[c.body]++];
            p.shape = c.shape; p.pose = c.local;
        }
    }
    for (u32 b = 0; b < nb; ++b) {
        RbBody& B = W.bodies[b];
        B = RbBody{};
        const i32 e = g_rb_ent[b];
        const RigidBodyState* r = rigidbody_c(e);
        const Transform& ow = g_entities.world(e);
        // a RigidBody under another rides it: kinematic, like an immovable (mass 0) one
        bool nested = false;
        for (i32 p = g_entities.parent(e); p >= 0 && p != EntityPool::ROOT; p = g_entities.parent(p))
            if (u32(p) < ENTITY_CAP && g_rb_of_entity[p] >= 0) { nested = true; break; }
        const bool kin = r->kinematic > 500 || r->mass <= 0 || nested;
        B.kind = kin ? RB_KINEMATIC : RB_DYNAMIC;
        Vec3fp com = {};
        // A body ASLEEP with one shape centred on it (a box) has its COM at its origin: its mass
        // and inertia are left for the tick that wakes it (rb_step asks physics_mass_fn).
        const u32 np0 = g_rb_part_at[b], npn = g_rb_part_at[b + 1] - np0;
        const bool lazy = !kin && pass && !r->awake && !r->wake && !r->hold_on && npn == 1 &&
                          g_rb_parts[np0].pose.p == Vec3fp{} && q_is_identity(g_rb_parts[np0].pose.q);
        if (lazy) {
            B.mass_pending = 1;
        } else if (!kin) {
            const RbMass m = rb_mass_properties(fp::from_ratio(r->mass, 1000), g_rb_parts + np0, npn);
            B.inv_mass = m.inv_mass; B.inv_inertia = m.inv_inertia; com = m.com;
        }
        g_rb_com[b] = com;
        B.x = ow.pos + q_rotate(ow.rot, com);
        B.q = ow.rot;
        B.v = v3raw(r->vx, r->vy, r->vz);
        B.w = v3raw(r->wx, r->wy, r->wz);
        B.awake = r->awake ? 1 : 0;
        B.sleep_ticks = u32(r->sleep_ticks);
        B.wait = u32(r->settle_wait);
        B.gravity_scale = fp::from_ratio(r->gravity, 1000);
        B.lin_damping = fp::from_ratio(r->lin_damping, 1000);
        B.ang_damping = fp::from_ratio(r->ang_damping, 1000);
        B.force = v3raw(r->fx, r->fy, r->fz);
        B.torque = v3raw(r->tx, r->ty, r->tz);
        B.wake = r->wake ? 1 : 0;
        const Transform& lt = g_entities.local(e);
        const bool moved = r->has_last && !(lt.pos == v3raw(r->lpx, r->lpy, r->lpz) &&
                                            lt.rot.x.raw == r->lqx && lt.rot.y.raw == r->lqy &&
                                            lt.rot.z.raw == r->lqz && lt.rot.w.raw == r->lqw);
        if (kin) {
            // a kinematic body goes from where the pass last left it to where it is now
            B.x_end = B.x; B.q_end = B.q;
            if (moved) {
                const i32 par = g_entities.parent(e);
                Vec3fp p0 = v3raw(r->lpx, r->lpy, r->lpz);
                Quatfp q0 = qraw(r->lqx, r->lqy, r->lqz, r->lqw);
                if (par != EntityPool::ROOT) {
                    const Transform& pw = g_entities.world(par);
                    p0 = pw.pos + q_rotate(pw.rot, p0 * pw.scale);
                    q0 = q_normalize(q_mul(pw.rot, q0));
                }
                B.x = p0 + q_rotate(q0, com); B.q = q0;
            }
            B.v = {}; B.w = {};
        } else if (moved) {
            B.wake = 1;                                       // moved by someone else: wake
        }
        if (r->hold_on && !kin) {
            B.hold = 1; B.hold_rot = r->hold_rot ? 1 : 0;
            B.hold_r = v3raw(r->hrx, r->hry, r->hrz) - com;
            B.hold_p1 = v3raw(r->htx, r->hty, r->htz);
            B.hold_p0 = v3raw(r->hpx, r->hpy, r->hpz);
            B.hold_q1 = qraw(r->hqx, r->hqy, r->hqz, r->hqw);
            B.hold_q0 = qraw(r->hpqx, r->hpqy, r->hpqz, r->hpqw);
            B.hold_compliance = fp::from_raw(r->h_compliance);
            B.hold_ang_compliance = fp::from_raw(r->h_ang_compliance);
            B.hold_damping = fp::from_raw(r->h_damping);
            B.hold_max_force = fp::from_raw(r->h_max_force);
        }
    }
    for (u32 k = 0; k < W.ncols; ++k) {                     // collider poses about the COM
        RbCollider& c = W.cols[k];
        if (c.body >= 0) c.local.p = c.local.p - g_rb_com[c.body];
    }
    // 4. joints
    if (bodies && pass && T_JOINT >= 0) {
        const u32 T = u32(T_JOINT);
        for (u32 i = 0; i < g_comps.instance_count(T) && W.njoints < g_rb_joint_cap; ++i) {
            const i32 e = g_comps.instance_entity(T, i);
            auto* js = static_cast<JointState*>(g_comps.instance_state(T, i));
            if (!g_entities.active_world(e) || js->enabled <= 500) continue;
            const i32 other = js->connected;
            // either end in a dormant region: the joint waits with it (never re-bound to the world)
            if (regions && (region_frozen(e) || (other >= 0 && region_frozen(other)))) continue;
            const i32 a = owner_body(e);
            const i32 b = (other >= 0 && g_entities.is_object(other) && g_entities.active_world(other))
                ? owner_body(other) : -1;
            if ((a < 0 && b < 0) || a == b) continue;
            if (!js->bound) {
                // fix the frames from the joint object's pose as it is now
                const Transform& jw = g_entities.world(e);
                const int ax = js->axis > 1500 ? 2 : js->axis > 500 ? 1 : 0;
                const Vec3fp units[3] = { { fp_one, fp_zero, fp_zero }, { fp_zero, fp_one, fp_zero },
                                          { fp_zero, fp_zero, fp_one } };
                const Vec3fp axis_w = q_rotate(jw.rot, units[ax]);
                const Vec3fp ref_w = q_rotate(jw.rot, units[(ax + 1) % 3]);
                auto frame = [&](i32 body, i64* r3, i64* a3, i64* f3) {
                    Vec3fp rr = jw.pos, aa = axis_w, ff = ref_w;
                    if (body >= 0) {
                        const Transform& bw = g_entities.world(g_rb_ent[body]);
                        const Quatfp ib = q_conjugate(bw.rot);
                        rr = q_rotate(ib, jw.pos - bw.pos); aa = q_rotate(ib, axis_w); ff = q_rotate(ib, ref_w);
                    }
                    r3[0] = rr.x.raw; r3[1] = rr.y.raw; r3[2] = rr.z.raw;
                    a3[0] = aa.x.raw; a3[1] = aa.y.raw; a3[2] = aa.z.raw;
                    f3[0] = ff.x.raw; f3[1] = ff.y.raw; f3[2] = ff.z.raw;
                };
                // the solver measures B's motion relative to A: A is `connected` (or the world),
                // B the joint's own body — so a door turning about +axis opens to +angle and a
                // drawer sliding along +axis comes out to +distance, as the inspector reads them
                frame(b, &js->rax, &js->aax, &js->fax);
                frame(a, &js->rbx, &js->abx, &js->fbx);
                const Quatfp qa = b >= 0 ? g_entities.world(g_rb_ent[b]).rot : Quatfp::identity();
                const Quatfp qb = a >= 0 ? g_entities.world(g_rb_ent[a]).rot : Quatfp::identity();
                const Quatfp qr = q_normalize(q_mul(q_conjugate(qa), qb));
                js->qrx = qr.x.raw; js->qry = qr.y.raw; js->qrz = qr.z.raw; js->qrw = qr.w.raw;
                js->bound = 1;
            }
            RbJoint& j = W.joints[W.njoints];
            j = RbJoint{};
            j.kind = js->kind > 1500 ? RBJ_FIXED : js->kind > 500 ? RBJ_SLIDER : RBJ_HINGE;
            j.a = b; j.b = a;                                  // see the binding above
            j.ra = v3raw(js->rax, js->ray, js->raz) - (b >= 0 ? g_rb_com[b] : Vec3fp{});
            j.rb = v3raw(js->rbx, js->rby, js->rbz) - (a >= 0 ? g_rb_com[a] : Vec3fp{});
            j.axa = v3raw(js->aax, js->aay, js->aaz); j.axb = v3raw(js->abx, js->aby, js->abz);
            j.refa = v3raw(js->fax, js->fay, js->faz); j.refb = v3raw(js->fbx, js->fby, js->fbz);
            j.qrel = qraw(js->qrx, js->qry, js->qrz, js->qrw);
            j.limited = js->limited > 500 ? 1 : 0;
            if (j.kind == RBJ_HINGE) {
                j.lo = fp::from_ratio(js->lo, 180000) * FP_PI;
                j.hi = fp::from_ratio(js->hi, 180000) * FP_PI;
            } else {
                j.lo = fp::from_ratio(js->lo, 1000); j.hi = fp::from_ratio(js->hi, 1000);
            }
            j.compliance = fp::from_ratio(js->compliance, 1000000);
            j.damping = fp::from_ratio(js->damping, 1000);
            g_rbj_inst[W.njoints] = i32(i);
            ++W.njoints;
        }
    }
}

// PhysicsContactEvent / CH_PHYSICS_CONTACT: engine/sim/rigid.h (game code listens for them).
// CH_COLLISION is 1 (engine/sim/collision.h), CH_NET_PEER 2 (engine/net/lockstep.h): mp-latejoin
// and physics-advanced both once claimed 2 (the bus asserts a double registration).
static_assert(CH_PHYSICS_CONTACT != CH_COLLISION && CH_PHYSICS_CONTACT != CH_NET_PEER,
              "sim bus channel ids must be distinct");
static_assert(CH_REGION != CH_COLLISION && CH_REGION != CH_NET_PEER && CH_REGION != CH_PHYSICS_CONTACT,
              "sim bus channel ids must be distinct");
static constexpr u32 PHYS_EVENTS_PER_TICK = 1024;   // the sim bus is 256 KB a tick

// The mass of a body rb_step woke that physics_gather left pending (one centred shape: COM 0).
static void physics_mass_fn(void*, u32 b, RbBody& B) {
    const RigidBodyState* r = rigidbody_c(g_rb_ent[b]);
    const RbMass m = rb_mass_properties(fp::from_ratio(r->mass, 1000), g_rb_parts + g_rb_part_at[b],
                                        g_rb_part_at[b + 1] - g_rb_part_at[b]);
    B.inv_mass = m.inv_mass; B.inv_inertia = m.inv_inertia;
}

static void physics_advanced_tick() {
    if (!physics_alloc()) return;
    BLISS_PROF_SCOPE("sim.physics");
    // the pass's own parts, profiled (2026-11-26: where a level's asleep racks spend it)
    { BLISS_PROF_SCOPE("phys.gather"); physics_gather(true, true); }
    RbWorld& W = g_rbw;
    W.mass_fn = &physics_mass_fn;
    const int hz = g_engine.sim_hz() > 0 ? g_engine.sim_hz() : 10;
    g_rbc.dt = fp::from_ratio(1, hz);
    g_rbc.substeps = g_physics_substeps ? g_physics_substeps : u32((200 + hz - 1) / hz);
    g_rbc.awake_budget = g_physics_awake_budget;
    g_rbc.gravity = g_phys_gravity;
    g_rbc.sleep_ticks = u32((hz + 1) / 2);                     // half a second still
    g_rbc.depen_ticks = u32(hz * 2 > 255 ? 255 : hz * 2);      // two seconds in old overlap: jammed, kept
    g_rbc.depen_max = fp_one;                                  // any body's old overlap: 1 m/s at most (rigid.h)
    // impulses the game asked for since the last pass land now
    for (u32 b = 0; b < W.nbodies; ++b) {
        RigidBodyState* r = rigidbody_of(g_rb_ent[b]);
        RbBody& B = W.bodies[b];
        if (B.kind != RB_DYNAMIC) continue;
        const Vec3fp j = v3raw(r->jx, r->jy, r->jz), k = v3raw(r->kx, r->ky, r->kz);
        if (!(j == Vec3fp{}) || !(k == Vec3fp{})) {
            B.v = B.v + j * B.inv_mass;
            B.w = B.w + m3_mul(rb_world_inv_inertia(B), k);
            B.wake = 1;
        }
        if (!(B.force == Vec3fp{}) || !(B.torque == Vec3fp{})) B.wake = 1;
    }
    { BLISS_PROF_SCOPE("phys.step"); rb_step(W, g_rbc); }
    if (W.nbodies > g_rb_peak_bodies) g_rb_peak_bodies = W.nbodies;
    if (W.ncols > g_rb_peak_cols) g_rb_peak_cols = W.ncols;
    if (W.stats.pairs > g_rb_peak_pairs) g_rb_peak_pairs = W.stats.pairs;
    if (g_rbq.ncols > g_rb_peak_live_cols) g_rb_peak_live_cols = g_rbq.ncols;
    if (g_qb_n > g_rb_peak_live_bodies) g_rb_peak_live_bodies = g_qb_n;
    // the query world takes the solver's poses and bounds for what it stepped (the rest stood still)
    for (u32 k = 0; k < W.ncols; ++k) {
        RbCollider& q = g_rbq.cols[g_rbc_inst[k]];
        q.world = W.cols[k].world; q.lo = W.cols[k].lo; q.hi = W.cols[k].hi;
    }
    // write back: poses into the transforms, motion into the components
    BLISS_PROF_SCOPE("phys.contacts");             // the write back and the contact lifecycle
    bool moved = false;
    for (u32 b = 0; b < W.nbodies; ++b) {
        const RbBody& B = W.bodies[b];
        const i32 e = g_rb_ent[b];
        RigidBodyState* r = rigidbody_of(e);
        Transform& lt = g_entities.local(e);
        if (B.kind == RB_DYNAMIC && B.awake) {
            const Vec3fp wp = B.x - q_rotate(B.q, g_rb_com[b]);
            const i32 par = g_entities.parent(e);
            if (par == EntityPool::ROOT) { lt.pos = wp; lt.rot = B.q; }
            else {
                lt.pos = world_to_parent_local(par, wp);
                lt.rot = q_normalize(q_mul(q_conjugate(g_entities.world(par).rot), B.q));
            }
            moved = true;
        }
        r->vx = B.v.x.raw; r->vy = B.v.y.raw; r->vz = B.v.z.raw;
        r->wx = B.w.x.raw; r->wy = B.w.y.raw; r->wz = B.w.z.raw;
        if (B.kind != RB_DYNAMIC) { r->vx = r->vy = r->vz = r->wx = r->wy = r->wz = 0; }
        r->awake = B.awake; r->sleep_ticks = i32(B.sleep_ticks);
        r->settle_wait = i32(B.wait);
        r->wake = 0;
        r->fx = r->fy = r->fz = r->tx = r->ty = r->tz = 0;
        r->jx = r->jy = r->jz = r->kx = r->ky = r->kz = 0;
        r->lpx = lt.pos.x.raw; r->lpy = lt.pos.y.raw; r->lpz = lt.pos.z.raw;
        r->lqx = lt.rot.x.raw; r->lqy = lt.rot.y.raw; r->lqz = lt.rot.z.raw; r->lqw = lt.rot.w.raw;
        r->has_last = 1;
        // the hold target the pass just reached is where the next one starts from
        r->hpx = r->htx; r->hpy = r->hty; r->hpz = r->htz;
        r->hpqx = r->hqx; r->hpqy = r->hqy; r->hpqz = r->hqz; r->hpqw = r->hqw;
    }
    if (moved) g_entities.update_world();
    g_phys_fresh = true;

    // CONTACTS. The lifecycle is the simple model's (Collider's symmetric contact list, events on
    // CH_COLLISION), so code written against one model hears the other; the rich event rides
    // CH_PHYSICS_CONTACT beside it.
    if (T_COLLIDER < 0) return;
    const u32 T = u32(T_COLLIDER);
    const u32 n_inst = g_comps.instance_count(T);
    const bool regions = g_frozen_any;            // as physics_gather left it this pass
    // the passive colliders, by entity: every live one the solver did not sweep (stepped or not)
    for (u32 k = 0; k < g_rbq.ncols; ++k) {
        const i32 s = g_q_sel[k];
        if ((s < 0 || !W.cols[s].swept) && u32(g_q_ent[k]) < ENTITY_CAP) g_passive[g_q_ent[k]] = 1;
    }
    auto passive = [](i32 e) { return e >= 0 && u32(e) < ENTITY_CAP && g_passive[e]; };
    u32 n_was = 0;
    // ONLY WHAT A SWEPT COLLIDER TOUCHES (2026-11-28): a contact between two passive colliders is kept as
    // it was, so the lists that can change are the swept colliders' and their partners' (the lists are
    // symmetric). Walked in instance order, they give the events the walk of every list gives, in its
    // order. Every list is walked when that cannot be trusted: the query world was rebuilt this pass (an
    // object turned off, destroyed, a region changed), a swept list is at its cap, or a pair was once left
    // out of one side's full list (g_contacts_asym, until a whole walk finds every list mirrored again).
    static bool g_contacts_asym = false;
    static std::vector<u32> cand;
    bool every = g_q_full_now || g_full_walks || g_contacts_asym;
    if (!every) {
        cand.clear();
        for (u32 k = 0; k < W.ncols && !every; ++k) {
            if (!W.cols[k].swept) continue;
            const u32 qk = g_rbc_inst[k];
            const u32 i = g_q_inst[qk];
            cand.push_back(i);
            const auto* c = static_cast<const ColliderState*>(g_comps.instance_state_c(T, i));
            if (c->contact_count >= i32(COLLIDER_MAX_CONTACTS)) { every = true; break; }
            for (i32 j = 0; j < c->contact_count; ++j) {
                const i32 oi = g_comps.instance_index(T, c->contacts[j]);
                if (oi >= 0) cand.push_back(u32(oi));
            }
        }
        std::sort(cand.begin(), cand.end());
        cand.erase(std::unique(cand.begin(), cand.end()), cand.end());
    }
    // a frozen collider's contacts are all suspended: only the awake ones are walked
    u32 nlive = 0;
    const u32* live = regions ? g_comps.live_instances(T, ComponentSystem::LIVE_TICK, &nlive) : nullptr;
    const u32 nrun = !every ? u32(cand.size()) : live ? nlive : n_inst;
    bool asym = false;                                  // (a whole walk: is every list still mirrored?)
    for (u32 q = 0; q < nrun; ++q) {
        const u32 i = !every ? cand[q] : live ? live[q] : q;
        const i32 e = g_comps.instance_entity(T, i);
        if (every) {                                    // (every whole walk re-learns it: a restore brings its lists)
            const auto* cs = static_cast<const ColliderState*>(g_comps.instance_state_c(T, i));
            for (i32 k = 0; k < cs->contact_count && k < i32(COLLIDER_MAX_CONTACTS) && !asym; ++k) {
                const i32 o = cs->contacts[k];
                const ColliderState* oc = collider_c(o);
                if (oc && !(regions && region_frozen(o)) && !collider_lists(oc, e)) asym = true;
            }
        }
        const auto* c = static_cast<const ColliderState*>(g_comps.instance_state_c(T, i));
        const bool pe_ = passive(e);
        for (i32 k = 0; k < c->contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k) {
            const i32 o = c->contacts[k];
            if (regions && (region_frozen(e) || region_frozen(o))) continue;   // suspended, not ended
            if (pe_ && passive(o)) continue;                                   // resting: kept as it was
            const ColliderState* oc = collider_c(o);
            const bool mirrored = oc && collider_lists(oc, e);
            if (mirrored && o < e) continue;
            if (n_was >= COLLIDER_PAIR_CAP) break;
            g_pairs_was[n_was++] = { e < o ? e : o, e < o ? o : e };
        }
    }
    auto contains = [](const EntityPairRec* list, u32 n, const EntityPairRec& p) {
        for (u32 k = 0; k < n; ++k) if (list[k].a == p.a && list[k].b == p.b) return true;
        return false;
    };
    // Is collider ca listed as touching cb by either side's body (the memory an asleep pair needs)?
    auto rb_listed = [](u32 ca, u32 cb) {
        for (int side = 0; side < 2; ++side) {
            const u32 own = side ? cb : ca, oth = side ? ca : cb;
            const i32 b = g_rbw.cols[own].body;
            if (b < 0) continue;
            const RigidBodyState* r = rigidbody_c(g_rb_ent[b]);
            const i32 oe = g_rbc_ent[oth];
            for (i32 i = 0; i < r->touch_count && i < i32(RB_TOUCH_MAX); ++i) if (r->touching[i] == oe) return true;
        }
        return false;
    };
    g_rb_touch_n = 0;
    u32 np = 0, nev = 0;
    for (u32 t = 0; t < W.ntouches && np < COLLIDER_PAIR_CAP; ++t) {
        const RbTouch& tc = W.touches[t];
        i32 ea = g_rbc_ent[tc.ca], eb = g_rbc_ent[tc.cb];
        const bool flip = ea > eb;
        const EntityPairRec pr = { flip ? eb : ea, flip ? ea : eb };
        const bool was = contains(g_pairs_was, n_was, pr);
        if (tc.dormant && !rb_listed(tc.ca, tc.cb)) continue;  // asleep and not touching before
        g_pairs_now[np++] = pr;
        if (g_rb_touch_n < g_rb_pair_budget) {
            g_rb_touch_pairs[g_rb_touch_n * 2] = tc.ca; g_rb_touch_pairs[g_rb_touch_n * 2 + 1] = tc.cb;
            ++g_rb_touch_n;
        }
        if (tc.dormant) continue;                              // asleep: still touching, no STAY
        CollisionEvent ev{};
        ev.a = pr.a; ev.b = pr.b;
        ev.phase = was ? CONTACT_STAY : CONTACT_ENTER;
        ev.resolved = tc.trigger ? 0 : 1;
        if (nev >= PHYS_EVENTS_PER_TICK) continue;
        ++nev;
        g_engine.sim_bus().publish(CH_COLLISION, ev);
        PhysicsContactEvent pe{};
        pe.a = pr.a; pe.b = pr.b;
        const i32 ba = g_rbw.cols[flip ? tc.cb : tc.ca].body, bb = g_rbw.cols[flip ? tc.ca : tc.cb].body;
        pe.body_a = ba >= 0 ? g_rb_ent[ba] : -1;
        pe.body_b = bb >= 0 ? g_rb_ent[bb] : -1;
        pe.phase = ev.phase; pe.trigger = tc.trigger;
        pe.impulse = tc.impulse.raw;
        pe.px = tc.point.x.raw; pe.py = tc.point.y.raw; pe.pz = tc.point.z.raw;
        const Vec3fp n = flip ? v3_neg(tc.normal) : tc.normal;
        pe.nx = n.x.raw; pe.ny = n.y.raw; pe.nz = n.z.raw;
        g_engine.sim_bus().publish(CH_PHYSICS_CONTACT, pe);
    }
    g_contact_pairs = np;
    for (u32 k = 0; k < n_was; ++k) {
        if (contains(g_pairs_now, np, g_pairs_was[k])) continue;
        CollisionEvent ev{};
        ev.a = g_pairs_was[k].a; ev.b = g_pairs_was[k].b; ev.phase = CONTACT_EXIT;
        g_engine.sim_bus().publish(CH_COLLISION, ev);
        PhysicsContactEvent pe{};
        pe.a = ev.a; pe.b = ev.b; pe.body_a = pe.body_b = -1; pe.phase = CONTACT_EXIT;
        g_engine.sim_bus().publish(CH_PHYSICS_CONTACT, pe);
    }
    if (every) g_contacts_asym = asym;
    const u32 nfin = every ? n_inst : u32(cand.size());
    for (u32 q = 0; q < nfin; ++q) {
        const u32 i = every ? q : cand[q];
        const i32 e = g_comps.instance_entity(T, i);
        if (regions && region_frozen(e)) continue;                           // a dormant room's: as they were
        // keep what this pass did not re-test (a passive pair; a pair into a dormant room). A list
        // that keeps everything (and is already zero past its count) is not written: TRACKED STATE
        const bool pe_ = passive(e);
        const auto* cc = static_cast<const ColliderState*>(g_comps.instance_state_c(T, i));
        bool same = true;
        for (i32 k = 0; k < cc->contact_count && k < i32(COLLIDER_MAX_CONTACTS) && same; ++k) {
            const i32 o = cc->contacts[k];
            same = (regions && region_frozen(o)) || (pe_ && passive(o));
        }
        const i32 cnt = cc->contact_count < i32(COLLIDER_MAX_CONTACTS) ? cc->contact_count : i32(COLLIDER_MAX_CONTACTS);
        for (i32 k = cnt > 0 ? cnt : 0; k < i32(COLLIDER_MAX_CONTACTS) && same; ++k) same = cc->contacts[k] == 0;
        if (same && cc->contact_count >= 0 && cc->contact_count <= i32(COLLIDER_MAX_CONTACTS)) continue;
        auto* c = static_cast<ColliderState*>(g_comps.instance_state(T, i));
        i32 kept = 0;
        for (i32 k = 0; k < c->contact_count && k < i32(COLLIDER_MAX_CONTACTS); ++k) {
            const i32 o = c->contacts[k];
            if ((regions && region_frozen(o)) || (pe_ && passive(o))) c->contacts[kept++] = o;
        }
        for (i32 k = kept; k < i32(COLLIDER_MAX_CONTACTS); ++k) c->contacts[k] = 0;
        c->contact_count = kept;
    }
    for (u32 k = 0; k < np; ++k) {
        ColliderState* ca = collider_of(g_pairs_now[k].a);
        ColliderState* cb = collider_of(g_pairs_now[k].b);
        const bool fa = ca && ca->contact_count >= i32(COLLIDER_MAX_CONTACTS), fb = cb && cb->contact_count >= i32(COLLIDER_MAX_CONTACTS);
        if (fa != fb) g_contacts_asym = true;           // one side's list is full: the pair is on the other only
        if (ca && !fa) ca->contacts[ca->contact_count++] = g_pairs_now[k].b;
        if (cb && !fb) cb->contacts[cb->contact_count++] = g_pairs_now[k].a;
    }
    // each body's own memory of what it touches (see RigidBodyState::touching)
    // a body none of whose colliders was swept rested all tick: what it touched among the passive
    // is unchanged (the union-find scratch, free after rb_step, marks the swept bodies)
    i32* body_swept = g_rbw.scratch.uf;
    for (u32 b = 0; b < W.nbodies; ++b) body_swept[b] = 0;
    for (u32 k = 0; k < W.ncols; ++k) if (W.cols[k].swept && W.cols[k].body >= 0) body_swept[W.cols[k].body] = 1;
    for (u32 b = 0; b < W.nbodies; ++b) {
        RigidBodyState* r = rigidbody_of(g_rb_ent[b]);
        i32 kept = 0;                              // what it touches in a dormant region waits too
        for (i32 i = 0; i < r->touch_count && i < i32(RB_TOUCH_MAX); ++i) {
            const i32 o = r->touching[i];
            if ((regions && region_frozen(o)) || (!body_swept[b] && passive(o))) r->touching[kept++] = o;
        }
        r->touch_count = kept;
        for (u32 i = u32(kept); i < RB_TOUCH_MAX; ++i) r->touching[i] = -1;
    }
    for (u32 k = 0; k < g_rb_touch_n; ++k) {
        const u32 ca = g_rb_touch_pairs[k * 2], cb = g_rb_touch_pairs[k * 2 + 1];
        for (int side = 0; side < 2; ++side) {
            const u32 own = side ? cb : ca, oth = side ? ca : cb;
            const i32 b = g_rbw.cols[own].body;
            if (b < 0) continue;
            RigidBodyState* r = rigidbody_of(g_rb_ent[b]);
            const i32 oe = g_rbc_ent[oth];
            bool dup = false;
            for (i32 i = 0; i < r->touch_count; ++i) if (r->touching[i] == oe) dup = true;
            if (!dup && r->touch_count < i32(RB_TOUCH_MAX)) r->touching[r->touch_count++] = oe;
        }
    }
    for (u32 k = 0; k < g_rbq.ncols; ++k)
        if (u32(g_q_ent[k]) < ENTITY_CAP) g_passive[g_q_ent[k]] = 0;
}

// REPARENT, KEEPING THE WORLD POSE (2026-09-05). The scene graph's own
// reparent keeps the LOCAL transform, which is what an editor dragging an
// object between parents wants. A character stepping from the ground onto a
// moving vehicle wants the opposite: same place in the world, new frame of
// reference. So the world pose is recomputed into the new parent's frame
// (position, rotation and uniform scale), and the collider's remembered
// previous position is carried across the same way, so the hand-off is not
// mistaken for a trajectory: the body's own motion this tick, in the new frame,
// is exactly what it was in the old one. Returns false where reparent would
// (cycle, root, dead ids).
static bool reparent_keep_world(i32 e, i32 new_parent) {
    if (new_parent == ENTITY_NONE) new_parent = EntityPool::ROOT;
    if (!g_entities.is_object(e) || !g_entities.alive(new_parent)) return false;
    const i32 old_parent = g_entities.parent(e);
    if (old_parent == new_parent) return true;
    const Transform w = g_entities.world(e);        // copy: reparent may recompose
    ColliderState* c = T_COLLIDER >= 0 ? collider_of(e) : nullptr;
    // the body's motion so far this tick, as a WORLD displacement, so it can be
    // re-expressed in the new frame (zero stays exactly zero)
    Vec3fp moved_world = {};
    bool carry = false;
    if (c && c->has_prev) {
        const Vec3fp lp = { fp::from_raw(c->prev_x), fp::from_raw(c->prev_y),
                            fp::from_raw(c->prev_z) };
        const Vec3fp dl = g_entities.local(e).pos - lp;
        carry = !(dl == Vec3fp{});
        if (carry)
            moved_world = old_parent == EntityPool::ROOT
                ? dl
                : q_rotate(g_entities.world(old_parent).rot,
                           dl * g_entities.world(old_parent).scale);
    }
    if (!g_entities.reparent(e, new_parent)) return false;
    Transform& l = g_entities.local(e);
    if (new_parent == EntityPool::ROOT) {
        l = w;
    } else {
        const Transform& p = g_entities.world(new_parent);
        l.pos = world_to_parent_local(new_parent, w.pos);
        l.rot = q_normalize(q_mul(q_conjugate(p.rot), w.rot));
        l.scale = p.scale.raw != 0 ? w.scale / p.scale : w.scale;
    }
    if (c && c->has_prev) {
        Vec3fp pl = l.pos;                            // unmoved: prev == now
        if (carry) {
            Vec3fp dl = moved_world;
            if (new_parent != EntityPool::ROOT) {
                const Transform& p = g_entities.world(new_parent);
                dl = q_rotate(q_conjugate(p.rot), moved_world);
                if (!(p.scale == fp_one) && p.scale.raw != 0)
                    dl = { dl.x / p.scale, dl.y / p.scale, dl.z / p.scale };
            }
            pl = l.pos - dl;
        }
        c->prev_x = pl.x.raw; c->prev_y = pl.y.raw; c->prev_z = pl.z.raw;
    }
    g_entities.update_world();
    return true;
}
BLISS_EXPORT int bliss_object_reparent_keep_world(int e, int parent) {
    return reparent_keep_world(e, parent) ? 1 : 0;
}

#include "portals.inc"            // portals, room acoustics (docs/portals.md)

// ---- DESYNC FORENSICS (off unless asked: bliss_hash_parts_enable) -------------------
// Two peers' tick hashes disagree: WHICH part? With this on, every tick also keeps, for each
// sim_hashed type, a hash of its instances' transforms and a hash of its state, for the last
// HPARTS_TICKS ticks; and for one FOCUS type, each instance's own two hashes for the last
// HFOCUS_TICKS. A test reads both peers' parts at the tick the tripwire named and diffs them
// (bliss_hash_parts_json, bliss_hash_focus_json; docs/networking.md ▸ Desync forensics). It
// only reads: no hash and no state changes with it on.
static bool g_hparts_on = false;
// FOCUS TYPES (up to HFOCUS_SLOTS, 2026-11-30): each one's instances are kept one by one. A desync
// shows as two or three types at once (a player's body and its game state; a held body's rigid body and its
// item), so a test focuses all of them and names the entities that differ (bliss_hash_focus_set).
static constexpr u32 HFOCUS_SLOTS = 4;
static i32 g_hfocus_types[HFOCUS_SLOTS] = { -1, -1, -1, -1 };
// 1024 ticks: a joiner checks the host's past as it replays, and the host may be that far on
static constexpr u32 HPARTS_TICKS = 1024, HFOCUS_TICKS = 32, HFOCUS_MAX = 16384;
struct HPart { u64 xf, st; };
struct HFocus { i32 e; u32 xf, st; };
static std::vector<u64> g_hparts_tick;
static std::vector<HPart> g_hparts;
static std::vector<u64> g_hfocus_tick;
static std::vector<u32> g_hfocus_n;
static std::vector<HFocus> g_hfocus;
static u64 hash_xf_of(i32 e) {          // what the tick hash mixes for one entity's transform
    u64 x = HASH_SEED;
    auto m = [&x](i64 v) { x = (x ^ u64(v)) * 1099511628211ULL; };
    m(e);
    m(g_entities.active_world(e) ? 1 : 0);
    const Transform& t = g_entities.local_c(e);
    m(t.pos.x.raw); m(t.pos.y.raw); m(t.pos.z.raw);
    m(t.rot.x.raw); m(t.rot.y.raw); m(t.rot.z.raw); m(t.rot.w.raw);
    return x;
}
// RAW TRANSFORMS for a small focus type (≤ HRAW_MAX instances: the players' bodies): the exact local
// pose, parent and active flag each tick, so two peers' differing bodies can be compared bit by bit
static constexpr u32 HRAW_MAX = 64;
struct HRaw { i32 e, parent, active; i64 pos[3], rot[4]; };
static std::vector<HRaw> g_hraw;                       // per slot × tick × HRAW_MAX
static std::vector<u32> g_hraw_n;                      // per slot × tick
struct HFocusCtx { HFocus* out; u32 n; };
static void hash_focus_inst(void* c, i32 e, u64 h) {
    auto* f = static_cast<HFocusCtx*>(c);
    if (f->n < HFOCUS_MAX) f->out[f->n++] = HFocus{ e, u32(hash_xf_of(e)), u32(h ^ (h >> 32)) };
}
static void hash_forensics(u64 tick, bool regions) {
    const u32 slot = u32(tick % HPARTS_TICKS);
    g_hparts_tick[slot] = tick;
    HPart* row = &g_hparts[usize(slot) * ComponentSystem::MAX_TYPES];
    const u32 fslot = u32(tick % HFOCUS_TICKS);
    for (u32 t = 0; t < g_comps.type_count() && t < ComponentSystem::MAX_TYPES; ++t) {
        row[t] = HPart{ 0, 0 };
        if (!g_comps.type(t).sim_hashed) continue;
        u64 x = HASH_SEED;
        u32 nlive = 0;
        const u32* live = regions ? g_comps.live_instances(t, ComponentSystem::LIVE_HASH, &nlive) : nullptr;
        const u32 n = live ? nlive : g_comps.instance_count(t);
        for (u32 k = 0; k < n; ++k) {
            const i32 e = g_comps.instance_entity(t, live ? live[k] : k);
            if (regions && region_hash_skip(e)) continue;
            x = (x ^ hash_xf_of(e)) * 1099511628211ULL;
        }
        row[t].xf = x;
        i32 fs = -1;
        for (u32 q = 0; q < HFOCUS_SLOTS; ++q) if (g_hfocus_types[q] == i32(t)) { fs = i32(q); break; }
        if (fs >= 0 && !g_hfocus.empty()) {
            const usize at = usize(fs) * HFOCUS_TICKS + fslot;
            HFocusCtx fc{ &g_hfocus[at * HFOCUS_MAX], 0 };
            row[t].st = g_comps.hash_type_part(t, HASH_SEED, &hash_focus_inst, &fc);
            g_hfocus_tick[at] = tick;
            g_hfocus_n[at] = fc.n;
            u32 nr = 0;
            if (fc.n <= HRAW_MAX && !g_hraw.empty())
                for (u32 k = 0; k < fc.n; ++k) {
                    const i32 e = fc.out[k].e;
                    const Transform& tl = g_entities.local_c(e);
                    g_hraw[at * HRAW_MAX + nr++] = HRaw{ e, g_entities.parent(e), g_entities.active_world(e) ? 1 : 0,
                        { tl.pos.x.raw, tl.pos.y.raw, tl.pos.z.raw }, { tl.rot.x.raw, tl.rot.y.raw, tl.rot.z.raw, tl.rot.w.raw } };
                }
            g_hraw_n[at] = nr;
        } else {
            row[t].st = g_comps.hash_type_part(t, HASH_SEED, nullptr, nullptr);
        }
    }
}
static bool hfocus_any() { for (i32 t : g_hfocus_types) if (t >= 0) return true; return false; }
static void hfocus_alloc() {
    g_hfocus_tick.assign(usize(HFOCUS_SLOTS) * HFOCUS_TICKS, ~u64(0));
    g_hfocus_n.assign(usize(HFOCUS_SLOTS) * HFOCUS_TICKS, 0);
    g_hfocus.assign(hfocus_any() ? usize(HFOCUS_SLOTS) * HFOCUS_TICKS * HFOCUS_MAX : 0, HFocus{});
    g_hraw.assign(hfocus_any() ? usize(HFOCUS_SLOTS) * HFOCUS_TICKS * HRAW_MAX : 0, HRaw{});
    g_hraw_n.assign(usize(HFOCUS_SLOTS) * HFOCUS_TICKS, 0);
}
// on: 1 keeps parts from the next tick on (0 frees them); focus_type: a component type id whose
// instances are kept one by one too (-1: none). It sets focus slot 0; bliss_hash_focus_set the rest.
BLISS_EXPORT void bliss_hash_parts_enable(int on, int focus_type) {
    g_hparts_on = on != 0;
    g_hfocus_types[0] = focus_type >= 0 ? focus_type : -1;
    if (g_hparts_on) {
        g_hparts_tick.assign(HPARTS_TICKS, ~u64(0));
        g_hparts.assign(usize(HPARTS_TICKS) * ComponentSystem::MAX_TYPES, HPart{ 0, 0 });
        hfocus_alloc();
    } else {
        for (i32& t : g_hfocus_types) t = -1;
        g_hparts_tick.clear(); g_hparts.clear(); g_hfocus_tick.clear(); g_hfocus_n.clear(); g_hfocus.clear();
        g_hparts.shrink_to_fit(); g_hfocus.shrink_to_fit();
    }
}
// focus slot 0..3 on component type `type` (-1 clears it); with forensics on, kept from the next tick
BLISS_EXPORT void bliss_hash_focus_set(int slot, int type) {
    if (slot < 0 || slot >= int(HFOCUS_SLOTS)) return;
    g_hfocus_types[slot] = type >= 0 ? type : -1;
    if (g_hparts_on) hfocus_alloc();
}
// a component type's id by name, -1 if none (a test choosing focus types)
BLISS_EXPORT int bliss_component_type_id(const char* name) {
    if (!name) return -1;
    for (u32 t = 0; t < g_comps.type_count(); ++t) if (!std::strcmp(g_comps.type(t).name, name)) return int(t);
    return -1;
}
// {"tick":N,"parts":[[type,"name","xf hex","state hex"],...]} for the sim_hashed types the tick
// hash covered, or {"tick":N,"missing":1} when that tick is not kept
BLISS_EXPORT const char* bliss_hash_parts_json(unsigned tick) {
    static std::string s;
    char b[160];
    std::snprintf(b, sizeof(b), "{\"tick\":%u", tick);
    s = b;
    if (!g_hparts_on || g_hparts_tick[tick % HPARTS_TICKS] != tick) { s += ",\"missing\":1}"; return s.c_str(); }
    s += ",\"parts\":[";
    const HPart* row = &g_hparts[usize(tick % HPARTS_TICKS) * ComponentSystem::MAX_TYPES];
    bool first = true;
    for (u32 t = 0; t < g_comps.type_count() && t < ComponentSystem::MAX_TYPES; ++t) {
        if (!g_comps.type(t).sim_hashed) continue;
        std::snprintf(b, sizeof(b), "%s[%u,\"%s\",\"%016llx\",\"%016llx\"]", first ? "" : ",", t, g_comps.type(t).name,
                      (unsigned long long)row[t].xf, (unsigned long long)row[t].st);
        s += b; first = false;
    }
    s += "]}";
    return s.c_str();
}
// {"tick":N,"type":T,"inst":[[entity,xf,state],...]} for focus slot `slot` (u32 hashes), or missing
BLISS_EXPORT const char* bliss_hash_focus_slot_json(unsigned tick, int slot) {
    static std::string s;
    char b[96];
    const i32 type = (slot >= 0 && slot < int(HFOCUS_SLOTS)) ? g_hfocus_types[slot] : -1;
    std::snprintf(b, sizeof(b), "{\"tick\":%u,\"type\":%d", tick, type);
    s = b;
    const usize at = usize(type >= 0 ? slot : 0) * HFOCUS_TICKS + tick % HFOCUS_TICKS;
    if (!g_hparts_on || type < 0 || g_hfocus.empty() || g_hfocus_tick[at] != tick) { s += ",\"missing\":1}"; return s.c_str(); }
    s += ",\"inst\":[";
    const HFocus* f = &g_hfocus[at * HFOCUS_MAX];
    for (u32 i = 0; i < g_hfocus_n[at]; ++i) {
        std::snprintf(b, sizeof(b), "%s[%d,%u,%u]", i ? "," : "", f[i].e, f[i].xf, f[i].st);
        s += b;
    }
    s += "]}";
    return s.c_str();
}
// focus slot 0 (bliss_hash_parts_enable's focus_type), as before
BLISS_EXPORT const char* bliss_hash_focus_json(unsigned tick) { return bliss_hash_focus_slot_json(tick, 0); }
// {"tick":N,"type":T,"raw":[[entity,parent,active,"px","py","pz","rx","ry","rz","rw"],...]} (raw fixed-point,
// as decimal strings) for a focus slot whose type had at most HRAW_MAX instances that tick, or missing
BLISS_EXPORT const char* bliss_hash_focus_raw_json(unsigned tick, int slot) {
    static std::string s;
    char b[320];
    const i32 type = (slot >= 0 && slot < int(HFOCUS_SLOTS)) ? g_hfocus_types[slot] : -1;
    std::snprintf(b, sizeof(b), "{\"tick\":%u,\"type\":%d", tick, type);
    s = b;
    const usize at = usize(type >= 0 ? slot : 0) * HFOCUS_TICKS + tick % HFOCUS_TICKS;
    if (!g_hparts_on || type < 0 || g_hraw.empty() || g_hfocus_tick[at] != tick) { s += ",\"missing\":1}"; return s.c_str(); }
    s += ",\"raw\":[";
    for (u32 i = 0; i < g_hraw_n[at]; ++i) {
        const HRaw& r = g_hraw[at * HRAW_MAX + i];
        std::snprintf(b, sizeof(b), "%s[%d,%d,%d,\"%lld\",\"%lld\",\"%lld\",\"%lld\",\"%lld\",\"%lld\",\"%lld\"]", i ? "," : "", r.e, r.parent, r.active,
                      (long long)r.pos[0], (long long)r.pos[1], (long long)r.pos[2],
                      (long long)r.rot[0], (long long)r.rot[1], (long long)r.rot[2], (long long)r.rot[3]);
        s += b;
    }
    s += "]}";
    return s.c_str();
}

// ---- the deterministic tick -------------------------------------------------
static void sim_tick_hook(u64 tick) {
    BLISS_PROF_SCOPE("sim.tick");
    g_in_sim_ticks = true;   // until bliss_frame's ticks are done (the sim bus drains after this hook)
    g_phys_fresh = false;

    // Membership changes this tick carries (the host's blob only), applied AFTER the tick's
    // commands: a leaving peer's last orders still reach its avatar, a joining one has none yet.
    struct MemberOp { u8 op; u8 slot; u8 reason; };
    MemberOp member_ops[8];
    u32 member_op_count = 0;
    if (g_net.active()) {
        g_net.begin_tick(tick);
        for (u32 p = 0; p < LockstepSession::MAX_NET_PLAYERS; ++p) {
            u32 blen = 0;
            const u8* blob = g_net.commands(tick, p, &blen);
            u32 off = 0;
            while (blob && off < blen) {
                PendingCmd c; u32 used = 0;
                if (!cmd_deserialize(blob + off, blen - off, c, &used)) break;
                off += used;
                if (c.type == CMD_NET_MEMBER) {
                    if (p == 0 && member_op_count < 8) member_ops[member_op_count++] = { c.op, u8(c.entity), u8((c.entity >> 8) & 0x7f) };
                    continue;
                }
                if (g_pending_count < 2048) g_pending[g_pending_count++] = c;
            }
        }
    }

    rows_roll();                             // prev = curr (only the rows that moved: ONLY WHAT MOVED)

    // 1. apply pending commands, insertion order
    for (u32 c = 0; c < g_pending_count; ++c) {
        const PendingCmd& cmd = g_pending[c];
        i32 e = cmd.entity;
        if (cmd.type == 4) {
            game::game_cmd(int(cmd.op), e, cmd.x, cmd.y, cmd.z,
                           cmd.qx, cmd.qy, cmd.qz, cmd.qw);
            continue;
        }
        if (cmd.type == CMD_PORTAL) {          // portals.inc: through a door, with what it carries
            const i32 carried[6] = { cmd.y, cmd.z, cmd.qx, cmd.qy, cmd.qz, cmd.qw };
            portal_traverse(e, cmd.x, carried, 6);
            continue;
        }
    }
    g_pending_count = 0;

    // 1b. membership: the roster changes HERE, at this tick, on every peer — and the game
    //     spawns or removes that peer's avatar here too (game_register_peer_hook), so the
    //     object ids it takes are the same everywhere.
    for (u32 k = 0; k < member_op_count; ++k) {
        const MemberOp m = member_ops[k];
        if (!g_net.apply_membership(m.op, m.slot, tick)) continue;
        const bool joined = m.op == LockstepSession::MEMBER_JOIN;
        g_net_leave_reason[m.slot & 3] = joined ? 0 : m.reason;   // world_net_leave_reason, for the hook
        NetPeerEvent ev{};
        ev.slot = m.slot; ev.joined = joined ? 1 : 0; ev.reason = joined ? 0 : m.reason;
        ev.generation = g_net.generation(m.slot); ev.tick = tick;
        g_engine.sim_bus().publish(CH_NET_PEER, ev);
        game::game_peer_event(int(m.slot), joined, tick);
    }

    // 2. game MOTION: whatever the game moves this tick, before the world is composed and
    //    collision resolves (game_register_motion_tick). Gated with the rest of the game so
    //    an editor never animates a scene.
    if (g_comps.game_ticks()) {
        BLISS_PROF_SCOPE("game.motion");
        ll_motion();
        game::game_motion_tick(tick);
    }

    // 3. compose world transforms + effective active, one pass
    {
        BLISS_PROF_SCOPE("scene.update_world");
        g_entities.update_world();
    }
    // 3a. THE REGION BOUNDARY (engine/scene/region.h): which rooms are awake this tick, decided
    //     where everyone has moved and nothing has yet been simulated. Gated with the game: an
    //     editor holding the scene shows (and keeps) every room as authored.
    g_world_ran = true;                 // (a save is laid only over a world that has not: deserialize_pending)
    if (g_comps.game_ticks()) { region_boundary(tick); residency_boundary(tick); }   // + a stored room loaded as it wakes
    // 3b. PHYSICS. The one thing the engine moves on its own authority, and it
    //     only ever moves things BACK: it undoes part of a step that already
    //     happened. It runs on freshly composed world transforms and recomposes
    //     them itself if it corrected anything.
    //
    //     Gated with the game, and that is a deliberate call rather than an
    //     oversight. Engine components tick in the editor so the viewport stays
    //     live — but depenetration WRITES TRANSFORMS, and an editor that shoves
    //     two objects apart because a designer dragged them together has
    //     silently edited the level. "An object looks exactly like its authored
    //     data until someone changes that data" (decisions.md) is the rule that
    //     settles it. Colliders are still attachable, inspectable and
    //     serializable while authoring; they simply do not act until Play.
    //     Which pass is the project's choice (project.json "physics_model"): the simple
    //     positional response, or the advanced rigid-body model in its place.
    if (g_comps.game_ticks()) {
        if (g_physics_model == 1) {
            physics_advanced_tick();
        } else {
            BLISS_PROF_SCOPE("sim.collision");
            collision_tick();
        }
    }
    {
        BLISS_PROF_SCOPE("scene.cache_world");
        cache_world_floats(false);
    }

    // 4. component lifecycle (scripts) then game systems — nothing under a dormant region runs
    //    (set_frozen_test; game systems ask world_region_frozen for their own pools)
    {
        BLISS_PROF_SCOPE("comps.tick");
        region_gate();
        g_comps.tick_all(tick);
    }
    if (g_comps.game_ticks()) {
        BLISS_PROF_SCOPE("game.sim");
        game::game_sim_tick(tick);
    }

    // 5. hash — the desync tripwire. sim_hashed component state plus the
    // transforms + active flags of every mover and camera.
    BLISS_PROF_SCOPE("sim.hash");
    u64 h = HASH_SEED;
    auto mix = [&h](i64 v) { h = (h ^ u64(v)) * 1099511628211ULL; };
    const bool regions = region_gate();     // a dormant region's contents: its Region's digest
    auto mix_entity = [&](i32 e) {
        if (regions && region_hash_skip(e)) return;
        mix(e);
        mix(g_entities.active_world(e) ? 1 : 0);
        const Transform& t = g_entities.local_c(e);    // a read: marks nothing for the compose
        mix(t.pos.x.raw); mix(t.pos.y.raw); mix(t.pos.z.raw);
        mix(t.rot.x.raw); mix(t.rot.y.raw); mix(t.rot.z.raw); mix(t.rot.w.raw);
    };
    // Transforms of everything carrying sim_hashed state. That is what "every
    // mover and camera" always meant; stated this way the engine needs no
    // opinion about which components those are.
    for (u32 t = 0; t < g_comps.type_count(); ++t) {
        if (!g_comps.type(t).sim_hashed) continue;
        if (g_hash_engine_only && g_comps.is_game_type(t)) continue;
        // the instances the hash does not skip, in attach order (the same ones mix_entity lets
        // through): a sleeping level is not walked instance by instance every tick
        u32 nlive = 0;
        const u32* live = regions ? g_comps.live_instances(t, ComponentSystem::LIVE_HASH, &nlive) : nullptr;
        if (live) for (u32 k = 0; k < nlive; ++k) mix_entity(g_comps.instance_entity(t, live[k]));
        else for (u32 i = 0; i < g_comps.instance_count(t); ++i) mix_entity(g_comps.instance_entity(t, i));
    }
    h = g_hash_engine_only ? g_comps.hash_engine_only(h) : g_comps.hash(h);
    h = (h ^ tick) * 1099511628211ULL;
    if (g_hparts_on) hash_forensics(tick, regions);
    g_state_hash = h;
    g_hash_ring_tick[tick % 64] = tick;
    g_hash_ring_val[tick % 64] = h;
    g_net.note_hash(tick, h);
}

static bool net_tick_gate(u64 next_tick) {
    if (g_scene_hold) return false;   // a scene request from the last tick is not performed yet
    return g_net.ready(next_tick);
}


// ---- byte stream helpers ----------------------------------------------------
struct ByteW {
    u8* p; u32 len = 0, cap; bool overflow = false;
    ByteW(u8* buf, u32 c) : p(buf), cap(c) {}
    void bytes(const void* src, u32 n) {
        if (len + n > cap) { overflow = true; return; }
        std::memcpy(p + len, src, n); len += n;
    }
    void w8(u8 v)   { bytes(&v, 1); }
    void w16(u16 v) { u8 b[2] = { u8(v), u8(v >> 8) }; bytes(b, 2); }
    void w32(u32 v) { u8 b[4] = { u8(v), u8(v >> 8), u8(v >> 16), u8(v >> 24) }; bytes(b, 4); }
    void wi32(i32 v) { w32(u32(v)); }
    void w64(u64 v) { w32(u32(v)); w32(u32(v >> 32)); }
    void wi64(i64 v) { w64(u64(v)); }
    void wstr(const char* s) {
        u32 n = u32(std::strlen(s)); if (n > 255) n = 255;
        w8(u8(n)); bytes(s, n);
    }
};
struct ByteR {
    const u8* p; u32 len, pos = 0; bool ok = true;
    ByteR(const u8* buf, u32 n) : p(buf), len(n) {}
    bool avail(u32 n) { if (pos + n > len) { ok = false; return false; } return true; }
    u8  r8()  { if (!avail(1)) return 0; return p[pos++]; }
    u16 r16() { if (!avail(2)) return 0; u16 v = u16(p[pos] | (p[pos+1] << 8)); pos += 2; return v; }
    u32 r32() {
        if (!avail(4)) return 0;
        u32 v = u32(p[pos]) | (u32(p[pos+1]) << 8) | (u32(p[pos+2]) << 16) | (u32(p[pos+3]) << 24);
        pos += 4; return v;
    }
    i32 ri32() { return i32(r32()); }
    u64 r64() { u64 lo = r32(); return lo | (u64(r32()) << 32); }
    i64 ri64() { return i64(r64()); }
    void rstr(char* out, u32 out_cap) {
        u32 n = r8();
        if (!avail(n)) { out[0] = 0; return; }
        u32 c = n < out_cap - 1 ? n : out_cap - 1;
        std::memcpy(out, p + pos, c); out[c] = 0; pos += n;
    }
};

// PACKED STATE (snapshot v2, 2026-11-26): a component's bytes as runs — [zeros u8][literals u8]
// [the literals] — so the zeros a resting body is mostly made of (velocities, forces, the hold, an
// empty contact list) cost two bytes a run. A thousand sleeping boxes: 773 KB of snapshot before.
static void write_packed(ByteW& w, const u8* s, u32 n) {
    u32 i = 0;
    while (i < n) {
        u32 z = 0;
        while (i + z < n && s[i + z] == 0 && z < 255) ++z;
        const u32 j = i + z;
        u32 l = 0;                                  // literals, up to the next pair of zeros
        while (j + l < n && l < 255 && !(s[j + l] == 0 && (j + l + 1 >= n || s[j + l + 1] == 0))) ++l;
        w.w8(u8(z)); w.w8(u8(l)); w.bytes(s + j, l);
        i = j + l;
    }
}
static bool read_packed(ByteR& r, u8* d, u32 n) {
    u32 i = 0;
    while (i < n) {
        const u32 z = r.r8(), l = r.r8();
        if (!r.ok || (z == 0 && l == 0) || i + z + l > n || !r.avail(l)) return false;
        std::memset(d + i, 0, z); i += z;
        std::memcpy(d + i, r.p + r.pos, l); r.pos += l; i += l;
    }
    return true;
}

static void write_transform(ByteW& w, const Transform& t) {
    w.wi64(t.pos.x.raw); w.wi64(t.pos.y.raw); w.wi64(t.pos.z.raw);
    w.wi64(t.rot.x.raw); w.wi64(t.rot.y.raw); w.wi64(t.rot.z.raw); w.wi64(t.rot.w.raw);
    w.wi64(t.scale.raw);
}
static Transform read_transform(ByteR& r) {
    Transform t;
    t.pos.x.raw = r.ri64(); t.pos.y.raw = r.ri64(); t.pos.z.raw = r.ri64();
    t.rot.x.raw = r.ri64(); t.rot.y.raw = r.ri64();
    t.rot.z.raw = r.ri64(); t.rot.w.raw = r.ri64();
    t.scale.raw = r.ri64();
    return t;
}

// ---- .bsb v5: portable scene object -----------------------------------------
static u8* g_bsb = nullptr;                     // g_bsb_cap bytes (alloc_cap_buffers)
static u8* g_bsb_stage = nullptr;               // bliss_bsb_write's object staging, g_bsb_cap: made at the first write
static constexpr u32 BSB_MAGIC = 0x4E435342u;   // 'BSCN'
static constexpr u16 BSB_VERSION = 6;

static i32* g_dfs = nullptr;                    // scratch traversal buffer, ENTITY_CAP
static i32* g_serial_of = nullptr;              // entity → serial (1-based), ENTITY_CAP
static i32* g_ent_scratch[5] = {};              // ENTITY_CAP each: subtree walks, load maps

static bool str_named(i32 idx) { return idx >= 0 && g_table.get_str(u32(idx))[0] != 0; }

// TEST ONLY (bliss_smoke ▸ the .bsb string table): write the table as the writer did before
// 2026-11-26 — no reserved "" at index 0 — to prove such files still load with their meaning.
static bool g_bsb_legacy_table = false;
// scratch table for compact-on-write
static u8* g_table2_region = nullptr;  // sized like g_table_region, at boot
static u8* g_table_blob = nullptr;     // a whole table's blob: 20 + 8 x entries + bytes
static u32 g_table_blob_cap = 0;
// a whole table's blob, written through g_table_blob: room for `need` bytes (it grows with the table)
static bool table_blob_room(u32 need) {
    if (need <= g_table_blob_cap) return true;
    u8* p = static_cast<u8*>(std::calloc(need, 1));
    if (!p) return false;
    std::free(g_table_blob);
    g_table_blob = p; g_table_blob_cap = need;
    return true;
}

BLISS_EXPORT u8* bliss_bsb_buffer() { return g_bsb; }
BLISS_EXPORT int bliss_bsb_capacity() { return int(g_bsb_cap); }

BLISS_EXPORT int bliss_bsb_write() {
    // Live UI labels live in component runtime buffers (so per-frame text
    // churn never grows the table); intern them into the authored string
    // fields just before they serialize.
    g_uisys.intern_strings();          // into the presentation side table: the sim table never moves
    // Compact the data table: only entries the scene still references, in
    // first-use order — deterministic, so write→load→write is byte-stable.
    DataTable compact;
    compact.init(g_table2_region, TABLE_ENTRIES, TABLE_BYTES);
    compact.set_growable(TABLE_MAX_ENTRIES, TABLE_MAX_BYTES);      // it holds whatever the live table does
    // index 0 is the empty string, in a file's table as in the live one (2026-11-26). Before, the
    // compacted table started with the first string referenced (the first object's name), so a
    // scene loaded from a .bsb had "" somewhere else and every FIELD_STRING read as `idx ? named :
    // empty` misread: a published game drew meshes that use their own material in plain white.
    if (!g_bsb_legacy_table) compact.add_str("");
    auto remap = [&](u32 old_idx) -> u32 {
        u32 len = 0;
        const u8* d = g_table.get(old_idx, &len);
        if (!d) return compact.add_str("");
        return compact.add(d, len);
    };

    u32 count = g_entities.traverse(g_dfs, ENTITY_CAP);
    for (u32 i = 0; i < count; ++i) g_serial_of[g_dfs[i]] = i32(i + 1);

    // objects into a staging buffer FIRST (the remapped table must be
    // complete before it serializes ahead of them)
    // THE STAGING BUFFER IS MADE AT THE FIRST WRITE (2026-12-08, the web memory walk): a player never
    // writes a scene (the editor and the tests do), and it was scene_kb (48 MB in a large project)
    // of wasm memory held from boot for nothing. Kept once made: an editor writes again and again.
    if (!g_bsb_stage) g_bsb_stage = static_cast<u8*>(std::calloc(g_bsb_cap ? g_bsb_cap : 1, 1));
    if (!g_bsb_stage) { std::printf("[bliss] bsb write: no room for the scene_kb staging buffer\n"); return 0; }
    u8* stage = g_bsb_stage;
    ByteW ow(stage, g_bsb_cap);
    for (u32 i = 0; i < count; ++i) {
        i32 e = g_dfs[i];
        i32 par = g_entities.parent(e);
        ow.w32(par == EntityPool::ROOT ? 0 : u32(g_serial_of[par]));
        ow.w8(g_entities.active_self(e) ? 1 : 0);
        ow.w8(g_entities.is_ui(e) ? 1 : 0);      // presentation band?
        ow.w32(remap(g_entities.name_idx(e)));
        write_transform(ow, g_entities.local(e));
        // count attached components first
        u16 n_comps = 0;
        for (u32 t = 0; t < g_comps.type_count(); ++t)
            if (g_comps.has(t, e)) ++n_comps;
        ow.w16(n_comps);
        for (u32 t = 0; t < g_comps.type_count(); ++t) {
            if (!g_comps.has(t, e)) continue;
            const ComponentTypeDef& d = g_comps.type(t);
            // straight into the file's table (the same bytes remap would copy): writing a scene
            // never adds to the live sim table
            ow.w32(compact.add_str(d.name));
            ow.w32(4 + d.field_count * 4);
            ow.w32(d.field_count);
            for (u32 f = 0; f < d.field_count; ++f) {
                i32 v = g_comps.get_field(t, e, f);
                if (d.fields[f].kind == FIELD_STRING) v = i32(remap(u32(v)));
                else if (d.fields[f].kind == FIELD_ENTITY)
                    v = (v >= 0 && g_entities.is_object(v)) ? g_serial_of[v] : -1;
                ow.wi32(v);
            }
        }
    }
    if (ow.overflow) return 0;
    // A component type's NAME goes into the file's table as it is written (above): with that
    // table full it came back NO_ENTRY and would be written as "", and every component of that
    // type would load as an unknown type and be skipped. Refuse the write instead of saving that.
    if (compact.refused()) {
        table_full_note("this scene was NOT written (the file's own string table is full)");
        return 0;
    }

    ByteW w(g_bsb, g_bsb_cap);
    w.w32(BSB_MAGIC); w.w16(BSB_VERSION);
    w.wstr(g_scene_name);
    w.w32(g_speed_milli);
    if (!table_blob_room(compact.blob_size())) return 0;
    u32 blob = compact.write_blob(g_table_blob, g_table_blob_cap);
    w.w32(blob);
    w.bytes(g_table_blob, blob);
    w.w32(count);
    w.bytes(stage, ow.len);
    return w.overflow ? 0 : int(w.len);
}

// Every object under `e`, deepest first, so components come off before the
// entity that owns them does. The same shape as world_destroy_object; it is
// here rather than reused because that one is a game-layer call defined far
// below and this is the engine's own teardown.
static void destroy_subtree(i32 e) {
    if (e < 0 || !g_entities.alive(e)) return;
    i32* stack = g_ent_scratch[0];
    i32* order = g_ent_scratch[1];
    u32 sp = 0, n = 0;
    stack[sp++] = e;
    while (sp > 0) {
        i32 cur = stack[--sp];
        if (n >= ENTITY_CAP) break;
        order[n++] = cur;
        for (i32 c = g_entities.first_child(cur); c != ENTITY_NONE;
             c = g_entities.next_sibling(c))
            if (sp < ENTITY_CAP) stack[sp++] = c;
    }
    for (u32 i = n; i > 0; --i) g_comps.detach_all(order[i - 1]);
    g_entities.destroy(e);
}

// ---- .bsb load, replacing OR additive ---------------------------------------
// One implementation, because the two differ in exactly three places and
// writing them twice is how they drift: whether the world is cleared first,
// whether the incoming string table replaces ours or is MERGED into it, and
// whether the scene registry is reset or appended to.
//
// THE STRING TABLE MERGE IS THE WHOLE DIFFICULTY, and it is worth naming. A
// .bsb addresses every name, every label and every FIELD_STRING by an INDEX
// into the file's own DataTable. Two files' indices mean different things, so
// an additive load cannot simply install the incoming table — it has to add
// each incoming entry to the live table and rewrite every index that referred
// to it. DataTable::add already deduplicates by content, so the shared
// vocabulary of two scenes (component names, "Canvas", every repeated object
// name) costs nothing the second time, and repeatedly loading and unloading the
// same scene does NOT grow the table without bound: the strings it needs are
// already in it.
//
// FAILURE ROLLS BACK. A truncated or malformed additive load would otherwise
// leave half a scene standing with no name and no way to unload it, so the
// roots created so far are destroyed on any error. A replacing load has nothing
// to roll back to and keeps its historical behaviour: the world is already gone.
static u8* g_addtab_region = nullptr;  // sized like g_table_region, at boot
static DataTable g_addtab;
static u32* g_str_map = nullptr;       // TABLE_ENTRIES at boot, more as a file's table needs
static u32 g_str_map_cap = 0;
static bool str_map_room(u32 n) {
    if (n <= g_str_map_cap) return true;
    u32* p = static_cast<u32*>(std::calloc(n, sizeof(u32)));
    if (!p) return false;
    std::free(g_str_map);
    g_str_map = p; g_str_map_cap = n;
    return true;
}
static u32 g_fix_cap = 0;              // deferred entity-field references a load may hold

static void net_baseline_capture();   // the join package's baseline (below, with the package)
static bool net_baseline_keep(const char* id);   // ...kept across a reload of the same scene
static int bsb_load_impl(int byte_len, bool additive, const char* id) {
    if (byte_len <= 0 || u32(byte_len) > g_bsb_cap) return 0;
    ByteR r(g_bsb, u32(byte_len));
    if (r.r32() != BSB_MAGIC || r.r16() != BSB_VERSION) return 0;
    char name[sizeof(g_scene_name)];
    r.rstr(name, sizeof(name));
    u32 speed = r.r32();
    u32 blob = r.r32();
    if (!r.ok || !r.avail(blob)) return 0;

    // Which slot this load will be recorded in, decided before anything is
    // built so a rollback knows what to undo.
    const char* slot_id = (id && id[0]) ? id : name;
    int slot = -1;
    if (!additive) {
        g_net.stop();
        scene_new(name);
        ll_begin();
        g_speed_milli = speed > 10000 ? 10000 : speed;
        g_loaded_count = 0;
        slot = 0;
        g_loaded_count = 1;
    } else {
        if (loaded_find(slot_id) >= 0) {
            std::printf("[bliss] scene: \"%s\" is already loaded - "
                        "additive load IGNORED\n", slot_id);
            return 0;
        }
        if (g_loaded_count >= SCENE_SLOTS) {
            std::printf("[bliss] scene: %d scenes already loaded (the cap) - "
                        "\"%s\" REFUSED\n", SCENE_SLOTS, slot_id);
            return 0;
        }
        slot = g_loaded_count++;
        ++g_view_epoch;
    }
    LoadedScene& rec = g_loaded[slot];
    loaded_reset(slot);
    std::strncpy(rec.id, slot_id, SCENE_ID_MAX - 1);
    rec.id[SCENE_ID_MAX - 1] = 0;

    // A rollback is only meaningful for an additive load; a replacing one has
    // already destroyed the world it would roll back to.
    const auto fail = [&]() -> int {
        if (additive) {
            for (i32 k = rec.root_count; k > 0; --k) destroy_subtree(rec.roots[k - 1]);
            g_loaded_count = slot;
            g_entities.update_world();
            cache_world_floats(true);
        }
        return 0;
    };

    // The string table: replaced, or merged and remapped. A replacing load takes the file's table
    // as it is only when it keeps the empty string at index 0, the invariant every
    // `idx ? named : empty` test relies on; a file written before 2026-11-26 (whose compacted
    // table started with the first object's name) is merged into the fresh table instead, which
    // scene_new left holding "" at 0 — so an old .bsb loads with the same meaning as a new one.
    ll_lap("prepare");
    g_addtab.init(g_addtab_region, TABLE_ENTRIES, TABLE_BYTES);
    g_addtab.set_growable(TABLE_MAX_ENTRIES, TABLE_MAX_BYTES);
    if (!g_addtab.read_blob(r.p + r.pos, blob)) return fail();
    bool empty_first = g_addtab.count() == 0;
    if (!empty_first) { u32 l0 = 0; const u8* p0 = g_addtab.get(0, &l0); empty_first = p0 && l0 == 1 && p0[0] == 0; }
    if (additive || !empty_first) {
        const u32 n_str = g_addtab.count();
        if (!str_map_room(n_str)) return fail();
        for (u32 i = 0; i < n_str; ++i) {
            u32 len = 0;
            const u8* p = g_addtab.get(i, &len);
            const u32 to = g_table.add(p, len);
            if (to == DATATABLE_NO_ENTRY) {
                // A cap that binds silently is the failure mode this codebase
                // has been bitten by twice; say so and refuse the load rather
                // than build a scene whose labels are all the empty string.
                std::printf("[bliss] scene: \"%s\" does not fit - the string "
                            "table is full (%u entries, %u bytes; it may grow to %u entries, %u KB: "
                            "caps \"strings_max\" / \"strings_max_kb\")\n",
                            slot_id, g_table.count(), g_table.bytes_used(),
                            TABLE_MAX_ENTRIES, unsigned(TABLE_MAX_BYTES / KB));
                return fail();
            }
            g_str_map[i] = to;
        }
        for (u32 i = n_str; i < g_str_map_cap; ++i) g_str_map[i] = 0;
    } else {
        if (!g_table.read_blob(r.p + r.pos, blob)) return 0;
        if (!str_map_room(g_table.count())) return 0;
        for (u32 i = 0; i < g_str_map_cap; ++i) g_str_map[i] = i;
    }
    const auto remap = [&](u32 idx) -> u32 {
        return idx < g_str_map_cap ? g_str_map[idx] : 0;
    };
    r.pos += blob;
    u32 count = r.r32();
    if (!r.ok || count > ENTITY_CAP - 1) return fail();
    i32* by_serial = g_ent_scratch[2];
    // FIELD_ENTITY values may reference objects serialized LATER (prefab
    // links, cross-references) — defer them to a second pass
    struct EntFix { u32 t; i32 e; u32 f; i32 serial; };
    // one per entity-field reference in the file (2 x the object cap, at boot). It used to be
    // a fixed 4096 that DROPPED references past it without a word; a load that outgrows it
    // now says so and refuses, like the string table and the root list above.
    static EntFix* fixups = nullptr;
    ll_lap("table");
    if (!fixups) fixups = static_cast<EntFix*>(std::calloc(g_fix_cap ? g_fix_cap : 1, sizeof(EntFix)));
    if (!fixups) return fail();
    u32 n_fix = 0;
    for (u32 i = 0; i < count; ++i) {
        u32 parent_serial = r.r32();
        u8 active = r.r8();
        u8 is_ui = r.r8();
        u32 name_idx = r.r32();
        Transform t = read_transform(r);
        u16 n_comps = r.r16();
        if (!r.ok || parent_serial > i) return fail();
        i32 parent = parent_serial == 0 ? EntityPool::ROOT : by_serial[parent_serial - 1];
        i32 e = g_entities.create_in(parent, is_ui != 0);
        if (e < 0) return fail();
        by_serial[i] = e;
        if (parent_serial == 0) {
            if (rec.root_count >= SCENE_ROOTS_MAX) {
                std::printf("[bliss] scene: \"%s\" has more than %d root "
                            "objects - it cannot be unloaded cleanly\n",
                            slot_id, SCENE_ROOTS_MAX);
                return fail();
            }
            rec.roots[rec.root_count++] = e;
        }
        g_entities.set_name_idx(e, i32(remap(name_idx)));
        g_entities.local(e) = t;
        g_entities.set_active(e, active != 0);
        for (u16 c = 0; c < n_comps; ++c) {
            u32 tname_idx = r.r32();
            u32 payload = r.r32();
            if (!r.ok || !r.avail(payload)) return fail();
            int tid = g_comps.find_type(g_table.get_str(remap(tname_idx)));
            if (tid < 0) { r.pos += payload; continue; }   // unknown: skip
            u32 end = r.pos + payload;
            u32 fcount = r.r32();
            // PHYSICS RESIDENCY: with it on, a room's physics is built straight into its record (its
            // Region is attached already: a parent comes before its children), never into a pool
            if (void* staged = residency_stage(u32(tid), e)) {
                const ComponentTypeDef& d = g_comps.type(u32(tid));
                for (u32 f = 0; f < fcount; ++f) {
                    i32 v = r.ri32();
                    if (f >= d.field_count) continue;
                    if (d.fields[f].kind == FIELD_ENTITY) {
                        if (v >= 1 && u32(v) <= count) residency_stage_fixup(u32(tid), e, f, u32(v));
                        v = -1;
                    } else if (d.fields[f].kind == FIELD_STRING) {
                        v = i32(remap(u32(v)));
                    }
                    g_comps.set_field_in(u32(tid), e, staged, f, v);
                }
                r.pos = end;
                continue;
            }
            g_comps.attach(u32(tid), e);
            const ComponentTypeDef& d = g_comps.type(u32(tid));
            for (u32 f = 0; f < fcount; ++f) {
                i32 v = r.ri32();
                if (f >= d.field_count) continue;
                if (d.fields[f].kind == FIELD_ENTITY) {
                    if (v >= 1 && u32(v) <= count) {
                        if (n_fix >= g_fix_cap) {
                            std::printf("[bliss] scene: \"%s\" has more than %u object references "
                                        "- raise project.json \"caps\": {\"entities\": ...}\n",
                                        slot_id, g_fix_cap);
                            return fail();
                        }
                        fixups[n_fix++] = { u32(tid), e, f, v };
                    }
                    v = -1;
                } else if (d.fields[f].kind == FIELD_STRING) {
                    v = i32(remap(u32(v)));
                }
                g_comps.set_field(u32(tid), e, f, v);
            }
            r.pos = end;
        }
    }
    for (u32 k = 0; k < n_fix; ++k)
        g_comps.set_field(fixups[k].t, fixups[k].e, fixups[k].f,
                          by_serial[fixups[k].serial - 1]);
    if (!r.ok) return fail();
    ll_lap("objects");
    residency_stage_finish(by_serial);           // the staged rooms' records written, their objects parked
    ll_lap("residency_stage");
    if (additive) {
        // NOT scene_finish(). That call means "a scene was built from nothing":
        // it clears the selection and resets the game layer's per-scene
        // bookkeeping (game_on_scene_finish → combat presentation, the event
        // ring, the tick counter). None of that is true of a scene that ARRIVED
        // beside a running one, and doing it would silently reset the world
        // that was already there. What genuinely has to happen is composing the
        // new objects' world transforms and priming the render cache so their
        // first frame is not an interpolation from the origin.
        g_entities.update_world();
        cache_world_floats(true);
        render_lists_clear();
        serial_scene_built(rec.roots, rec.root_count, rec.id);   // its stable ids and baseline
    } else {
        scene_finish();
        if (!net_baseline_keep(id)) net_baseline_capture();   // THE BASELINE: this scene as built, for a delta join package
        ll_lap("net_baseline");
        ll_end(rec.id);
    }
    return 1;
}

BLISS_EXPORT int bliss_bsb_load(int byte_len) {
    return bsb_load_impl(byte_len, false, nullptr);
}
// The same load, recorded under the id the SHELL asked for rather than the
// name inside the file. A game says world_scene_go("pet_shop") and later
// world_scene_unload("pet_shop"); the file calls itself "Pet Shop". The id the
// caller used is the one that has to be unloadable.
BLISS_EXPORT int bliss_bsb_load_as(int byte_len, const char* id) {
    return bsb_load_impl(byte_len, false, id);
}
// ADDITIVE: load beside what is already there, disturbing nothing.
BLISS_EXPORT int bliss_bsb_load_additive(int byte_len, const char* id) {
    return bsb_load_impl(byte_len, true, id);
}

// Unload one loaded scene: its root objects and their subtrees, and nothing
// else. Returns 0 when no scene is loaded under that id — which a caller may
// legitimately ignore, since "make sure the shop is not up" is a reasonable
// thing to ask twice.
BLISS_DEV_EXPORT int bliss_scene_unload(const char* id) {
    const int i = loaded_find(id);
    if (i < 0) return 0;
    for (i32 k = g_loaded[i].root_count; k > 0; --k)
        destroy_subtree(g_loaded[i].roots[k - 1]);
    for (int j = i + 1; j < g_loaded_count; ++j) g_loaded[j - 1] = g_loaded[j];
    --g_loaded_count;
    g_loaded[g_loaded_count] = LoadedScene{};
    ++g_view_epoch;
    g_entities.update_world();
    cache_world_floats(true);
    render_lists_clear();
    return 1;
}
BLISS_EXPORT int bliss_scene_loaded_count() { return g_loaded_count; }
BLISS_EXPORT const char* bliss_scene_loaded_id(int i) {
    return (i >= 0 && i < g_loaded_count) ? g_loaded[i].id : "";
}
BLISS_EXPORT int bliss_scene_is_loaded(const char* id) {
    return loaded_find(id) >= 0 ? 1 : 0;
}

// ---- SNAPSHOTS: an exact copy of this running world (debugging, tests) -------------
// A SNAPSHOT is every byte of the simulation — every object, every component's whole state,
// the free lists, the string table, the tick — so restoring one resumes THIS process exactly:
// the same ids, the same iteration order, the same hash sequence. That is what a determinism
// test, a crash capture or a "rewind to before the bug" needs.
//
// IT IS NOT A SAVE SYSTEM. It is only meaningful to the build that wrote it (it refuses any
// other), it carries the UI and everything the build could rebuild, and it is as large as the
// world. A game keeps what a player made with SERIALIZATION (world_serialize,
// engine/scene/serialize.h): the changes a session made, by name, readable by later builds.
static u8* g_bsav = nullptr;                    // g_bsav_cap bytes (alloc_cap_buffers)
static constexpr u32 SNAP_MAGIC = 0x50414E53u;  // 'SNAP'
// 2: component states packed (write_packed); 3 (2026-11-28): the presentation side table
// (g_ptable) follows the string table
static constexpr u16 SNAP_VERSION = 3;

BLISS_EXPORT u8* bliss_snapshot_buffer() { return g_bsav; }
BLISS_EXPORT int bliss_snapshot_capacity() { return int(g_bsav_cap); }
// world_serial.inc: the serializer's own bookkeeping travels with a snapshot too (the runtime uid
// counter, and what the scenes built: the lists "removed" and "detached" are worked out from)
static u64 g_uid_next_snap();
static void g_uid_next_restore(u64 v);
static void snapshot_write_bases(ByteW& w);
static bool snapshot_read_bases(ByteR& r, bool apply);

BLISS_EXPORT int bliss_snapshot_write() {
    g_uisys.intern_strings();
    ByteW w(g_bsav, g_bsav_cap);
    w.w32(SNAP_MAGIC); w.w16(SNAP_VERSION);
    // THE BUILD: every type's name and size. A snapshot restores only into the same.
    w.w16(u16(g_comps.type_count()));
    for (u32 t = 0; t < g_comps.type_count(); ++t) { w.wstr(g_comps.type(t).name); w.w32(g_comps.type(t).state_size); }
    w.wstr(g_scene_name);
    w.w32(g_speed_milli);
    w.w64(g_engine.current_tick());
    w.w64(g_uid_next_snap());
    if (!table_blob_room(g_table.blob_size())) return 0;
    u32 blob = g_table.write_blob(g_table_blob, g_table_blob_cap);
    w.w32(blob);
    w.bytes(g_table_blob, blob);
    // the presentation side table: the names this peer draws, under the tagged indices its
    // components hold (never hashed; a joiner draws the host's labels until it sets its own)
    if (!table_blob_room(g_ptable.blob_size())) return 0;
    blob = g_ptable.write_blob(g_table_blob, g_table_blob_cap);
    w.w32(blob);
    w.bytes(g_table_blob, blob);
    // pool slots, DFS order (exact indices/generations/sibling order)
    u32 count = g_entities.traverse(g_dfs, ENTITY_CAP);
    w.w32(g_entities.high_index());
    w.w32(g_entities.ui_high_index());
    w.w32(count);
    for (u32 i = 0; i < count; ++i) {
        i32 e = g_dfs[i];
        w.w32(u32(e));
        w.w16(g_entities.generation(e));
        w.w8(g_entities.active_self(e) ? 1 : 0);
        w.w32(g_entities.name_idx(e));
        i32 par = g_entities.parent(e);
        w.w32(u32(par));
        write_transform(w, g_entities.local(e));
        w.w64(g_entities.uid(e)); w.w64(g_entities.origin(e)); w.w64(g_entities.base(e)); w.w64(g_entities.cbase(e));
    }
    // free lists (sim band, then presentation band), head-first
    for (int band = 0; band < 2; ++band) {
        u32 fn = g_entities.free_count(band != 0);
        w.w32(fn);
        for (u32 k = 0; k < fn; ++k) w.w32(u32(g_entities.free_at(k, band != 0)));
    }
    // component instances, attach order
    for (u32 t = 0; t < g_comps.type_count(); ++t) {
        const ComponentTypeDef& d = g_comps.type(t);
        w.w32(g_comps.instance_count(t));
        for (u32 i = 0; i < g_comps.instance_count(t); ++i) {
            w.w32(u32(g_comps.instance_entity(t, i)));
            w.w8(g_comps.instance_started(t, i));
            w.w8(g_comps.instance_was_active(t, i));
            w.w64(g_comps.instance_base(t, i));
            write_packed(w, static_cast<const u8*>(g_comps.instance_state_c(t, i)), d.state_size);
        }
    }
    // which scenes are loaded, and which roots each brought
    w.w32(u32(g_loaded_count));
    for (int i = 0; i < g_loaded_count; ++i) {
        w.wstr(g_loaded[i].id);
        w.w32(u32(g_loaded[i].root_count));
        for (i32 k = 0; k < g_loaded[i].root_count; ++k)
            w.w32(u32(g_loaded[i].roots[k]));
    }
    snapshot_write_bases(w);
    // PHYSICS RESIDENCY (only when on: a snapshot without it is byte-for-byte what it was): every
    // room's stored flag, grace count and record, so a joiner holds exactly what this peer holds
    if (g_res_on || !g_res_regions.empty()) {
        w.w32(0x44535252u);                             // 'RRSD'
        w.w8(g_res_on ? 1 : 0); w.w32(g_res_grace);
        w.w32(u32(g_res_regions.size()));
        std::vector<u8> tmp;
        for (const ResidencyRegion& R : g_res_regions) {
            const std::vector<u8>& b = residency_peek(R, tmp);   // one room's bytes in wasm at a time, a copy
            w.w32(u32(R.region)); w.w8(R.stored ? 1 : 0); w.w32(R.outside); w.w32(R.store_count);
            w.w64(R.digest); w.w32(R.entries); w.w32(R.objects);
            w.w32(u32(b.size())); write_packed(w, b.data(), u32(b.size()));   // packed as the pools' states are
        }
    }
    // THE STATE HASH STAYS LAST: tests read the trailing eight bytes of a snapshot as the
    // hash at snapshot time, a contract about the END of the file
    w.w64(g_state_hash);
    return w.overflow ? 0 : int(w.len);
}

// ---- restoring: checked first, then applied, never half-done ------------------------
// A snapshot that cannot be restored leaves the running world exactly as it was: a DRY RUN
// over the whole file first (the build matches, every size fits, nothing touched), then the
// real run, backed by a snapshot of the world it replaces.
static char g_load_error[192] = "";
static void load_fail(const char* fmt, ...) {
    va_list ap; va_start(ap, fmt);
    std::vsnprintf(g_load_error, sizeof(g_load_error), fmt, ap);
    va_end(ap);
}

static int snapshot_restore_impl(const u8* data, u32 len, bool apply) {
    g_load_error[0] = 0;
    ByteR r(data, len);
    if (r.r32() != SNAP_MAGIC) { load_fail("not a snapshot"); return 0; }
    if (r.r16() != SNAP_VERSION) { load_fail("a snapshot from another build"); return 0; }
    const u16 ntypes = r.r16();
    if (ntypes != g_comps.type_count()) { load_fail("a snapshot from another build (%u component types, this one has %u)", unsigned(ntypes), g_comps.type_count()); return 0; }
    for (u32 t = 0; t < ntypes; ++t) {
        char tname[64]; r.rstr(tname, sizeof(tname));
        const u32 size = r.r32();
        if (!r.ok || std::strcmp(tname, g_comps.type(t).name) != 0 || size != g_comps.type(t).state_size) {
            load_fail("a snapshot from another build (component %s differs)", tname); return 0;
        }
    }
    if (apply) g_net.stop();
    char name[sizeof(g_scene_name)];
    r.rstr(name, sizeof(name));
    u32 speed = r.r32();
    u64 tick = r.r64();
    u64 uid_next = r.r64();
    u32 blob = r.r32();
    if (!r.ok || !r.avail(blob)) { load_fail("truncated (header)"); return 0; }
    if (apply) {
        scene_new(name);
        g_speed_milli = speed > 10000 ? 10000 : speed;
        if (!g_table.read_blob(r.p + r.pos, blob)) { load_fail("string table unreadable"); return 0; }
    }
    r.pos += blob;
    const u32 pblob = r.r32();
    if (!r.ok || !r.avail(pblob)) { load_fail("truncated (presentation strings)"); return 0; }
    if (apply && !g_ptable.read_blob(r.p + r.pos, pblob)) { load_fail("presentation strings unreadable"); return 0; }
    r.pos += pblob;
    u32 high = r.r32();
    u32 ui_high = r.r32();
    u32 count = r.r32();
    if (!r.ok || high > ENTITY_CAP || ui_high > ENTITY_CAP || count > ENTITY_CAP) { load_fail("too many objects for this build"); return 0; }
    if (apply) g_entities.raw_begin(high, ui_high);
    for (u32 i = 0; i < count; ++i) {
        i32 e = r.ri32();
        u16 gen = r.r16();
        u8 active = r.r8();
        u32 name_idx = r.r32();
        i32 parent = r.ri32();
        Transform t = read_transform(r);
        const u64 uid = r.r64(), origin = r.r64(), base = r.r64(), cbase = r.r64();
        if (!r.ok) { load_fail("truncated (objects)"); return 0; }
        if (apply && !g_entities.raw_place(e, gen, parent, active, name_idx, t, uid, origin, base, cbase)) { load_fail("object %d unplaceable", int(e)); return 0; }
    }
    for (int band = 0; band < 2; ++band) {
        u32 fn = r.r32();
        if (!r.ok || fn > ENTITY_CAP) { load_fail("truncated (free lists)"); return 0; }
        i32* chain = g_ent_scratch[3];
        for (u32 k = 0; k < fn; ++k) chain[k] = r.ri32();
        if (apply) g_entities.raw_free_chain(chain, fn, band != 0);
    }
    for (u32 t = 0; t < ntypes; ++t) {
        const ComponentTypeDef& d = g_comps.type(t);
        const u32 icount = r.r32();
        if (!r.ok || icount > d.capacity) { load_fail("%s: too many instances", d.name); return 0; }
        for (u32 i = 0; i < icount; ++i) {
            const i32 e = r.ri32();
            const u8 started = r.r8();
            const u8 was_active = r.r8();
            const u64 base = r.r64();
            static std::vector<u8> unpacked;
            unpacked.resize(d.state_size);
            if (!r.ok || !read_packed(r, unpacked.data(), d.state_size)) { load_fail("truncated (%s states)", d.name); return 0; }
            if (apply) {
                const int inst = g_comps.attach(t, e);
                if (inst != int(i)) { load_fail("%s: instance order not restored", d.name); return 0; }
                std::memcpy(g_comps.instance_state(t, u32(inst)), unpacked.data(), d.state_size);
                g_comps.raw_instance_flags(t, u32(inst), started, was_active);
                g_comps.set_instance_base(t, u32(inst), base);
            }
        }
    }
    u32 nloaded = r.r32();
    if (!r.ok || nloaded > u32(SCENE_SLOTS)) { load_fail("truncated (scenes)"); return 0; }
    if (apply) g_loaded_count = 0;
    for (u32 i = 0; i < nloaded; ++i) {
        char id[SCENE_ID_MAX];
        r.rstr(id, SCENE_ID_MAX);
        u32 nr = r.r32();
        if (!r.ok || nr > u32(SCENE_ROOTS_MAX)) { load_fail("truncated (scene roots)"); return 0; }
        LoadedScene* rec = nullptr;
        if (apply) { rec = &g_loaded[i]; loaded_reset(int(i)); std::snprintf(rec->id, SCENE_ID_MAX, "%s", id); }
        for (u32 k = 0; k < nr; ++k) { const i32 root = r.ri32(); if (rec) rec->roots[k] = root; }
        if (rec) rec->root_count = i32(nr);
    }
    if (!snapshot_read_bases(r, apply)) { load_fail("truncated (built objects)"); return 0; }
    // the residency section, when there are bytes for it before the hash
    if (apply) residency_clear();
    if (r.pos + 8 < r.len) {
        if (r.r32() != 0x44535252u) { load_fail("an unknown section before the hash"); return 0; }
        const u8 on = r.r8(); const u32 grace = r.r32(), nregions = r.r32();
        if (!r.ok || nregions > ENTITY_CAP) { load_fail("truncated (residency)"); return 0; }
        if (apply) { g_res_on = on != 0; g_res_grace = grace ? grace : 1; }
        for (u32 k = 0; k < nregions; ++k) {
            ResidencyRegion R;
            R.region = r.ri32(); R.stored = r.r8() != 0; R.outside = r.r32(); R.store_count = r.r32();
            R.digest = r.r64(); R.entries = r.r32(); R.objects = r.r32();
            const u32 n = r.r32();
            if (!r.ok || n > (1u << 30)) { load_fail("truncated (a stored region)"); return 0; }
            R.rec.resize(n);
            if (!read_packed(r, R.rec.data(), n)) { load_fail("truncated (a stored region's record)"); return 0; }
            if (apply) {
                residency_repark(R);
                residency_rekey(R);
                g_res_regions.push_back(std::move(R));
                residency_off(g_res_regions.back());
                residency_index_dirty();
            }
        }
    }
    u64 hash = r.r64();
    if (!r.ok) { load_fail("truncated (hash)"); return 0; }
    if (!apply) return 1;
    g_loaded_count = int(nloaded);
    ++g_view_epoch;
    g_uid_next_restore(uid_next);
    region_gate_dirty();                // the restored Regions' awake
    g_entities.update_world();
    cache_world_floats(true);
    game::player_select_clear();
    game::game_on_scene_finish();
    g_engine.set_sim_tick(tick);
    g_state_hash = hash;
    g_pending_count = 0;
    return 1;
}

// Could these bytes be restored into this build? Nothing is touched; on false,
// bliss_snapshot_error() says why.
static bool snapshot_check(const u8* data, u32 len) { return snapshot_restore_impl(data, len, false) == 1; }

// Restore, all or nothing: checked first; then applied over a snapshot of the world it
// replaces, which comes back if the restore still fails half way.
static int snapshot_restore(const u8* data, u32 len) {
    if (!snapshot_check(data, len)) return 0;
    static std::vector<u8> src, backup;
    src.assign(data, data + len);                       // `data` may be the buffer the backup reuses
    const int blen = bliss_snapshot_write();
    backup.assign(g_bsav, g_bsav + (blen > 0 ? blen : 0));
    if (snapshot_restore_impl(src.data(), u32(src.size()), true)) return 1;
    char why[sizeof(g_load_error)];
    std::snprintf(why, sizeof(why), "%s", g_load_error);
    if (!backup.empty()) snapshot_restore_impl(backup.data(), u32(backup.size()), true);
    std::snprintf(g_load_error, sizeof(g_load_error), "%s", why);
    return 0;
}

BLISS_EXPORT int bliss_snapshot_restore(int byte_len) {
    if (byte_len <= 0 || u32(byte_len) > g_bsav_cap) { load_fail("no snapshot"); return 0; }
    return snapshot_restore(g_bsav, u32(byte_len));
}
BLISS_EXPORT int bliss_snapshot_check(int byte_len) {
    if (byte_len <= 0 || u32(byte_len) > g_bsav_cap) { load_fail("no snapshot"); return 0; }
    return snapshot_check(g_bsav, u32(byte_len)) ? 1 : 0;
}
BLISS_EXPORT const char* bliss_snapshot_error() { return g_load_error; }

// ---- object exports ---------------------------------------------------------
BLISS_DEV_EXPORT void bliss_scene_new(const char* name) { scene_new(name); }
BLISS_DEV_EXPORT void bliss_scene_finish() { scene_finish(); }
BLISS_EXPORT void bliss_sim_reset() { g_engine.reset_sim(); }
BLISS_EXPORT const char* bliss_scene_name() { return g_scene_name; }
BLISS_EXPORT void bliss_set_scene_name(const char* n) {
    if (!n || !n[0]) return;
    std::strncpy(g_scene_name, n, sizeof(g_scene_name) - 1);
    g_scene_name[sizeof(g_scene_name) - 1] = 0;
}
BLISS_EXPORT int bliss_object_new(int parent) {
    const i32 e = g_entities.create(parent);
    if (e >= 0) serial_object_made(e);                  // made in play: a runtime uid (a scene being built gets its stable ids at scene_finish)
    return e;
}
// The presentation (UI) band: per-user interface objects live in their own index range
// (EntityPool's ui band), which the .bsb records per object (the is_ui byte). A loader that
// rebuilds a scene from its .bscene XML makes a ui="1" <o> here, so an XML round trip keeps
// the HUD out of the sim band (and the world it hashes and saves).
BLISS_EXPORT int bliss_object_new_ui(int parent) {
    const i32 e = g_entities.create_ui(parent);
    if (e >= 0) serial_object_made(e);
    return e;
}
BLISS_EXPORT int bliss_object_is_ui(int e) {
    return g_entities.is_object(e) && g_entities.is_ui(e) ? 1 : 0;
}
BLISS_EXPORT void bliss_object_destroy(int e) {
    if (!g_entities.is_object(e)) return;
    u32 n = 0;
    i32* sub = g_ent_scratch[4];
    // detach components bottom-up across the subtree, then free the slots
    sub[n++] = e;
    for (u32 i = 0; i < n; ++i)
        for (i32 c = g_entities.first_child(sub[i]); c != ENTITY_NONE;
             c = g_entities.next_sibling(c))
            sub[n++] = c;
    for (u32 i = n; i > 0; --i) g_comps.detach_all(sub[i - 1]);
    g_entities.destroy(e);
}
BLISS_EXPORT int bliss_object_reparent(int e, int parent) {
    return g_entities.reparent(e, parent) ? 1 : 0;
}
// Sibling order is scene data (traversal, serialization and draw order all
// follow it), so placement must be exact: insert before the index-th child.
BLISS_EXPORT int bliss_object_reparent_at(int e, int parent, int index) {
    return g_entities.reparent_at(e, parent, index) ? 1 : 0;
}
BLISS_EXPORT int bliss_object_child_index(int e) {
    return g_entities.child_index(e);
}
// Instantiate: deep-copy a subtree — the runtime prefab primitive. Copies
// structure, local transforms, names, active flags, and each attached
// component's FIELD PREFIX (its serialized data). Runtime state starts
// fresh through the normal attach/start lifecycle, exactly like
// instantiating a prefab in any standard engine. Deterministic: creation
// order is the source's child order.
static i32 instantiate_subtree(i32 src, i32 parent) {
    i32 dst = g_entities.create(parent);
    if (dst < 0) return -1;
    g_entities.local(dst) = g_entities.local(src);
    g_entities.set_name_idx(dst, g_entities.name_idx(src));
    g_entities.set_active(dst, g_entities.active_self(src));
    for (u32 t = 0; t < g_comps.type_count(); ++t) {
        if (!g_comps.has(t, src)) continue;
        if (g_comps.attach(t, dst) < 0) continue;
        const ComponentTypeDef& d = g_comps.type(t);
        for (u32 f = 0; f < d.field_count; ++f)
            g_comps.set_field(t, dst, f, g_comps.get_field(t, src, f));
    }
    for (i32 c = g_entities.first_child(src); c != ENTITY_NONE;
         c = g_entities.next_sibling(c))
        instantiate_subtree(c, dst);
    return dst;
}
BLISS_EXPORT int bliss_instantiate(int src, int parent) {
    if (!g_entities.is_object(src)) return -1;
    // refuse to instantiate into the source's own subtree
    for (i32 a = parent; g_entities.is_object(a); a = g_entities.parent(a))
        if (a == src) return -1;
    const i32 dst = instantiate_subtree(src, parent < 0 ? EntityPool::ROOT : parent);
    if (dst >= 0) serial_copy_made(dst, src, 0);       // a copy: stable ids, and what it was copied from
    return dst;
}
BLISS_EXPORT int bliss_object_alive(int e) { return g_entities.is_object(e) ? 1 : 0; }
BLISS_EXPORT int bliss_object_count() { return int(g_entities.object_count()); }
BLISS_EXPORT int bliss_high_index() { return int(g_entities.high_index()); }
BLISS_EXPORT int bliss_object_parent(int e) {
    i32 p = g_entities.parent(e);
    return p == EntityPool::ROOT ? -1 : p;              // the root is not an object
}
BLISS_EXPORT int bliss_object_first_child(int e) {
    return e < 0 ? g_entities.first_child(EntityPool::ROOT) : g_entities.first_child(e);
}
BLISS_EXPORT int bliss_object_next_sibling(int e) { return g_entities.next_sibling(e); }
BLISS_EXPORT const char* bliss_object_name(int e) {
    return g_entities.is_object(e) ? g_table.get_str(g_entities.name_idx(e)) : "";
}
BLISS_EXPORT void bliss_object_set_name(const char* n, int e) {
    if (g_entities.is_object(e)) g_entities.set_name_idx(e, g_table.add_str(n ? n : ""));
}
BLISS_EXPORT int bliss_object_active(int e) { return g_entities.active_self(e) ? 1 : 0; }
BLISS_EXPORT int bliss_object_active_world(int e) { return g_entities.active_world(e) ? 1 : 0; }
BLISS_EXPORT void bliss_object_set_active(int e, int on) { g_entities.set_active(e, on != 0); }

BLISS_EXPORT void bliss_object_set_pos_milli(int e, int xm, int ym, int zm) {
    if (!g_entities.is_object(e)) return;
    g_entities.local(e).pos = { fp::from_ratio(xm, 1000), fp::from_ratio(ym, 1000),
                                fp::from_ratio(zm, 1000) };
}
BLISS_EXPORT int bliss_object_get_pos_milli(int e, int axis) {
    if (!g_entities.alive(e)) return 0;
    const Vec3fp& p = g_entities.local(e).pos;
    return fp_to_milli(axis == 0 ? p.x : axis == 1 ? p.y : p.z);
}
BLISS_EXPORT void bliss_object_set_rot_milli(int e, int qx, int qy, int qz, int qw) {
    if (!g_entities.is_object(e)) return;
    g_entities.local(e).rot = { fp::from_ratio(qx, 1000), fp::from_ratio(qy, 1000),
                                fp::from_ratio(qz, 1000), fp::from_ratio(qw, 1000) };
}
BLISS_EXPORT int bliss_object_get_rot_milli(int e, int axis) {
    if (!g_entities.alive(e)) return axis == 3 ? 1000 : 0;
    const Quatfp& q = g_entities.local(e).rot;
    fp v = axis == 0 ? q.x : axis == 1 ? q.y : axis == 2 ? q.z : q.w;
    return fp_to_milli(v);
}
BLISS_EXPORT void bliss_object_set_scale_milli(int e, int s) {
    if (g_entities.is_object(e)) g_entities.local(e).scale = fp::from_ratio(s, 1000);
}
BLISS_EXPORT int bliss_object_get_scale_milli(int e) {
    return g_entities.alive(e) ? fp_to_milli(g_entities.local(e).scale) : 1000;
}

// How many collider pairs were touching at the end of the last tick. The one
// number the physics pass exposes: enough for a test or an overlay to prove
// contacts are happening, without inventing a query API nobody has asked for.
BLISS_EXPORT int bliss_collision_pairs() { return int(g_contact_pairs); }

// THE PHYSICS MODEL IS A PROJECT SETTING (project.json "physics_model": "simple" | "advanced";
// docs/project-json.md). The shells call this from the project before the first scene, exactly
// as they call bliss_set_sim_hz; every peer of a session runs the same project, so the same model.
// 0 simple (the default: the positional response, byte-identical to every game before), 1 advanced.
BLISS_EXPORT void bliss_set_physics_model(int m) {
    g_physics_model = m == 1 ? 1 : 0; g_phys_fresh = false;
    // the ADVANCED model hashes colliders in words too (the simple model's pinned hashes are bytes)
    if (T_COLLIDER >= 0) g_comps.set_hash_words(u32(T_COLLIDER), g_physics_model == 1);
    // ...and folds them by TRACKED STATE (a digest per collider, taken again only when written)
    if (T_COLLIDER >= 0) g_comps.set_track_writes(u32(T_COLLIDER), g_physics_model == 1);
}
BLISS_EXPORT int  bliss_physics_model() { return g_physics_model; }
// The advanced model's buffers: bytes they take of the sim heap once allocated (0 before), and
// whether they failed to fit (then physics is off and the console said why).
BLISS_EXPORT double bliss_physics_heap_bytes() { return double(g_rb_bytes); }
BLISS_EXPORT int bliss_physics_no_room() { return g_rb_no_room ? 1 : 0; }
#ifdef __EMSCRIPTEN__
// THE ALLOCATOR'S OWN FIGURES (2026-12-06, the web memory accounting: BlissDiag.mem in
// shell/bliss_diag.js): malloc's arena, in use (small + mapped), free, and the top of its heap.
// The engine's arena is one malloc inside this; its heaps' use is bliss_stats_json's "heaps".
// Returns the address of five ints.
BLISS_EXPORT int bliss_mem_stats() {
    static int out[5];
    struct mallinfo mi = mallinfo();
    out[0] = int(mi.arena); out[1] = int(mi.uordblks); out[2] = int(mi.fordblks); out[3] = int(mi.hblkhd);
    out[4] = int(uintptr_t(sbrk(0)));
    return int(uintptr_t(out));
}
#endif
// The physics raycast for tools and tests (milli in, milli out): the distance to the nearest
// collider along (dx, dy, dz) from (ox, oy, oz), or -1; bliss_phys_ray_collider() is what it hit.
static int g_phys_ray_hit = -1;
BLISS_EXPORT int bliss_phys_raycast_milli(int ox, int oy, int oz, int dx, int dy, int dz, int max_milli) {
    const Vec3fp o = { fp::from_ratio(ox, 1000), fp::from_ratio(oy, 1000), fp::from_ratio(oz, 1000) };
    Vec3fp d = { fp::from_ratio(dx, 1000), fp::from_ratio(dy, 1000), fp::from_ratio(dz, 1000) };
    const fp len = fp_length(d);
    if (len.raw == 0) return -1;
    d = { d.x / len, d.y / len, d.z / len };
    game::WorldPhysHit h;
    g_phys_ray_hit = -1;
    if (!game::world_phys_raycast(o, d, fp::from_ratio(max_milli, 1000), ~0u, &h)) return -1;
    g_phys_ray_hit = h.collider;
    return fp_to_milli(h.t);
}
BLISS_EXPORT int bliss_phys_ray_collider() { return g_phys_ray_hit; }
// "physics_substeps": substeps per sim tick for the advanced model; 0 (the default) is about 200
// a second — 20 at 10 Hz, 7 at 30 Hz. Stacks want ≥ 10 at any rate.
// REGIONS, for the shells, the editor and the tests (world_api.h has the game's calls)
// the region gate's memo: 0 answers from the memo, 1 dormant-set signatures walked (since boot)
BLISS_EXPORT double bliss_region_gate_stat(int which) { return double(which == 0 ? g_gate_hits : g_gate_walks); }
BLISS_EXPORT int bliss_region_awake(int e) { return game::world_region_awake(e) ? 1 : 0; }
BLISS_EXPORT int bliss_region_frozen(int e) { return game::world_region_frozen(e) ? 1 : 0; }
// PARKED (residency): mark an object whose room is stored; it reads frozen until unparked
BLISS_EXPORT int bliss_entity_park(int e, int on) { return entity_park(e, on != 0) ? 1 : 0; }
BLISS_EXPORT int bliss_entity_parked(int e) { return g_parked && e > 0 && u32(e) < g_parked_hi && g_parked[e] ? 1 : 0; }
BLISS_EXPORT int bliss_parked_count() { return int(g_parked_n); }
BLISS_EXPORT int bliss_region_of(int e) { return game::world_region_of(e); }
BLISS_EXPORT void bliss_region_set_control(int e, int control) { game::world_region_set_control(e, control); }
// REGION FIT (authoring, 2026-11-26): the occupancy box that holds every Collider at or under
// `region` (its floors, walls, ceilings, stairs — the room as it is built), in the region
// object's own frame, grown by `pad_milli` on every side. A sphere counts as its cube, a capsule
// as its box, a hull as its bounding box. The answer is read back with bliss_region_fit_value
// (0-2 centre, 3-5 half extents, milli) and written by the `region.fit` op (tools/scene_ops.js)
// as an ordinary component.set, so it undoes like any edit. Returns the colliders counted.
static i32 g_region_fit[6];
BLISS_EXPORT int bliss_region_fit(int region, int pad_milli) {
    for (i32& v : g_region_fit) v = 0;
    if (!g_entities.is_object(region) || T_COLLIDER < 0) return 0;
    g_entities.update_world();
    const Transform& rw = g_entities.world(region);
    const Quatfp inv = q_conjugate(rw.rot);
    const bool scaled = !(rw.scale == fp_one) && rw.scale.raw > 0;
    Vec3fp lo{}, hi{};
    int n = 0;
    const u32 T = u32(T_COLLIDER);
    for (u32 i = 0; i < g_comps.instance_count(T); ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        if (!entity_under(e, region)) continue;
        const auto* c = static_cast<const ColliderState*>(g_comps.instance_state_c(T, i));
        const Transform& w = g_entities.world(e);
        const fp r = fp::from_ratio(c->radius, 1000);
        Vec3fp h;
        if (c->shape > 1500 && c->shape <= 2500) h = { r, fp::from_ratio(c->half_y, 1000) + r, r };
        else if (c->shape > 500) h = { fp::from_ratio(c->half_x, 1000), fp::from_ratio(c->half_y, 1000), fp::from_ratio(c->half_z, 1000) };
        else h = { r, r, r };
        h = h * w.scale;
        for (int k = 0; k < 8; ++k) {
            const Vec3fp corner = { (k & 1) ? h.x : -h.x, (k & 2) ? h.y : -h.y, (k & 4) ? h.z : -h.z };
            Vec3fp l = q_rotate(inv, w.pos + q_rotate(w.rot, corner) - rw.pos);
            if (scaled) l = { l.x / rw.scale, l.y / rw.scale, l.z / rw.scale };
            if (!n && !k) { lo = l; hi = l; }
            lo = { l.x < lo.x ? l.x : lo.x, l.y < lo.y ? l.y : lo.y, l.z < lo.z ? l.z : lo.z };
            hi = { l.x > hi.x ? l.x : hi.x, l.y > hi.y ? l.y : hi.y, l.z > hi.z ? l.z : hi.z };
        }
        ++n;
    }
    if (!n) return 0;
    const fp half = fp::from_ratio(1, 2), pad = fp::from_ratio(pad_milli < 0 ? 0 : pad_milli, 1000);
    const Vec3fp ctr = (lo + hi) * half, ext = (hi - lo) * half;
    g_region_fit[0] = fp_to_milli(ctr.x); g_region_fit[1] = fp_to_milli(ctr.y); g_region_fit[2] = fp_to_milli(ctr.z);
    g_region_fit[3] = fp_to_milli(ext.x + pad); g_region_fit[4] = fp_to_milli(ext.y + pad); g_region_fit[5] = fp_to_milli(ext.z + pad);
    return n;
}
BLISS_EXPORT int bliss_region_fit_value(int k) { return k >= 0 && k < 6 ? g_region_fit[k] : 0; }
// THE HOLD AND SLEEP, for shells, tools and the e2e suite (game code uses world_api.h): grab
// `e` at a world point (milli) and pull it toward a target (milli), move the target, let go.
BLISS_EXPORT int bliss_rb_hold_milli(int e, int gx, int gy, int gz, int tx, int ty, int tz) {
    auto M = [](int v) { return fp::from_ratio(v, 1000); };
    return game::world_rb_hold(e, { M(gx), M(gy), M(gz) }, { M(tx), M(ty), M(tz) }, nullptr, game::WorldHold{}) ? 1 : 0;
}
BLISS_EXPORT void bliss_rb_hold_move_milli(int e, int tx, int ty, int tz) {
    game::world_rb_hold_move(e, { fp::from_ratio(tx, 1000), fp::from_ratio(ty, 1000), fp::from_ratio(tz, 1000) }, nullptr);
}
BLISS_EXPORT void bliss_rb_release(int e) { game::world_rb_release(e); }
BLISS_EXPORT int bliss_rb_asleep(int e) { return game::world_rb_asleep(e) ? 1 : 0; }
BLISS_EXPORT void bliss_rb_wake(int e) { game::world_rb_wake(e); }
BLISS_EXPORT void bliss_rb_impulse_milli(int e, int jx, int jy, int jz) {   // milli N s
    game::world_rb_add_impulse(e, { fp::from_ratio(jx, 1000), fp::from_ratio(jy, 1000), fp::from_ratio(jz, 1000) });
}
BLISS_EXPORT void bliss_set_physics_substeps(int n) { g_physics_substeps = n < 0 ? 0 : n > 64 ? 64 : u32(n); }
BLISS_EXPORT int  bliss_physics_substeps() { return int(g_physics_substeps); }
BLISS_EXPORT void bliss_set_physics_awake_budget(int n) { g_physics_awake_budget = n < 0 ? 0 : u32(n); }
BLISS_EXPORT int  bliss_physics_awake_budget() { return int(g_physics_awake_budget); }
// The last advanced pass, for an overlay or a test: 0 bodies, 1 awake, 2 broad-phase pairs,
// 3 active pairs, 4 contacts in the last substep, 5 overflows (a cap was hit), 6 joints,
// 7 the substeps the pass used.
// THE COMPOSE (EntityPool ▸ SEALED SUBTREES): what the last one visited and how many sleeping
// subtrees it skipped, and the barrier's own check (1 = every world transform is the full pass's)
BLISS_EXPORT int bliss_compose_visited() { return int(g_entities.last_composed()); }
BLISS_EXPORT int bliss_compose_skipped() { return int(g_entities.last_skipped()); }
BLISS_EXPORT int bliss_worlds_match_full() { return g_entities.worlds_match_full() ? 1 : 0; }
// TEST ONLY: 1 puts every live body and collider in the solver every pass, as the pass did before
// 2026-11-28 (the A/B the dense-scene fixture compares bit for bit); 0, the default, steps what can change
BLISS_EXPORT void bliss_set_physics_full_gather(int on) { g_rb_full_gather = on != 0; }
// TEST ONLY: 1 recomputes every pose-cache hit and counts a difference (bliss_physics_stat 18)
BLISS_EXPORT void bliss_set_physics_pose_check(int on) { g_qpose_check = on != 0; }
BLISS_EXPORT void bliss_physics_peaks_reset() {
    g_rb_peak_bodies = g_rb_peak_cols = g_rb_peak_pairs = g_rb_peak_live_cols = g_rb_peak_live_bodies = 0;
}
BLISS_EXPORT int bliss_physics_stat(int i) {
    const RbStats& s = g_rbw.stats;
    switch (i) {
    case 0: return int(g_qb_n); case 1: return int(s.awake); case 2: return int(s.pairs);
    case 3: return int(s.active_pairs); case 4: return int(s.contacts_last); case 5: return int(s.overflow);
    case 6: return int(g_rbw.njoints);
    case 7: return int(g_rbc.substeps);
    case 8: return int(s.woken);           // sleepers an energetic body woke this tick (2026-11-26)
    case 9: return int(s.swept);           // colliders whose pairs were made (the rest rested)
    case 10: return int(g_rb_budget_hit);       // the awake budgets this tick's gather ran into (1 bodies, 2 colliders)
    case 11: return int(g_rb_body_cap);         // the budgets in force (physics_bodies / _colliders / _pairs)
    case 12: return int(g_rb_col_cap);
    case 13: return int(g_rb_pair_budget);
    case 14: return int(s.deferred);       // awake bodies the settle budget left for a later tick (10-13: the awake budgets)
    // 2026-11-28 (the dense scene at 35k): stat 0 is the live bodies (every one in an awake room); the
    // solver steps only what can change (physics_gather ▸ THE QUERY WORLD AND THE SOLVER'S)
    case 15: return int(g_rb_solver_bodies);  // bodies the last pass stepped
    case 16: return int(g_rb_solver_cols);    // colliders it stepped
    case 17: return int(g_rbq.ncols);         // live colliders (the query world)
    case 18: return int(g_qpose_bad);         // pose-cache hits that differed from a fresh pose (check mode)
    case 19: return int(g_qpose_hits);        // pose-cache hits, all passes so far
    case 20: return int(g_q_stat_full);       // query-world gathers rebuilt whole (THE QUERY WORLD, KEPT)
    case 21: return int(g_q_stat_inc);        // ...brought up to date with what changed
    case 22: return int(g_q_stat_dirty);      // ...and the colliders that took
    case 23: return int(g_rb_peak_bodies);    // HIGH-WATER MARKS (bliss_physics_peaks_reset): solver bodies,
    case 24: return int(g_rb_peak_cols);      // solver colliders,
    case 25: return int(g_rb_peak_pairs);     // pairs made in one pass (physics_pairs),
    case 26: return int(g_rb_peak_live_cols); // live colliders (the query world: also physics_colliders),
    case 27: return int(g_rb_peak_live_bodies); // live bodies
    default: return 0;
    }
}

// ---- component exports ------------------------------------------------------
BLISS_EXPORT int bliss_comp_find(const char* name) { return g_comps.find_type(name); }
BLISS_EXPORT int bliss_comp_type_count() { return int(g_comps.type_count()); }
BLISS_EXPORT int bliss_attach(int t, int e) { return g_comps.attach(u32(t), e); }
BLISS_EXPORT void bliss_detach(int t, int e) { g_comps.detach(u32(t), e); }
BLISS_EXPORT int bliss_comp_has(int t, int e) { return g_comps.has(u32(t), e) ? 1 : 0; }
BLISS_EXPORT int bliss_comp_get(int t, int e, int f) { return g_comps.get_field(u32(t), e, u32(f)); }
BLISS_DEV_EXPORT void bliss_comp_set(int t, int e, int f, int v) { g_comps.set_field(u32(t), e, u32(f), v); }
BLISS_EXPORT int bliss_comp_count(int t) { return int(g_comps.instance_count(u32(t))); }
BLISS_EXPORT int bliss_comp_instance_entity(int t, int i) {
    return g_comps.instance_entity(u32(t), u32(i));
}
BLISS_EXPORT const char* bliss_components_json() { return g_comps.schema_json(); }

static bool scene_requests_outstanding();   // below, with the scene requests
#include "world_serial.inc"
// A FULL TABLE SAYS SO (2026-11-26): the first refusal in a scene is printed with the cap to
// raise. A refused add returns -1; stored as a string field it reads back "".
static void table_full_note(const char* what) {
    std::printf("[bliss] scene: the string table is full (%u entries, %u KB; it grows to at most %u entries, %u KB) "
                "- %s; raise project.json \"caps\": {\"strings_max\": ..., \"strings_max_kb\": ...}\n",
                g_table.count(), unsigned(g_table.bytes_used() / KB), TABLE_MAX_ENTRIES, unsigned(TABLE_MAX_BYTES / KB), what);
}
BLISS_EXPORT int bliss_table_add_str(const char* s) {
    const u32 was = g_table.refused();
    const u32 i = g_table.add_str(s);
    if (i == DATATABLE_NO_ENTRY && was == 0) table_full_note("strings added from here on are lost");
    return int(i);
}
BLISS_EXPORT const char* bliss_table_str(int idx) { return g_table.get_str(u32(idx)); }
// how full the scene string table is (caps "strings" / "strings_kb" bound it)
BLISS_EXPORT int bliss_table_count() { return int(g_table.count()); }
BLISS_EXPORT int bliss_table_bytes() { return int(g_table.bytes_used()); }

// ---- boot -------------------------------------------------------------------
static HeapConfig g_boot_heaps = HeapConfig::dev_small();

BLISS_EXPORT int bliss_init_config(int persist_mb, int sim_mb, int asset_mb,
                                   int frame_mb, int debug_mb) {
    if (persist_mb < 8) persist_mb = 8;
    if (sim_mb < 16) sim_mb = 16;
    if (asset_mb < 16) asset_mb = 16;
    if (frame_mb < 2) frame_mb = 2;
    if (debug_mb < 1) debug_mb = 1;
    i64 total = i64(persist_mb) + sim_mb + asset_mb + 2 * i64(frame_mb) + debug_mb;
    if (total > 2048) return 0;
    g_boot_heaps = { usize(persist_mb) * MB, usize(sim_mb) * MB,
                     usize(asset_mb) * MB, usize(frame_mb) * MB,
                     usize(debug_mb) * MB };
    std::printf("[bliss] boot heaps: %d/%d/%d/2x%d/%d MB (total %lld MB)\n",
                persist_mb, sim_mb, asset_mb, frame_mb, debug_mb,
                (long long)total);
    return 1;
}

// THE PROJECT'S CAPS (project.json "caps"), one name at a time, BEFORE bliss_init
// (the pools and buffers they size are allocated once, at boot; after init this
// refuses). Names: entities, ui_nodes, renders, colliders, collider_pairs,
// scene_roots, scene_kb (the .bsb buffer), save_kb (the snapshot buffer),
// strings / strings_kb (the scene string table's entries and bytes), and
// "component:<TypeName>" for one component type's pool. Returns 1 when applied.
// Values are clamped to sane bounds; an unknown name is refused (0) so a typo in
// project.json shows up in the console instead of silently doing nothing.
BLISS_EXPORT int bliss_set_cap(const char* name, int value) {
    if (!name || g_caps_frozen) return 0;
    auto clamp = [](int v, int lo, int hi) { return u32(v < lo ? lo : v > hi ? hi : v); };
    if (std::strncmp(name, "component:", 10) == 0)
        return ComponentSystem::set_capacity_override(name + 10, clamp(value, 1, 1 << 20)) ? 1 : 0;
    if (!std::strcmp(name, "entities"))       { ENTITY_CAP = clamp(value, 1024, 1 << 20); return 1; }
    if (!std::strcmp(name, "ui_nodes"))       { UI_ENTITY_CAP = clamp(value, 64, UiSystem::MAX_NODES_LIMIT); return 1; }
    if (!std::strcmp(name, "renders"))        { RENDER_CAP = clamp(value, 256, 1 << 20); return 1; }
    if (!std::strcmp(name, "colliders"))      { COLLIDER_CAP = clamp(value, 64, 1 << 18); return 1; }
    if (!std::strcmp(name, "collider_pairs")) { COLLIDER_PAIR_CAP = clamp(value, 256, 1 << 20); return 1; }
    if (!std::strcmp(name, "physics_bodies"))    { PHYS_BODY_CAP = value <= 0 ? 0 : clamp(value, 16, 1 << 20); return 1; }
    if (!std::strcmp(name, "physics_colliders")) { PHYS_COLLIDER_CAP = value <= 0 ? 0 : clamp(value, 64, 1 << 18); return 1; }
    if (!std::strcmp(name, "physics_pairs"))     { PHYS_PAIR_CAP = value <= 0 ? 0 : clamp(value, 256, 1 << 20); return 1; }
    if (!std::strcmp(name, "physics_solver_colliders")) { PHYS_SOLVER_COL_CAP = value <= 0 ? 0 : clamp(value, 64, 1 << 18); return 1; }
    if (!std::strcmp(name, "physics_hulls"))     { HULL_CACHE = clamp(value, 64, 1 << 16); return 1; }
    if (!std::strcmp(name, "scene_roots"))    { SCENE_ROOTS_MAX = int(clamp(value, 16, 1 << 18)); return 1; }
    if (!std::strcmp(name, "scene_kb"))       { g_bsb_cap = clamp(value, 256, 256 * 1024) * KB; return 1; }
    if (!std::strcmp(name, "save_kb"))        { g_bsav_cap = clamp(value, 256, 512 * 1024) * KB; return 1; }
    if (!std::strcmp(name, "strings"))        { TABLE_ENTRIES = clamp(value, 1024, 1 << 20); return 1; }
    if (!std::strcmp(name, "strings_kb"))     { TABLE_BYTES = clamp(value, 64, 256 * 1024) * KB; return 1; }
    if (!std::strcmp(name, "strings_max"))    { TABLE_MAX_ENTRIES = clamp(value, 1024, DATATABLE_SIDE_BIT - 1); return 1; }
    if (!std::strcmp(name, "strings_max_kb")) { TABLE_MAX_BYTES = usize(clamp(value, 64, 1024 * 1024)) * KB; return 1; }
    std::printf("[bliss] caps: unknown cap \"%s\"\n", name);
    return 0;
}
BLISS_EXPORT int bliss_get_cap(const char* name) {
    if (!name) return 0;
    if (std::strncmp(name, "component:", 10) == 0) {
        const int t = g_comps.find_type(name + 10);
        return t >= 0 ? int(g_comps.type(u32(t)).capacity) : 0;
    }
    if (!std::strcmp(name, "entities")) return int(ENTITY_CAP);
    if (!std::strcmp(name, "ui_nodes")) return int(UI_ENTITY_CAP);
    if (!std::strcmp(name, "renders")) return int(RENDER_CAP);
    if (!std::strcmp(name, "colliders")) return int(COLLIDER_CAP);
    if (!std::strcmp(name, "collider_pairs")) return int(COLLIDER_PAIR_CAP);
    if (!std::strcmp(name, "physics_bodies")) return int(phys_body_budget());
    if (!std::strcmp(name, "physics_colliders")) return int(phys_collider_budget());
    if (!std::strcmp(name, "physics_pairs")) return int(phys_pair_budget());
    if (!std::strcmp(name, "physics_solver_colliders")) return int(phys_solver_collider_budget());
    if (!std::strcmp(name, "physics_hulls")) return int(HULL_CACHE);
    if (!std::strcmp(name, "scene_roots")) return SCENE_ROOTS_MAX;
    if (!std::strcmp(name, "scene_kb")) return int(g_bsb_cap / KB);
    if (!std::strcmp(name, "save_kb")) return int(g_bsav_cap / KB);
    if (!std::strcmp(name, "strings")) return int(TABLE_ENTRIES);
    if (!std::strcmp(name, "strings_kb")) return int(TABLE_BYTES / KB);
    if (!std::strcmp(name, "strings_max")) return int(TABLE_MAX_ENTRIES);
    if (!std::strcmp(name, "strings_max_kb")) return int(TABLE_MAX_BYTES / KB);
    return 0;
}

static bool alloc_cap_buffers();   // below the render lists it sizes

// THE SIM TICK RATE IS A PROJECT SETTING (project.json ▸ sim_hz). The shells
// call this when a project opens (editor) or a built game boots (game.html,
// window.BLISS_SIM_HZ) — before or after bliss_init, either is fine. Clamped by
// the engine to [1, 240].
BLISS_EXPORT void bliss_set_sim_hz(int hz) { g_engine.set_sim_hz(hz); }
BLISS_EXPORT int  bliss_sim_hz() { return g_engine.sim_hz(); }
BLISS_EXPORT double bliss_sim_dt_ms() { return g_engine.sim_dt_ms(); }

// WHAT OF THE ENGINE'S COMPONENTS IS SERIALIZED (engine/scene/serialize.h): the SERIALIZED
// markers in the structs above, turned into tables at build time (shell/serial.json,
// tools/gen_serial_tables.py) — the build directory's serial/ is on the include path.
#include "engine_serial_tables.inc"

// THE BOOT'S INIT, TIMED (2026-12-10: bliss_init took 1.6 s of a 3.8 s boot to the title): each phase's
// wall time, printed once in the "[bliss] init:" line (the page's console; tests/e2e_ui_pointer.js reads it)
static double init_now_ms() {
#ifdef __EMSCRIPTEN__
    return emscripten_get_now();
#else
    return double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count()) / 1000.0;
#endif
}
BLISS_EXPORT int bliss_init() {
    struct Phase { const char* name; double ms; };
    Phase ph[12]; int nph = 0;
    double t_ph = init_now_ms();
    auto lap = [&](const char* name) { const double t = init_now_ms(); if (nph < 12) ph[nph++] = { name, t - t_ph }; t_ph = t; };
    if (!g_engine.init(g_boot_heaps)) return 0;
    lap("heaps");
    // the project's caps size everything below, once (bliss_set_cap refuses after this)
    if (!g_caps_frozen) {
        g_caps_frozen = true;
        if (!alloc_cap_buffers()) { std::printf("[bliss] caps: boot buffers could not be allocated\n"); return 0; }
        g_uisys.set_max_nodes(int(UI_ENTITY_CAP));
        std::printf("[bliss] caps: %u objects (%u UI), %u renders, %u colliders, %d scene roots, "
                    "scene %u KB, save %u KB, %u strings (%u KB)\n", ENTITY_CAP, UI_ENTITY_CAP, RENDER_CAP,
                    COLLIDER_CAP, SCENE_ROOTS_MAX, unsigned(g_bsb_cap / KB), unsigned(g_bsav_cap / KB),
                    TABLE_ENTRIES, unsigned(TABLE_BYTES / KB));
    }
    lap("cap buffers");

    u8* region = static_cast<u8*>(
        g_engine.heaps().sim().alloc(EntityPool::storage_bytes(ENTITY_CAP)));
    g_entities.init(region, ENTITY_CAP, UI_ENTITY_CAP);
    g_comps.init(&g_engine.heaps().sim(), &g_entities, ENTITY_CAP);
    g_table.init(g_table_region, TABLE_ENTRIES, TABLE_BYTES);
    g_table.set_growable(TABLE_MAX_ENTRIES, TABLE_MAX_BYTES);
    g_ptable.init(g_ptable_region, PTABLE_ENTRIES, PTABLE_BYTES);
    g_ptable.set_growable(TABLE_MAX_ENTRIES, TABLE_MAX_BYTES);
    g_table.set_side(&g_ptable);
    lap("entities, tables");

    g_net.init(static_cast<u8*>(
        g_engine.heaps().sim().alloc(LockstepSession::storage_bytes())));
    g_engine.set_tick_gate(net_tick_gate);

    // Collision reports on the SIM bus: deterministic, drained once per tick,
    // delivery order part of the lockstep contract. The channel exists whether
    // or not anything subscribes — a manager script, an object, or nobody.
    g_engine.sim_bus().register_channel<CollisionEvent>(CH_COLLISION);
    // Drop-in multiplayer: a slot joined or left, at a deterministic tick (NetPeerEvent).
    g_engine.sim_bus().register_channel<NetPeerEvent>(CH_NET_PEER);
    g_engine.sim_bus().register_channel<PhysicsContactEvent>(CH_PHYSICS_CONTACT);
    g_engine.sim_bus().register_channel<RegionEvent>(CH_REGION);
    g_comps.set_frozen_test(&region_frozen);   // a dormant region's components neither tick nor draw
    g_comps.set_hash_skip(&region_gate, &region_hash_skip);   // ...nor are re-hashed every tick
    g_comps.set_frozen_version(&frozen_generation);   // ...and passes walk only what is awake

    // Registration order is part of the serialized contract: engine
    // built-ins first, then the presentation types and the game's registered scripts.
    lap("net, buses");
    register_engine_components();
    lap("engine components");
    if (T_COLLIDER >= 0) g_comps.set_hash_words(u32(T_COLLIDER), g_physics_model == 1);   // set before init
    if (T_COLLIDER >= 0) g_comps.set_track_writes(u32(T_COLLIDER), g_physics_model == 1);
    // RigidBody and Joint are the advanced model's and no pinned hash covers them: tracked always
    if (T_RIGIDBODY >= 0) g_comps.set_track_writes(u32(T_RIGIDBODY), true);
    g_uisys.register_types(g_comps);          // Canvas/RectTransform/UiImage/…
    g_comps.mark_engine_types();              // ← everything past here is GAME
    lap("ui types");
    game::game_components_register(g_comps);
    lap("game components");
    describe_engine_serial(g_comps);          // after Environment/Light (registered with the game layer)
    g_uisys.init(&g_entities, &g_comps, &g_table);
    g_uinav.init(&g_uisys, &g_entities);
#ifdef __EMSCRIPTEN__
    g_uisys.set_measure(rich_js_measure, nullptr);   // the page's own fonts (rich_text.h)
#endif

    lap("serial, ui, nav");
    game::game_actions_register(g_engine.input());
    game::player_init(&g_engine.input());
    lap("actions, player");

    // Booting is not authoring. The engine comes up with an EMPTY scene —
    // named, finished, zero objects — and whoever is driving decides what
    // goes in it: the editor makes a fresh scene or opens a project's, the
    // game loads what it loads, a built page loads its embedded start scene.
    // The engine has no default scene.
    scene_new("Untitled");
    scene_finish();

    g_engine.set_tick_hook(sim_tick_hook);
    lap("empty scene");
    {
        char line[512]; int n = 0; double total = 0;
        for (int i = 0; i < nph; ++i) total += ph[i].ms;
        n += std::snprintf(line + n, sizeof(line) - size_t(n), "[bliss] init: %.0f ms --", total);
        for (int i = 0; i < nph && n < int(sizeof(line)); ++i)
            n += std::snprintf(line + n, sizeof(line) - size_t(n), "%s %s %.0f", i ? "," : "", ph[i].name, ph[i].ms);
        std::printf("%s\n", line);
    }

    std::printf("[bliss] engine v%d.%d up — arena %zu MB, %u objects, "
                "%u component types, sim online (%d Hz, state-hashed)\n",
                BLISS_VERSION_MAJOR, BLISS_VERSION_MINOR,
                g_engine.heaps().arena_total() / MB, g_entities.object_count(),
                g_comps.type_count(), g_engine.sim_hz());
    return 1;
}

// ---- services a game's screens call (world_api.h) ---------------------------
// one queue of requests the shell performs at its frame boundary
struct ShellReq { int kind; int arg; char text[64]; };
enum { REQ_BUS = 4, REQ_CAPTURE = 5, REQ_KEYS_RESET = 6, REQ_RUMBLE = 7, REQ_CAPTURE_PAD = 8,
       REQ_AXIS = 9, REQ_PAD_TUNING = 10, REQ_BIND = 11,
       // saves and the UI scale (2026-11-28; 20 and up, apart from other branches' kinds)
       REQ_SAVE_EXPORT = 20, REQ_SAVE_IMPORT = 21, REQ_UI_SCALE = 22, REQ_STORAGE_PERSIST = 23,
       REQ_A11Y = 24 };     // the accessibility settings changed: the shell keeps them
static ShellReq g_reqs[32];
static int g_req_count = 0;
static void shell_req(int kind, int arg, const char* text) {
    if (g_req_count >= 32) return;
    ShellReq& r = g_reqs[g_req_count++];
    r.kind = kind; r.arg = arg; r.text[0] = 0;
    if (text) { std::strncpy(r.text, text, sizeof(r.text) - 1); r.text[sizeof(r.text) - 1] = 0; }
}
// the file store (world_file_*): the shell mirrors it to IndexedDB
// inflight: in the flush the shell is writing (bliss_files_flush_begin/_done); verify: the shell
// reads it back after the write (a save's files); gen: bumps on every write and delete
struct FileRec { std::string name; std::vector<unsigned char> data; bool dirty = false, deleted = false;
                 bool inflight = false, verify = false; u32 gen = 0, inflight_gen = 0; };
static std::vector<FileRec> g_files;
static FileRec* file_find(const char* name) {
    for (auto& f : g_files) if (!f.deleted && f.name == name) return &f;
    return nullptr;
}
// a world_snapshot_restore waiting for the next frame
static std::vector<unsigned char> g_restore;
static bool g_restore_pending = false;
static int g_restore_status = 0;              // world_snapshot_restore_status: 0 none/pending, 1 done, -1 refused
static float g_bus[6] = { 1.f, 1.f, 1.f, 1.f, 1.f, 1.f };   // world_api.h ▸ BUS_*: master music sfx voice ui ambience
struct ActionMirror { char name[32]; char label[96]; char key[32]; char pad[32]; };
// the navigation layer's table as the shell gave it (names, for prompts): verb, code
struct NavMirror { int verb; char code[32]; };
static NavMirror g_nav_m[64];
static int g_nav_m_count = 0;
static float g_safe[4] = { 0, 0, 0, 0 };
static ActionMirror g_actions_m[128];
static int g_action_m_count = 0;
static bool g_capturing = false;

static void captions_tick(double dt_ms);   // accessibility.inc
static void docview_frame(double dt_ms);   // docview.inc
BLISS_EXPORT void bliss_frame(double dt_ms) {
    g_nudge_n = 0;                           // world_render_nudge lasts one frame
#ifndef __EMSCRIPTEN__
    // a link clicked in a native build (UiSystem ▸ LINKS): there is no browser here to open it in; the game still hears it
    if (const char* url = g_uisys.take_link_open()) std::printf("[bliss] a link was clicked: %s (not opened: no browser in this build)\n", url);
#endif
    ++g_frames_run;
    captions_tick(dt_ms);                    // captions fade on display time
    const u64 tick_before = g_engine.current_tick();
    region_gate_dirty();                     // the gate's memo lasts a frame at most
    if (g_restore_pending) {                 // world_snapshot_restore: replace the world BEFORE this frame's tick
        g_restore_pending = false;
        // all or nothing (snapshot_restore): refused, the world is left exactly as it was
        g_restore_status = (!g_restore.empty() && snapshot_restore(g_restore.data(), u32(g_restore.size()))) ? 1 : -1;
        g_restore.clear(); g_restore.shrink_to_fit();
    }
    deserialize_pending();                   // world_deserialize: laid over the world BEFORE this frame's tick
    // a frame that starts behind is a replay frame from its first tick (audio_replaying)
    if (g_net.active() && g_net.behind(g_engine.current_tick())) g_net_replaying = true;
    net_release_hold_if_shared();            // a hold made alone ends when someone joins (▸ Session rules)
    // A TEXT FIELD HOLDS THE KEYBOARD (ui.h ▸ focus): while one is focused no key reaches a game
    // binding (bliss_input_key), and keys held when it took focus let go, so W does not walk on
    {
        static int s_focus_was = -1;
        const int f = g_uisys.focus();
        if (f >= 0 && s_focus_was < 0) g_engine.input().release_keyboard();
        s_focus_was = f;
    }
    g_uisys.latch_frame();                           // the UI's press since the last frame (world_ui_pressed_since)
    g_engine.begin_frame(g_sim_held ? 0.0 : dt_ms);   // held (world_set_sim_paused): frames run, ticks do not
    // CATCH-UP. A peer that has more ticks ready to run than a live member ever can (a late
    // joiner replaying the host's command stream from its snapshot, or a resynced member) runs
    // them now, back to back, inside a time budget — the accumulator alone would only ever keep
    // pace. A live member never qualifies: its own blobs run at most input_delay ahead.
    // 48 a frame, under the 64-deep tick-hash ring, so every tick's hash is still readable.
    if (g_net.active() && !g_sim_held) {
        BLISS_PROF_SCOPE("net.catch_up");
        const double t0 = prof_now_ms();
        // FAR BEHIND, A BIGGER BUDGET (2026-11-30). 12 ms a frame kept a late joiner on the dense scene
        // 30-50 s in catch-up: its ticks cost 4-10 ms on a loaded machine, so 1-3 fit a frame, while
        // the host added 15-20 a second. A full tick window (the rest of the stream waits in the
        // shell's queue behind it) means far behind: a peer that is not playing yet (a joiner
        // catching up, a resynced member), so its frames may run long: 45 ms. Once the window is
        // no longer full, 12 ms as before, so the last stretch stays smooth.
        const bool far_behind = g_net.ready_ahead(g_engine.current_tick()) >= LockstepSession::WINDOW - 2;
        const double budget_ms = far_behind ? 45.0 : 12.0;
        int extra = 0;
        for (; extra < 48 && !g_scene_hold && g_net.behind(g_engine.current_tick()) &&
               prof_now_ms() - t0 < budget_ms; ++extra) {
            g_net_replaying = true;      // these ticks are the past (audio_replaying)
            g_engine.sim_tick();
        }
        if (!extra) g_net_replaying = false;   // a frame at the live pace: sounds are now again
    } else g_net_replaying = false;
    g_in_sim_ticks = false;   // everything from here on (input, on_frame, UI) is outside the sim
    // A SIM TICK RAN: compose the world it left behind and roll the sprite-pose cache NOW,
    // before anything presents. Game code moves Transform::local during tick_all, after the
    // tick's own compose, so until the end-of-frame compose below the world transforms still
    // describe the PREVIOUS tick — and a follow camera placed from them (player_frame, next)
    // stepped a tick behind the sprites it follows. Once per tick, not per frame.
    if (g_engine.current_tick() != tick_before) {
        BLISS_PROF_SCOPE("scene.compose_after_tick");
        g_entities.update_world();
        g_tick_composed = g_entities.compose_count();
        ensure_sprite_cache();
    }
    {
        BLISS_PROF_SCOPE("game.player");
        const InputSystem& in = g_engine.input();
        for (u32 i = 0; i < in.event_count(); ++i)
            game::game_actions_dispatch(in.events()[i]);
        float dt = float(dt_ms) / 1000.f;
        if (dt > 0.1f) dt = 0.1f;
        game::player_frame(prof_now_ms(), dt);
    }
    // PRESENTATION, at the display rate. Third in the frame on purpose:
    // begin_frame() has already run this frame's 0..n sim ticks and
    // game.player has already turned this frame's input into camera and
    // selection state, so what on_frame sees is this frame's world — and
    // ui.solve, below, lays out what it just wrote rather than what it wrote
    // last frame. A component that animates a UI node from here therefore
    // moves once per displayed frame; before this existed the only callback
    // was on_tick, so it moved in 100 ms steps and looked like it.
    u32 presented = 0;
    {
        BLISS_PROF_SCOPE("comps.frame");
        region_gate();                       // a dormant region's on_frame does not run
        presented = g_comps.frame_all(float(dt_ms));
    }
    {
        // the animators' clocks, after on_frame: a clip it chose this frame starts this frame
        // (render_anim.inc; presentation, never hashed — it moves no transform either)
        BLISS_PROF_SCOPE("anim.frame");
        anim_frame(double(dt_ms));
    }
    // …AND THEN COMPOSE WHAT IT JUST MOVED. Without this the paragraph
    // above is not true: `update_world()` ran exactly once per SIM TICK, at
    // step 3 of sim_tick_hook, which is before `tick_all` and long before
    // `frame_all`. A script that sets a transform — from either hook — writes
    // Transform::local, and the renderer reads Transform::world, so nothing a
    // script moved was visible until the NEXT tick composed it. Two things
    // followed, and both were live:
    //
    //   * on_frame's whole reason for existing was defeated. The habitat's bob,
    //     its bubbles and its nine risers were being recomputed sixty times a
    //     second and rendered ten times a second — the 100 ms steps the hook
    //     was added to remove, still there, just more expensively.
    //   * A SPRITE SHOWN AND POSITIONED IN THE SAME PASS RENDERED AT ITS STALE
    //     WORLD TRANSFORM FOR UP TO A FULL TICK. For an object that had never
    //     been composed since it was instantiated, that transform is its
    //     parent's origin — the middle of the screen: a sprite instantiated by
    //     a script flickered between its place and the centre of the screen
    //     for one tick each time a fresh one was revealed.
    //
    // IT IS GATED ON A CALLBACK HAVING ACTUALLY RUN, and that gate is not
    // frugality for its own sake. Composing the scene is the dominant cost of
    // a frame in a big scene — a 2000-frame benchmark run went
    // from 671 ms to 5372 ms when this was unconditional, because a 10 Hz
    // compose had become a 60 Hz one over thousands of objects. `frame_all`
    // therefore reports how many presentation callbacks it invoked, and zero
    // means nothing in this scene presents anything, so nothing can have moved
    // since the tick already composed it. Every scene with no frame hook, and
    // every menu screen whose frame hook returns at once, pays nothing at all.
    //
    // It writes no component state, touches no `local`, and cannot move the
    // sim hash: the tick hashes `local` and `active_world`, and both are
    // recomputed inside the tick, from the same inputs, before the hash runs.
    // tests/test_main.cpp ▸ test_frame_hook_determinism and the smoke run's
    // own on_frame check are the proof, and both still pass.
    if (presented) {
        BLISS_PROF_SCOPE("scene.update_world_frame");
        g_entities.update_world();
    }
    docview_frame(dt_ms);                  // docview.inc: the fit or the held document's place, a scroll cut to its height
    {
        BLISS_PROF_SCOPE("ui.solve");
        g_uisys.solve(g_ui_vw, g_ui_vh);
    }
    g_engine.end_frame();
}

// Presentation off — for a run that has nothing to present. The tick hash must
// not notice; tests/test_main.cpp ▸ test_frame_hook_determinism is the proof.
BLISS_EXPORT void bliss_set_frame_hooks(int on) {
    g_comps.set_frame_hooks(on != 0);
}
BLISS_EXPORT int bliss_frame_hook_violation() {
    return g_comps.frame_hash_violation() ? 1 : 0;
}

// ---- command exports --------------------------------------------------------
// The engine has no verbs of its own: every command is the game's, on the game channel, with
// an op the game defines (game_register_cmd_range) — applied at the tick boundary.
BLISS_DEV_EXPORT void bliss_cmd_game(int op, int entity, int a, int b, int c, int d) {
    submit_cmd({ entity, a, b, c, d, 0, 0, 1000, 4, u8(op) });
}

// ---- lockstep networking exports ---------------------------------------------
// The engine owns every lockstep rule; shell/bliss_net.js moves bytes and keeps the
// session's membership (who is connected, which slot they hold). docs/networking.md.
static u8 g_net_in[80 * KB];   // the widest packet: a CMD header + a full 64 KB blob
static std::vector<u8> g_net_pkg;   // a join / resync package, either direction

BLISS_EXPORT int bliss_net_start(int players, int local, int delay) {
    if (players < 1 || players > int(LockstepSession::MAX_NET_PLAYERS) ||
        local < 0 || local >= players || delay < 1 || delay > 6) return 0;
    LockstepConfig c;
    c.player_count = u8(players); c.local_player = u8(local);
    c.input_delay = u8(delay);
    g_pending_count = 0;
    std::memset(g_hash_ring_tick, 0, sizeof(g_hash_ring_tick));
    g_net.start(c);
    g_engine.reset_sim();
    std::printf("[bliss] lockstep session: %d players, local=%d, delay=%d ticks\n",
                players, local, delay);
    return 1;
}
// HOST A RUNNING GAME (drop-in): an open session over the world as it is, from the CURRENT
// tick — no scene reload, no clock reset. The host is slot 0 and the only member until it
// admits someone; from here on its own commands take the input delay too. 1 = hosting.
// delay <= 0: the project's (bliss_set_net_input_delay; project.json net_input_delay_ticks).
BLISS_EXPORT int bliss_net_host(int delay) {
    if (g_net.active()) return g_net.is_host() ? 1 : 0;
    if (delay <= 0) delay = g_net_delay_default;
    if (delay < 1 || delay > 6) return 0;
    LockstepConfig c;
    c.player_count = 1; c.local_player = 0; c.input_delay = u8(delay); c.open = true;
    g_net.start(c, g_engine.current_tick());
    // ORDERS IN FLIGHT (2026-11-28, e2e_coop4 in the dense scene). The session opens between frames,
    // when the first joiner arrives, and the host's player may have given orders solo since the
    // last tick: they wait in the pending list. Run from there on the next tick they would be in
    // no blob, so in no package and no stream, and the joiner's world would lack them (a test scene
    // showed the player and a carried item elsewhere on the joiner until a resync). They go into
    // the host's own blob instead, the way bliss_net_stop hands a session's back: one tick, every peer.
    if (g_pending_count) {
        u8 buf[64];
        for (u32 i = 0; i < g_pending_count; ++i) g_net.queue_local(buf, cmd_serialize(g_pending[i], buf));
        g_pending_count = 0;
    }
    std::printf("[bliss] hosting a drop-in session at tick %llu, delay=%d ticks\n",
                (unsigned long long)g_engine.current_tick(), delay);
    return 1;
}
// Leaving: what this peer said and the session has not run yet runs locally, next tick,
// rather than vanishing (up to `delay` ticks of input — a click, a step).
// THE INPUT DELAY IS A PROJECT SETTING (project.json net_input_delay_ticks, default 2,
// clamped to 1..6): ticks, so its length in time is the project's sim_hz's business. Read
// when a session opens; a joiner takes the host's from the join package.
BLISS_EXPORT void bliss_set_net_input_delay(int ticks) {
    g_net_delay_default = ticks < 1 ? 1 : ticks > 6 ? 6 : ticks;
}
BLISS_EXPORT int bliss_net_delay() { return g_net.active() ? int(g_net.config().input_delay) : g_net_delay_default; }
BLISS_EXPORT void bliss_net_stop() {
    g_scene_hold = false;
    g_net_host_paused = false;
    g_net_shell_arriving = 0;
    if (!g_net.active()) return;
    static std::vector<u8> mine;
    mine.resize(LockstepSession::BLOB_CAP * 4);
    const u32 n = g_net.take_local(mine.data(), u32(mine.size()));
    g_net.stop();
    for (u32 off = 0; off < n;) {
        PendingCmd c; u32 used = 0;
        if (!cmd_deserialize(mine.data() + off, n - off, c, &used)) break;
        off += used;
        if (c.type != CMD_NET_MEMBER && g_pending_count < 2048) g_pending[g_pending_count++] = c;
    }
}
BLISS_EXPORT int bliss_net_active() { return g_net.active() ? 1 : 0; }
BLISS_EXPORT u8* bliss_net_in_buffer() { return g_net_in; }
// 1 taken, 0 dropped, -1 DEFERRED: too far ahead to hold yet — the transport keeps it and
// offers it again next frame, in order, before anything that arrived after it.
BLISS_EXPORT int bliss_net_packet_in(int len) {
    if (len > 0 && u32(len) <= sizeof(g_net_in)) return g_net.on_packet(g_net_in, u32(len));
    return 0;
}
BLISS_EXPORT int bliss_net_out_count() { return int(g_net.out_count()); }
BLISS_EXPORT const u8* bliss_net_out_ptr(int i) {
    u32 len = 0;
    return g_net.out_data(u32(i), &len);
}
BLISS_EXPORT int bliss_net_out_len(int i) {
    u32 len = 0;
    g_net.out_data(u32(i), &len);
    return int(len);
}
BLISS_EXPORT void bliss_net_out_clear() { g_net.out_clear(); }
BLISS_EXPORT int bliss_net_desync_tick() { return int(g_net.desync_tick()); }
BLISS_EXPORT unsigned bliss_net_waiting_tick() { return unsigned(g_net.waiting_tick()); }

// ---- drop-in membership (host side) ----------------------------------------------
// Admit `slot` (1..3): a membership command into the host's own blob, so it executes at
// the returned tick on every peer, the joiner included. 0 = refused (not the host, slot
// taken, bad slot).
BLISS_EXPORT unsigned bliss_net_admit(int slot) {
    if (!g_net.is_host() || slot < 1 || slot >= int(LockstepSession::MAX_NET_PLAYERS) ||
        g_net.in_roster(u32(slot))) return 0;
    PendingCmd c{}; c.type = CMD_NET_MEMBER; c.op = LockstepSession::MEMBER_JOIN; c.entity = slot;
    u8 buf[8]; const u32 n = cmd_serialize(c, buf);
    if (!g_net.queue_local(buf, n)) return 0;
    g_net.note_membership_queued();
    return unsigned(g_engine.current_tick() + 1 + g_net.config().input_delay);
}
// `slot` is gone (its connection closed, or it said goodbye). The host speaks for it until
// the leave executes — empty blobs for every tick it has not sent, broadcast as its own —
// so nobody stalls waiting for a peer that is never coming back. Returns the leave's tick.
// WHY it went rides in the command (the entity's high byte: the slot is the low one), so every
// peer's peer hook reads the same reason at the same tick (world_net_leave_reason): 0 it said
// goodbye, 1 its connection was lost (closed, failed, timed out).
BLISS_EXPORT unsigned bliss_net_drop_reason(int slot, int reason) {
    if (!g_net.is_host() || slot < 1 || slot >= int(LockstepSession::MAX_NET_PLAYERS)) return 0;
    PendingCmd c{}; c.type = CMD_NET_MEMBER; c.op = LockstepSession::MEMBER_LEAVE;
    c.entity = slot | ((reason & 0x7f) << 8);
    u8 buf[8]; const u32 n = cmd_serialize(c, buf);
    if (!g_net.queue_local(buf, n)) return 0;
    g_net.note_membership_queued();
    const u64 leave_at = g_engine.current_tick() + 1 + g_net.config().input_delay;
    g_net.host_cover(u32(slot), g_engine.current_tick() + 1, leave_at);
    return unsigned(leave_at);
}
BLISS_EXPORT unsigned bliss_net_drop(int slot) { return bliss_net_drop_reason(slot, 0); }
BLISS_EXPORT int bliss_net_local_slot() { return g_net.active() ? int(g_net.config().local_player) : 0; }
BLISS_EXPORT int bliss_net_is_host() { return g_net.is_host() ? 1 : 0; }
BLISS_EXPORT int bliss_net_member(int slot) { return g_net.active() && g_net.in_roster(u32(slot)) ? 1 : 0; }
BLISS_EXPORT int bliss_net_local_member() { return g_net.local_member() ? 1 : 0; }
BLISS_EXPORT int bliss_net_member_count() { return g_net.active() ? int(g_net.member_count()) : 0; }
BLISS_EXPORT int bliss_net_generation(int slot) { return int(g_net.generation(u32(slot))); }
BLISS_EXPORT int bliss_net_pending() { return int(g_net.pending_membership()); }
BLISS_EXPORT int bliss_net_behind() { return g_net.behind(g_engine.current_tick()) ? 1 : 0; }
BLISS_EXPORT int bliss_net_ready_ahead() { return int(g_net.ready_ahead(g_engine.current_tick())); }
BLISS_EXPORT unsigned bliss_net_desync_mask() { return g_net.desync_mask(); }
BLISS_EXPORT void bliss_net_desync_clear(int slot) { g_net.clear_desync(u32(slot)); }
BLISS_EXPORT int bliss_net_drops() { return int(g_net.drops()); }

// ---- join / resync packages --------------------------------------------------------
// [magic 'BLJP' u32][version u16][slot u8][flags u8: 1 = resync]
// [net state len u32][LockstepSession::write_state]
// [world snapshot len u32][packed len u32][bliss_snapshot_write, packed (engine/core/lz.h)]
// The snapshot is the exact one (every byte of every component, whatever the build
// registered), so state a later engine version adds — physics bodies, say — rides along
// with no change here. The same build only, as every snapshot.
// PACKED (version 2, 2026-11-26): a level of 20,000 shelved items is a 19.2 MB snapshot,
// 70% zeros and records repeating every few hundred bytes; a joiner waited for all of it.
// Packed it is ~1/10 of that. The packing is transport only: the joiner unpacks exactly the
// host's bytes before anything checks or restores them.
static constexpr u32 NETPKG_MAGIC = 0x504A4C42u;   // 'BLJP'
static constexpr u16 NETPKG_VERSION = 2;
static u32 g_net_pkg_raw = 0;                      // the last package's snapshot, unpacked (bytes)
static u64 g_net_pkg_base = 0;
static int g_net_pkg_delta = 0;                    // the last package written or loaded was a delta
static u32 g_net_pkg_ops = 0;                      // ...and its op stream, before packing (bytes)
static int g_scene_req_count_fwd();
static void scene_requests_drop();

// THE BASELINE (2026-11-28; docs/networking.md ▸ The package ▸ Delta). Every peer takes the
// snapshot of a scene AS BUILT, once, when it loads one (not an additive one), before any tick:
// a joiner boots the same published scene as the host, so the two baselines are the same bytes,
// and a join package can be the host's world as a delta against it (engine/core/delta.h) —
// what play changed, not the whole scene. Its id (a hash) goes in the joiner's hello; a host
// whose baseline has the same id sends a delta, any other a full package.
static std::vector<u8> g_net_baseline;
static u64 g_net_baseline_hash = 0;
// ITS HASH, WHEN FIRST ASKED (the boot runs, 2026-12-11: net_baseline was ~180 ms of the start scene's load, the
// hash ~35 of it): the bytes are taken at the load, as they must be (before any tick); their id only when a hello, a
// package or a check wants it. Not state.
static bool g_net_baseline_hashed = false;
static u64 net_baseline_hash() {
    if (!g_net_baseline_hashed) {
        g_net_baseline_hash = g_net_baseline.empty() ? 0 : delta_hash(g_net_baseline.data(), g_net_baseline.size());
        g_net_baseline_hashed = true;
    }
    return g_net_baseline_hash;
}
// THE FIRST BUILD OF A SCENE IS ITS BASELINE (2026-11-30). A quick load rebuilds the start scene and
// lays the save over it; the rebuild, on a page that has played a while (strings interned, the
// game's own state), is not byte for byte the build a fresh joiner makes, so its baseline id no
// longer matched and every rejoin after a load got the whole 4.8 MB package. The first build of a
// named scene is kept for the page's life; another scene takes its own. (A delta is used only when
// the ids match, and the rebuilt snapshot is checked against its hash, so a stale one costs a
// whole package, never a wrong world.)
static char g_net_baseline_scene[64] = "";
static bool net_baseline_keep(const char* id) {
    if (!id || !*id || g_net_baseline.empty() || std::strcmp(g_net_baseline_scene, id) != 0) {
        std::snprintf(g_net_baseline_scene, sizeof(g_net_baseline_scene), "%s", id ? id : "");
        return false;
    }
    return true;
}
static void net_baseline_capture() {
    const int n = bliss_snapshot_write();
    g_net_baseline_hashed = false;
    if (n <= 0) { g_net_baseline.clear(); return; }
    g_net_baseline.assign(g_bsav, g_bsav + n);
}
// "" when this peer has none (a world built by ops, not loaded from a scene file)
BLISS_EXPORT const char* bliss_net_baseline_id() {
    static char hex[17];
    if (g_net_baseline.empty()) return "";
    std::snprintf(hex, sizeof(hex), "%016llx", (unsigned long long)net_baseline_hash());
    return hex;
}
BLISS_EXPORT int bliss_net_baseline_bytes() { return int(g_net_baseline.size()); }
BLISS_EXPORT void bliss_net_baseline_take() { net_baseline_capture(); }   // tools and tests; a load takes its own
BLISS_EXPORT void bliss_net_baseline_drop() { g_net_baseline.clear(); g_net_baseline.shrink_to_fit(); g_net_baseline_hashed = false; }

// The package for `slot`: delta 1 = as a delta against this peer's baseline (the shell sends it
// only to a joiner whose baseline id is this one), 0 = the whole snapshot. A delta that would not
// be smaller than the whole is written whole.
//   whole:  [magic][version][slot][flags][state len][state][snapshot len][packed len][lz(snapshot)]
//   delta:  flags | 2, then [snapshot len][packed len][ops len][baseline hash u64][snapshot hash u64][lz(ops)]
BLISS_EXPORT int bliss_net_package_write_delta(int slot, int resync, int delta) {
    if (!g_net.is_host() || slot < 1 || slot >= int(LockstepSession::MAX_NET_PLAYERS)) return 0;
    // Not between a scene request and its performance: the snapshot would hold a world that
    // has not had the change yet, and nothing would ever give it to the joiner. The shell
    // tries again next frame (bliss_net_scene_hold says why).
    if (g_scene_hold || g_scene_req_count_fwd() > 0) return 0;
    const int slen = bliss_snapshot_write();
    if (slen <= 0) return 0;
    const u64 base = g_engine.current_tick();
    const usize net_cap = LockstepSession::storage_bytes() + 4096;
    static std::vector<u8> ops;
    ops.clear();
    const bool as_delta = delta && !g_net_baseline.empty();
    if (as_delta) delta_encode(g_net_baseline.data(), g_net_baseline.size(), g_bsav, usize(slen), ops);
    const bool use_delta = as_delta && ops.size() < usize(slen);
    const usize payload = use_delta ? ops.size() : usize(slen);
    const usize zcap = lz_bound(payload);
    g_net_pkg.resize(36 + net_cap + zcap);
    u8* p = g_net_pkg.data();
    auto w32 = [](u8* q, u32 v) { q[0] = u8(v); q[1] = u8(v >> 8); q[2] = u8(v >> 16); q[3] = u8(v >> 24); };
    auto w64 = [&](u8* q, u64 v) { w32(q, u32(v)); w32(q + 4, u32(v >> 32)); };
    w32(p, NETPKG_MAGIC); p[4] = u8(NETPKG_VERSION); p[5] = u8(NETPKG_VERSION >> 8);
    p[6] = u8(slot); p[7] = u8((resync ? 1 : 0) | (use_delta ? 2 : 0));
    const u32 nlen = g_net.write_state(p + 12, u32(net_cap), base);
    if (!nlen) return 0;
    w32(p + 8, nlen);
    u8* h = p + 12 + nlen;
    const usize head = use_delta ? 28 : 8;
    const usize zlen = lz_compress(use_delta ? ops.data() : g_bsav, payload, h + head, zcap);
    if (!zlen) return 0;
    w32(h, u32(slen));
    w32(h + 4, u32(zlen));
    if (use_delta) {
        w32(h + 8, u32(ops.size()));
        w64(h + 12, net_baseline_hash());
        w64(h + 20, delta_hash(g_bsav, usize(slen)));
    }
    const usize total = 12 + usize(nlen) + head + zlen;
    g_net_pkg.resize(total);
    g_net_pkg_base = base;
    g_net_pkg_raw = u32(slen);
    g_net_pkg_delta = use_delta ? 1 : 0;
    g_net_pkg_ops = use_delta ? u32(ops.size()) : 0;
    return int(total);
}
BLISS_EXPORT int bliss_net_package_write(int slot, int resync) { return bliss_net_package_write_delta(slot, resync, 0); }
BLISS_EXPORT int bliss_net_package_delta() { return g_net_pkg_delta; }
BLISS_EXPORT unsigned bliss_net_package_ops_bytes() { return g_net_pkg_ops; }
BLISS_EXPORT u8* bliss_net_package_ptr() { return g_net_pkg.empty() ? nullptr : g_net_pkg.data(); }
// the last package written or loaded: its snapshot's size before packing (bytes)
BLISS_EXPORT unsigned bliss_net_package_raw_bytes() { return g_net_pkg_raw; }
// the tick the last package written or loaded was taken at
BLISS_EXPORT unsigned bliss_net_package_base() { return unsigned(g_net_pkg_base); }
BLISS_EXPORT u8* bliss_net_package_reserve(int len) {
    if (len <= 0 || usize(len) > usize(g_bsav_cap) + LockstepSession::storage_bytes() + 64 * KB) return nullptr;
    g_net_pkg.assign(usize(len), 0);
    return g_net_pkg.data();
}
static bool net_package_load(const u8* p, u32 len) {
    auto r32 = [](const u8* q) { return u32(q[0]) | (u32(q[1]) << 8) | (u32(q[2]) << 16) | (u32(q[3]) << 24); };
    if (len < 16 || r32(p) != NETPKG_MAGIC || u16(p[4] | (p[5] << 8)) != NETPKG_VERSION) { load_fail("not a join package"); return false; }
    const u8 slot = p[6];
    const bool resync = (p[7] & 1) != 0;
    const bool delta = (p[7] & 2) != 0;
    const u32 nlen = r32(p + 8);
    const u64 head = delta ? 28 : 8;
    if (12 + u64(nlen) + head > len) { load_fail("join package truncated"); return false; }
    const u8* h = p + 12 + nlen;
    const u32 slen = r32(h), zlen = r32(h + 4);
    if (12 + u64(nlen) + head + zlen != len) { load_fail("join package truncated"); return false; }
    if (slen > g_bsav_cap) { load_fail("join package: the host's world is larger than this build's snapshot buffer (save_kb)"); return false; }
    static std::vector<u8> unpacked;
    unpacked.resize(slen);
    if (delta) {
        // the host's world as a delta against the scene as built: this peer's baseline must be the
        // host's (its id came in the hello), and what it rebuilds must hash to what the host had
        auto r64 = [&](const u8* q) { return u64(r32(q)) | (u64(r32(q + 4)) << 32); };
        const u32 olen = r32(h + 8);
        const u64 bh = r64(h + 12), th = r64(h + 20);
        if (g_net_baseline.empty() || bh != net_baseline_hash()) { load_fail("join package: a delta against a scene this peer did not build as the host did"); return false; }
        if (olen > 2 * u64(g_bsav_cap) + 4096) { load_fail("join package: the world snapshot is damaged"); return false; }
        static std::vector<u8> ops;
        ops.resize(olen);
        if (!lz_decompress(h + head, zlen, ops.data(), olen) ||
            !delta_decode(g_net_baseline.data(), g_net_baseline.size(), ops.data(), olen, unpacked.data(), slen) ||
            delta_hash(unpacked.data(), slen) != th) {
            load_fail("join package: the world snapshot is damaged"); return false;
        }
        g_net_pkg_ops = olen;
        ops.clear(); ops.shrink_to_fit();
    } else {
        if (!lz_decompress(h + head, zlen, unpacked.data(), slen)) { load_fail("join package: the world snapshot is damaged"); return false; }
        g_net_pkg_ops = 0;
    }
    g_net_pkg_delta = delta ? 1 : 0;
    g_net_pkg_raw = slen;
    const u8* snap = unpacked.data();
    if (!snapshot_check(snap, slen)) return false;      // another build's world: refused, nothing touched
    // the world first (restoring stops the session), then the session over it
    if (!snapshot_restore(snap, slen)) return false;
    u64 base = 0;
    if (!g_net.read_state(p + 12, nlen, slot, resync, &base)) { load_fail("join package: session state unreadable"); return false; }
    if (base != g_engine.current_tick()) { g_net.stop(); load_fail("join package: snapshot and session disagree about the tick"); return false; }
    for (u32 i = 0; i < 64; ++i) if (g_hash_ring_tick[i] > base) g_hash_ring_tick[i] = 0;
    // a scene request from the world just replaced belongs to that world (the host never
    // writes a package between a request and its performance, so the new one has none)
    scene_requests_drop();
    g_scene_hold = false;
    g_net_replaying = true;            // what runs next is the host's past, until caught up
    g_net_pkg_base = base;
    g_world_foreign = true;
    std::printf("[bliss] %s: slot %u at tick %llu (%u KB)\n", resync ? "resynced" : "joined a session",
                unsigned(slot), (unsigned long long)base, unsigned(len / KB));
    unpacked.clear(); unpacked.shrink_to_fit();
    return true;
}
// Become the peer the package describes: restore the host's world, then the session over it.
// A first join arrives as a SPECTATOR (it runs the relayed stream, gating nobody, until the
// host admits it); a resync keeps this peer's own blobs. 1 = done; 0 = refused, and the reason
// is bliss_snapshot_error() (another build's world is refused before anything is touched).
BLISS_EXPORT int bliss_net_package_load(int len) {
    if (len <= 0 || usize(len) > g_net_pkg.size()) { load_fail("no join package"); return 0; }
    const int ok = net_package_load(g_net_pkg.data(), u32(len)) ? 1 : 0;
    g_net_pkg.clear(); g_net_pkg.shrink_to_fit();
    return ok;
}
BLISS_EXPORT int bliss_net_foreign_world() { return g_world_foreign ? 1 : 0; }
BLISS_EXPORT int bliss_net_scene_hold() { return (g_scene_hold || g_scene_req_count_fwd() > 0) ? 1 : 0; }

// ---- what a game asks its shell to do (world_net_request_*) --------------------------
// 0 none, 1 host, 2 join, 3 leave; the room is the game's string. The shell performs it
// after the frame, like a scene request, and clears it.
static int g_net_req = 0;
static char g_net_req_room[33] = "";
BLISS_EXPORT int bliss_net_request() { return g_net_req; }
BLISS_EXPORT const char* bliss_net_request_room() { return g_net_req_room; }
BLISS_EXPORT void bliss_net_request_clear() { g_net_req = 0; g_net_req_room[0] = 0; }

// ---- the shell's account of the session, for a game's co-op screen -------------------
// shell/bliss_net.js writes it (status, error, the room code, an English line); the game reads
// it with world_net_status / world_net_error / world_net_room_code / world_net_error_text
// (game/world_api.h ▸ CO-OP BY ROOM CODE). The network's state, not the simulation's.
static int g_net_shell_status = 0, g_net_shell_error = 0;
static char g_net_shell_code[16] = "";
static char g_net_shell_text[160] = "";
BLISS_EXPORT void bliss_net_shell_state(int status, int error) { g_net_shell_status = status; g_net_shell_error = error; }
BLISS_EXPORT char* bliss_net_shell_code_buffer() { return g_net_shell_code; }   // 16 bytes, NUL-terminated
BLISS_EXPORT char* bliss_net_shell_text_buffer() { return g_net_shell_text; }   // 160 bytes, NUL-terminated
BLISS_EXPORT int bliss_net_shell_status() { return g_net_shell_status; }
BLISS_EXPORT int bliss_net_shell_error() { return g_net_shell_error; }

// THE BUILD'S FINGERPRINT: what a join package must match, said before any WebRTC (the signaling
// server compares the host's with a joiner's: server/signal_server.py ▸ /room). The snapshot and
// package formats and every component type's name, size and hashed flag, in registration order —
// exactly what snapshot_check refuses on — as 16 hex digits. A shell may append its own build id
// (export_static.js: a hash of the wasm) so two builds with the same schema are told apart too.
BLISS_EXPORT const char* bliss_build_fingerprint() {
    static char out[17];
    u64 h = 1469598103934665603ULL;
    auto mix = [&h](u64 v) { h = (h ^ v) * 1099511628211ULL; };
    mix(SNAP_VERSION); mix(NETPKG_VERSION); mix(g_comps.type_count());
    for (u32 t = 0; t < g_comps.type_count(); ++t) {
        const ComponentTypeDef& d = g_comps.type(t);
        for (const char* c = d.name; c && *c; ++c) mix(u8(*c));
        mix(d.state_size); mix(d.sim_hashed ? 1 : 0);
    }
    std::snprintf(out, sizeof(out), "%016llx", (unsigned long long)h);
    return out;
}
BLISS_EXPORT unsigned bliss_tick_hash_lo(unsigned tick) {
    return g_hash_ring_tick[tick % 64] == tick ? unsigned(g_hash_ring_val[tick % 64]) : 0;
}
BLISS_EXPORT unsigned bliss_tick_hash_hi(unsigned tick) {
    return g_hash_ring_tick[tick % 64] == tick
        ? unsigned(g_hash_ring_val[tick % 64] >> 32) : 0;
}
BLISS_EXPORT unsigned bliss_current_tick() { return unsigned(g_engine.current_tick()); }
// The display-frame counter. A capture keys its JS-side and GPU-side timings
// on this, so both halves of a frame land on the same record — cheap enough
// to ask for every frame, unlike bliss_stats_json.
BLISS_EXPORT unsigned bliss_frame_number() {
    return unsigned(g_engine.frame_number());
}


// ---- input exports ----------------------------------------------------------
BLISS_EXPORT void bliss_input_clear_bindings() { g_engine.input().clear_bindings(); }
BLISS_EXPORT void bliss_input_bind(unsigned code_hash, int action) {
    g_engine.input().bind(code_hash, u16(action));
}
BLISS_EXPORT void bliss_input_key(unsigned code_hash, int down) {
    // a focused UI text field has the keyboard: a press is a character, never a binding (a
    // release still goes through, so nothing held before is left down)
    if (down && g_uisys.focus() >= 0) return;
    g_engine.input().feed_key(code_hash, down != 0);
}
BLISS_EXPORT void bliss_input_button(int button, int down, float x, float y) {
    g_engine.input().feed_button(button, down != 0, x, y);
}
BLISS_EXPORT void bliss_input_move(float x, float y) {
    g_engine.input().feed_move(x, y);
}
BLISS_EXPORT void bliss_input_wheel(float dy) {
    g_engine.input().feed_wheel(dy);
}
BLISS_EXPORT void bliss_input_release_all() { g_engine.input().release_all(); }
// MOUSE-LOOK (input.h ▸ AXES, POINTER LOCK). The shell feeds movementX/Y on every pointer move,
// asks bliss_pointer_lock_wanted() each frame whether to request a lock, and reports what the
// browser did (pointerlockchange; a pointerlockerror is a 0).
BLISS_EXPORT void bliss_input_mouse_delta(float dx, float dy) { g_engine.input().feed_mouse_delta(dx, dy); }
BLISS_EXPORT int bliss_pointer_lock_wanted() { return g_engine.input().pointer_lock_wanted() ? 1 : 0; }
BLISS_EXPORT void bliss_pointer_lock_feed(int locked) { g_engine.input().feed_pointer_lock(locked != 0); }
BLISS_EXPORT int bliss_pointer_locked() { return g_engine.input().pointer_locked() ? 1 : 0; }
// the player's axis settings, laid over the project's scale by the shell (kept in the browser)
BLISS_EXPORT void bliss_input_axis_player(int action, float sensitivity, int invert) {
    if (action >= 0) g_engine.input().axis_set_player(u16(action), sensitivity, invert != 0);
}
BLISS_EXPORT float bliss_input_axis_sensitivity(int action) {
    return action >= 0 ? g_engine.input().axis_tuning(u16(action)).sensitivity : 1.f;
}
BLISS_EXPORT int bliss_input_axis_inverted(int action) {
    return (action >= 0 && g_engine.input().axis_tuning(u16(action)).invert) ? 1 : 0;
}
// THE PLAYER'S PAD TUNING (input.h), for the shell to keep and restore: field 0 deadzone, 1 outer,
// 2 curve, 3 sensitivity, 4 invert x, 5 invert y (a stick, `which` 0 left / 1 right); the
// triggers' 0 deadzone, 1 press. A set from here is the shell restoring, not the game changing.
BLISS_EXPORT float bliss_input_stick_tuning_get(int which, int f) {
    const InputSystem::StickTuning& s = g_engine.input().pad_tuning().stick[which == 1 ? 1 : 0];
    switch (f) { case 0: return s.deadzone; case 1: return s.outer; case 2: return s.curve; case 3: return s.sensitivity;
                 case 4: return s.invert_x ? 1.f : 0.f; case 5: return s.invert_y ? 1.f : 0.f; default: return 0.f; }
}
BLISS_EXPORT void bliss_input_stick_tuning_set(int which, float dz, float outer, float curve, float sens, int ix, int iy) {
    if (which != 0 && which != 1) return;
    InputSystem::PadTuning t = g_engine.input().pad_tuning();
    t.stick[which] = InputSystem::StickTuning{ dz, outer, curve, sens, ix != 0, iy != 0 };
    g_engine.input().pad_set_tuning(t);
}
BLISS_EXPORT float bliss_input_trigger_tuning_get(int f) {
    return f == 0 ? g_engine.input().pad_tuning().trigger_deadzone : g_engine.input().pad_tuning().trigger_press;
}
BLISS_EXPORT void bliss_input_trigger_tuning_set(float dz, float press) {
    InputSystem::PadTuning t = g_engine.input().pad_tuning();
    t.trigger_deadzone = dz; t.trigger_press = press;
    g_engine.input().pad_set_tuning(t);
}
BLISS_EXPORT void bliss_input_pad_tuning_reset() { g_engine.input().pad_reset_tuning(); }
BLISS_EXPORT float bliss_input_trigger(int which) { return g_engine.input().trigger(which); }
// for tools and tests: an action (by id) held and its value; a nav verb pressed this frame
BLISS_EXPORT int bliss_input_held(int action) { return action >= 0 && g_engine.input().held(u16(action)) ? 1 : 0; }
BLISS_EXPORT float bliss_input_value(int action) { return action >= 0 ? g_engine.input().value(u16(action)) : 0.f; }
BLISS_EXPORT int bliss_nav_pressed(int verb) { return verb >= 0 && verb < NAVV_COUNT && g_engine.input().nav_pressed(u8(verb)) ? 1 : 0; }
// an action's axis amount over the last frame, for tools and tests
BLISS_EXPORT float bliss_input_axis(int action) { return action >= 0 ? g_engine.input().axis(u16(action)) : 0.f; }
// GAMEPADS (polled by the shell each frame, before bliss_frame) and TOUCH (input.h)
BLISS_EXPORT void bliss_input_pad_button(int pad, int index, float v) { g_engine.input().feed_pad_button(pad, index, v); }
BLISS_EXPORT void bliss_input_pad_axes(int pad, float lx, float ly, float rx, float ry) { g_engine.input().feed_pad_axes(pad, lx, ly, rx, ry); }
BLISS_EXPORT void bliss_input_pad_connected(int pad, int on, int family) { g_engine.input().feed_pad_connected(pad, on != 0, family); }
// a contact: the zone that took it (>= 0) or -1 (free: the shell offers it to the UI next)
BLISS_EXPORT int bliss_input_touch(unsigned id, int phase, float x, float y) { return g_engine.input().feed_touch(id, u8(phase), x, y); }
// ...and one the UI declined, to the zones under it (-1: none took it, it stays free)
BLISS_EXPORT int bliss_input_touch_under(unsigned id, float x, float y) { return g_engine.input().feed_touch_under(id, x, y); }
BLISS_EXPORT void bliss_input_touch_pointer(int phase, float x, float y) { g_engine.input().feed_touch_pointer(u8(phase), x, y); }
BLISS_EXPORT void bliss_input_touch_cursor(float x, float y) { g_engine.input().feed_touch_cursor(x, y); }   // one the UI holds
BLISS_EXPORT int bliss_input_device() { return int(g_engine.input().device()); }
BLISS_EXPORT void bliss_set_safe_area(float l, float t, float r, float b) { g_safe[0] = l; g_safe[1] = t; g_safe[2] = r; g_safe[3] = b; }
// THE NAVIGATION LAYER's table, by code NAME (the shell hands over the project's "nav" table,
// or nothing: the engine's defaults stand). Names are mirrored for prompts.
BLISS_EXPORT void bliss_nav_clear() { g_engine.input().nav_clear_bindings(); g_nav_m_count = 0; }
BLISS_EXPORT void bliss_nav_bind(const char* code, int verb) {
    if (!code || verb < 0 || verb >= NAVV_COUNT) return;
    g_engine.input().nav_bind(input_hash(code), u8(verb));
    if (g_nav_m_count < 64) { NavMirror& m = g_nav_m[g_nav_m_count++]; m.verb = verb; std::strncpy(m.code, code, sizeof(m.code) - 1); m.code[sizeof(m.code) - 1] = 0; }
}
BLISS_EXPORT void bliss_nav_defaults() {
    static const struct { const char* code; int verb; } D[] = {
        { "PadUp", 0 }, { "PadDown", 1 }, { "PadLeft", 2 }, { "PadRight", 3 },
        { "PadLStickUp", 0 }, { "PadLStickDown", 1 }, { "PadLStickLeft", 2 }, { "PadLStickRight", 3 },
        { "ArrowUp", 0 }, { "ArrowDown", 1 }, { "ArrowLeft", 2 }, { "ArrowRight", 3 },
        { "PadA", 4 }, { "Enter", 4 }, { "NumpadEnter", 4 }, { "PadB", 5 }, { "Backspace", 5 },
        { "PadLB", 6 }, { "PadRB", 7 }, { "PageUp", 6 }, { "PageDown", 7 }, { "PadX", 8 }, { "PadY", 9 }, { "PadView", 10 } };
    bliss_nav_clear();
    for (const auto& d : D) bliss_nav_bind(d.code, d.verb);
}

// ---- game/player exports ----------------------------------------------------
BLISS_EXPORT const char* bliss_actions_json() { return game::game_actions_json(); }
// A PROJECT'S OWN ACTION TABLE (project.json "actions"; game/game_actions.h).
// The shells hand it over row by row — no JSON parser in the engine: begin,
// one add per row (keys comma-separated DOM codes, handler a registered C++
// handler's name or ""), commit. Reset returns to the built-in table.
BLISS_EXPORT void bliss_actions_begin(const char* project) { game::game_actions_project_begin(project); }
BLISS_EXPORT int bliss_actions_add(const char* name, const char* desc, const char* keys, const char* handler) {
    return game::game_actions_project_add(name, desc, keys, handler) ? 1 : 0;
}
// an AXIS row's scale (project.json "axis": {"per_count", "per_second"}), after its add()
BLISS_EXPORT int bliss_actions_axis(const char* name, float per_count, float per_second) {
    return game::game_actions_project_axis(name, per_count, per_second) ? 1 : 0;
}
BLISS_EXPORT void bliss_actions_commit() { game::game_actions_project_commit(); }
BLISS_EXPORT void bliss_actions_reset() { game::game_actions_project_reset(); }
// The object the game says is its player (player_register_entity_fn), or -1.
BLISS_EXPORT int bliss_player_entity() { return game::player_entity(); }
BLISS_EXPORT void bliss_set_viewport(float w, float h, float dpr) {
    game::player_set_viewport(w, h, dpr);
    if (w > 1) g_ui_vw = w;
    if (h > 1) g_ui_vh = h;
}
BLISS_EXPORT const float* bliss_camera_vp() { return game::player_vp(); }
BLISS_EXPORT const float* bliss_camera_eye() { return game::player_eye(); }
// right(3) up(3) forward(3): the advanced lighting model builds its view matrix (clusters,
// cascades) from these rather than taking the VP apart.
BLISS_EXPORT const float* bliss_camera_basis() { return game::player_camera_basis(); }
BLISS_EXPORT float bliss_camera_fov_y() { return game::player_camera_fov_y(); }
BLISS_EXPORT const float* bliss_ui_state() { return game::player_ui_state(); }
BLISS_EXPORT void bliss_camera_orbit(float dx, float dy) { game::player_camera_orbit(dx, dy); }
BLISS_EXPORT void bliss_camera_pan(float dx, float dy) { game::player_camera_pan(dx, dy); }
BLISS_EXPORT void bliss_camera_zoom(float d) { game::player_camera_zoom(d); }
BLISS_EXPORT void bliss_camera_focus() { game::player_camera_focus(); }
BLISS_EXPORT void bliss_camera_reset() { game::player_camera_reset(); }
// Aim the view: orbit centre, yaw / pitch (radians) and distance. For a render or a test
// that needs to look at one place (POST /api/render "camera").
BLISS_EXPORT void bliss_camera_look_at(float cx, float cy, float cz, float yaw, float pitch, float dist) {
    game::player_camera_look_at(cx, cy, cz, yaw, pitch, dist);
}
BLISS_EXPORT void bliss_set_play_mode(int on) { game::player_set_play_mode(on); }
// Editor: "someone is authoring, not playing". Game code that would CHANGE the
// world from a user gesture checks this first, so a viewport click in the
// editor selects an object instead of acting in the game. The game shell
// never sets it, so play is unaffected.
//
// This is narrower than it should be. Game components still tick while
// authoring; only world-changing gestures are gated. The full rule — engine
// components run in the editor, GAME components do not — wants tick_all to
// skip on_tick for game-registered types, which is cheap to tell apart because
// register_engine_components() runs before game_components_register().
BLISS_EXPORT void bliss_set_authoring(int on) {
    game::player_set_authoring(on);
    // The whole point: GAME code stops. Engine components keep ticking, so the
    // viewport, transforms and the renderer's own bookkeeping stay live, but
    // nothing in the game decides anything until Play.
    g_comps.set_game_ticks(on == 0);
}
BLISS_EXPORT int bliss_authoring() { return game::player_authoring(); }
BLISS_EXPORT int bliss_frame_owned() { return game::player_frame_owned(); }
BLISS_EXPORT int bliss_boot_cover() { return game::player_boot_cover(); }   // (game/player.h: the first screen covers the world)
// which object this client looks through (game/world_api.h ▸ cameras); for tools and tests
BLISS_EXPORT void bliss_camera_follow(int e) { game::player_camera_follow(e); }
BLISS_EXPORT int bliss_camera_followed() { return game::player_camera_followed(); }
BLISS_EXPORT int bliss_local_player() { return game::world_local_player(); }
BLISS_EXPORT int bliss_play_mode() { return game::player_play_mode(); }
BLISS_EXPORT void bliss_set_mouse_captured(int on) { game::player_set_mouse_captured(on); }
// THE CLIP PLANES from project.json "camera" (the shells), and read back: 0 near, 1 far
BLISS_EXPORT int bliss_set_camera_clip(float near_plane, float far_plane) { return game::player_set_clip(near_plane, far_plane) ? 1 : 0; }
BLISS_EXPORT float bliss_camera_clip(int which) { return which == 1 ? game::player_camera_far() : game::player_camera_near(); }
BLISS_EXPORT const float* bliss_cursor_plane(float px, float py, float plane_y) {
    return game::player_cursor_plane(px, py, plane_y);
}
BLISS_EXPORT int bliss_selection_count() { return game::player_selection_count(); }
BLISS_EXPORT const int* bliss_selection_list() { return game::player_selection_list(); }
BLISS_EXPORT unsigned bliss_selection_version() { return game::player_selection_version(); }
BLISS_DEV_EXPORT void bliss_select_single(int e) { game::player_select_single(e); }
BLISS_EXPORT void bliss_select_toggle(int e) { game::player_select_toggle(e); }
BLISS_EXPORT void bliss_select_clear() { game::player_select_clear(); }

BLISS_EXPORT void bliss_set_speed_milli(int speed_milli) {
    if (speed_milli < 0) speed_milli = 0;
    if (speed_milli > 10000) speed_milli = 10000;
    g_speed_milli = u32(speed_milli);
}
BLISS_EXPORT int bliss_get_speed_milli() { return int(g_speed_milli); }
BLISS_EXPORT unsigned bliss_state_hash_lo() { return unsigned(g_state_hash); }
BLISS_EXPORT unsigned bliss_state_hash_hi() { return unsigned(g_state_hash >> 32); }

// ---- render exports ---------------------------------------------------------
// THE INSTANCE RECORD, per drawn mesh instance (bliss_render_instances, stride
// bliss_render_instance_floats()):
//   0-2 pos   3-6 quat   7 scale (vis_scale)   8-10 tint   11 packed (shadow bit, variant, palette)
//   12-14 per-axis scale (MeshRenderer.scale_x/y/z, 1 = none; on top of 7)
//   15 the material regions' variants (MeshRenderer.variant2/3), each + 1 (0 none), base 4096
// 16 floats from 2026-11-27 (it was 12): every reader takes the stride from here or the export.
static constexpr u32 INSTANCE_FLOATS = 16;
static float* g_instances = nullptr;          // RENDER_CAP * INSTANCE_FLOATS
// Sprite instances: world-anchored 2D sprites the shell composites. The engine
// emits whatever carries a VISIBLE SpriteRenderer and takes no view on what any
// of it means — no game concepts, no LOD policy, no colour schemes.
// x y z size tint_r tint_g tint_b name_idx entity angle
// `angle` (2026-09-05) is the sprite's on-screen rotation in radians for a
// WORLD-measured sprite: the object's local +X axis projected to the screen.
// A screen-measured glyph (world_size 0) is a marker and never turns,
// so its angle is 0. APPENDED, and every reader takes the stride from
// bliss_render_sprite_stride(), so nothing that read nine floats moved.
// Then (2026-10-01, tiled and round sprites), appended the same way:
//   10 tile    CSS px per texture repeat (0 = draw the image once)
//   11 disc    1 = clip to the circle of diameter `size`
//   12 rim     CSS px of the edge glow (0 = none)
//   13-15      the glow's colour
// Then (2026-10-01, building roofs and rectangular squares):
//   16 aspect  height / width to draw at (0 = the art's own aspect)
static constexpr u32 SPRITE_FLOATS = 17;
static float* g_sprite_buf = nullptr;         // RENDER_CAP * SPRITE_FLOATS
// Draw-order machinery (BE-58). One key per emitted sprite, one scratch array
// for the merge, one staging buffer for the permute. Static, because a render
// pass allocates nothing — see engine/core/sort.h.
static u64* g_sprite_key = nullptr;           // RENDER_CAP
static u64* g_sprite_scratch = nullptr;       // RENDER_CAP
static float* g_sprite_sorted = nullptr;      // RENDER_CAP * SPRITE_FLOATS
static void sort_sprite_list();
static int g_sprite_count = 0;
// Which frame the sprite list was last built for — see ensure_sprite_list().
static u64 g_sprite_built_frame = ~0ull;
static int g_rendered = 0;
// draw list: [cmds, per cmd: mesh_name_table_idx, first, count]
// DRAW_BUCKETS_MAX was 64 when a bucket was a mesh. A bucket is a (mesh, material) pair
// since 2026-11-25, and a scene of many materials reaches 64 quickly — a bucket past the
// cap is not drawn at all, so the cap went up rather than becoming a new way to vanish.
// 256 -> 2048 (2026-12-07): the dense scene's entry region alone is 227 pairs and it and a neighbour awake at a
// door ~315, so the buckets filled in attach order and whatever was attached LAST lost its bucket: the
// player's hands (instance 47,096 of 47,100), and with them every Attach whose target is the hands (a
// held letter fell back to its sim pose 0.8 m out). The whole dense scene is ~1,190 pairs. An instance a
// full table still turns away is COUNTED (bliss_render_bucket_drops) and said once on stderr.
static constexpr u32 DRAW_BUCKETS_MAX = 2048;
static int g_draw_list[1 + DRAW_BUCKETS_MAX * 3];
// The material of each draw command, parallel to the triples above (a DataTable index,
// 0 = the mesh's own). A separate array so the triple format every reader walks is unchanged.
static int g_draw_mat[DRAW_BUCKETS_MAX];
static u32 g_bucket_drops = 0;     // last instance list: shown instances with no bucket left (not drawn)
static int g_lights_dirty_all = 1;     // shell/render_lights.inc: every shadow map redraws
static float* g_entity_view = nullptr;        // ENTITY_CAP * 10
static u32* g_view_stamp = nullptr;     // ENTITY_CAP: the stamp a row was written at (0 = not written)
static u16* g_view_gen = nullptr;       // ENTITY_CAP: ...for which generation of the slot

// THE STALE RENDER LIST, AND WHY IT ONLY BIT ONCE SCENES COULD CHANGE AT RUNTIME
//
// bliss_render_sprites fills g_sprite_buf once per frame, and each entry holds
// its sprite's name as a DATA TABLE INDEX — cheap, and correct for exactly as
// long as the table it indexes is the one the entry was written against.
//
// Loading a scene replaces the table. Between the load and the next
// bliss_frame, the buffer still describes the OLD scene, so any shell that
// draws in that window resolves old indices against new strings: the engine
// asked for sprite #37 and got whatever the new scene keeps at 37. What that
// looked like in practice was a browser fetching sprites/<an object name>.png,
// sprites/<a clip name>.png and sprites/<a 500-character hex string>.png,
// requested as artwork, 404 after 404, with nothing anywhere saying the render list was a
// scene out of date.
//
// It could not happen before, because a scene only ever changed between a
// shell's own calls; world_scene_go makes it something a GAME does, mid-run,
// with a shell drawing on both sides of it. So the lists are emptied whenever
// what they describe stops existing: a new scene, an additive load, an unload.
// An empty list draws one blank frame, which is what a world that has just
// been replaced honestly contains.
static void render_lists_clear() {
    g_sprite_count = 0;
    g_rendered = 0;
    g_draw_list[0] = 0;
    g_lights_dirty_all = 1;           // a different world: no cached shadow map describes it
    // …and the empty list is THIS FRAME'S answer, not a stale one waiting to be
    // refilled. Without the stamp, the first export a shell pulls after a scene
    // change would see an out-of-date frame number, rebuild, and resolve the
    // half-swapped scene — which is the fetch storm the note above describes.
    // With it, the blank frame this function promises is the frame that draws.
    g_sprite_built_frame = g_engine.frame_number();
}

// Every boot-time buffer the caps size, allocated once (like the fixed arrays they
// replace, they live as long as the page). Zeroed.
template <typename T> static T* cap_alloc(usize n) {
    return static_cast<T*>(std::calloc(n ? n : 1, sizeof(T)));
}
static bool alloc_cap_buffers() {
    if (UI_ENTITY_CAP * 2 > ENTITY_CAP) UI_ENTITY_CAP = ENTITY_CAP / 2;   // the UI band is the pool's top
    g_spr_prev = reinterpret_cast<float(*)[7]>(cap_alloc<float>(usize(ENTITY_CAP) * 7));
    g_spr_curr = reinterpret_cast<float(*)[7]>(cap_alloc<float>(usize(ENTITY_CAP) * 7));
    g_spr_stamp = cap_alloc<u64>(ENTITY_CAP);
    g_world_prev = reinterpret_cast<float(*)[7]>(cap_alloc<float>(usize(RENDER_CAP) * 7));
    g_world_curr = reinterpret_cast<float(*)[7]>(cap_alloc<float>(usize(RENDER_CAP) * 7));
    g_world_row_ent = cap_alloc<i32>(RENDER_CAP);
    g_world_row_stamp = cap_alloc<u32>(RENDER_CAP);
    g_world_row_framed = cap_alloc<i32>(RENDER_CAP);
    for (int i = 0; i < SCENE_SLOTS; ++i) {
        g_loaded_roots[i] = cap_alloc<i32>(usize(SCENE_ROOTS_MAX));
        g_loaded[i].roots = g_loaded_roots[i];
    }
    g_bodies = cap_alloc<ColliderBody>(COLLIDER_CAP);
    g_body_inst = cap_alloc<u32>(COLLIDER_CAP);
    g_body_pairs = cap_alloc<ContactPair>(COLLIDER_PAIR_CAP);
    g_pairs_now = cap_alloc<EntityPairRec>(COLLIDER_PAIR_CAP);
    g_pairs_was = cap_alloc<EntityPairRec>(COLLIDER_PAIR_CAP);
    g_bsb = cap_alloc<u8>(g_bsb_cap);
    g_bsav = cap_alloc<u8>(g_bsav_cap);
    g_dfs = cap_alloc<i32>(ENTITY_CAP);
    g_serial_of = cap_alloc<i32>(ENTITY_CAP);
    for (auto& p : g_ent_scratch) p = cap_alloc<i32>(ENTITY_CAP);
    g_instances = cap_alloc<float>(usize(RENDER_CAP) * INSTANCE_FLOATS);
    g_sprite_buf = cap_alloc<float>(usize(RENDER_CAP) * SPRITE_FLOATS);
    g_sprite_key = cap_alloc<u64>(RENDER_CAP);
    g_sprite_scratch = cap_alloc<u64>(RENDER_CAP);
    g_sprite_sorted = cap_alloc<float>(usize(RENDER_CAP) * SPRITE_FLOATS);
    g_entity_view = cap_alloc<float>(usize(ENTITY_CAP) * 10);
    g_view_stamp = cap_alloc<u32>(ENTITY_CAP);
    g_view_gen = cap_alloc<u16>(ENTITY_CAP);
    g_ui_draw = cap_alloc<float>(usize(UI_ENTITY_CAP) * UI_DRAW_FLOATS);
    g_frozen = cap_alloc<u8>(ENTITY_CAP);
    g_parked = cap_alloc<u8>(ENTITY_CAP);
    g_frozen_stack = cap_alloc<i32>(ENTITY_CAP);
    // the string table, its compact-on-write scratch, an additive load's table, the blob both
    // write through, and the additive remap (caps "strings" / "strings_kb")
    const usize tab = DataTable::storage_bytes(TABLE_ENTRIES, TABLE_BYTES);
    g_table_region = cap_alloc<u8>(tab);
    g_table2_region = cap_alloc<u8>(tab);
    g_addtab_region = cap_alloc<u8>(tab);
    g_ptable_region = cap_alloc<u8>(DataTable::storage_bytes(PTABLE_ENTRIES, PTABLE_BYTES));
    g_table_blob_cap = 20 + 8 * TABLE_ENTRIES + TABLE_BYTES;
    g_table_blob = cap_alloc<u8>(g_table_blob_cap);
    g_str_map = cap_alloc<u32>(TABLE_ENTRIES);
    g_str_map_cap = TABLE_ENTRIES;
    g_fix_cap = 2 * ENTITY_CAP;
    bool ok = g_table_region && g_table2_region && g_addtab_region && g_table_blob && g_str_map &&
              g_frozen && g_frozen_stack && g_spr_prev && g_spr_curr && g_spr_stamp && g_world_prev && g_world_curr && g_world_row_ent && g_world_row_stamp && g_world_row_framed &&
              g_bodies && g_body_inst && g_body_pairs && g_pairs_now && g_pairs_was &&
              g_bsb && g_bsav && g_dfs && g_serial_of && g_instances &&
              g_sprite_buf && g_sprite_key && g_sprite_scratch && g_sprite_sorted &&
              g_entity_view && g_view_stamp && g_view_gen && g_ui_draw;
    for (int i = 0; i < SCENE_SLOTS; ++i) ok = ok && g_loaded_roots[i];
    for (auto* p : g_ent_scratch) ok = ok && p;
    return ok;
}

// WHAT THE ENGINE HOLDS, BY NAME (2026-12-08, the web memory walk: the wasm heap was 1070 MB and
// most of it unnamed). JSON: the boot buffers the caps size (calloc'd once, outside the engine's
// heaps), the heaps (capacity, used, high water), and of the sim heap its parts: the entity pool,
// the lockstep session, the physics buffers and every component type's pool, biggest first.
// Bytes are what was asked for (an allocator's own rounding left out). BlissDiag.mem reads it.
BLISS_EXPORT const char* bliss_mem_report() {
    static std::string s;
    s.clear();
    char tmp[256];
    auto add = [&](const char* name, double bytes, bool comma = true) {
        std::snprintf(tmp, sizeof(tmp), "%s[\"%s\",%.0f]", comma ? "," : "", name, bytes); s += tmp;
    };
    const double E = ENTITY_CAP, R = RENDER_CAP;
    const double tab = double(DataTable::storage_bytes(TABLE_ENTRIES, TABLE_BYTES));
    s += "{\"boot\":[";
    add("sprite poses (2 x objects x 7 floats)", 2 * E * 7 * 4, false);
    add("sprite stamps (objects)", E * 8);
    add("world poses (2 x renders x 7 floats)", 2 * R * 7 * 4);
    add("world rows (renders)", R * 8);
    add("scene roots (slots x scene_roots)", double(SCENE_SLOTS) * SCENE_ROOTS_MAX * 4);
    add("collider bodies (colliders)", double(COLLIDER_CAP) * (sizeof(ColliderBody) + 4));
    add("collider pairs (3 x collider_pairs)", double(COLLIDER_PAIR_CAP) * (sizeof(ContactPair) + 2 * sizeof(EntityPairRec)));
    add("scene buffer (scene_kb)", double(g_bsb_cap));
    add("scene write staging (scene_kb)", g_bsb_stage ? double(g_bsb_cap) : 0);
    add("snapshot buffer (save_kb)", double(g_bsav_cap));
    add("object scratch (7 x objects)", 7 * E * 4);
    add("render instances (renders x 16 floats)", R * INSTANCE_FLOATS * 4);
    add("sprite lists (renders: 2 x 17 floats, 2 keys)", R * (2 * SPRITE_FLOATS * 4 + 2 * 8));
    add("entity view (objects x 10 floats)", E * (10 * 4 + 4 + 2));
    add("ui draw list (ui objects)", double(UI_ENTITY_CAP) * UI_DRAW_FLOATS * 4);
    add("frozen and parked (objects)", E * (1 + 1 + 4));
    add("string tables (3 x strings/strings_kb)", 3 * tab);
    add("string blob and map", double(g_table_blob_cap) + double(TABLE_ENTRIES) * 4);
    s += "],\"heaps\":[";
    HeapStats hs[Heaps::HEAP_COUNT];
    g_engine.heaps().get_stats(hs);
    for (int i = 0; i < Heaps::HEAP_COUNT; ++i) {
        std::snprintf(tmp, sizeof(tmp), "%s[\"%s\",%.0f,%.0f,%.0f]", i ? "," : "", hs[i].name, double(hs[i].capacity), double(hs[i].used), double(hs[i].high_water));
        s += tmp;
    }
    s += "],\"sim\":[";
    add("entity pool (objects)", double(EntityPool::storage_bytes(ENTITY_CAP)), false);
    add("lockstep session", double(LockstepSession::storage_bytes()));
    add("physics buffers (advanced model)", double(g_rb_bytes));
    s += "],\"components\":[";
    u32 order[ComponentSystem::MAX_TYPES]; u32 n = g_comps.type_count();
    for (u32 t = 0; t < n; ++t) order[t] = t;
    std::sort(order, order + n, [](u32 a, u32 b) { return g_comps.pool_bytes(a) > g_comps.pool_bytes(b); });
    for (u32 k = 0; k < n; ++k) {
        const u32 t = order[k];
        std::snprintf(tmp, sizeof(tmp), "%s[\"%s\",%.0f,%u,%u,%u]", k ? "," : "", g_comps.type_name(t), double(g_comps.pool_bytes(t)),
                      g_comps.type_capacity(t), g_comps.instance_count(t), g_comps.type_state_size(t));
        s += tmp;
    }
    s += "]}";
    return s.c_str();
}

BLISS_EXPORT int bliss_render_instance_count() { return int(RENDER_CAP); }
// ---- audio exports ----------------------------------------------------------
// Drained once per FRAME by the shell, then cleared. Presentation only: nothing
// here is hashed and nothing reaches the wire.
BLISS_EXPORT float* bliss_audio_events() { return g_audio_events; }
BLISS_EXPORT int bliss_audio_event_count() { return int(g_audio_event_count); }
BLISS_EXPORT int bliss_audio_event_stride() { return int(AUDIO_EVENT_FLOATS); }
BLISS_EXPORT void bliss_audio_events_clear() { g_audio_event_count = 0; }
BLISS_EXPORT unsigned bliss_audio_replay_skipped() { return g_audio_replay_skipped; }
// the clip NAME of a CLIP event (a one-shot with no object); "" for any other op
BLISS_EXPORT const char* bliss_audio_event_name(int k) {
    return (k >= 0 && u32(k) < g_audio_event_count) ? g_audio_event_names[k] : "";
}
// The ears: first enabled AudioListener, or -1. The shell pans against it.
// JS needs the trigger too: UI buttons fire sounds, and the editor previews a
// clip without entering play mode.
BLISS_EXPORT void bliss_audio_play(int entity) { game::world_audio_play(entity); }
BLISS_EXPORT void bliss_audio_stop(int entity) { game::world_audio_stop(entity); }
// the same surface game code has (world_audio_*), for the shells, a console and the suites
BLISS_EXPORT void bliss_audio_play_clip(const char* clip, int bus, int xm, int ym, int zm,
                                        int vol, int pitch, int ref_m, int max_m, int rolloff) {
    game::world_audio_play_clip(clip, bus, xm, ym, zm, vol, pitch, ref_m, max_m, rolloff);
}
BLISS_EXPORT void bliss_audio_play_clip_2d(const char* clip, int bus, int vol, int pitch) {
    game::world_audio_play_clip_2d(clip, bus, vol, pitch);
}
// looping clips with a handle (world_audio_loop_clip), for the shells' tests and tools
BLISS_EXPORT int bliss_audio_loop_clip(const char* clip, int bus, int xm, int ym, int zm, int vol, int pitch,
                                       int ref_m, int max_m, int rolloff, int fade_ms) {
    return game::world_audio_loop_clip(clip, bus, xm, ym, zm, vol, pitch, ref_m, max_m, rolloff, fade_ms);
}
BLISS_EXPORT int bliss_audio_loop_clip_2d(const char* clip, int bus, int vol, int pitch, int fade_ms) {
    return game::world_audio_loop_clip_2d(clip, bus, vol, pitch, fade_ms);
}
BLISS_EXPORT void bliss_audio_stop_clip(int handle, int fade_ms) { game::world_audio_stop_clip(handle, fade_ms); }
BLISS_EXPORT void bliss_audio_move_clip(int handle, int xm, int ym, int zm) { game::world_audio_move_clip(handle, xm, ym, zm); }
BLISS_EXPORT void bliss_audio_set_clip_volume(int handle, int vol, int ramp_ms) { game::world_audio_set_clip_volume(handle, vol, ramp_ms); }
BLISS_EXPORT int bliss_audio_clip_loop_count() { return int(g_audio_clip_loop_count); }
// the long sounds held by a handle (world_audio_shot_2d), for the shells' tests and tools
BLISS_EXPORT int bliss_audio_shot_2d(const char* clip, int bus, int vol, int fade_ms) { return game::world_audio_shot_2d(clip, bus, vol, fade_ms); }
BLISS_EXPORT void bliss_audio_shot_pause(int handle, int on, int fade_ms, int from_ms) { game::world_audio_shot_pause(handle, on != 0, fade_ms, from_ms); }
BLISS_EXPORT void bliss_audio_shot_stop(int handle, int fade_ms) { game::world_audio_shot_stop(handle, fade_ms); }
BLISS_EXPORT int bliss_audio_shot_state(int handle) { return game::world_audio_shot_state(handle); }
BLISS_EXPORT int bliss_audio_shot_ms(int handle) { return game::world_audio_shot_ms(handle); }
// THE SHELL'S WORD on a long sound, each frame: 1 waiting, 2 sounding, 3 paused, 4 failed, 0 ended; ms into the clip.
// A test with no shell speaks for it
BLISS_EXPORT void bliss_audio_shot_note(int handle, int state, int ms) {
    for (AudioShot& s : g_audio_shots) {
        if (handle <= 0 || s.handle != handle) continue;
        if (state <= 0) { s = AudioShot{}; return; }
        s.state = state > 4 ? 4 : state;
        s.ms = ms < 0 ? 0 : ms;
    }
}
BLISS_EXPORT void bliss_audio_set_volume(int entity, int vol, int ramp_ms) { game::world_audio_set_volume(entity, vol, ramp_ms); }
BLISS_EXPORT void bliss_audio_duck_bus(int bus, int gain_milli, int ramp_ms) { game::world_audio_duck_bus(bus, float(gain_milli) / 1000.f, ramp_ms); }
BLISS_EXPORT int bliss_audio_play_group(const int* entities, int n, int fade_ms) { return game::world_audio_play_group(entities, n, fade_ms); }
// JS has no allocator exported: a start group's entity ids are written here, then passed
static int g_audio_group_buf[16];
BLISS_EXPORT int* bliss_audio_group_buffer() { return g_audio_group_buf; }
// the player's mix, ramped (world_audio_set_bus_volume): the shell saves it
BLISS_EXPORT void bliss_audio_set_bus_volume(int bus, int milli, int ramp_ms) { game::world_audio_set_bus_volume(bus, float(milli) / 1000.f, ramp_ms); }

// Mute: the engine holds the flag, the shell holds the persistence and owns the
// actual gain. Split that way because the two halves belong in different
// places -- only the browser can write localStorage and only game code knows
// where the mute button is -- and because a single flag with one owner cannot
// drift the way two independent copies would.
BLISS_EXPORT int bliss_audio_muted() { return g_audio_muted; }
BLISS_EXPORT void bliss_audio_set_muted(int on) { g_audio_muted = on ? 1 : 0; }

// Re-ask for every LOOPING source that the engine believes is playing.
//
// This exists for the autoplay gate. A browser refuses to start an
// AudioContext without a user gesture, so a scene whose music has
// play_on_start fires that request into a suspended context and the shell,
// correctly, drops it -- nobody could have heard it. For a one-shot that is the
// end of the matter. For a loop it is not: the loop's whole purpose is to be
// playing, and it has no second chance to ask.
//
// So the shell calls this on the first gesture and the requests come back. It
// is the generic form of what the original prototype does by hand
// (`unlockAudio` -> `reapplyScene`), and it is the engine's business rather
// than the shell's because only the engine knows which sources are live.
//
// One-shots are deliberately NOT replayed: re-firing a one-shot the moment
// somebody clicks, seconds after it happened, would be a bug, not a feature.
BLISS_EXPORT void bliss_audio_replay_loops() {
    if (T_AUDIO < 0) return;
    u32 n = g_comps.instance_count(u32(T_AUDIO));
    for (u32 i = 0; i < n; ++i) {
        i32 e = g_comps.instance_entity(u32(T_AUDIO), i);
        auto* a = static_cast<AudioSourceState*>(
            g_comps.instance_state(u32(T_AUDIO), i));
        if (a->playing > 500 && a->loop > 500 && g_entities.active_world(e))
            audio_emit(e, a);                 // (one in a dormant region waits for it to wake)
    }
    // and every looping clip with a handle (the shell starts none twice)
    for (u32 i = 0; i < g_audio_clip_loop_count; ++i) {
        float* o = audio_slot();
        if (!o) return;
        std::memcpy(o, g_audio_clip_loops[i].rec, sizeof g_audio_clip_loops[i].rec);
        o[9] = 0.f;
        std::memcpy(g_audio_event_names[g_audio_event_count], g_audio_clip_loops[i].name, AUDIO_NAME_MAX);
        ++g_audio_event_count;
    }
}

// ---- persistence ------------------------------------------------------------
// THE CHANNEL, AND NOTHING ELSE. game/world_api.h states the contract; this is
// the half that lives in the engine, and the entire design fits in one idea:
// the engine owns a handful of named strings, and the shell syncs them with
// wherever it keeps bytes.
//
// WHY A MIRROR AND NOT A DIRECT CALL. The obvious implementation is an EM_JS
// that reaches into localStorage from world_persist_set. It was not written
// that way for two reasons. It would make persistence a WASM-only feature, so
// the same code could not run in a native test; and it would put a synchronous
// browser API on whatever tick happened to change a coin count. Instead the
// engine holds the authoritative copy and bumps a revision, exactly as the UI
// text does, and the shell watches one integer and writes when it moves. That
// is the same shape as the audio event queue and for the same reason: the
// engine describes, the shell performs.
//
// FOUR SLOTS. A save game, and room for a shell to keep options and a profile
// beside it without this growing a hash map. The cost is the text buffers, and
// those are sized for a save that carries a few user-made levels (~17 KB: a
// 32x32 level is two thousand hex digits). 32 KB each is one page of slack on
// that, and 128 KB of static in a build whose persistent heap is measured in
// megabytes.
//
// A SLOT NEVER DISAPPEARS once written, which is what lets the shell walk the
// list on every flush rather than tracking which one changed.
static constexpr int PERSIST_SLOTS = 4;
static constexpr int PERSIST_KEY_MAX = 64;
static constexpr int PERSIST_TEXT_MAX = 32 * 1024;
struct PersistSlot {
    char key[PERSIST_KEY_MAX] = {};
    char text[PERSIST_TEXT_MAX] = {};
};
static PersistSlot g_persist[PERSIST_SLOTS];
static int g_persist_count = 0;
static u32 g_persist_rev = 0;

// -1 when the name is not held and there is no room for it. Linear over four
// entries: a map would be more code than the thing it indexes.
static int persist_find(const char* slot, bool create) {
    if (!slot || !slot[0]) return -1;
    for (int i = 0; i < g_persist_count; ++i)
        if (std::strncmp(g_persist[i].key, slot, PERSIST_KEY_MAX - 1) == 0) return i;
    if (!create) return -1;
    if (g_persist_count >= PERSIST_SLOTS) {
        // SAY SO. A cap that binds silently is the worst kind — the save
        // simply stops being written and nothing anywhere says why.
        // Once, because this is called from a per-tick flush.
        static bool said = false;
        if (!said) {
            said = true;
            std::printf("[bliss] persist: no slot for \"%s\" (%d in use, "
                        "PERSIST_SLOTS is %d) - it will NOT be saved\n",
                        slot, g_persist_count, PERSIST_SLOTS);
        }
        return -1;
    }
    const int i = g_persist_count++;
    std::strncpy(g_persist[i].key, slot, PERSIST_KEY_MAX - 1);
    g_persist[i].key[PERSIST_KEY_MAX - 1] = 0;
    g_persist[i].text[0] = 0;
    return i;
}

// The shell's side of the boot handshake: whatever storage had, before the
// first scene runs. Deliberately NOT a revision bump — loading what is already
// on disk is not a change that needs writing back, and bumping here would make
// every boot dirty the store.
BLISS_EXPORT void bliss_persist_load(const char* slot, const char* text) {
    const int i = persist_find(slot, true);
    if (i < 0) return;
    std::strncpy(g_persist[i].text, text ? text : "", PERSIST_TEXT_MAX - 1);
    g_persist[i].text[PERSIST_TEXT_MAX - 1] = 0;
}
BLISS_EXPORT int bliss_persist_count() { return g_persist_count; }
BLISS_EXPORT const char* bliss_persist_key(int i) {
    return (i >= 0 && i < g_persist_count) ? g_persist[i].key : "";
}
BLISS_EXPORT const char* bliss_persist_text(int i) {
    return (i >= 0 && i < g_persist_count) ? g_persist[i].text : "";
}
// One integer for "has anything I hold gone stale", watched per frame. Same
// device as bliss_ui_text_rev, and cheap for the same reason: it moves when the
// data moves, not when the frame does.
BLISS_EXPORT int bliss_persist_rev() { return int(g_persist_rev); }

// ---- scene flow -------------------------------------------------------------
// THE ENGINE DESCRIBES, THE SHELL PERFORMS — the third instance of the pattern
// in this file, after the audio event queue and the persistence mirror, and for
// the third distinct reason. Audio is queued because only the shell owns an
// AudioContext; persistence is mirrored because only the shell owns
// localStorage; a scene change is queued because only the shell knows where a
// scene's bytes come from (a fetch, an embedded base64 blob, a local file) —
// AND because it must not happen while game code is on the stack.
//
// That second reason is the one that would bite. game/world_api.h states it:
// a load destroys every entity and every component instance, and the caller is
// a component method executing out of exactly that memory. The shell drains
// this after bliss_frame() returns, which is the one point in a frame where
// nothing in the world is mid-update.
//
// WHY THIS IS A QUEUE AND NOT ONE SLOT. It was one slot while the only verb was
// "go to that scene", where last-request-wins is right: a destination is not an
// event stream, and honouring two would load a scene in order to throw it away.
// Additive loading breaks that. "Unload the shop, load the habitat" is TWO
// requests in one frame and both of them mean something, and their ORDER
// matters. So the requests are a small FIFO, applied in the order they were
// made.
//
// A GO still supersedes: it replaces the whole world, so anything queued before
// it is about a world that will not exist. The queue is emptied when one is
// enqueued rather than special-cased in the shell, because "drain in order" is
// the whole of the shell's job here.
//
// A NAME TOO LONG IS REFUSED, NOT TRUNCATED. Truncation would silently name a
// DIFFERENT scene — or none — and the symptom would be a button that does
// nothing on some scene names and works on others.
static constexpr int SCENE_REQUEST_MAX = 64;
static constexpr int SCENE_REQUEST_CAP = 8;
// Kept in step with SceneOp in game/world_api.h and with the switch in each
// shell's drain. Three verbs, and the numbers are the contract.
enum SceneReqOp : int { SCENE_REQ_GO = 0, SCENE_REQ_LOAD = 1, SCENE_REQ_UNLOAD = 2 };
struct SceneRequest {
    int op = SCENE_REQ_GO;
    char name[SCENE_REQUEST_MAX] = {};
};
static SceneRequest g_scene_req[SCENE_REQUEST_CAP];
static int g_scene_req_count = 0;

static void scene_request_push(int op, const char* name) {
    if (!name || !name[0]) return;
    const usize n = std::strlen(name);
    if (n >= usize(SCENE_REQUEST_MAX)) {
        std::printf("[bliss] scene: name \"%s\" is longer than %d chars - "
                    "IGNORED (a truncated name is a different scene)\n",
                    name, SCENE_REQUEST_MAX - 1);
        return;
    }
    // IN A SESSION, additive loads and unloads are simulation: they change the world every
    // peer hashes. Asked from inside a tick, every peer asks at the same tick, and the next
    // tick waits until this peer's shell has performed it (g_scene_hold). Asked from outside
    // one — a frame hook, a UI click — only this peer asked, so it is REFUSED: route it
    // through a game command, which executes in a tick on every peer. A GO still ends the
    // session (decisions.md ▸ SCENES ARE THE UNIT OF GAME CONTENT).
    if (g_net.active() && op != SCENE_REQ_GO) {
        if (!g_in_sim_ticks) {
            std::printf("[bliss] scene: %s \"%s\" asked outside the sim during a session - "
                        "REFUSED (send a game command; its handler can ask)\n",
                        op == SCENE_REQ_LOAD ? "load" : "unload", name);
            return;
        }
        g_scene_hold = true;
    }
    // Going somewhere else voids everything asked for in the world being left.
    if (op == SCENE_REQ_GO) g_scene_req_count = 0;
    if (g_scene_req_count >= SCENE_REQUEST_CAP) {
        std::printf("[bliss] scene: %d requests already pending this frame - "
                    "\"%s\" DROPPED\n", SCENE_REQUEST_CAP, name);
        return;
    }
    SceneRequest& q = g_scene_req[g_scene_req_count++];
    q.op = op;
    std::memcpy(q.name, name, n + 1);
}

// The shell drains in order: count, then op/name per index, then clear. Cleared
// BEFORE the loads are performed, so a scene whose own first tick asks to go
// somewhere else is not wiped by the load that brought it in.
BLISS_EXPORT int bliss_scene_request_count() { return g_scene_req_count; }
BLISS_EXPORT int bliss_scene_request_op(int i) {
    return (i >= 0 && i < g_scene_req_count) ? g_scene_req[i].op : 0;
}
BLISS_EXPORT const char* bliss_scene_request_name(int i) {
    return (i >= 0 && i < g_scene_req_count) ? g_scene_req[i].name : "";
}
// Taking the batch (clear) is not performing it: a shell that fetches scenes builds them frames
// later. Until it says the batch is settled, the scene requests are still IN FLIGHT, and a
// deserialize made after them waits for them (scene_requests_outstanding, world_serial.inc).
static bool g_scene_inflight = false;
BLISS_EXPORT void bliss_scene_request_clear() { if (g_scene_req_count) g_scene_inflight = true; g_scene_req_count = 0; }
// The shell has PERFORMED the batch it took (loaded, unloaded — or failed to). Releases the
// tick a session was holding for it. Both shells call it when their drain finishes; a shell
// that never calls it would hold a session's sim for ever, and outside a session it is a no-op.
BLISS_EXPORT void bliss_scene_requests_settled() { if (!g_scene_req_count) g_scene_hold = false; g_scene_inflight = false; }
static bool scene_requests_outstanding() { return g_scene_req_count > 0 || g_scene_inflight; }
static int g_scene_req_count_fwd() { return g_scene_req_count; }
static void scene_requests_drop() { g_scene_req_count = 0; }

// THE EARS (G6), for the shell's listener: position, forward, up of the first enabled
// AudioListener (or the origin facing -Z), nine floats. Read straight off the world
// transform, so it never depends on a shell's own entity view being current.
static float g_audio_ears[9];
static int bliss_audio_listener_impl();
BLISS_EXPORT float* bliss_audio_ears() {
    float* o = g_audio_ears;
    o[0] = o[1] = o[2] = 0.f; o[3] = 0.f; o[4] = 0.f; o[5] = -1.f; o[6] = 0.f; o[7] = 1.f; o[8] = 0.f;
    const int e = bliss_audio_listener_impl();
    if (e < 0 || !g_entities.alive(e)) return o;
    const Transform& w = g_entities.world(e);
    const Vec3fp f = q_rotate(w.rot, Vec3fp{ fp_zero, fp_zero, fp::from_int(-1) });
    const Vec3fp u = q_rotate(w.rot, Vec3fp{ fp_zero, fp_one, fp_zero });
    o[0] = w.pos.x.to_float_presentation_only(); o[1] = w.pos.y.to_float_presentation_only(); o[2] = w.pos.z.to_float_presentation_only();
    o[3] = f.x.to_float_presentation_only(); o[4] = f.y.to_float_presentation_only(); o[5] = f.z.to_float_presentation_only();
    o[6] = u.x.to_float_presentation_only(); o[7] = u.y.to_float_presentation_only(); o[8] = u.z.to_float_presentation_only();
    return o;
}
// where an emitter is now (a positioned voice follows a moving object), three floats
static float g_audio_at[3];
BLISS_EXPORT float* bliss_audio_entity_pos(int e) {
    g_audio_at[0] = g_audio_at[1] = g_audio_at[2] = 0.f;
    if (e >= 0 && g_entities.alive(e)) {
        const Transform& w = g_entities.world(e);
        g_audio_at[0] = w.pos.x.to_float_presentation_only();
        g_audio_at[1] = w.pos.y.to_float_presentation_only();
        g_audio_at[2] = w.pos.z.to_float_presentation_only();
    }
    return g_audio_at;
}
static int bliss_audio_listener_impl();
BLISS_EXPORT int bliss_audio_listener() { return bliss_audio_listener_impl(); }
static int bliss_audio_listener_impl() {
    if (T_LISTENER < 0) return -1;
    u32 n = g_comps.instance_count(u32(T_LISTENER));
    for (u32 i = 0; i < n; ++i) {
        i32 e = g_comps.instance_entity(u32(T_LISTENER), i);
        const auto* l = static_cast<const AudioListenerState*>(
            g_comps.instance_state(u32(T_LISTENER), i));
        if (l->enabled > 500 && g_entities.active_world(e)) return e;
    }
    return -1;
}
static i32 audio_listener_entity() { return bliss_audio_listener_impl(); }

// ---- ROOMS, for the audio shell (portals.inc, docs/portals.md). Presentation reads. ----------------
// The room (Region entity) an object is in — its Region in the tree, else the box holding it — or -1.
BLISS_EXPORT int bliss_audio_entity_region(int e) { return region_containing(e); }
BLISS_EXPORT int bliss_audio_listener_region() { return audio_listener_region(); }
BLISS_EXPORT unsigned bliss_audio_dormant_skipped() { return g_audio_dormant_skipped; }
// The listener's reverb zone (an AudioReverb entity) or -1, and its parameters in the shell's
// units: 0 wet (0..1) 1 decay (s) 2 pre_delay (s) 3 damping (Hz) 4 fade (s) 5 ambience_send
// (0..1) 6 impulse (data-table index of the clip name; 0 = parametric) 7 the zone's room.
BLISS_EXPORT int bliss_audio_reverb_zone() { return audio_reverb_zone(); }
static float g_reverb_params[8];
BLISS_EXPORT float* bliss_audio_reverb_params(int e) {
    for (float& v : g_reverb_params) v = 0.f;
    const auto* z = (T_REVERB >= 0 && g_entities.is_object(e))
        ? static_cast<const AudioReverbState*>(g_comps.state(u32(T_REVERB), e)) : nullptr;
    if (!z) return g_reverb_params;
    g_reverb_params[0] = float(z->wet) / 1000.f;
    g_reverb_params[1] = float(z->decay) / 1000.f;
    g_reverb_params[2] = float(z->pre_delay) / 1000.f;
    g_reverb_params[3] = float(z->damping);
    g_reverb_params[4] = float(z->fade) / 1000.f;
    g_reverb_params[5] = float(z->ambience_send) / 1000.f;
    g_reverb_params[6] = float(z->impulse_idx);
    g_reverb_params[7] = float(region_of(e));
    return g_reverb_params;
}
// PORTALS from the shell (a console, a suite): QUEUED as the engine's portal command, never
// applied directly — in a session it rides the lockstep stream like any order.
BLISS_EXPORT void bliss_portal_traverse(int body, int portal) { game::world_cmd_portal(body, portal); }

static void build_sprite_list();
// THE COUNT AND THE BUFFER MUST DESCRIBE THE SAME BUILD.
//
// THE BUG THIS FIXES (a playtest: "sprites flicker a lot, occasionally flip
// invisible"). These two exports used to be asymmetric:
// bliss_render_sprites() BUILT the list as a side effect and returned it,
// while bliss_render_sprite_count() was a pure read of whatever the previous
// build had left behind. Both shells, and eight e2e suites, do the natural
// thing and read the count first:
//
//     const sc = Module._bliss_render_sprite_count();   // LAST frame's count
//     const sp = Module._bliss_render_sprites() >> 2;   // THIS frame's list
//
// so every frame was drawn with the previous frame's count. While the sprite
// population held still that is invisible, and it holds still most of the
// time — which is why this survived. The moment it changes, the frame is
// drawn wrong: one sprite MORE than last frame and the last record in draw
// order is never painted; one FEWER and the shell walks a record past the end
// of the fresh data and paints last frame's leftover at last frame's place.
//
// Measured in the browser against an idle scene, nobody touching anything:
// over 329 consecutive shell draws the count disagreed with the list 10 times
// — 5 frames where a sprite was simply not painted, 5 where a stale trailing
// record was. Roughly one wrong frame per
// second, on a different object each time, which is exactly what "something
// pops out of visibility and back in" looks like. The engine's own list was
// innocent: across those same 329 builds no entity ever left it and returned.
//
// THE FIX IS TO THE API, NOT TO THE CALLERS. Two of two shells and eight of
// eight suites got the order wrong, and the one place in this file that got
// it right did so with a comment explaining the trap ("the count is whatever
// the LAST build left behind, so build first") rather than removing it. An
// interface where the obvious call order is the broken one is the defect. So
// BOTH exports now go through ensure_sprite_list(), the list is built at most
// once per frame, and the order the shell asks in cannot matter.
//
// It costs nothing. build_sprite_list() ran once per frame before and runs
// once per frame now — the frame stamp is what stops the second export
// repeating it, and any DELIBERATE rebuild inside this file (world_pick_sprite
// after input, the smoke probes, the timed benchmark) still calls
// build_sprite_list() directly and is unaffected.
static void ensure_sprite_list() {
    if (g_sprite_built_frame == g_engine.frame_number()) return;
    build_sprite_list();
}
BLISS_EXPORT int bliss_render_sprite_count() {
    ensure_sprite_list();
    return g_sprite_count;
}
// The stride is EXPORTED, not duplicated as a literal in the shells. The
// buffer this replaces was duplicated once: it went 7 floats -> 5 and both
// shells kept reading 7, which silently scattered every icon up to 1500 units
// from its object.
BLISS_EXPORT int bliss_render_sprite_stride() { return int(SPRITE_FLOATS); }
// Instances the renderer actually drew — it has no idea what it is drawing,
// which is the point.
BLISS_EXPORT int bliss_rendered_instances() { return g_rendered; }

// MeshRenderer.variant (milli) -> the record's 10 variant bits: 0..1023. The field reaches 4095,
// but 1024 and up would spill into the joint palette above 2048 (render_anim.inc), so it is
// clamped: a variant past 1023 draws 1023 (an atlas material's tiles: docs/lighting.md > Atlases).
static i32 variant_bits(i32 milli) {
    const i32 v = milli < 0 ? 0 : (milli + 500) / 1000;
    return v > 1023 ? 1023 : v;
}
// a material region's variant in the record: 0 none (milli < 0), else the variant + 1 (at most 4095)
static i32 region_bits(i32 milli) {
    if (milli < 0) return 0;
    const i32 v = (milli + 500) / 1000;
    return (v > 4094 ? 4094 : v) + 1;
}
static void write_instance_raw(float* o, const float* pos, const float* quat,
                               float scale, float r, float g, float b) {
    o[0]=pos[0]; o[1]=pos[1]; o[2]=pos[2];
    o[3]=quat[0]; o[4]=quat[1]; o[5]=quat[2]; o[6]=quat[3];
    o[7]=scale; o[8]=r; o[9]=g; o[10]=b; o[11]=0.f;
}

// World-anchored sprites, built from SpriteRenderer instances only. Separate
// sweep from the mesh pass on purpose: a sprite is not a property of having a
// mesh, so a marker, a waypoint or a label can carry one with no MeshRenderer
// anywhere on the object.
static void build_sprite_list() {
    // The zone lives HERE, not on the export, because the export is no longer
    // where the work happens — whichever of the two a shell calls first is the
    // one that builds, and a profiler that only instrumented one of them would
    // report the sprite pass as free on half the frames.
    BLISS_PROF_SCOPE("render.build_sprites");
    // Stamp first: everything below is unconditional, so the list IS this
    // frame's the moment this function is entered, and every route into it —
    // the two exports, a pick, a benchmark pass — leaves it fresh.
    g_sprite_built_frame = g_engine.frame_number();
    g_sprite_count = 0;
    ensure_sprite_cache();
    const bool regions = region_gate();
    u32 n = g_comps.instance_count(u32(T_SPRITE));
    for (u32 i = 0; i < n && g_sprite_count < int(RENDER_CAP); ++i) {
        const auto* sr = static_cast<const SpriteRendererState*>(
            g_comps.instance_state(u32(T_SPRITE), i));
        if (sr->shown <= 500) continue;
        i32 e = g_comps.instance_entity(u32(T_SPRITE), i);
        if (!g_entities.active_world(e) || (regions && region_frozen(e))) continue;
        const Transform& w = g_entities.world(e);
        // the frame's pose, as floats: blended between the last two sim ticks (sprite_render_pose)
        float pf[7];
        if (!sprite_render_pose(e, pf)) pose_floats(w, pf);
        float* sp = g_sprite_buf + g_sprite_count * SPRITE_FLOATS;
        sp[0] = pf[0];
        sp[1] = pf[1];
        sp[2] = pf[2];
        // Screen-measured by default. A WORLD-measured sprite is converted
        // here, in C++, rather than by widening the record the shells read:
        // project the centre and a point one world-size along the camera's
        // right axis, and the distance between them is the sprite's size in
        // CSS pixels under whatever projection the camera currently has. The
        // shells therefore need no change at all, and sprite_stride is
        // unmoved. Falls back to the screen size when the point is behind the
        // camera, where a projection has no answer.
        sp[3] = float(sr->size) / 1000.f;
        if (sr->world_size > 0) {
            const float* basis = game::player_camera_basis();
            // the object's world scale counts: a world-measured sprite on a scaled object is
            // drawn that much larger (a shrinking burst, a shot drawn to read at a far view)
            const float ws = float(sr->world_size) / 1000.f * w.scale.to_float_presentation_only();
            float ax, ay, bx, by;
            if (game::player_project_css(sp[0], sp[1], sp[2], &ax, &ay) &&
                game::player_project_css(sp[0] + basis[0] * ws,
                                         sp[1] + basis[1] * ws,
                                         sp[2] + basis[2] * ws, &bx, &by)) {
                const float ddx = bx - ax, ddy = by - ay;
                sp[3] = std::sqrt(ddx * ddx + ddy * ddy);
            }
            // OFF SCREEN, NOT DRAWN. A large world has thousands of sprites a shell would
            // otherwise paint every frame, nearly all of them kilometres away: such a
            // scene spent ~43 ms a frame in the 2D painter on 3,880 sprites, a
            // frame rate low enough to read as judder. A world-measured sprite whose disc
            // (half its size, times 1.5 for a turned square's corners) cannot reach the
            // viewport is dropped here, once, in C++.
            {
                const float* vp = game::player_viewport_css();
                const float r = sp[3] * 0.75f * (sr->aspect > 1000 ? float(sr->aspect) / 1000.f : 1.f);   // a tall one reaches further
                float cx, cy;
                if (vp[0] > 0 && vp[1] > 0 &&
                    (!game::player_project_css(sp[0], sp[1], sp[2], &cx, &cy) ||
                     cx + r < 0 || cy + r < 0 || cx - r > vp[0] || cy - r > vp[1])) continue;
            }
            // BELOW A PIXEL, NOT DRAWN. Pulled far back (a view kilometres across), the
            // people, props and crates in view are fractions of a pixel: painting
            // them costs the 2D painter as much as a full-size sprite and shows nothing.
            if (sp[3] < 0.6f) continue;
        }
        sp[4] = float(sr->rt_r) / 1000.f;
        sp[5] = float(sr->rt_g) / 1000.f;
        sp[6] = float(sr->rt_b) / 1000.f;
        sp[7] = float(sr->rt_sprite);
        sp[8] = float(e);
        // A sprite that is part of the world turns with its object. Project
        // the centre and a point along the object's own +X, and the angle
        // between them on screen is the rotation to draw with — whatever the
        // camera is doing. Presentation floats; nothing here is hashed.
        sp[9] = 0.f;
        // tiling and the disc: world lengths into CSS px by the same scale as `size`
        {
            const float px_per_u = sr->world_size > 0 ? sp[3] / (float(sr->world_size) / 1000.f) : 1.f;
            sp[10] = sr->tile > 0 ? float(sr->tile) / 1000.f * px_per_u : 0.f;
            sp[11] = sr->disc > 500 ? 1.f : 0.f;
            sp[12] = sr->rim > 0 ? float(sr->rim) / 1000.f * px_per_u : 0.f;
            sp[13] = float(sr->rim_r) / 1000.f;
            sp[14] = float(sr->rim_g) / 1000.f;
            sp[15] = float(sr->rim_b) / 1000.f;
            sp[16] = float(sr->aspect) / 1000.f;
        }
        if (sr->world_size > 0) {
            // the object's +X under the frame's (blended) rotation
            const float qx = pf[3], qy = pf[4], qz = pf[5], qw = pf[6];
            const float axx = 1.f - 2.f * (qy * qy + qz * qz), axy = 2.f * (qx * qy + qw * qz), axz = 2.f * (qx * qz - qw * qy);
            float cx, cy, px, py;
            if (game::player_project_css(sp[0], sp[1], sp[2], &cx, &cy) &&
                game::player_project_css(sp[0] + axx, sp[1] + axy, sp[2] + axz, &px, &py))
                sp[9] = std::atan2(py - cy, px - cx);
        }
        g_sprite_key[g_sprite_count] = sort_key(sr->order, u32(g_sprite_count));
        ++g_sprite_count;
    }
    sort_sprite_list();
}

// DRAW ORDER, and the reason it costs a scene that does not use it nothing.
//
// The keys were built during the sweep above: sort value in the high 32 bits,
// original position in the low 32 (engine/core/sort.h), so no two keys are
// equal and "stable" is a property of the key rather than of the algorithm.
// A scene where every sprite's order is 0 therefore produces keys that are
// already strictly ascending, sorted_u64() sees that in one linear pass over
// data it just wrote, and NOTHING ELSE HAPPENS — no sort, no permute, no
// second buffer touched. That linear pass is the entire price of the feature
// for a scene that never sets it, and it is the reason the check is a scan for order rather than
// a "does any sprite use this" flag: the scan is also correct for a scene that
// authored its sprites in order deliberately.
//
// When it IS out of order, the sort is O(n log n) and the permute writes each
// record exactly once. Deterministic on every machine: the key is a total
// order, the merge is a fixed sequence of comparisons, and no address or
// hash-table iteration enters into it.
static void sort_sprite_list() {
    const u32 n = u32(g_sprite_count);
    if (n < 2 || sorted_u64(g_sprite_key, n)) return;
    sort_u64(g_sprite_key, n, g_sprite_scratch);
    for (u32 i = 0; i < n; ++i) {
        const float* src = g_sprite_buf + sort_key_index(g_sprite_key[i]) * SPRITE_FLOATS;
        float* dst = g_sprite_sorted + i * SPRITE_FLOATS;
        for (u32 f = 0; f < SPRITE_FLOATS; ++f) dst[f] = src[f];
    }
    std::memcpy(g_sprite_buf, g_sprite_sorted,
                sizeof(float) * SPRITE_FLOATS * n);
}

BLISS_EXPORT float* bliss_render_sprites() {
    ensure_sprite_list();
    return g_sprite_buf;
}

// THE MESHES NOT FROZEN, in attach order — ComponentSystem::live_instances' list kept for the
// render pass, in the shell's own memory rather than the sim heap (drawing must not change what
// the simulation can allocate: a headless peer and a drawing one stay the same). Rebuilt when the
// frozen set (frozen_generation) or the pools' layout changed; null when nothing is frozen.
static u32* g_mesh_live = nullptr;
static u32 g_mesh_live_n = 0, g_mesh_live_layout = 0, g_mesh_live_cap = 0;
static u64 g_mesh_live_gen = 0, g_mesh_live_builds = 0;
static const u32* mesh_live_instances(u32* n) {
    *n = 0;
    const u64 gen = frozen_generation();
    if (!gen || T_MESH < 0 || g_full_walks) return nullptr;
    const u32 T = u32(T_MESH), count = g_comps.instance_count(T);
    if (count > g_mesh_live_cap) {
        std::free(g_mesh_live);
        g_mesh_live_cap = count > RENDER_CAP ? count : RENDER_CAP;
        g_mesh_live = static_cast<u32*>(std::malloc(sizeof(u32) * g_mesh_live_cap));
        g_mesh_live_gen = 0;
        if (!g_mesh_live) { g_mesh_live_cap = 0; return nullptr; }   // the per-instance test, as before
    }
    if (g_mesh_live_gen != gen || g_mesh_live_layout != g_comps.layout_version()) {
        u32 k = 0;
        for (u32 i = 0; i < count; ++i) if (!region_frozen(g_comps.instance_entity(T, i))) g_mesh_live[k++] = i;
        g_mesh_live_n = k;
        g_mesh_live_gen = gen;
        g_mesh_live_layout = g_comps.layout_version();
        ++g_mesh_live_builds;
    }
    *n = g_mesh_live_n;
    return g_mesh_live;
}
BLISS_EXPORT double bliss_mesh_live_stat(int which) { return which == 0 ? double(g_mesh_live_n) : double(g_mesh_live_builds); }
BLISS_EXPORT float* bliss_render_instances() {
    BLISS_PROF_SCOPE("render.build_instances");
    float alpha = float(g_engine.interp_alpha());
    if (alpha > 1.f) alpha = 1.f;
    // bucket instances by (mesh name index, material name index), first-seen order. A
    // scene that names no materials buckets by mesh alone, exactly as it always did.
    static i32 mesh_ids[DRAW_BUCKETS_MAX];
    static i32 mat_ids[DRAW_BUCKETS_MAX];
    static i32* bucket_of = nullptr;
    if (!bucket_of) bucket_of = static_cast<i32*>(std::calloc(RENDER_CAP, sizeof(i32)));
    static u32 bucket_n[DRAW_BUCKETS_MAX];
    u32 nmesh = 0;
    u32 n = g_comps.instance_count(u32(T_MESH));
    std::memset(bucket_n, 0, sizeof(bucket_n));
    // (mesh, material) -> bucket through a small open-addressed table (2026-11-28, docs/lighting.md ▸
    // Small props at scale): a large scene has a couple of hundred buckets, and a linear search per instance
    // over them was ~100 compares an instance. Buckets are still numbered in first-seen order.
    static constexpr u32 BH = 8192;                         // 4 × DRAW_BUCKETS_MAX: short probes
    static_assert(BH >= 4 * DRAW_BUCKETS_MAX && (BH & (BH - 1)) == 0, "the bucket hash: a power of two, 4x the buckets");
    static i32 bh_mesh[BH], bh_mat[BH], bh_val[BH];
    std::memset(bh_val, 0xff, sizeof(bh_val));              // -1: empty
    anim_begin_list();                       // the skinned instances' poses, rebuilt with the list
    attach_begin_list();                     // ...and what rides their sockets
    const bool regions = region_gate();      // a dormant region is not drawn (nor shadows anything)
    // ONLY THE AWAKE REGIONS' INSTANCES are visited (mesh_live_instances): the dense scene is 40k
    // meshes of which one region's ~2k can draw. In attach order, as the walk over every
    // instance was, so the buckets and the records are the same.
    u32 nlive = 0;
    const u32* live = regions ? mesh_live_instances(&nlive) : nullptr;
    const u32 nrun = live ? nlive : n;
    std::memset(bucket_of, 0xFF, sizeof(i32) * n);   // -1: not drawn
    u32 drops = 0;                                   // shown, but no bucket left for its (mesh, material)
    for (u32 k = 0; k < nrun; ++k) {
        const u32 i = live ? live[k] : k;
        i32 e = g_comps.instance_entity(u32(T_MESH), i);
        if (!g_entities.active_world(e) || (!live && regions && region_frozen(e))) continue;
        const auto* mr = static_cast<const MeshRendererState*>(
            g_comps.instance_state(u32(T_MESH), i));
        // NO INTERPOLATION HERE. This pass only COUNTS what goes in each
        // bucket; the second pass below writes the instances and interpolates
        // then. A copy of the lerp and the quaternion slerp-normalise used to
        // sit here as well, computing a pose into locals that nothing read —
        // dead work per mesh instance per frame, and the `pos` set-but-unused
        // warning was the compiler saying so.
        //
        // Mesh visibility is a FLAG now, not a distance the renderer judges.
        // Whoever owns the object decides (a game may swap a mesh for a sprite
        // as the camera pulls out).
        if (mr->shown > 500) {
            i32 bi = -1;
            u32 h = (u32(mr->mesh_idx) * 0x9E3779B1u ^ u32(mr->rt_material) * 0x85EBCA77u) >> 19;   // 13 bits (BH)
            for (;; h = (h + 1) & (BH - 1)) {
                if (bh_val[h] < 0) break;
                if (bh_mesh[h] == mr->mesh_idx && bh_mat[h] == mr->rt_material) { bi = bh_val[h]; break; }
            }
            if (bi < 0 && nmesh < DRAW_BUCKETS_MAX) {
                bi = i32(nmesh); mesh_ids[nmesh] = mr->mesh_idx; mat_ids[nmesh] = mr->rt_material; ++nmesh;
                bh_mesh[h] = mr->mesh_idx; bh_mat[h] = mr->rt_material; bh_val[h] = bi;
            }
            if (bi >= 0) {
                bucket_of[i] = bi;
                ++bucket_n[bi];
            } else ++drops;
        }
    }
    g_bucket_drops = drops;
    if (drops) {
        static bool said = false;
        if (!said) { said = true; std::fprintf(stderr, "[bliss] render: %u drawn instances turned away, all %u draw buckets taken (bliss_render_bucket_drops)\n", drops, DRAW_BUCKETS_MAX); }
    }
    // prefix sums → bucket starts
    static u32 bucket_start[DRAW_BUCKETS_MAX];
    u32 acc = 0;
    for (u32 m = 0; m < nmesh; ++m) { bucket_start[m] = acc; acc += bucket_n[m]; }
    g_rendered = int(acc);
    // second pass writes instances into their buckets
    static u32 cursor[DRAW_BUCKETS_MAX];
    std::memcpy(cursor, bucket_start, sizeof(u32) * nmesh);
    for (u32 k = 0; k < nrun; ++k) {
        const u32 i = live ? live[k] : k;
        if (bucket_of[i] < 0) continue;
        i32 e = g_comps.instance_entity(u32(T_MESH), i);
        const auto* mr = static_cast<const MeshRendererState*>(
            g_comps.instance_state(u32(T_MESH), i));
        const float* a = g_world_prev[i];
        const float* b = g_world_curr[i];
        float pos[3], quat[4];
        const bool framed = frame_moved(i, e);
        float raw[7];
        if (framed) { pose_floats(g_entities.world(e), raw); a = b = raw; }
        for (int k = 0; k < 3; ++k) pos[k] = a[k] + (b[k] - a[k]) * alpha;
        float dot = a[3]*b[3] + a[4]*b[4] + a[5]*b[5] + a[6]*b[6];
        float sign = dot < 0 ? -1.f : 1.f;
        float ql = 0;
        for (int k = 0; k < 4; ++k) {
            quat[k] = a[3+k] + (b[3+k]*sign - a[3+k]) * alpha;
            ql += quat[k]*quat[k];
        }
        ql = ql > 0 ? 1.0f / __builtin_sqrtf(ql) : 0;
        for (int k = 0; k < 4; ++k) quat[k] *= ql;
        { float nd[3]; if (nudge_of(e, nd)) for (int k = 0; k < 3; ++k) pos[k] += nd[k]; }   // world_render_nudge
        u32 slot = cursor[bucket_of[i]]++;
        write_instance_raw(g_instances + slot * INSTANCE_FLOATS, pos, quat,
                           float(mr->vis_scale) / 1000.f,
                           float(mr->rt_r) / 1000.f,
                           float(mr->rt_g) / 1000.f,
                           float(mr->rt_b) / 1000.f);
        // the record's spare float, packed: bit 0 casts shadows, the rest the variant
        // (advanced model; the simple model ignores it). Exact in a float up to 2^24.
        g_instances[slot * INSTANCE_FLOATS + 11] =
            float((mr->cast_shadows > 500 ? 1 : 0) + 2 * variant_bits(mr->variant));
        // the per-axis draw scale (1 = none), and the reserved float
        g_instances[slot * INSTANCE_FLOATS + 12] = float(mr->scale_x) / 1000.f;
        g_instances[slot * INSTANCE_FLOATS + 13] = float(mr->scale_y) / 1000.f;
        g_instances[slot * INSTANCE_FLOATS + 14] = float(mr->scale_z) / 1000.f;
        // the material regions' variants, each + 1 (0 = none), base 4096: exact in a float (< 2^24)
        g_instances[slot * INSTANCE_FLOATS + 15] = float(region_bits(mr->variant2) + 4096 * region_bits(mr->variant3));
        // …and, above 2048, which joint palette poses it (an Animator's: render_anim.inc)
        anim_pack(slot, e);
        attach_note_slot(e, slot);
    }
    attach_place_all();                      // the attached instances, at their targets' sockets
    // draw list
    int* w = g_draw_list + 1;
    int cmds = 0;
    for (u32 m = 0; m < nmesh && cmds < int(DRAW_BUCKETS_MAX); ++m) {
        if (!bucket_n[m]) continue;
        g_draw_mat[cmds] = mat_ids[m];
        *w++ = mesh_ids[m];
        *w++ = int(bucket_start[m]);
        *w++ = int(bucket_n[m]);
        ++cmds;
    }
    g_draw_list[0] = cmds;
    return g_instances;
}
BLISS_EXPORT int* bliss_render_draw_list() { return g_draw_list; }
BLISS_EXPORT float* bliss_render_instance_data() { return g_instances; }   // the last list's records, not built again
// floats per instance record in bliss_render_instances (16; it was 12 before the per-axis scale)
BLISS_EXPORT int bliss_render_instance_floats() { return int(INSTANCE_FLOATS); }
// Per draw command, the material's DataTable index (0 = the mesh's own), parallel to the
// draw list's triples. Read by the advanced lighting model and by the simple model's base map.
BLISS_EXPORT int* bliss_render_draw_materials() { return g_draw_mat; }
BLISS_EXPORT int bliss_draw_buckets_max() { return int(DRAW_BUCKETS_MAX); }
// the last instance list's shown mesh instances that found every draw bucket taken (0 = all drawn)
BLISS_EXPORT int bliss_render_bucket_drops() { return int(g_bucket_drops); }

#include "render_anim.inc"      // skeletal animation: the Animator and the poses' list
#include "render_attach.inc"    // ...and objects drawn at a joint or socket
// WHERE AN OBJECT WAS DRAWN THIS FRAME (tests: the smoothness probe, 2026-12-02): entity e's mesh
// instance record as bliss_render_instances left it (blended, then placed at its socket if it rides
// one), pos3 + quat4; NaN when e drew no mesh this frame. Reads presentation buffers only.
BLISS_EXPORT const float* bliss_render_drawn_pose(int e) {
    static float o[7];
    const i32 s = attach_slot_of(e);
    if (s < 0 || !g_instances) { for (float& v : o) v = __builtin_nanf(""); return o; }
    for (int k = 0; k < 7; ++k) o[k] = g_instances[usize(s) * INSTANCE_FLOATS + k];
    return o;
}
#include "render_quality.inc"    // graphics quality: the player's settings (presentation)
#include "render_atmo.inc"      // the day / season keys drive the sun the light list emits
#include "render_region_grade.inc"      // a region's grade: grades the day's ambient, exposure, fog
#include "render_lights.inc"
#include "render_fx.inc"        // flashes, gutters, directed bursts, heat shimmer (spells, magic)
#include "render_moment.inc"    // the grade (saturation, exposure, tint, edges, ghost) and the light wave
#include "render_outline.inc"    // a bright line round an object's silhouette
#include "render_stream.inc"     // which materials the drawn rooms need (texture streaming)

// A ROW IS WRITTEN WHEN ITS WORLD CHANGED (2026-11-27). Every frame this exported every object's
// pose and facing, a quaternion rotate each: 20,000 items in sleeping rooms, every frame, for the
// same numbers. Each row remembers the compose stamp it was written at (EntityPool::world_stamp;
// generation too, so a reused slot is rewritten); a row whose object's world has not changed
// since is left as it is. Presentation only.
// what the view last caught up to (EntityPool ▸ THE CHANGE LOG): the log position, the tree's
// structure and the high index; g_view_walks / g_view_logged count the two ways (bliss_view_stat)
static u64 g_view_log = 0;
static u32 g_view_ver = 0, g_view_hi = 0;
static bool g_view_primed = false;
static u64 g_view_walks = 0, g_view_logged = 0;
static void entity_view_row(u32 i);
BLISS_EXPORT float* bliss_entity_view() {
    BLISS_PROF_SCOPE("view.export_entities");
    const u32 hi = g_entities.high_index();
    const u64 nc = g_entities.change_count();
    if (!g_full_walks && g_view_primed && g_entities.structure_version() == g_view_ver && hi == g_view_hi &&
        nc - g_view_log <= EntityPool::CHANGE_LOG) {
        // only what a compose changed since the last look: the row's own stamp check below
        // makes a doubly-logged object cost one compare
        for (u64 k = g_view_log; k < nc; ++k) {
            const i32 e = g_entities.changed_at(k);
            if (e > 0 && u32(e) < hi) entity_view_row(u32(e));
        }
        ++g_view_logged;
    } else {
        for (u32 i = 0; i < hi; ++i) entity_view_row(i);
        ++g_view_walks;
    }
    g_view_log = nc; g_view_ver = g_entities.structure_version(); g_view_hi = hi; g_view_primed = true;
    return g_entity_view;
}
BLISS_EXPORT double bliss_view_stat(int which) { return double(which == 0 ? g_view_logged : g_view_walks); }
// TESTS ONLY (tests/e2e_web_perf.js): 1 = every "only what changed" path takes the full walk it
// replaced (g_full_walks), so a page can hold the two to the same bytes. Presentation and memo
// paths only; the tick hash is the same either way (bliss_smoke --web-perf proves it).
BLISS_EXPORT void bliss_set_full_walks(int on) { g_full_walks = on != 0; }
static void entity_view_row(u32 i) {
    static constexpr Vec3fp LOCAL_FORWARD = { fp_zero, fp_zero, fp::from_int(-1) };
    {
        float* o = g_entity_view + i * 10;
        if (!g_entities.alive(i32(i))) {
            if (g_view_stamp[i] != 0xFFFFFFFFu) { std::memset(o, 0, sizeof(float) * 10); g_view_stamp[i] = 0xFFFFFFFFu; }
            return;
        }
        const u32 stamp = g_entities.world_stamp(i32(i));
        const u16 gen = g_entities.generation(i32(i));
        if (stamp && g_view_stamp[i] == stamp && g_view_gen[i] == gen) return;
        g_view_stamp[i] = stamp;
        g_view_gen[i] = gen;
        const Transform& w = g_entities.world(i32(i));
        Vec3fp fwd = q_rotate(w.rot, LOCAL_FORWARD);
        o[0] = w.pos.x.to_float_presentation_only();
        o[1] = w.pos.y.to_float_presentation_only();
        o[2] = w.pos.z.to_float_presentation_only();
        o[3] = fwd.x.to_float_presentation_only();
        o[4] = fwd.y.to_float_presentation_only();
        o[5] = fwd.z.to_float_presentation_only();
        o[6] = w.rot.x.to_float_presentation_only();
        o[7] = w.rot.y.to_float_presentation_only();
        o[8] = w.rot.z.to_float_presentation_only();
        o[9] = w.rot.w.to_float_presentation_only();
    }
}

// ---- BlissUI exports (unchanged surface) ------------------------------------
BLISS_EXPORT int  bliss_ui_add(int parent, int type) { return g_uisys.add(parent, type); }
BLISS_EXPORT void bliss_ui_remove(int node) { g_uisys.remove(node); }
BLISS_EXPORT void bliss_ui_clear() { g_uisys.clear(); }
BLISS_EXPORT int  bliss_ui_count() {
    if (g_uisys.count() == 0) g_uisys.solve(g_ui_vw, g_ui_vh);
    return g_uisys.count();
}
BLISS_EXPORT int  bliss_ui_alive(int n) { return g_uisys.valid(n) ? 1 : 0; }
BLISS_EXPORT int  bliss_ui_parent(int n) { return g_uisys.parent_of(n); }
BLISS_EXPORT int  bliss_ui_type(int n) { return g_uisys.type_of(n); }
BLISS_EXPORT float bliss_ui_get(int n, int f) { return g_uisys.get(n, f); }
BLISS_EXPORT void bliss_ui_set(int n, int f, float v) { g_uisys.set(n, f, v); }
BLISS_EXPORT void bliss_ui_set_text(const char* s, int n) { g_uisys.set_text(n, s); }
BLISS_EXPORT const char* bliss_ui_text(int n) { return g_uisys.text_of(n); }
// A UiText node's font family ("" = the UI font): project fonts (docs/project-json.md ▸ Fonts)
// the player's UI scale, for the shell to keep and restore (world_ui_set_scale)
BLISS_EXPORT void bliss_ui_set_player_scale(float s) { g_uisys.set_player_scale(s); }
BLISS_EXPORT float bliss_ui_player_scale() { return g_uisys.player_scale(); }
BLISS_EXPORT void bliss_ui_set_font(const char* s, int n) { g_uisys.set_font(n, s); }
BLISS_EXPORT const char* bliss_ui_font(int n) { return g_uisys.font_of(n); }
BLISS_EXPORT float bliss_ui_text_width(int n) { return g_uisys.text_width(n); }   // reference px, as drawn
// Bumped whenever any live label changes. A shell that caches decoded strings
// must drop its cache when this moves — see UiSystem::text_rev.
BLISS_EXPORT int bliss_ui_text_rev() { return int(g_uisys.text_rev()); }
// ---- RICH TEXT (UiRichText; engine/ui/rich_text.h) -------------------------------------
// The text itself goes through bliss_ui_set_text / bliss_ui_text like a label's. A shell draws a
// rich node's CURRENT PAGE from three tables, cached by bliss_ui_rich_rev (it bumps on every
// re-layout) and the page:
//   plain   the text without markup (bytes; fragments index it)
//   styles  stride bliss_ui_rich_style_stride(): family index, size (reference px), weight,
//           italic, underline, r, g, b, a, letter spacing (em); bliss_ui_rich_family(n, i) names the family
//   frags   stride bliss_ui_rich_frag_stride(): x, y (BASELINE), w (reference px from the
//           node's rect, times bliss_ui_rich_scale(n)), style, start, len, flags (1 drop cap,
//           2 draw a hyphen after), line
enum { RICH_STYLE_STRIDE = 10, RICH_FRAG_STRIDE = 8 };
static std::vector<float> g_rich_out;
BLISS_EXPORT int bliss_ui_rich_style_stride() { return RICH_STYLE_STRIDE; }
BLISS_EXPORT int bliss_ui_rich_frag_stride() { return RICH_FRAG_STRIDE; }
BLISS_EXPORT int bliss_ui_rich_rev(int n) { return int(g_uisys.rich_rev(n)); }
BLISS_EXPORT int bliss_ui_rich_page_count(int n) { return g_uisys.rich_page_count(n); }
BLISS_EXPORT int bliss_ui_rich_page(int n) { return g_uisys.rich_page(n); }
BLISS_EXPORT void bliss_ui_rich_set_page(int n, int p) { g_uisys.rich_set_page(n, p); }
BLISS_EXPORT int bliss_ui_rich_page_of_byte(int n, int b) { return g_uisys.rich_page_of_byte(n, b); }
BLISS_EXPORT int bliss_ui_rich_page_start(int n, int p) { return g_uisys.rich_page_start(n, p); }
BLISS_EXPORT float bliss_ui_rich_scale(int n) {
    const auto* rt = g_uisys.valid(n) ? static_cast<const RectTransformState*>(g_comps.state_c(u32(g_uisys.type_rect()), n)) : nullptr;
    return rt && rt->scale > 0.f ? rt->scale : 1.f;
}
BLISS_EXPORT const char* bliss_ui_rich_plain(int n) { const RichLayout* L = g_uisys.rich_layout_of(n); return L ? L->plain.c_str() : ""; }
BLISS_EXPORT int bliss_ui_rich_plain_len(int n) { const RichLayout* L = g_uisys.rich_layout_of(n); return L ? int(L->plain.size()) : 0; }
BLISS_EXPORT int bliss_ui_rich_style_count(int n) { const RichLayout* L = g_uisys.rich_layout_of(n); return L ? int(L->styles.size()) : 0; }
BLISS_EXPORT const float* bliss_ui_rich_styles(int n) {
    g_rich_out.clear();
    if (const RichLayout* L = g_uisys.rich_layout_of(n))
        for (const RichStyle& st : L->styles)
            g_rich_out.insert(g_rich_out.end(), { float(st.family), st.size, float(st.weight), st.italic ? 1.f : 0.f,
                                                   st.underline ? 1.f : 0.f, st.r, st.g, st.b, st.a, st.spacing });
    return g_rich_out.data();
}
BLISS_EXPORT const char* bliss_ui_rich_family(int n, int i) {
    const RichLayout* L = g_uisys.rich_layout_of(n);
    return (L && i >= 0 && i < int(L->families.size())) ? L->families[usize(i)].c_str() : "";
}
// the CURRENT page's fragments (valid until the next bliss_ui_rich_* call that returns a table)
BLISS_EXPORT int bliss_ui_rich_frag_count(int n) {
    const RichLayout* L = g_uisys.rich_layout_of(n);
    const int p = g_uisys.rich_page(n);
    if (!L || p < 0 || p >= int(L->pages.size())) return 0;
    return L->pages[usize(p)].frag_end - L->pages[usize(p)].frag_begin;
}
BLISS_EXPORT const float* bliss_ui_rich_frags(int n) {
    g_rich_out.clear();
    const RichLayout* L = g_uisys.rich_layout_of(n);
    const int p = g_uisys.rich_page(n);
    if (L && p >= 0 && p < int(L->pages.size()))
        for (int k = L->pages[usize(p)].frag_begin; k < L->pages[usize(p)].frag_end; ++k) {
            const RichFrag& f = L->frags[usize(k)];
            g_rich_out.insert(g_rich_out.end(), { f.x, f.y, f.w, float(f.style), float(f.start), float(f.len),
                                                   float(f.flags), float(f.line) });
        }
    return g_rich_out.data();
}
// AN INLINE ICON (<icon=NAME scale= tint=>; a fragment flagged 4): its sprite name, and 1 when it is drawn in the
// text colour, by the fragment's start byte ("" / 0 when there is none)
BLISS_EXPORT const char* bliss_ui_rich_icon_name(int n, int byte) {
    const RichLayout* L = g_uisys.rich_layout_of(n);
    const RichIcon* ic = L ? L->icon_at(byte) : nullptr;
    return ic ? ic->name.c_str() : "";
}
BLISS_EXPORT int bliss_ui_rich_icon_tint(int n, int byte) {
    const RichLayout* L = g_uisys.rich_layout_of(n);
    const RichIcon* ic = L ? L->icon_at(byte) : nullptr;
    return ic && ic->tint ? 1 : 0;
}
// fonts changed (a web font finished loading): measure and lay everything out again
BLISS_EXPORT void bliss_ui_rich_invalidate() { g_uisys.rich_invalidate(); }
// a NAMED STYLE (rich_text.h); "" attrs removes it
BLISS_EXPORT void bliss_ui_text_style(const char* name, const char* attrs) { g_uisys.define_text_style(name, attrs); }
BLISS_EXPORT void bliss_ui_set_event(const char* s, int n) { g_uisys.set_event(n, s); }
BLISS_EXPORT const char* bliss_ui_event(int n) { return g_uisys.event_of(n); }
// The UiImage TEXTURE name, same shape as the label and event doors above
// (string first, so ccall's 'string' argument lands where Emscripten puts it).
BLISS_EXPORT void bliss_ui_set_image(const char* s, int n) { g_uisys.set_image(n, s); }
BLISS_EXPORT const char* bliss_ui_image(int n) { return g_uisys.image_of(n); }
BLISS_EXPORT int bliss_ui_pointer_move(float x, float y) {
    return g_uisys.pointer_move(x, y) ? 1 : 0;
}
BLISS_EXPORT int bliss_ui_pointer_button(int down, float x, float y) {
    return g_uisys.pointer_button(down != 0, x, y) ? 1 : 0;
}
BLISS_EXPORT int bliss_ui_pointer_over() { return g_uisys.pointer_over() ? 1 : 0; }
// LINKS, the shell's half (UiSystem ▸ LINKS): right after bliss_ui_pointer_button(0, ..) in the same pointer handler, the
// link that release clicked, once ("" none), for the shell to open; and whether a link is under the pointer (its node)
BLISS_EXPORT const char* bliss_ui_link_take() { const char* v = g_uisys.take_link_open(); return v ? v : ""; }
BLISS_EXPORT int bliss_ui_link_hovered() { return g_uisys.link_hovered(); }
BLISS_EXPORT const char* bliss_ui_link_last() { return g_uisys.link_last(); }   // (the last clicked link's value: tools and tests)
// Escape, offered to the game first (world_set_escape_handler): 1 = the game
// used it (closed a window of its own), so the shell must not open its menu.
namespace game { int world_escape_offer(); }
BLISS_EXPORT int bliss_game_escape() { return game::world_escape_offer(); }
// ---- services a game's screens call: the shell side (game.html drains these) ----
BLISS_EXPORT int bliss_sim_held() { return g_sim_held ? 1 : 0; }
// the game's world_set_sim_paused, for a shell or a test (a joiner's hold is refused the same way)
BLISS_DEV_EXPORT void bliss_set_sim_paused(int on) { game::world_set_sim_paused(on != 0); }
// a joiner's shell: the host has held (1) or released (0) its sim (bliss_net.js 'pause'). A pause
// holds only alone, so a host with joiners never holds; kept for a host that still says so.
BLISS_EXPORT void bliss_net_shell_host_paused(int on) { g_net_host_paused = on != 0; }
// the host's shell: how many joiners it is bringing in (a package sent, not yet in the roster).
// Anyone arriving releases a hold made alone at once, so the world in the package runs on.
BLISS_EXPORT void bliss_net_shell_arriving(int n) {
    g_net_shell_arriving = n > 0 ? n : 0;
    net_release_hold_if_shared();
}
BLISS_EXPORT int bliss_sim_hold_allowed() { return game::world_sim_hold_allowed() ? 1 : 0; }
BLISS_EXPORT int bliss_net_host_paused() { return game::world_net_host_paused() ? 1 : 0; }
BLISS_EXPORT int bliss_net_leave_reason(int slot) { return game::world_net_leave_reason(slot); }
// THE PAGE (2026-11-28): the player shell says when the tab is hidden or shown, and when the
// player asks it for a save (game_registry.h ▸ the page). Between frames only; this peer only.
static bool g_page_hidden = false;
// the last PAGE_SAVE_ASKED: the game's answer (0 none, 1 saved, 2 nothing to save, -1 not saved), and whether a
// write it made was refused or failed (bliss_page_save_result)
static int g_page_save_answer = 0;
static std::string g_page_save_why;
static bool g_page_write_refused = false, g_page_write_failed = false, g_build_gone = false;
BLISS_EXPORT void bliss_build_gone_feed() { g_build_gone = true; }
// may a message offer to save? Not without a hook to answer it, nor where saves are refused (a joiner's world is the
// host's: world_net_may_save)
BLISS_EXPORT int bliss_page_save_offered() { return game::game_page_hook_count() > 0 && game::world_net_may_save() ? 1 : 0; }
// the shell's page events: 1 hidden, 2 visible (game::GamePageEvent; a save asked for: bliss_page_save_asked)
BLISS_EXPORT void bliss_page_event(int ev) {
    if (ev == game::PAGE_HIDDEN) g_page_hidden = true;
    else if (ev == game::PAGE_VISIBLE) g_page_hidden = false;
    game::game_page_event(ev);
}
// PAGE_SAVE_ASKED: the player pressed save on a message of the shell's
BLISS_EXPORT void bliss_page_save_asked() {
    g_page_save_answer = 0; g_page_save_why.clear();
    g_page_write_refused = g_page_write_failed = false;
    game::game_page_event(game::PAGE_SAVE_ASKED);
}
BLISS_EXPORT const char* bliss_page_save_why() { return g_page_save_why.c_str(); }
BLISS_EXPORT int bliss_shell_req_count() { return g_req_count; }
BLISS_EXPORT int bliss_shell_req_kind(int i) { return (i >= 0 && i < g_req_count) ? g_reqs[i].kind : 0; }
BLISS_EXPORT int bliss_shell_req_arg(int i) { return (i >= 0 && i < g_req_count) ? g_reqs[i].arg : 0; }
BLISS_EXPORT const char* bliss_shell_req_text(int i) { return (i >= 0 && i < g_req_count) ? g_reqs[i].text : ""; }
BLISS_EXPORT void bliss_shell_req_clear() { g_req_count = 0; }
// the file store, for the shell: what changed (to write to IndexedDB), and loading it back at boot
BLISS_EXPORT int bliss_files_total() { return int(g_files.size()); }
BLISS_EXPORT int bliss_file_dirty(int i) { return (i >= 0 && i < int(g_files.size()) && g_files[i].dirty) ? (g_files[i].deleted ? 2 : 1) : 0; }
BLISS_EXPORT const char* bliss_file_name_at(int i) { return (i >= 0 && i < int(g_files.size())) ? g_files[i].name.c_str() : ""; }
BLISS_EXPORT const unsigned char* bliss_file_data_at(int i) { return (i >= 0 && i < int(g_files.size()) && !g_files[i].data.empty()) ? g_files[i].data.data() : nullptr; }
BLISS_EXPORT int bliss_file_size_at(int i) { return (i >= 0 && i < int(g_files.size())) ? int(g_files[i].data.size()) : 0; }
BLISS_EXPORT void bliss_files_clean() {          // after the shell wrote them: dirty -> clean, deleted -> gone
    std::vector<FileRec> keep;
    for (auto& f : g_files) if (!f.deleted) { f.dirty = false; keep.push_back(std::move(f)); }
    g_files.swap(keep);
}
BLISS_EXPORT unsigned char* bliss_file_load_begin(const char* name, int len) {   // boot: the shell copies stored bytes in
    if (!name || len < 0) return nullptr;
    FileRec* f = file_find(name);
    if (!f) { g_files.push_back(FileRec{}); f = &g_files.back(); f->name = name; }
    f->data.assign(size_t(len), 0); f->dirty = false; f->deleted = false;
    return f->data.empty() ? nullptr : f->data.data();
}
BLISS_EXPORT void bliss_bus_mirror(int bus, float v) { if (bus >= 0 && bus < 6) g_bus[bus] = v; }
BLISS_EXPORT float bliss_bus_value(int bus) { return (bus >= 0 && bus < 6) ? g_bus[bus] : 1.f; }
BLISS_EXPORT void bliss_actions_mirror_clear() { g_action_m_count = 0; }
BLISS_EXPORT void bliss_actions_mirror_add(const char* name, const char* label, const char* key, const char* pad) {
    if (g_action_m_count >= 128 || !name) return;
    ActionMirror& a = g_actions_m[g_action_m_count++];
    std::strncpy(a.name, name, sizeof(a.name) - 1); a.name[sizeof(a.name) - 1] = 0;
    std::strncpy(a.label, label ? label : "", sizeof(a.label) - 1); a.label[sizeof(a.label) - 1] = 0;
    std::strncpy(a.key, key ? key : "", sizeof(a.key) - 1); a.key[sizeof(a.key) - 1] = 0;
    std::strncpy(a.pad, pad ? pad : "", sizeof(a.pad) - 1); a.pad[sizeof(a.pad) - 1] = 0;
}
BLISS_EXPORT void bliss_capture_done() { g_capturing = false; }
// A wheel over a scroll viewport. 1 = consumed, so the shell knows not to hand
// the same gesture to the camera. Offered to the UI FIRST, exactly as the
// pointer is.
// a finger dragging a list: the scroll viewport under (x, y) moves with it; 0, 0 asks whether there is one
BLISS_EXPORT int bliss_ui_pan(float x, float y, float dx, float dy) { return g_uisys.pan(x, y, dx, dy) ? 1 : 0; }
BLISS_EXPORT int bliss_ui_wheel(float x, float y, float dx, float dy) {
    return g_uisys.wheel(x, y, dx, dy) ? 1 : 0;
}
// Content size MEASURED at the last solve, reference px, axis 0 = x, 1 = y.
// Never authored: it is the union of the child rects, so a list that grows a
// row scrolls a row further with nothing else to edit.
BLISS_EXPORT float bliss_ui_content(int n, int axis) {
    return g_uisys.content_size(n, axis);
}
static char g_ui_event_buf[24];
BLISS_EXPORT const char* bliss_ui_poll_event() {
    if (!g_uisys.poll_event(g_ui_event_buf, sizeof(g_ui_event_buf)))
        g_ui_event_buf[0] = 0;
    return g_ui_event_buf;
}
// ---- keyboard focus and text entry -----------------------------------------
// A shell asks bliss_ui_focus() before it decides what a keystroke means: with
// a field focused, a letter is a character and not a game binding. One integer,
// and it is the whole routing contract.
BLISS_EXPORT int  bliss_ui_focus() { return g_uisys.focus(); }
BLISS_EXPORT void bliss_ui_set_focus(int n) { g_uisys.set_focus(n); }
// An EDITING key (UiKey, engine/ui/ui.h) — never a printable character; those
// arrive through bliss_ui_insert_text so a typed letter, a paste and an IME
// commit all travel one road. 1 = consumed, and a consumed key must not also
// reach the game.
BLISS_EXPORT int bliss_ui_key(int code, int shift, int ctrl) {
    return g_uisys.key(code, shift != 0, ctrl != 0) ? 1 : 0;
}
BLISS_EXPORT int bliss_ui_insert_text(const char* s) {
    return g_uisys.insert_text(s) ? 1 : 0;
}
// The selected substring, so a shell can implement copy and cut. The clipboard
// stays the shell's: asking a browser for clipboard permission is not the
// engine's business, and a native host would answer differently anyway.
// (Unbounded: a text area's selection can be pages.)
static std::string g_ui_sel_buf;
BLISS_EXPORT const char* bliss_ui_selection() {
    g_uisys.selection_string(g_ui_sel_buf);
    return g_ui_sel_buf.c_str();
}
// Caret placement from a CLICK needs text metrics and the engine has no font,
// so the shell measures its own glyphs and says where the caret goes. extend
// keeps the anchor, which is a drag-select.
BLISS_EXPORT void bliss_ui_set_caret(int n, int byte_index, int extend) {
    g_uisys.set_caret(n, byte_index, extend != 0);
}
BLISS_EXPORT int bliss_ui_caret(int n) { return g_uisys.caret_of(n); }
// THE TEXT AREA (UiTextArea, ui.h) as laid out at the last solve, for a shell to draw:
//   [0] line count (-1: not a laid-out text area)  [1] line height  [2] inset  [3] scroll
//   [4] content height  [5] caret x  [6] caret top  [7] text size, in the node's layout px
//   then per line: its start and end byte in bliss_ui_text (end excludes its '\n')
static std::vector<float> g_ta_buf;
BLISS_EXPORT float* bliss_ui_text_area(int n) {
    g_ta_buf.assign(8, 0.f);
    if (!g_uisys.text_area_metrics(n, g_ta_buf.data())) { g_ta_buf[0] = -1.f; return g_ta_buf.data(); }
    if (const TaLayout* L = g_uisys.text_area_layout(n))
        for (const TaLine& ln : L->lines) { g_ta_buf.push_back(float(ln.start)); g_ta_buf.push_back(float(ln.end)); }
    return g_ta_buf.data();
}
// A press or drag on a text area (screen px): the caret goes under it; extend = a drag-select.
BLISS_EXPORT void bliss_ui_text_area_hit(int n, float x, float y, int extend) {
    g_uisys.text_area_hit(n, x, y, extend != 0);
}
BLISS_EXPORT const char* bliss_ui_placeholder(int n) {
    return g_uisys.placeholder_of(n);
}

BLISS_EXPORT int bliss_ui_find(const char* ev) { return g_uisys.find_by_event(ev); }
BLISS_EXPORT float bliss_ui_rect(int n, int k) {
    const float* r = g_uisys.rect_of(n);
    return (r && k >= 0 && k < 4) ? r[k] : 0;
}
// UI nodes ARE scene objects: enumerate them in solved (draw) order.
BLISS_EXPORT int bliss_ui_at(int i) { return g_uisys.at(i); }
static int g_ui_draw_count = 0;
BLISS_EXPORT float* bliss_ui_draw_list() {
    g_uisys.solve(g_ui_vw, g_ui_vh);
    g_ui_draw_count = g_ui_draw ? g_uisys.build_draw_list(g_ui_draw, g_uisys.max_nodes()) : 0;
    return g_ui_draw;
}
BLISS_EXPORT int bliss_ui_draw_count() { return g_ui_draw_count; }
// The stride, ASKED FOR rather than assumed. Both shells walk this buffer, and
// both used to carry their own literal 23 — so the frame the draw list grew a
// column (text weight) every label in both of them read a neighbour's byte.
// The sprite buffer learned this lesson first; see e2e_rts's stride assertions.
BLISS_EXPORT int bliss_ui_draw_stride() { return UI_DRAW_FLOATS; }
BLISS_EXPORT const char* bliss_ui_schema_json() { return ui_schema_json(); }
// Live labels live in the components' runtime buffers so per-frame text
// churn never grows the scene's string table. Serializers call this first
// to publish them into the authored (serialized) string fields — the C++
// .bsb and snapshot writers do it internally; the editor's XML writer calls it.
BLISS_EXPORT void bliss_ui_sync_strings() { g_uisys.intern_strings(); }

// ---- misc -------------------------------------------------------------------
BLISS_EXPORT void bliss_set_profiling(int on) {
    Profiler::instance().enabled = (on != 0);
}
BLISS_EXPORT int bliss_profiling() { return Profiler::instance().enabled ? 1 : 0; }

// ---- frame capture ----------------------------------------------------------
// The profiler's per-frame ring, read back as a flat float buffer — same
// contract as the render buffers: C++ emits binary, JS walks it blind. An
// EMA cannot show a stutter; this can, because it keeps every frame.
//
// Record layout, `bliss_capture_stride()` floats per frame, oldest first:
//   [0] frame number   [1] sim tick   [2] dt_ms   [3] cost_ms
//   [4] t_ms — start time RELATIVE to bliss_capture_origin_ms() (≤ 0)
//   then per zone i:  [5 + i*2] calls,  [5 + i*2 + 1] ms
// Zone i is named by bliss_capture_zone_name(i); the zone table only ever
// grows, so an older frame simply reads 0 for a zone that had not registered
// yet. Times are relative because a float holds a duration exactly and a
// clock reading (millions of ms into a session) does not.
static float g_capture_buf[Profiler::CAPTURE_FRAMES * (5 + Profiler::MAX_ZONES * 2)];
static double g_capture_origin_ms = 0.0;

BLISS_EXPORT int bliss_capture_zone_count() {
    return int(Profiler::instance().zone_count());
}
BLISS_EXPORT const char* bliss_capture_zone_name(int i) {
    return Profiler::instance().zone_name(u32(i < 0 ? 0 : i));
}
BLISS_EXPORT int bliss_capture_frames_available() {
    return int(Profiler::instance().captured_frames());
}
BLISS_EXPORT int bliss_capture_stride() {
    return 5 + int(Profiler::instance().zone_count()) * 2;
}
BLISS_EXPORT float* bliss_capture_buffer() { return g_capture_buf; }
BLISS_EXPORT double bliss_capture_origin_ms() { return g_capture_origin_ms; }
BLISS_EXPORT void bliss_capture_clear() { Profiler::instance().capture_clear(); }

// Fill the buffer with the most recent `max_frames`, OLDEST FIRST (reading
// order is timeline order). Returns the frame count written.
BLISS_EXPORT int bliss_capture_read(int max_frames) {
    Profiler& p = Profiler::instance();
    u32 have = p.captured_frames();
    u32 want = max_frames <= 0 ? have : u32(max_frames);
    if (want > have) want = have;
    if (want > Profiler::CAPTURE_FRAMES) want = Profiler::CAPTURE_FRAMES;
    const u32 zn = p.zone_count();
    const u32 stride = 5 + zn * 2;

    static u16 calls[Profiler::MAX_ZONES];
    static float ms[Profiler::MAX_ZONES];
    ProfFrame newest;
    g_capture_origin_ms = p.capture_frame(0, newest, nullptr, nullptr)
        ? newest.start_ms : 0.0;

    for (u32 k = 0; k < want; ++k) {
        // age counts back from the newest; write oldest first
        ProfFrame f;
        if (!p.capture_frame(want - 1 - k, f, calls, ms)) break;
        float* o = g_capture_buf + k * stride;
        o[0] = float(f.frame);
        o[1] = float(f.tick);
        o[2] = f.dt_ms;
        o[3] = f.cost_ms;
        o[4] = float(f.start_ms - g_capture_origin_ms);
        for (u32 z = 0; z < zn; ++z) {
            o[5 + z * 2] = float(calls[z]);
            o[5 + z * 2 + 1] = ms[z];
        }
    }
    return int(want);
}

// The engine's own clock, so a JS-side capture can put its timings on the
// SAME timeline as the engine's zones instead of guessing at the offset.
BLISS_EXPORT double bliss_now_ms() { return prof_now_ms(); }
BLISS_EXPORT double bliss_benchmark(int frames) {
    double t0 = prof_now_ms();
    for (int i = 0; i < frames; ++i) bliss_frame(16.6667);
    double ms = prof_now_ms() - t0;
    std::printf("[bliss] benchmark: %d frames in %.1f ms (%.0f fps uncapped)\n",
                frames, ms, 1000.0 * frames / ms);
    return ms;
}

BLISS_EXPORT const char* bliss_stats_json() {
    EngineStats st;
    g_engine.get_stats(st);
    int n = std::snprintf(g_stats_json, sizeof(g_stats_json),
        "{\"version\":\"%d.%d\",\"arena_total\":%zu,\"frame\":%llu,"
        "\"sim_tick\":%llu,\"last_frame_ms\":%.2f,\"frame_cost_ms\":%.4f,"
        "\"last_cost_ms\":%.4f,\"captured_frames\":%u,"
        "\"objects\":%u,\"state_hash\":\"%08x%08x\",\"prof_enabled\":%d,"
        "\"net\":{\"active\":%d,\"players\":%d,\"waiting\":%u,\"desync\":%d,"
        "\"in\":%u,\"out\":%u,\"drops\":%u},\"heaps\":[",
        BLISS_VERSION_MAJOR, BLISS_VERSION_MINOR,
        st.arena_total, (unsigned long long)st.frame_number,
        (unsigned long long)st.sim_tick, st.last_frame_ms, st.frame_cost_ms,
        st.last_cost_ms, st.captured_frames,
        g_entities.object_count(),
        unsigned(g_state_hash >> 32), unsigned(g_state_hash),
        Profiler::instance().enabled ? 1 : 0,
        g_net.active() ? 1 : 0, int(g_net.config().player_count),
        unsigned(g_net.waiting_tick()), int(g_net.desync_tick()),
        g_net.packets_in(), g_net.packets_out(), g_net.drops());
    // never past the end: snprintf returns what it WOULD have written, and an n past the buffer
    // made every later size (sizeof - n, unsigned) huge, so the next write ran off the end
    const int CAP = int(sizeof(g_stats_json));
    auto clamp = [&] { if (n < 0) n = 0; if (n > CAP - 1) n = CAP - 1; };
    clamp();
    for (int i = 0; i < Heaps::HEAP_COUNT; ++i) {
        const HeapStats& h = st.heaps[i];
        n += std::snprintf(g_stats_json + n, sizeof(g_stats_json) - n,
            "%s{\"name\":\"%s\",\"capacity\":%zu,\"used\":%zu,"
            "\"high_water\":%zu,\"allocs\":%u}",
            i ? "," : "", h.name, h.capacity, h.used, h.high_water, h.alloc_count);
        clamp();
    }
    n += std::snprintf(g_stats_json + n, sizeof(g_stats_json) - n, "],\"prof\":[");
    clamp();
    ProfZoneStat zones[Profiler::MAX_ZONES];
    u32 zn = Profiler::instance().snapshot(zones, Profiler::MAX_ZONES);
    // a zone goes in whole or not at all, with room kept for the close: what did not fit is counted
    u32 dropped = 0;
    char one[192];
    for (u32 i = 0; i < zn; ++i) {
        const int m = std::snprintf(one, sizeof(one), "%s{\"name\":\"%s\",\"calls\":%u,\"ms\":%.4f}",
                                    i ? "," : "", zones[i].name, zones[i].calls, zones[i].total_ms);
        if (m < 0 || m >= int(sizeof(one)) || n + m + 32 >= CAP) { dropped = zn - i; break; }
        std::memcpy(g_stats_json + n, one, usize(m));
        n += m;
    }
    std::snprintf(g_stats_json + n, usize(CAP - n), "],\"prof_dropped\":%u}", dropped);
    return g_stats_json;
}

// ---- game world API (game/world_api.h) --------------------------------------
namespace game {
bliss::EntityPool& W_entities() { return g_entities; }
bliss::ComponentSystem& W_comps() { return g_comps; }
bliss::DataTable& W_table() { return g_table; }
void world_cmd_game(int op, int e, int a, int b, int c, int d) {
    bliss_cmd_game(op, e, a, b, c, d);
}
void world_audio_play(int e) {
    auto* a = static_cast<AudioSourceState*>(g_comps.state(u32(T_AUDIO), e));
    if (!a || !g_entities.active_world(e)) return;
    a->playing = 1000;
    audio_emit(e, a);
}
void world_audio_stop(int e) {
    auto* a = static_cast<AudioSourceState*>(g_comps.state(u32(T_AUDIO), e));
    if (!a) return;
    a->playing = 0;
    audio_emit_stop(e);          // and TELL the shell, or the voice plays on
}
void world_audio_play_fade(int e, int fade_ms) {
    auto* a = static_cast<AudioSourceState*>(g_comps.state(u32(T_AUDIO), e));
    if (!a || !g_entities.active_world(e)) return;
    a->playing = 1000;
    audio_emit(e, a, fade_ms > 0 ? float(fade_ms) / 1000.f : 0.f);
}
void world_audio_stop_fade(int e, int fade_ms) {
    auto* a = static_cast<AudioSourceState*>(g_comps.state(u32(T_AUDIO), e));
    if (!a) return;
    a->playing = 0;              // stopped NOW as far as anyone asks; only the sound tails off
    audio_emit_stop(e, fade_ms > 0 ? float(fade_ms) / 1000.f : 0.f);
}
// LIVE VOLUME (G2): the voice's own gain, ramped; remembered as the source's volume from
// here on (a replay, or the next play, starts at it) until set again. The authored
// `volume` field is untouched.
void world_audio_set_volume(int e, int vol_milli, int ramp_ms) {
    auto* a = static_cast<AudioSourceState*>(g_comps.state(u32(T_AUDIO), e));
    if (!a) return;
    const i32 v = vol_milli < 0 ? 0 : vol_milli > 1000 ? 1000 : vol_milli;
    a->live_volume = v + 1;                  // stored +1: 0 is "unset" (see the struct)
    float* o = audio_slot();
    if (!o) return;
    o[0] = float(e);
    o[2] = float(v) / 1000.f;
    o[8] = AUDIO_OP_VOLUME;
    o[9] = ramp_ms > 0 ? float(ramp_ms) / 1000.f : 0.f;
    ++g_audio_event_count;
}
// FIRE-AND-FORGET (G10): a clip at a point, with no object. Allocates NOTHING in the sim —
// no entity, no component, no data-table string (the name rides in the event's own slot) —
// so a game may call it from a tick, a frame hook or a peer-local effect without shifting
// any id another peer will agree on. Positions in milli world units.
// a positioned clip is IN the room whose box holds its point (unpositioned: no room)
static i32 audio_clip_region(bool spatial, int xm, int ym, int zm) {
    return spatial ? region_at_point(Vec3fp{ fp::from_ratio(xm, 1000), fp::from_ratio(ym, 1000),
                                             fp::from_ratio(zm, 1000) }) : -1;
}
// the fields a named clip's record carries, one-shot or loop
static void audio_clip_fill(float* o, i32 region, int bus, bool spatial, int xm, int ym, int zm,
                            int vol, int pitch, int ref_m, int max_m, int rolloff) {
    o[18] = float(region);
    o[0] = -1.f;
    o[2] = float(vol < 0 ? 0 : vol > 1000 ? 1000 : vol) / 1000.f;
    o[3] = float(pitch < 250 ? 250 : pitch > 4000 ? 4000 : pitch) / 1000.f;
    o[4] = float(bus < 0 ? 0 : bus > 4 ? 4 : bus);
    o[6] = float(xm) / 1000.f; o[10] = float(ym) / 1000.f; o[7] = float(zm) / 1000.f;
    o[8] = AUDIO_OP_CLIP;
    o[14] = spatial ? 1.f : 0.f;
    o[15] = float(ref_m > 0 ? ref_m : 1) / 1000.f;
    o[16] = float(max_m > 0 ? max_m : 1) / 1000.f;
    o[17] = float(rolloff < 0 ? 0 : rolloff) / 1000.f;
}
static void audio_clip_event(const char* clip, int bus, bool spatial, int xm, int ym, int zm,
                             int vol, int pitch, int ref_m, int max_m, int rolloff) {
    if (!clip || !clip[0] || std::strlen(clip) >= AUDIO_NAME_MAX) return;
    if (audio_replaying()) { ++g_audio_replay_skipped; return; }   // the past, replayed (audio_emit)
    const i32 region = audio_clip_region(spatial, xm, ym, zm);
    if (!region_awake(region)) { ++g_audio_dormant_skipped; return; }
    float* o = audio_slot();
    if (!o) return;
    std::memcpy(g_audio_event_names[g_audio_event_count], clip, std::strlen(clip) + 1);
    audio_clip_fill(o, region, bus, spatial, xm, ym, zm, vol, pitch, ref_m, max_m, rolloff);
    ++g_audio_event_count;
}
void world_audio_play_clip(const char* clip, int bus, int xm, int ym, int zm,
                           int vol, int pitch, int ref_m, int max_m, int rolloff) {
    audio_clip_event(clip, bus, true, xm, ym, zm, vol, pitch, ref_m, max_m, rolloff);
}
void world_audio_play_clip_2d(const char* clip, int bus, int vol, int pitch) {
    audio_clip_event(clip, bus, false, 0, 0, 0, vol, pitch, 1000, 1000, 0);
}
// LOOPING CLIPS WITH A HANDLE (2026-11-28): a named clip that loops until it is stopped, with
// no object behind it -- a hum that follows a carried thing, a room loop the game owns. Like the
// one-shots it allocates NOTHING in the sim: the handle is a presentation counter and the table
// (g_audio_clip_loops) is presentation. The shell files the voice under -1 - handle, so a stop,
// a volume or a move reaches exactly that voice. Unlike a one-shot, a loop is STATE ("the hum is
// on"): it is queued while a peer catches up, and one in a dormant room is started behind the
// room gate (the shell opens the gate when the room wakes) rather than dropped.
static AudioClipLoop* audio_clip_loop_find(int handle) {
    if (handle <= 0) return nullptr;
    for (u32 i = 0; i < g_audio_clip_loop_count; ++i)
        if (g_audio_clip_loops[i].handle == handle) return &g_audio_clip_loops[i];
    return nullptr;
}
static float audio_clip_key(int handle) { return float(-1 - handle); }
static void audio_clip_loop_emit(const AudioClipLoop& L, float fade_s) {
    float* o = audio_slot();
    if (!o) return;
    std::memcpy(o, L.rec, sizeof L.rec);
    o[9] = fade_s;
    std::memcpy(g_audio_event_names[g_audio_event_count], L.name, sizeof L.name);
    ++g_audio_event_count;
}
static int audio_clip_loop_start(const char* clip, int bus, bool spatial, int xm, int ym, int zm,
                                 int vol, int pitch, int ref_m, int max_m, int rolloff, int fade_ms) {
    if (!clip || !clip[0] || std::strlen(clip) >= AUDIO_NAME_MAX) return 0;
    if (g_audio_clip_loop_count >= AUDIO_CLIP_LOOP_CAP) return 0;
    // handles stay below 2^22 so -1 - handle is exact in the record's float
    if (++g_audio_clip_next >= (1 << 22)) g_audio_clip_next = 1;
    AudioClipLoop& L = g_audio_clip_loops[g_audio_clip_loop_count++];
    L.handle = g_audio_clip_next;
    for (u32 i = 0; i < AUDIO_EVENT_FLOATS; ++i) L.rec[i] = 0.f;
    audio_clip_fill(L.rec, audio_clip_region(spatial, xm, ym, zm), bus, spatial, xm, ym, zm,
                    vol, pitch, ref_m, max_m, rolloff);
    L.rec[0] = audio_clip_key(L.handle);
    L.rec[5] = 1.f;                                    // loop
    std::memset(L.name, 0, sizeof L.name);
    std::memcpy(L.name, clip, std::strlen(clip) + 1);
    audio_clip_loop_emit(L, fade_ms > 0 ? float(fade_ms) / 1000.f : 0.f);
    return L.handle;
}
int world_audio_loop_clip(const char* clip, int bus, int xm, int ym, int zm,
                          int vol, int pitch, int ref_m, int max_m, int rolloff, int fade_ms) {
    return audio_clip_loop_start(clip, bus, true, xm, ym, zm, vol, pitch, ref_m, max_m, rolloff, fade_ms);
}
int world_audio_loop_clip_2d(const char* clip, int bus, int vol, int pitch, int fade_ms) {
    return audio_clip_loop_start(clip, bus, false, 0, 0, 0, vol, pitch, 1000, 1000, 0, fade_ms);
}
void world_audio_stop_clip(int handle, int fade_ms) {
    AudioClipLoop* L = audio_clip_loop_find(handle);
    if (!L) return;
    *L = g_audio_clip_loops[--g_audio_clip_loop_count];   // order does not matter
    float* o = audio_slot();
    if (!o) return;
    o[0] = audio_clip_key(handle);
    o[8] = AUDIO_OP_STOP;
    o[9] = fade_ms > 0 ? float(fade_ms) / 1000.f : 0.f;
    ++g_audio_event_count;
}
// ONE LONG SOUND, HELD BY ITS HANDLE (world_audio_shot_2d): filed by the shell under -1 - handle like a looping clip,
// but played once, paused and resumed in place, and answered for: the shell says each frame how it stands
static AudioShot* audio_shot_find(int handle) {
    if (handle <= 0) return nullptr;
    for (AudioShot& s : g_audio_shots) if (s.handle == handle) return &s;
    return nullptr;
}
static float* audio_shot_event(int handle, float op, int fade_ms) {
    float* o = audio_slot();
    if (!o) return nullptr;
    o[0] = audio_clip_key(handle);
    o[8] = op;
    o[9] = fade_ms > 0 ? float(fade_ms) / 1000.f : 0.f;
    ++g_audio_event_count;
    return o;
}
int world_audio_shot_2d(const char* clip, int bus, int vol, int fade_ms) {
    if (!clip || !clip[0] || std::strlen(clip) >= AUDIO_NAME_MAX || audio_replaying()) return 0;
    AudioShot* s = nullptr;
    for (AudioShot& x : g_audio_shots) if (!x.handle) { s = &x; break; }
    if (!s || g_audio_event_count >= AUDIO_EVENT_CAP) return 0;
    if (++g_audio_clip_next >= (1 << 22)) g_audio_clip_next = 1;
    float* o = audio_shot_event(g_audio_clip_next, AUDIO_OP_SHOT, fade_ms);
    std::memcpy(g_audio_event_names[g_audio_event_count - 1], clip, std::strlen(clip) + 1);
    o[2] = float(vol < 0 ? 0 : vol > 1000 ? 1000 : vol) / 1000.f;
    o[3] = 1.f;
    o[4] = float(bus < 0 ? 0 : bus > 4 ? 4 : bus);
    s->handle = g_audio_clip_next;
    s->state = SHOT_WAITING;
    return s->handle;
}
void world_audio_shot_pause(int handle, bool on, int fade_ms, int from_ms) {
    AudioShot* s = audio_shot_find(handle);
    if (!s || s->state == SHOT_FAILED || s->paused == on) return;
    float* o = audio_shot_event(handle, on ? AUDIO_OP_PAUSE : AUDIO_OP_RESUME, fade_ms);
    if (!o) return;                                       // (a flooded queue: not paused, and asked again next frame)
    o[11] = !on && from_ms >= 0 ? float(from_ms) / 1000.f : -1.f;
    if (!on && from_ms >= 0) s->ms = from_ms;
    s->paused = on;
}
void world_audio_shot_stop(int handle, int fade_ms) {
    AudioShot* s = audio_shot_find(handle);
    if (!s) return;
    *s = AudioShot{};
    audio_shot_event(handle, AUDIO_OP_STOP, fade_ms);
}
int world_audio_shot_state(int handle) {
    const AudioShot* s = audio_shot_find(handle);
    return !s ? SHOT_DEAD : s->state == SHOT_FAILED ? SHOT_FAILED : s->paused ? SHOT_PAUSED : s->state == SHOT_PAUSED ? SHOT_WAITING : s->state;
}
int world_audio_shot_ms(int handle) { const AudioShot* s = audio_shot_find(handle); return s ? s->ms : 0; }
void world_audio_move_clip(int handle, int xm, int ym, int zm) {
    AudioClipLoop* L = audio_clip_loop_find(handle);
    if (!L || L->rec[14] < 0.5f) return;                  // an unplaced loop has nowhere to move
    const float x = float(xm) / 1000.f, y = float(ym) / 1000.f, z = float(zm) / 1000.f;
    const i32 region = audio_clip_region(true, xm, ym, zm);
    if (L->rec[6] == x && L->rec[10] == y && L->rec[7] == z && L->rec[18] == float(region)) return;
    L->rec[6] = x; L->rec[10] = y; L->rec[7] = z; L->rec[18] = float(region);
    float* o = audio_slot();
    if (!o) return;
    o[0] = audio_clip_key(handle);
    o[6] = x; o[10] = y; o[7] = z; o[18] = float(region);
    o[8] = AUDIO_OP_MOVE;
    ++g_audio_event_count;
}
void world_audio_set_clip_volume(int handle, int vol_milli, int ramp_ms) {
    AudioClipLoop* L = audio_clip_loop_find(handle);
    if (!L) return;
    const i32 v = vol_milli < 0 ? 0 : vol_milli > 1000 ? 1000 : vol_milli;
    L->rec[2] = float(v) / 1000.f;                       // a replay starts at it
    float* o = audio_slot();
    if (!o) return;
    o[0] = audio_clip_key(handle);
    o[2] = float(v) / 1000.f;
    o[8] = AUDIO_OP_VOLUME;
    o[9] = ramp_ms > 0 ? float(ramp_ms) / 1000.f : 0.f;
    ++g_audio_event_count;
}
bool world_audio_clip_playing(int handle) { return audio_clip_loop_find(handle) != nullptr; }
// START GROUP (G3): every source starts at one instant, once every clip is decoded.
int world_audio_play_group(const int* entities, int n, int fade_ms) {
    if (!entities || n <= 0) return 0;
    if (++g_audio_group_next == 0) ++g_audio_group_next;   // 0 means "no group"
    const u32 group = g_audio_group_next;
    int started = 0;
    for (int i = 0; i < n; ++i) {
        auto* a = static_cast<AudioSourceState*>(g_comps.state(u32(T_AUDIO), entities[i]));
        if (!a || !g_entities.active_world(entities[i])) continue;
        a->playing = 1000;
        audio_emit(entities[i], a, fade_ms > 0 ? float(fade_ms) / 1000.f : 0.f, group);
        ++started;
    }
    return started;
}
// DUCKING (G4): the game's own gain on a bus, ramped, on top of the player's mix and
// never saved — a stinger pulls the music down and lets it back up; the slider is untouched.
void world_audio_duck_bus(int bus, float gain, int ramp_ms) {
    if (bus < 0 || bus >= 6) return;
    float* o = audio_slot();
    if (!o) return;
    o[0] = -1.f;
    o[2] = gain < 0.f ? 0.f : gain > 2.f ? 2.f : gain;
    o[4] = float(bus);                   // a MIXER index here (world_api.h ▸ BUS_*)
    o[8] = AUDIO_OP_DUCK;
    o[9] = ramp_ms > 0 ? float(ramp_ms) / 1000.f : 0.f;
    ++g_audio_event_count;
}
bool world_audio_playing(int e) {
    const auto* a = static_cast<const AudioSourceState*>(g_comps.state(u32(T_AUDIO), e));
    return a && a->playing > 500;
}
bool world_audio_muted() { return g_audio_muted != 0; }
void world_audio_set_muted(bool on) { g_audio_muted = on ? 1 : 0; }
int world_ui_poll_event(char* out, int cap) {
    return g_uisys.poll_event(out, cap);
}
void world_ui_set_text(int e, const char* s) { g_uisys.set_text(e, s); }
void world_ui_set_font(int e, const char* family) { g_uisys.set_font(e, family); }
const char* world_ui_font(int e) { return g_uisys.font_of(e); }
float world_ui_text_width(int e) { return g_uisys.text_width(e); }
void world_ui_set_image(int e, const char* name) { g_uisys.set_image(e, name); }
void world_ui_set(int e, int field, float v) { g_uisys.set(e, field, v); }
float world_ui_get(int e, int field) { return g_uisys.get(e, field); }
void world_ui_set_placeholder(int e, const char* hint) { g_uisys.set_placeholder(e, hint); }
void world_ui_set_event(int e, const char* name, int which) { g_uisys.set_event_of(e, which, name); }
const char* world_ui_text(int e) { return g_uisys.text_of(e); }
int world_ui_text_copy(int e, char* out, int cap) {
    const char* s = g_uisys.text_of(e);
    const int len = int(std::strlen(s));
    if (!out || cap <= 0) return len;
    int n = len < cap - 1 ? len : cap - 1;
    while (n > 0 && n < len && (u8(s[n]) & 0xC0u) == 0x80u) --n;   // never half a code point
    std::memcpy(out, s, usize(n));
    out[n] = 0;
    return len;
}
int  world_ui_rich_page_count(int e) { return g_uisys.rich_page_count(e); }
int  world_ui_rich_page(int e) { return g_uisys.rich_page(e); }
void world_ui_rich_set_page(int e, int page) { g_uisys.rich_set_page(e, page); }
int  world_ui_rich_page_of_byte(int e, int byte) { return g_uisys.rich_page_of_byte(e, byte); }
int  world_ui_rich_page_start(int e, int page) { return g_uisys.rich_page_start(e, page); }
void world_ui_text_style(const char* name, const char* attrs) { g_uisys.define_text_style(name, attrs); }
int world_ui_focus() { return g_uisys.focus(); }
int world_ui_add(int parent, int type) { return g_uisys.add(parent, type); }
void world_ui_remove(int e) { g_uisys.remove(e); }
void world_ui_set_focus(int e) { g_uisys.set_focus(e); }
int world_ui_hover() { return g_uisys.hovered(); }
int world_ui_pressed() { return g_uisys.pressed(); }
int world_ui_pressed_since() { return g_uisys.pressed_since(); }
int world_ui_link_last(char* out, int cap, int* node) {
    if (node) *node = g_uisys.link_last_node();
    const char* v = g_uisys.link_last();
    const int n = int(std::strlen(v));
    if (out && cap > 0) { const int m = n < cap - 1 ? n : cap - 1; std::memcpy(out, v, usize(m)); out[m] = 0; }
    return n;
}
int world_ui_link_hovered() { return g_uisys.link_hovered(); }
void world_ui_beside_exclusive(int canvas) { g_uisys.set_beside_exclusive(canvas); }
bool world_ui_rect(int e, float* out4) {
    const float* r = g_uisys.rect_of(e);
    if (!r || !out4) return false;
    for (int k = 0; k < 4; ++k) out4[k] = r[k];
    return true;
}
static int (*g_escape_handler)() = nullptr;
int world_escape_offer() { return g_escape_handler ? g_escape_handler() : 0; }
void world_set_escape_handler(int (*fn)()) { g_escape_handler = fn; }
void world_mesh_shown(int e, bool on) {
    if (auto* m = static_cast<MeshRendererState*>(g_comps.state(u32(T_MESH), e)))
        m->shown = on ? 1000 : 0;
}
void world_sprite_shown(int e, bool on) {
    if (auto* sp = static_cast<SpriteRendererState*>(g_comps.state(u32(T_SPRITE), e)))
        sp->shown = on ? 1000 : 0;
}
static int g_highlight = -1;
void world_set_highlight(int e) { g_highlight = e; }
BLISS_EXPORT int bliss_render_highlight() { return g_highlight; }
void world_sprite_set(int e, const char* name) {
    if (auto* sp = static_cast<SpriteRendererState*>(g_comps.state(u32(T_SPRITE), e)))
        sp->rt_sprite = (name && name[0]) ? i32(g_table.add_str_side(name)) : sp->sprite_idx;
}
void world_sprite_set_index(int e, int idx) {
    if (auto* sp = static_cast<SpriteRendererState*>(g_comps.state(u32(T_SPRITE), e)))
        sp->rt_sprite = idx >= 0 ? idx : sp->sprite_idx;
}
void world_sprite_tint(int e, int r, int g, int b) {
    if (auto* sp = static_cast<SpriteRendererState*>(g_comps.state(u32(T_SPRITE), e))) {
        sp->rt_r = r; sp->rt_g = g; sp->rt_b = b;
    }
}
void world_mesh_tint(int e, int r, int g, int b) {
    if (auto* m = static_cast<MeshRendererState*>(g_comps.state(u32(T_MESH), e))) {
        m->rt_r = r; m->rt_g = g; m->rt_b = b;
    }
}
void world_mesh_material(int e, const char* name) {
    if (auto* m = static_cast<MeshRendererState*>(g_comps.state(u32(T_MESH), e)))
        m->rt_material = (name && name[0]) ? i32(g_table.add_str_side(name)) : m->material;
}
void world_scene_new(const char* name) { scene_new(name); }
void world_scene_finish() { scene_finish(); }
void world_scene_go(const char* name) { scene_request_push(SCENE_REQ_GO, name); }
bool world_net_active() { return g_net.active(); }
// ---- LOCAL PREDICTION'S INPUTS (presentation, 2026-12-02) ----
unsigned long long world_current_tick() { return (unsigned long long)g_engine.current_tick(); }
float world_interp_alpha() { const double a = g_engine.interp_alpha(); return float(a < 0 ? 0 : a > 1 ? 1 : a); }
int world_net_input_delay() { return g_net.active() ? int(g_net.config().input_delay) : 0; }
bool world_predict_local() { return g_predict_local; }
// THE DRAW NUDGE: up to 8 entities (each with its subtree) drawn offset by a vector this frame, cleared at
// the next frame's start. The game's local prediction moves its camera ahead of the sim's body; what rides
// that body (the body in hand) is nudged by the same amount so it stays in front of the eyes.
void world_render_nudge(int entity, float dx, float dy, float dz) {
    if (entity < 0 || g_nudge_n >= NUDGE_MAX) return;
    g_nudge_e[g_nudge_n] = entity; g_nudge_d[g_nudge_n][0] = dx; g_nudge_d[g_nudge_n][1] = dy; g_nudge_d[g_nudge_n][2] = dz; ++g_nudge_n;
}
int  world_net_local_slot() { return g_net.active() ? int(g_net.config().local_player) : 0; }
bool world_net_is_host() { return !g_net.active() || g_net.config().local_player == 0; }
bool world_net_slot_present(int slot) {
    if (slot < 0 || slot >= int(LockstepSession::MAX_NET_PLAYERS)) return false;
    if (!g_net.active()) return slot == 0;
    return g_net.in_roster(u32(slot));
}
int  world_net_present_count() { return g_net.active() ? int(g_net.member_count()) : 1; }
int  world_net_slot_count() { return int(LockstepSession::MAX_NET_PLAYERS); }
bool world_net_local_present() { return !g_net.active() || g_net.local_member(); }
bool world_net_foreign_world() { return g_world_foreign; }
void world_net_allow_joiner_files(bool allow) { g_joiner_files_allowed = allow; }
static void net_request(int kind, const char* room) {
    g_net_req = kind;
    std::snprintf(g_net_req_room, sizeof(g_net_req_room), "%s", room ? room : "");
}
void world_net_request_host(const char* room) { net_request(1, room); }
void world_net_request_join(const char* room) { net_request(2, room); }
void world_net_request_leave() { net_request(3, ""); }
bool world_net_host_paused() {
    if (!g_net.active()) return false;
    return g_net.is_host() ? g_sim_held : g_net_host_paused;
}
int world_net_leave_reason(int slot) { return (slot >= 0 && slot < 4) ? int(g_net_leave_reason[slot]) : 0; }
bool world_net_may_save() { return !g_world_foreign || g_joiner_files_allowed; }
int world_net_status() { return g_net_shell_status; }
int world_net_error() { return g_net_shell_error; }
const char* world_net_room_code() { return g_net_shell_code; }
const char* world_net_error_text() { return g_net_shell_text; }
void world_scene_load(const char* name) { scene_request_push(SCENE_REQ_LOAD, name); }
void world_scene_unload(const char* name) { scene_request_push(SCENE_REQ_UNLOAD, name); }
bool world_scene_loaded(const char* name) { return loaded_find(name) >= 0; }
const char* world_scene_id(int i) { return (i >= 0 && i < g_loaded_count) ? g_loaded[i].id : ""; }
Transform& world_local(int e) { return g_entities.local(e); }
bool world_active(int e) { return g_entities.active_world(e); }
void world_set_local_rot(int e, const Quatfp& q) { g_entities.local(e).rot = q; }
Vec3fp world_to_local_milli(int e, int xm, int ym, int zm) {
    Vec3fp wt = { fp::from_ratio(xm, 1000), fp::from_ratio(ym, 1000),
                  fp::from_ratio(zm, 1000) };
    return world_to_parent_local(g_entities.parent(e), wt);
}
int world_sim_speed_milli() { return int(g_speed_milli); }
void world_set_object_name(int e, const char* n) { bliss_object_set_name(n, e); }
int world_authoring() { return game::player_authoring(); }
int world_get_world_pos_milli(int e, int axis) {
    if (!g_entities.alive(e)) return 0;
    const Vec3fp& p = g_entities.world(e).pos;
    return fp_to_milli(axis == 0 ? p.x : axis == 1 ? p.y : p.z);
}
int world_get_pos_milli(int e, int axis) { return bliss_object_get_pos_milli(e, axis); }
void world_set_pos_milli(int e, int x, int y, int z) { bliss_object_set_pos_milli(e, x, y, z); }
const float* world_entity_view() { return bliss_entity_view(); }
// A MESH-drawn object's pose blended between the last two sim ticks, from the renderer's
// own instance records (false: the object draws no mesh).
// The object's one MeshRenderer instance by the component system's own entity index — it was
// a walk of every MeshRenderer, which at the dense scene's 40k objects was half of a busy frame
// (game code asks this per sound, per marker, per held thing).
static bool mesh_render_pose(int entity, float* pos3, float* quat4) {
    i32 idx = g_comps.instance_index(u32(T_MESH), entity);
    if (g_full_walks) {                      // the scan it replaced (bliss_smoke --web-perf's "before")
        idx = -1;
        for (u32 i = 0, n = g_comps.instance_count(u32(T_MESH)); i < n && idx < 0; ++i)
            if (g_comps.instance_entity(u32(T_MESH), i) == entity) idx = i32(i);
    }
    float alpha = float(g_engine.interp_alpha());
    if (alpha > 1.f) alpha = 1.f;
    if (idx >= 0) {
        const u32 i = u32(idx);
        const float* a = g_world_prev[i];
        const float* b = g_world_curr[i];
        float raw[7];
        if (frame_moved(i, entity)) { pose_floats(g_entities.world(entity), raw); a = b = raw; }
        for (int k = 0; k < 3; ++k) pos3[k] = a[k] + (b[k] - a[k]) * alpha;
        const float dot = a[3]*b[3] + a[4]*b[4] + a[5]*b[5] + a[6]*b[6];
        const float sign = dot < 0 ? -1.f : 1.f;
        float ql = 0;
        for (int k = 0; k < 4; ++k) {
            quat4[k] = a[3+k] + (b[3+k]*sign - a[3+k]) * alpha;
            ql += quat4[k]*quat4[k];
        }
        ql = ql > 0 ? 1.0f / __builtin_sqrtf(ql) : 0;
        for (int k = 0; k < 4; ++k) quat4[k] *= ql;
        return true;
    }
    return false;
}
// WHAT DRAWS NOTHING STILL MOVES SMOOTHLY (2026-12-02). world_render_pos blended only objects that
// draw a sprite or a mesh; anything else came back RAW: a 30 Hz step on a 60 or 165 Hz display. The
// worst case is the one every frame shows: the game places the first-person camera at its own body's
// drawn position, and that body draws no mesh (hidden in first person), so the whole view held still on
// 59% of frames at 60 Hz and 78% at 165 (game tests/probe_smooth.js). An entity asked about here that
// draws nothing is TRACKED: its world pose cached at every tick's roll, as sprites are, and drawn blended
// by the frame's alpha. The same rules as sprites: moved since the tick (a frame-time edit) draws raw; a
// fresh entry or a leap (a teleport, a portal) starts its blend where it landed. Presentation only.
static constexpr u32 TRACK_MAX = 64;
static i32 g_trk_e[TRACK_MAX];
static float g_trk_prev[TRACK_MAX][7], g_trk_curr[TRACK_MAX][7];
static u64 g_trk_tick[TRACK_MAX], g_trk_asked[TRACK_MAX];
static u32 g_trk_n = 0;
static constexpr u32 TRACK_IDLE_S = 4;        // an entry nobody has asked for in this long gives up its place
static void track_roll() {
    const u64 idle = u64(TRACK_IDLE_S) * u64(g_engine.sim_hz());
    for (u32 i = 0; i < g_trk_n; ) {
        const i32 e = g_trk_e[i];
        // not asked for in TRACK_IDLE_S, or gone: its place goes to the last entry
        if (!g_entities.alive(e) || g_spr_tick - g_trk_asked[i] > idle) {
            --g_trk_n;
            if (i != g_trk_n) {
                g_trk_e[i] = g_trk_e[g_trk_n]; g_trk_tick[i] = g_trk_tick[g_trk_n]; g_trk_asked[i] = g_trk_asked[g_trk_n];
                std::memcpy(g_trk_prev[i], g_trk_prev[g_trk_n], sizeof(g_trk_prev[i]));
                std::memcpy(g_trk_curr[i], g_trk_curr[g_trk_n], sizeof(g_trk_curr[i]));
            }
            continue;
        }
        float c[7]; pose_floats(g_entities.world(e), c);
        float* cur = g_trk_curr[i]; float* prv = g_trk_prev[i];
        const bool fresh = g_trk_tick[i] != g_spr_tick - 1 || pose_leapt(cur, c, LEAP_TRACKED_MPS) ||
                           (g_snap_n && snap_wanted(e));
        for (int k = 0; k < 7; ++k) { prv[k] = fresh ? c[k] : cur[k]; cur[k] = c[k]; }
        g_trk_tick[i] = g_spr_tick;
        ++i;
    }
}
// the blended pose of a tracked entity (true), or false: not tracked yet (it is now, from the next tick), not
// rolled this tick, or moved since the tick (draw it raw)
static bool track_render_pose(i32 e, float* out) {
    u32 i = 0;
    while (i < g_trk_n && g_trk_e[i] != e) ++i;
    if (i == g_trk_n) {
        if (g_trk_n < TRACK_MAX) { g_trk_e[g_trk_n] = e; g_trk_tick[g_trk_n] = 0; g_trk_asked[g_trk_n] = g_spr_tick; ++g_trk_n; }
        return false;
    }
    g_trk_asked[i] = g_spr_tick;
    if (g_trk_tick[i] != g_spr_tick || g_spr_tick == 0) return false;
    float now[7]; pose_floats(g_entities.world(e), now);
    const float* b = g_trk_curr[i];
    for (int k = 0; k < 7; ++k) if (now[k] != b[k]) return false;    // moved since the tick: draw it where it is
    const float* a = g_trk_prev[i];
    float alpha = float(g_engine.interp_alpha());
    if (alpha < 0.f) alpha = 0.f;
    if (alpha > 1.f) alpha = 1.f;
    for (int k = 0; k < 3; ++k) out[k] = a[k] + (b[k] - a[k]) * alpha;
    const float dot = a[3] * b[3] + a[4] * b[4] + a[5] * b[5] + a[6] * b[6];
    const float sign = dot < 0 ? -1.f : 1.f;
    float ql = 0;
    for (int k = 3; k < 7; ++k) { out[k] = a[k] + (b[k] * sign - a[k]) * alpha; ql += out[k] * out[k]; }
    ql = ql > 0 ? 1.f / std::sqrt(ql) : 0.f;
    for (int k = 3; k < 7; ++k) out[k] *= ql;
    return true;
}
const float* world_render_pos(int entity) {
    static float out[3];
    ensure_sprite_cache();
    float pf[7];
    if (entity >= 0 && g_entities.alive(entity) && sprite_render_pose(entity, pf)) { out[0] = pf[0]; out[1] = pf[1]; out[2] = pf[2]; return out; }
    if (entity >= 0 && g_entities.alive(entity) && mesh_render_pose(entity, pf, pf + 3)) { out[0] = pf[0]; out[1] = pf[1]; out[2] = pf[2]; return out; }
    if (entity >= 0 && g_entities.alive(entity) && track_render_pose(entity, pf)) { out[0] = pf[0]; out[1] = pf[1]; out[2] = pf[2]; return out; }
    if (entity >= 0 && g_entities.alive(entity)) {
        const Vec3fp& p = g_entities.world(entity).pos;
        out[0] = p.x.to_float_presentation_only(); out[1] = p.y.to_float_presentation_only(); out[2] = p.z.to_float_presentation_only();
    } else { out[0] = out[1] = out[2] = 0; }
    return out;
}
const float* world_render_quat(int entity) {
    static float out[4];
    ensure_sprite_cache();
    float pf[7];
    if (entity >= 0 && g_entities.alive(entity) && sprite_render_pose(entity, pf)) { for (int k = 0; k < 4; ++k) out[k] = pf[3 + k]; return out; }
    if (entity >= 0 && g_entities.alive(entity) && mesh_render_pose(entity, pf, pf + 3)) { for (int k = 0; k < 4; ++k) out[k] = pf[3 + k]; return out; }
    if (entity >= 0 && g_entities.alive(entity) && track_render_pose(entity, pf)) { for (int k = 0; k < 4; ++k) out[k] = pf[3 + k]; return out; }
    if (entity >= 0 && g_entities.alive(entity)) { pose_floats(g_entities.world(entity), pf); for (int k = 0; k < 4; ++k) out[k] = pf[3 + k]; }
    else { out[0] = out[1] = out[2] = 0; out[3] = 1; }
    return out;
}

// ---- pointing at the world (BE-54) ------------------------------------------
// The camera these read is game/player.cpp's, and that is the gap this change
// does NOT close. `Camera` the engine component carries enabled / player /
// dist / height and no projection at all, so the engine owns no lens: the only
// eye, basis, fov and viewport in the build belong to the player layer's camera.
// What this does close is the one that matters for a second game — the QUERY
// is now the engine's, has a unit test that needs no scene, and is reachable
// from world_api.h. Moving the camera itself into the engine is a larger change
// with a serialized field on Camera at the end of it; it is written up in the
// handoff rather than smuggled in here.
bool world_screen_ray(float px_css, float py_css, float* origin3, float* dir3) {
    const float* vp = player_viewport_css();
    if (vp[0] <= 1.f || vp[1] <= 1.f) return false;
    const Ray r = ray_from_screen(player_eye(), player_camera_basis(),
                                  player_camera_fov_y(), vp[0], vp[1],
                                  px_css, py_css);
    if (origin3) { origin3[0] = r.ox; origin3[1] = r.oy; origin3[2] = r.oz; }
    if (dir3)    { dir3[0] = r.dx; dir3[1] = r.dy; dir3[2] = r.dz; }
    return true;
}

bool world_screen_to_plane(float px_css, float py_css, float plane_y,
                           float* out3) {
    const float* vp = player_viewport_css();
    if (vp[0] <= 1.f || vp[1] <= 1.f) return false;
    const Ray r = ray_from_screen(player_eye(), player_camera_basis(),
                                  player_camera_fov_y(), vp[0], vp[1],
                                  px_css, py_css);
    const float t = ray_plane_y(r, plane_y);
    if (t < 0.f) return false;
    if (out3) ray_at(r, t, out3);
    return true;
}

bool world_raycast(const float* origin3, const float* dir3, float max_dist,
                   WorldPick* out) {
    if (out) { out->entity = -1; out->x = out->y = out->z = 0.f; out->distance = 0.f; }
    if (!origin3 || !dir3 || T_COLLIDER < 0) return false;
    Ray r;
    r.ox = origin3[0]; r.oy = origin3[1]; r.oz = origin3[2];
    r.dx = dir3[0]; r.dy = dir3[1]; r.dz = dir3[2];
    // Normalize here rather than trusting the caller: `distance` is only a
    // distance if the direction is unit length, and a caller who built the
    // vector by subtracting two points has no reason to have normalized it.
    const float len = std::sqrt(r.dx*r.dx + r.dy*r.dy + r.dz*r.dz);
    if (len < 1e-12f) return false;
    r.dx /= len; r.dy /= len; r.dz /= len;

    const u32 T = u32(T_COLLIDER);
    const u32 n = g_comps.instance_count(T);
    float best_t = -1.f;
    i32 best_e = -1;
    for (u32 i = 0; i < n; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        if (!g_entities.active_world(e)) continue;
        const auto* c = static_cast<const ColliderState*>(g_comps.instance_state_c(T, i));
        const Transform& w = g_entities.world(e);
        const float centre[3] = { w.pos.x.to_float_presentation_only(),
                                  w.pos.y.to_float_presentation_only(),
                                  w.pos.z.to_float_presentation_only() };
        // Same scaling rule the collision pass uses, so a pick and a contact
        // agree about how big the thing is.
        // A box presents its bounding sphere to a pick: good enough to select
        // a wall; a game that needs the exact face intersects the box itself.
        float radius = float(c->radius) / 1000.f;
        if (c->shape > 500) {
            const float hx = float(c->half_x) / 1000.f, hy = float(c->half_y) / 1000.f,
                        hz = float(c->half_z) / 1000.f;
            radius = std::sqrt(hx*hx + hy*hy + hz*hz);
        }
        radius *= w.scale.to_float_presentation_only();
        const float t = ray_sphere(r, centre, radius);
        if (t < 0.f) continue;
        if (max_dist > 0.f && t > max_dist) continue;
        // Strictly nearer, so the FIRST collider at a given distance wins and
        // the answer does not depend on instance order for a tie.
        if (best_t < 0.f || t < best_t) { best_t = t; best_e = e; }
    }
    if (best_e < 0) return false;
    if (out) {
        float p[3];
        ray_at(r, best_t, p);
        out->entity = best_e;
        out->x = p[0]; out->y = p[1]; out->z = p[2];
        out->distance = best_t;
    }
    return true;
}

bool world_pick_sprite(float px_css, float py_css, WorldPick* out) {
    if (out) { out->entity = -1; out->x = out->y = out->z = 0.f; out->distance = 0.f; }
    // Rebuild the list the renderer would draw, so the pick sees exactly the
    // sprites and exactly the ORDER that are on screen — including whatever
    // SpriteRenderer.order last decided. Cheap enough for a click, and it is
    // the only way the answer cannot drift from the picture.
    //
    // This build is FOR THE PICK, and the pick is answering input — whatever
    // the caller does with the answer may well change what is on screen. So it
    // does not count as the frame's build: the stamp is dropped below, and the
    // next export to ask rebuilds. A click paying for two sweeps is not a cost
    // anybody can measure; a click whose consequence is invisible until the
    // following frame is one a player can see.
    build_sprite_list();
    struct DropStamp { ~DropStamp() { g_sprite_built_frame = ~0ull; } } drop_stamp;
    const float* eye = player_eye();
    // BACKWARDS: last drawn is on top, and the top one is what was clicked.
    for (int k = g_sprite_count - 1; k >= 0; --k) {
        const float* sp = g_sprite_buf + k * SPRITE_FLOATS;
        float sx, sy;
        if (!player_project_css(sp[0], sp[1], sp[2], &sx, &sy)) continue;
        // A SQUARE OF SIDE `size`, centred on the projected position. The
        // shells draw the art at its own aspect ratio (game.html ▸ drawSprite),
        // and the engine never loads the image, so its height is not knowable
        // here. Square is the honest approximation and it is the same one the
        // authored `size` field already makes.
        const float half = sp[3] * 0.5f;
        if (sx < px_css - half || sx > px_css + half) continue;
        if (sy < py_css - half || sy > py_css + half) continue;
        if (out) {
            out->entity = int(sp[8]);
            out->x = sp[0]; out->y = sp[1]; out->z = sp[2];
            const float dx = sp[0] - eye[0], dy = sp[1] - eye[1], dz = sp[2] - eye[2];
            out->distance = std::sqrt(dx*dx + dy*dy + dz*dz);
        }
        return true;
    }
    return false;
}

bool world_pick(float px_css, float py_css, WorldPick* out) {
    if (world_pick_sprite(px_css, py_css, out)) return true;
    float o[3], d[3];
    if (!world_screen_ray(px_css, py_css, o, d)) return false;
    return world_raycast(o, d, 0.f, out);
}

void world_cursor(float* x_css, float* y_css) {
    if (x_css) *x_css = g_engine.input().cursor_x();
    if (y_css) *y_css = g_engine.input().cursor_y();
}
bool world_camera_set_clip(float n, float f) { return game::player_set_clip(n, f); }
void world_camera_clip(float* n, float* f) {
    if (n) *n = game::player_camera_near();
    if (f) *f = game::player_camera_far();
}
double world_now_ms() { return bliss::prof_now_ms(); }

// LOCAL time, not UTC, and the conversion is std::localtime's — which under
// emscripten reads the browser's own timezone, so "today" is the date on the
// player's wall. tm_year is years since 1900 and tm_mon is 0-based; both are
// normalised here so no caller has to remember it twice.
void world_today(int* year, int* month, int* day) {
    const std::time_t t = std::time(nullptr);
    const std::tm* lt = std::localtime(&t);
    if (!lt) { if (year) *year = 0; if (month) *month = 0; if (day) *day = 0; return; }
    if (year)  *year  = lt->tm_year + 1900;
    if (month) *month = lt->tm_mon + 1;
    if (day)   *day   = lt->tm_mday;
}

int world_persist_get(const char* slot, char* out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    const int i = persist_find(slot, false);
    if (i < 0) return 0;
    const int n = int(std::strlen(g_persist[i].text));
    if (n >= cap) return 0;          // truncating a save is worse than losing it
    std::memcpy(out, g_persist[i].text, usize(n) + 1);
    return n;
}

void world_persist_set(const char* slot, const char* text) {
    const int i = persist_find(slot, true);
    if (i < 0) return;
    const char* src = text ? text : "";
    // Only a CHANGE bumps the revision, for the same reason set_text does it:
    // a caller that writes its whole save every second — which is the honest
    // way to be sure nothing is missed — would otherwise ask the shell to hit
    // localStorage every second forever.
    if (std::strncmp(g_persist[i].text, src, PERSIST_TEXT_MAX - 1) == 0) return;
    std::strncpy(g_persist[i].text, src, PERSIST_TEXT_MAX - 1);
    g_persist[i].text[PERSIST_TEXT_MAX - 1] = 0;
    ++g_persist_rev;
}

// The rest of the PlayerPrefs surface. Each of these is two lines because the
// store is four named strings and deliberately stayed that way; what they add
// is the VERBS a game would otherwise fake — and faking them is how you get a
// save that will not delete, or a settings screen that cannot list what it is
// about to wipe.
bool world_persist_has(const char* slot) {
    const int i = persist_find(slot, false);
    return i >= 0 && g_persist[i].text[0] != 0;
}
// A CLEARED SLOT IS EMPTY, NOT ABSENT, and the shell turns empty into removeItem
// on the next flush. The slot itself stays in the engine's list because the
// shell walks that list to decide what to write — a slot that vanished here
// would leave the old value in storage with nothing left to say so, i.e. a
// delete that comes back after a reload.
void world_persist_clear(const char* slot) { world_persist_set(slot, ""); }

// ---- services a game's screens call: the game side --------------------------
// A PAUSE HOLDS ONLY ALONE (the design ruling, 2026-11-29; ▸ net_others_present): with another
// player in the session, host or joiner, a hold is refused and the pause menu sits over a running
// world. Alone (no session, or a hosted one nobody has joined) it stops the clock. A hold made
// alone is released when someone joins (net_release_hold_if_shared).
void world_set_sim_paused(bool on) {
    if (on && net_others_present()) {
        std::printf("[bliss] sim hold refused: other players are here, so the pause is this player's menu only\n");
        return;
    }
    g_sim_held = on;
}
bool world_sim_hold_allowed() { return !net_others_present(); }
bool world_sim_paused() { return g_sim_held; }
bool world_page_hidden() { return g_page_hidden; }
void world_page_saved(bool ok, const char* why) { g_page_save_answer = ok ? 1 : -1; g_page_save_why = !ok && why ? why : ""; }
void world_page_nothing_to_save() { g_page_save_answer = 2; g_page_save_why.clear(); }
bool world_build_gone() { return g_build_gone; }
int world_snapshot_take() { const int n = bliss_snapshot_write(); return n > 0 ? n : 0; }
const unsigned char* world_snapshot_buffer() { return reinterpret_cast<const unsigned char*>(bliss_snapshot_buffer()); }
void world_snapshot_restore(const unsigned char* bytes, int len) {
    if (!bytes || len <= 0) return;
    g_restore.assign(bytes, bytes + len);
    g_restore_pending = true;
    g_restore_status = 0;
}
int world_snapshot_restore_status() { return g_restore_status; }
const char* world_snapshot_error() { return g_load_error; }

int world_serialize() { return serialize_world(); }
void world_set_uid_key_fn(const char* (*key_of)(int e)) { g_uid_key_fn = key_of; }
void world_set_uid_alias_fn(const char* (*old_name_of)(int e, int* old_count)) { g_uid_alias_fn = old_name_of; }
void world_set_uid_takeover_fn(const char* (*took_over)(int e, int* old_count)) { g_uid_takeover_fn = took_over; }
const unsigned char* world_serialized() { return g_ser.data(); }
bool world_deserialize_check(const unsigned char* bytes, int len) {
    if (!bytes || len <= 0) { ser_fail("no data"); return false; }
    SerData d;
    return ser_parse(bytes, u32(len), d);
}
void world_deserialize(const unsigned char* bytes, int len) {
    if (!bytes || len <= 0) { g_deser_status = -1; ser_fail("no data"); return; }
    g_deser.assign(bytes, bytes + len);
    g_deser_pending = true;
    g_deser_status = 0;
}
int world_deserialize_status() { return g_deser_status; }
const char* world_serial_error() { return g_ser_error; }
const char* world_serial_scene(const unsigned char* bytes, int len, int i) {
    static std::string out;
    out.clear();
    SerData d;
    if (bytes && len > 0 && ser_parse(bytes, u32(len), d) && i >= 0 && i < int(d.scenes.size())) out = d.scenes[size_t(i)];
    return out.c_str();
}
// THE SAVE BELONGS TO THE HOST. A peer whose world arrived in a join package is running the
// host's game, so its file store refuses writes and deletes until it builds a world of its
// own again (any scene load). A game that does want joiners to keep files of their own — a
// per-player profile, say — opts in with world_net_allow_joiner_files(true).
static bool file_writes_refused() { return g_world_foreign && !g_joiner_files_allowed; }
bool world_file_write(const char* name, const unsigned char* data, int len) {
    if (file_writes_refused()) { g_page_write_refused = true; return false; }
    if (!name || !name[0] || len < 0 || (len > 0 && !data)) return false;
    FileRec* f = file_find(name);
    if (!f) { g_files.push_back(FileRec{}); f = &g_files.back(); f->name = name; }
    f->data.assign(data, data + len);
    f->dirty = true; f->deleted = false; f->verify = false; ++f->gen;
    return true;
}
int world_file_size(const char* name) { const FileRec* f = name ? file_find(name) : nullptr; return f ? int(f->data.size()) : -1; }
int world_file_read(const char* name, unsigned char* out, int cap) {
    const FileRec* f = name ? file_find(name) : nullptr;
    if (!f || !out || cap <= 0) return 0;
    const int n = int(f->data.size()) < cap ? int(f->data.size()) : cap;
    std::memcpy(out, f->data.data(), size_t(n));
    return n;
}
void world_file_delete(const char* name) {
    if (file_writes_refused()) return;
    if (FileRec* f = name ? file_find(name) : nullptr) { f->deleted = true; f->dirty = true; f->data.clear(); ++f->gen; }
}
int world_file_count() { int n = 0; for (auto& f : g_files) if (!f.deleted) ++n; return n; }
const char* world_file_name(int i) {
    for (auto& f : g_files) if (!f.deleted && i-- == 0) return f.name.c_str();
    return "";
}
float world_audio_bus_volume(int bus) { return (bus >= 0 && bus < 6) ? g_bus[bus] : 0.f; }
void  world_audio_set_bus_volume(int bus, float v, int ramp_ms) {
    if (bus < 0 || bus >= 6) return;
    if (v < 0.f) v = 0.f;
    if (v > 2.f) v = 2.f;
    g_bus[bus] = v;
    char ramp[16];
    std::snprintf(ramp, sizeof(ramp), "%d", ramp_ms > 0 ? ramp_ms : 0);   // the shell ramps (setTargetAtTime)
    shell_req(REQ_BUS, bus, ramp);
}
int  world_input_action_count() { return g_action_m_count; }
const char* world_input_action_name(int i) { return (i >= 0 && i < g_action_m_count) ? g_actions_m[i].name : ""; }
const char* world_input_action_label(int i) { return (i >= 0 && i < g_action_m_count) ? g_actions_m[i].label : ""; }
const char* world_input_action_key(int i) { return (i >= 0 && i < g_action_m_count) ? g_actions_m[i].key : ""; }
void world_input_capture_key(int i) { if (i >= 0 && i < g_action_m_count) { g_capturing = true; shell_req(REQ_CAPTURE, i, g_actions_m[i].name); } }
bool world_input_capturing() { return g_capturing; }
void world_input_reset_keys() { shell_req(REQ_KEYS_RESET, 0, nullptr); }
const char* world_input_action_pad(int i) { return (i >= 0 && i < g_action_m_count) ? g_actions_m[i].pad : ""; }
void world_input_capture_pad(int i) { if (i >= 0 && i < g_action_m_count) { g_capturing = true; shell_req(REQ_CAPTURE_PAD, i, g_actions_m[i].name); } }
const char* world_input_code_of(const char* action, int cls) {
    if (!action) return "";
    for (int i = 0; i < g_action_m_count; ++i)
        if (!std::strcmp(g_actions_m[i].name, action)) return cls == INPUT_PAD ? g_actions_m[i].pad : g_actions_m[i].key;
    return "";
}
int  world_input_device() { return int(g_engine.input().device()); }
unsigned world_input_device_serial() { return g_engine.input().device_serial(); }
int  world_input_pad_family() { return g_engine.input().pad_family(); }
void world_safe_area(float* o) { if (o) for (int k = 0; k < 4; ++k) o[k] = g_safe[k]; }
void world_cursor_set(float x, float y) { g_engine.input().set_cursor(x, y); }
void world_pointer_lock(bool on) { g_engine.input().pointer_lock_request(on); }
bool world_pointer_lock_wanted() { return g_engine.input().pointer_lock_wanted(); }
bool world_pointer_locked() { return g_engine.input().pointer_locked(); }
bool world_pointer_lock_lost() { return g_engine.input().pointer_lock_lost(); }
float world_input_axis(const char* action) {
    if (!action || !*action) return 0.f;
    const u16 id = game::game_action_id(action);
    return id == 0xFFFF ? 0.f : g_engine.input().axis(id);
}
void world_input_mouse_delta(float* dx, float* dy) {
    if (dx) *dx = g_engine.input().mouse_dx();
    if (dy) *dy = g_engine.input().mouse_dy();
}
static u16 mirrored_action_id(int i) {
    return (i >= 0 && i < g_action_m_count) ? game::game_action_id(g_actions_m[i].name) : u16(0xFFFF);
}
bool world_input_action_is_axis(int i) { const u16 id = mirrored_action_id(i); return id != 0xFFFF && g_engine.input().is_axis(id); }
float world_input_axis_sensitivity(int i) {
    const u16 id = mirrored_action_id(i);
    return id == 0xFFFF ? 1.f : g_engine.input().axis_tuning(id).sensitivity;
}
bool world_input_axis_inverted(int i) {
    const u16 id = mirrored_action_id(i);
    return id != 0xFFFF && g_engine.input().axis_tuning(id).invert;
}
void world_input_set_axis(int i, float sensitivity, bool invert) {
    const u16 id = mirrored_action_id(i);
    if (id == 0xFFFF) return;
    g_engine.input().axis_set_player(id, sensitivity, invert);
    // the shell keeps it; it reads the value back through bliss_input_axis_sensitivity/_inverted
    shell_req(REQ_AXIS, int(id), g_actions_m[i].name);
}
// THE PLAYER'S PAD TUNING (input.h): set here, kept by the shell (REQ_PAD_TUNING: it reads the
// values back through bliss_input_*_tuning_get), reset with the keys
void world_input_stick_tuning(int which, float* deadzone, float* outer, float* curve, float* sensitivity,
                              bool* invert_x, bool* invert_y) {
    const InputSystem::StickTuning& s = g_engine.input().pad_tuning().stick[which == 1 ? 1 : 0];
    if (deadzone) *deadzone = s.deadzone;
    if (outer) *outer = s.outer;
    if (curve) *curve = s.curve;
    if (sensitivity) *sensitivity = s.sensitivity;
    if (invert_x) *invert_x = s.invert_x;
    if (invert_y) *invert_y = s.invert_y;
}
void world_input_set_stick_tuning(int which, float deadzone, float outer, float curve, float sensitivity,
                                  bool invert_x, bool invert_y) {
    if (which != 0 && which != 1) return;
    InputSystem::PadTuning t = g_engine.input().pad_tuning();
    t.stick[which] = InputSystem::StickTuning{ deadzone, outer, curve, sensitivity, invert_x, invert_y };
    g_engine.input().pad_set_tuning(t);
    shell_req(REQ_PAD_TUNING, which, nullptr);
}
void world_input_trigger_tuning(float* deadzone, float* press) {
    if (deadzone) *deadzone = g_engine.input().pad_tuning().trigger_deadzone;
    if (press) *press = g_engine.input().pad_tuning().trigger_press;
}
void world_input_set_trigger_tuning(float deadzone, float press) {
    InputSystem::PadTuning t = g_engine.input().pad_tuning();
    t.trigger_deadzone = deadzone; t.trigger_press = press;
    g_engine.input().pad_set_tuning(t);
    shell_req(REQ_PAD_TUNING, 2, nullptr);
}
float world_input_trigger(int which) { return g_engine.input().trigger(which); }
// REBIND WITHOUT A CAPTURE: labelled action i gets `code` ("KeyE", "MouseRight", "PadRB",
// "PadRStickX", ...) as its binding OF THAT CODE'S CLASS (pad / keyboard-mouse), taken off any
// action that had it: the capture's rule. Performed and kept by the shell (REQ_BIND), so it
// lands at the next frame boundary; world_input_action_key / _pad read it back after.
void world_input_bind_code(int i, const char* code) {
    if (i < 0 || i >= g_action_m_count || !code || !*code || std::strlen(code) > 40) return;
    char t[96]; std::snprintf(t, sizeof(t), "%s\t%s", g_actions_m[i].name, code);
    shell_req(REQ_BIND, i, t);
}
void world_pad_rumble(float strong, float weak, int ms) {
    char t[32]; std::snprintf(t, sizeof(t), "%.3f %.3f", double(strong), double(weak));
    shell_req(REQ_RUMBLE, ms, t);
}
void world_nav_set_active(bool on) { g_engine.input().nav_set_active(on); }
bool world_nav_active() { return g_engine.input().nav_active(); }
bool world_nav_pressed(int v) { return v >= 0 && v < NAVV_COUNT && g_engine.input().nav_pressed(u8(v)); }
bool world_nav_held(int v) { return v >= 0 && v < NAVV_COUNT && g_engine.input().nav_held(u8(v)); }
const char* world_nav_code(int v, int cls) {
    for (int i = 0; i < g_nav_m_count; ++i) {
        if (g_nav_m[i].verb != v) continue;
        const bool pad = !std::strncmp(g_nav_m[i].code, "Pad", 3);
        if (pad == (cls == INPUT_PAD)) return g_nav_m[i].code;
    }
    return "";
}
bool world_ui_navigable(int e) { return g_uisys.navigable(e); }
bool world_ui_visible_rect(int e, float* o) { return o && g_uisys.visible_rect(e, o); }
void world_ui_nav_hover(int e) { g_uisys.nav_hover(e); }
int  world_ui_nav_hovered() { return g_uisys.nav_hovered(); }
bool world_ui_activate(int e) { return g_uisys.activate(e); }
// THE PLAYER'S UI SCALE (accessibility; UiSystem::set_player_scale): kept by the shell, never sim state
float world_ui_scale() { return g_uisys.player_scale(); }
void world_ui_set_scale(float s) { g_uisys.set_player_scale(s); shell_req(REQ_UI_SCALE, 0, nullptr); }
void world_ui_scroll_into_view(int e) { g_uisys.scroll_into_view(e); }
int  world_ui_nav_step(const int* roots, int n, int from, int dir, bool wrap) {
    return (dir < 0 || dir > 3) ? -1 : g_uinav.step(roots, n, from, NavDir(dir), wrap);
}
int  world_ui_nav_first(const int* roots, int n, int prefer) { return g_uinav.first(roots, n, prefer); }
int  world_ui_nav_count(const int* roots, int n) { return g_uinav.count(roots, n); }
void world_ui_nav_link(int e, int dir, int to) { if (dir >= 0 && dir <= 3) g_uinav.link(e, NavDir(dir), to); }
// THE D-PAD DRIVER for a screen (2026-11-28): one call a frame while the screen is open does what
// every game would otherwise write the same way. While the UI holds the controller
// (world_nav_set_active): the focus is put on the scope's first stop when it is on none of the
// scope's stops; Up / Down / Left / Right (D-pad, left stick, arrows: the nav table) snap it,
// wrapping when asked, and scroll it into view; Accept activates it (its click). Back, the tabs,
// Alt1/2 and Leave stay the game's, through world_nav_pressed. Returns the focused node (-1 none).
int world_ui_nav_drive(const int* roots, int n, bool wrap) {
    InputSystem& in = g_engine.input();
    int cur = g_uisys.nav_hovered();
    if (!in.nav_active()) return cur;
    static NavCandidate cand[UiNav::MAX_CANDIDATES];
    const int k = g_uinav.gather(roots, n, cand, UiNav::MAX_CANDIDATES);
    if (k <= 0) return -1;
    // A TEXT FIELD OF THIS SCREEN HAS FOCUS (Accept on it, or a click): the D-pad moves its caret
    // instead of the focus, and Back gives the field up — and is USED UP, so the same press does
    // not also close the screen (world_nav_pressed(NAV_BACK_V) is false this frame).
    const int fld = g_uisys.focus();
    bool fld_here = false;
    for (int j = 0; j < k && !fld_here && fld >= 0; ++j) fld_here = cand[j].node == fld;
    if (fld_here) {
        static const int CARET_KEYS[4] = { UIK_UP, UIK_DOWN, UIK_LEFT, UIK_RIGHT };
        for (int d = 0; d < 4; ++d)
            if (in.nav_pressed(u8(NAVV_UP + d))) g_uisys.key(CARET_KEYS[d], false, false);
        if (in.nav_pressed(NAVV_BACK)) { g_uisys.set_focus(-1); in.nav_consume(NAVV_BACK); }
        in.nav_consume(NAVV_ACCEPT);          // A on the field it is already in does nothing
        if (cur != fld) g_uisys.nav_hover(fld);
        return fld;
    }
    bool in_scope = false;
    for (int j = 0; j < k && !in_scope && cur >= 0; ++j) in_scope = cand[j].node == cur;
    if (!in_scope) {                                  // nothing of this screen focused: its first stop
        cur = g_uinav.first(roots, n, -1);
        if (cur >= 0) { g_uisys.nav_hover(cur); g_uisys.scroll_into_view(cur); }
        return cur;
    }
    for (int d = 0; d < 4; ++d) {
        if (!in.nav_pressed(u8(NAVV_UP + d))) continue;
        const int next = g_uinav.step(roots, n, cur, NavDir(d), wrap);
        if (next >= 0 && next != cur) { cur = next; g_uisys.nav_hover(cur); g_uisys.scroll_into_view(cur); }
    }
    if (in.nav_pressed(NAVV_ACCEPT) && cur >= 0) g_uisys.activate(cur);
    return cur;
}
void world_ui_nav_exclude(int e, bool on) { g_uinav.exclude(e, on); }
void world_ui_nav_include(int e, bool on) { g_uinav.include(e, on); }
bool world_ui_insert_text(const char* s) { return s && g_uisys.insert_text(s); }
bool world_ui_key(int k) { return g_uisys.key(k, false, false); }
int world_local_player() { return g_net.active() ? int(g_net.config().local_player) : 0; }
// Drop-in (late join): config().player_count is only who was present at the session's
// origin tick; peers join and leave after it. The live roster is the answer, the same one
// world_net_present_count gives (and world_local_player is world_net_local_slot).
int world_player_count() { return g_net.active() ? int(g_net.member_count()) : 1; }
int world_camera_for_player(int player) {
    if (T_CAMERA < 0) return -1;
    for (u32 i = 0; i < g_comps.instance_count(u32(T_CAMERA)); ++i) {
        const auto* c = static_cast<const CameraCompState*>(g_comps.instance_state_c(u32(T_CAMERA), i));
        const i32 e = g_comps.instance_entity(u32(T_CAMERA), i);
        if (c->enabled >= 500 && (c->player + 500) / 1000 == player && g_entities.active_world(e)) return e;
    }
    return -1;
}
void world_camera_follow(int e) { game::player_camera_follow(e); }
bool world_camera_lens(int e, float* fov_deg, float* near_plane, float* far_plane) {
    const auto* c = (T_CAMERA >= 0 && g_entities.is_object(e))
        ? static_cast<const CameraCompState*>(g_comps.state_c(u32(T_CAMERA), e)) : nullptr;
    if (!c) return false;
    if (fov_deg) *fov_deg = float(c->fov) / 1000.f;
    if (near_plane) *near_plane = float(c->near_clip) / 1000.f;
    if (far_plane) *far_plane = float(c->far_clip) / 1000.f;
    return true;
}
bool world_camera_set_lens(int e, float fov_deg, float near_plane, float far_plane) {
    if (T_CAMERA < 0 || !g_entities.is_object(e) || !g_comps.has(u32(T_CAMERA), e)) return false;
    auto milli = [](float v) { return v > 0.f ? i32(v * 1000.f + 0.5f) : 0; };
    g_comps.set_field(u32(T_CAMERA), e, 4, milli(fov_deg));
    g_comps.set_field(u32(T_CAMERA), e, 5, milli(near_plane));
    g_comps.set_field(u32(T_CAMERA), e, 6, milli(far_plane));
    if (game::player_camera_followed() == e) game::player_camera_apply();
    return true;
}
int  world_camera_followed() { return game::player_camera_followed(); }
int world_persist_count() { return g_persist_count; }
const char* world_persist_name(int i) {
    return (i >= 0 && i < g_persist_count) ? g_persist[i].key : "";
}
// Nothing to write here, and that is the design: the shell owns storage, so the
// most this can do is tell it there is something worth writing. It bumps the
// revision the shell already watches, which turns "flush" into "you will not
// have to wait for the next change to notice".
void world_persist_flush() { ++g_persist_rev; }

int world_instantiate(int src, int parent) { return bliss_instantiate(src, parent); }
void world_destroy_object(int e) { bliss_object_destroy(e); }
void world_set_world_pos_milli(int e, int xm, int ym, int zm) {
    if (!g_entities.is_object(e)) return;
    Vec3fp w = { fp::from_ratio(xm, 1000), fp::from_ratio(ym, 1000),
                 fp::from_ratio(zm, 1000) };
    g_entities.local(e).pos = world_to_parent_local(g_entities.parent(e), w);
}
// (to a micrometre and a millionth: at the eye a millimetre is two or three pixels, and a thousandth of a quaternion as many)
void world_set_world_pose_frame(int e, const float* pos3, const float* quat4) {
    if (!g_entities.is_object(e) || !pos3 || !quat4) return;
    const auto fine = [](float v) { return fp::from_ratio(i64(std::llround(double(v) * 1e6)), 1000000); };
    const i32 p = g_entities.parent(e);
    Transform& t = g_entities.local(e);
    t.pos = world_to_parent_local(p, Vec3fp{ fine(pos3[0]), fine(pos3[1]), fine(pos3[2]) });
    const Quatfp q{ fine(quat4[0]), fine(quat4[1]), fine(quat4[2]), fine(quat4[3]) };
    t.rot = p > EntityPool::ROOT ? q_mul(q_conjugate(g_entities.world(p).rot), q) : q;
}
bool world_reparent_keep_world(int e, int new_parent) {
    return reparent_keep_world(e, new_parent);
}
int world_sim_hz() { return g_engine.sim_hz(); }

// ---- rooms (portals.inc) ------------------------------------------------------------------------
int world_region_containing(int e) { return region_containing(e); }
bool world_portal_traverse(int body, int portal, const int* carried, int n) {
    return portal_traverse(body, portal, carried, n);
}
void world_cmd_portal(int body, int portal, const int* carried, int n) {
    i32 c[6] = { -1, -1, -1, -1, -1, -1 };
    for (int k = 0; k < n && k < 6 && carried; ++k) c[k] = carried[k];
    submit_cmd({ body, portal, c[0], c[1], c[2], c[3], c[4], c[5], CMD_PORTAL, 0 });
}
int world_portal_target(int portal) {
    if (T_PORTAL < 0 || !g_entities.is_object(portal)) return -1;
    const auto* P = static_cast<const PortalState*>(g_comps.state(u32(T_PORTAL), portal));
    return P ? P->target : -1;
}
void world_set_follower(int e, int leader) {
    if (T_FOLLOWER < 0 || !g_entities.is_object(e) || e == leader) return;
    if (!g_comps.has(u32(T_FOLLOWER), e)) { if (leader < 0) return; g_comps.attach(u32(T_FOLLOWER), e); }
    auto* F = static_cast<FollowerState*>(g_comps.state(u32(T_FOLLOWER), e));
    if (F) F->leader = g_entities.is_object(leader) ? leader : -1;
}
int world_follower_leader(int e) {
    if (T_FOLLOWER < 0 || !g_entities.is_object(e)) return -1;
    const auto* F = static_cast<const FollowerState*>(g_comps.state(u32(T_FOLLOWER), e));
    return F ? F->leader : -1;
}
void world_portal_set_enabled(int portal, bool on) {
    if (T_PORTAL < 0 || !g_entities.is_object(portal)) return;
    auto* P = static_cast<PortalState*>(g_comps.state(u32(T_PORTAL), portal));
    if (P) P->enabled = on ? 1000 : 0;
}

// ---- physics: the advanced model's game-facing calls (world_api.h) --------------------------
int world_physics_model() { return g_physics_model; }
EventBus& W_sim_bus() { return g_engine.sim_bus(); }
void world_phys_set_gravity(const Vec3fp& g) { g_phys_gravity = g; }
Vec3fp world_phys_gravity() { return g_phys_gravity; }

static RigidBodyState* rb_for_write(int e) {
    if (!g_entities.is_object(e)) return nullptr;
    RigidBodyState* r = rigidbody_of(e);
    if (r) r->wake = 1;
    return r;
}
// A VERB ON ANY BODY: in the pools, or in a stored room's record (physics residency: what the verb does
// with residency off, the room asleep — the record is that room's state). f(RigidBodyState*), true if
// the body is there either way.
template <typename F> static bool rb_edit(int e, F f) {
    if (!g_entities.is_object(e) || T_RIGIDBODY < 0) return false;
    if (RigidBodyState* r = rigidbody_of(e)) { f(r); return true; }
    return residency_stored_edit(e, u32(T_RIGIDBODY), sizeof(RigidBodyState), [&](void* p) { f(static_cast<RigidBodyState*>(p)); });
}
// ...and a look at one (a copy; nothing taken back): false if there is none
static bool rb_look(int e, RigidBodyState& out, int why) {
    if (!g_entities.is_object(e) || T_RIGIDBODY < 0) return false;
    if (const RigidBodyState* r = rigidbody_c(e)) { out = *r; return true; }
    return residency_stored_read(e, u32(T_RIGIDBODY), &out, sizeof out, why);
}
static void add3(i64* p, const Vec3fp& v) { p[0] += v.x.raw; p[1] += v.y.raw; p[2] += v.z.raw; }
// The COM in the world as the body stands now (a fresh pass's, else the object origin).
static Vec3fp rb_com_world(int e) {
    if (g_phys_fresh && u32(e) < ENTITY_CAP && g_rb_of_entity && g_rb_of_entity[e] >= 0)
        return g_rbw.bodies[g_rb_of_entity[e]].x;
    // a body the solver did not step stood still: its COM is where the query world posed it
    if (g_phys_fresh && u32(e) < ENTITY_CAP && g_qb_of_entity && g_qb_of_entity[e] >= 0) {
        const Transform& ow = g_entities.world(e);
        return ow.pos + q_rotate(ow.rot, g_qb_com[g_qb_of_entity[e]]);
    }
    return g_entities.world(e).pos;
}
// (each: a body in a stored room too, into its record: rb_edit)
void world_rb_add_force(int e, const Vec3fp& f) { rb_edit(e, [&](RigidBodyState* r) { r->wake = 1; add3(&r->fx, f); }); }
void world_rb_add_torque(int e, const Vec3fp& t) { rb_edit(e, [&](RigidBodyState* r) { r->wake = 1; add3(&r->tx, t); }); }
void world_rb_add_force_at(int e, const Vec3fp& f, const Vec3fp& p) {
    const Vec3fp arm = p - rb_com_world(e);
    rb_edit(e, [&](RigidBodyState* r) { r->wake = 1; add3(&r->fx, f); add3(&r->tx, fp_cross(arm, f)); });
}
void world_rb_add_impulse(int e, const Vec3fp& j) { rb_edit(e, [&](RigidBodyState* r) { r->wake = 1; add3(&r->jx, j); }); }
void world_rb_add_impulse_at(int e, const Vec3fp& j, const Vec3fp& p) {
    const Vec3fp arm = p - rb_com_world(e);
    rb_edit(e, [&](RigidBodyState* r) { r->wake = 1; add3(&r->jx, j); add3(&r->kx, fp_cross(arm, j)); });
}
void world_rb_set_velocity(int e, const Vec3fp& v) {
    rb_edit(e, [&](RigidBodyState* r) { r->wake = 1; r->vx = v.x.raw; r->vy = v.y.raw; r->vz = v.z.raw; });
}
void world_rb_set_angular_velocity(int e, const Vec3fp& w) {
    rb_edit(e, [&](RigidBodyState* r) { r->wake = 1; r->wx = w.x.raw; r->wy = w.y.raw; r->wz = w.z.raw; });
}
Vec3fp world_rb_velocity(int e) {
    RigidBodyState r;
    return rb_look(e, r, RES_WHY_VELOCITY) ? v3raw(r.vx, r.vy, r.vz) : Vec3fp{};
}
Vec3fp world_rb_angular_velocity(int e) {
    RigidBodyState r;
    return rb_look(e, r, RES_WHY_ANGULAR) ? v3raw(r.wx, r.wy, r.wz) : Vec3fp{};
}
// BLISS_TRACE_THAW=1 (2026-12-06, slotted bodies found thawed): every thaw of a frozen body, its tick and
// entity, on stderr; the engine itself never thaws one (dense_physics' freeze_check), so the line names the game's call
static void rb_trace_thaw(int e, const char* how) {
#ifdef __EMSCRIPTEN__
    // never getenv on the web: it makes emscripten declare a global `var ENV`, and game.html's own
    // `const ENV` then fails to parse ("Identifier 'ENV' has already been declared"): no game page
    static const bool on = false;
#else
    static const bool on = std::getenv("BLISS_TRACE_THAW") != nullptr;
#endif
    if (!on || !world_rb_kinematic(e)) return;
    std::fprintf(stderr, "[bliss] thaw: tick %llu, entity %d (%s), by %s\n", (unsigned long long)g_engine.current_tick(), e,
                 g_table.get_str(u32(g_entities.name_idx(e))), how);
}
void world_rb_set_kinematic(int e, bool on) {
    if (!on) rb_trace_thaw(e, "world_rb_set_kinematic(false)");
    rb_edit(e, [&](RigidBodyState* r) {
        r->wake = 1;
        r->kinematic = on ? 1000 : 0;
        r->has_last = 0;              // a switch is not a move
        if (on) { r->vx = r->vy = r->vz = r->wx = r->wy = r->wz = 0; }
    });
}
bool world_rb_kinematic(int e) {
    RigidBodyState r;
    return rb_look(e, r, RES_WHY_KINEMATIC) && r.kinematic > 500;
}
// FREEZE / THAW (2026-11-25: an item in a slot is collidable but not movable). Freeze snaps the
// body to a world pose and makes it kinematic AT REST: the snap is a teleport, never a sweep
// (has_last cleared, so the pass sees no motion to push with), velocities zeroed, the hold let go.
// A frozen body is never part of a dynamic island, so neither freezing nor thawing one wakes its
// neighbours. Thaw makes it dynamic again where it stands, at rest and awake. Both are ordinary
// SERIALIZED state — a snapshot, a save and a late joiner carry them exactly.
void world_rb_freeze(int e, const Vec3fp& pos, const Quatfp& rot) {
    if (!g_entities.is_object(e)) return;
    // the body: in the pools, or in its stored room's record (late-join's drift: a body racked into a
    // stored room was left on the floor)
    const bool there = rb_edit(e, [&](RigidBodyState* r) {
        r->kinematic = 1000;
        r->has_last = 0;
        r->wake = 0;
        r->hold_on = 0; r->hold_rot = 0;
        r->vx = r->vy = r->vz = r->wx = r->wy = r->wz = 0;
        r->fx = r->fy = r->fz = r->tx = r->ty = r->tz = 0;
        r->jx = r->jy = r->jz = r->kx = r->ky = r->kz = 0;
    });
    if (!there) return;
    Transform& lt = g_entities.local(e);
    const i32 par = g_entities.parent(e);
    if (par == EntityPool::ROOT) { lt.pos = pos; lt.rot = rot; }
    else {
        lt.pos = world_to_parent_local(par, pos);
        lt.rot = q_normalize(q_mul(q_conjugate(g_entities.world(par).rot), rot));
    }
    g_entities.update_world();
}
void world_rb_unfreeze(int e) {
    rb_trace_thaw(e, "world_rb_unfreeze");
    rb_edit(e, [](RigidBodyState* r) {
        r->kinematic = 0;
        r->has_last = 0;                  // where it stands is not a move
        r->vx = r->vy = r->vz = r->wx = r->wy = r->wz = 0;
        r->awake = 1; r->sleep_ticks = 0;
        r->wake = 1;
    });
}
bool world_rb_frozen(int e) { RigidBodyState r; return rb_look(e, r, RES_WHY_FROZEN) && r.kinematic > 500; }

// ---- REGIONS: the game-facing calls (world_api.h, engine/scene/region.h) ---------------------
static RegionState* region_state(int e) {
    return (T_REGION >= 0 && g_entities.is_object(e))
        ? static_cast<RegionState*>(g_comps.state(u32(T_REGION), e)) : nullptr;
}
int world_region_of(int e) { return g_entities.is_object(e) ? region_of(e) : -1; }
bool world_region_awake(int region) {
    const RegionState* R = region_state(region);
    return !R || R->awake != 0;
}
bool world_region_frozen(int e) { return region_gate() && region_frozen(e); }
void world_region_set_control(int region, int control) {
    if (RegionState* R = region_state(region))
        R->control = control == REGION_DORMANT ? REGION_DORMANT : control == REGION_AWAKE ? REGION_AWAKE : REGION_AUTO;
}
int world_region_control(int region) {
    const RegionState* R = region_state(region);
    return R ? (R->control > 1500 ? REGION_DORMANT : R->control > 500 ? REGION_AWAKE : REGION_AUTO) : REGION_AUTO;
}
int world_region_occupants(int region) {
    const RegionState* R = region_state(region);
    return R ? R->occupants : 0;
}
void world_region_set_occupant(int e, bool on) {
    if (T_OCCUPANT < 0 || !g_entities.is_object(e)) return;
    auto* O = static_cast<RegionOccupantState*>(g_comps.state(u32(T_OCCUPANT), e));
    if (!O && on && g_comps.attach(u32(T_OCCUPANT), e) >= 0)
        O = static_cast<RegionOccupantState*>(g_comps.state(u32(T_OCCUPANT), e));
    if (O) O->enabled = on ? 1000 : 0;
}

// THE PORTAL. Moves `e` (and everything under it) to a world pose under `dest_parent` — the room
// it arrives in, usually — in one step: a teleport, never a sweep. The object's own motion is
// turned with it (keep_velocity: a crate thrown through a door flies on out of the other one; the
// turn is from the object's old world orientation to the new one), or stopped. A body arrives
// awake, with no trajectory charged for the jump (has_last cleared, as world_rb_freeze does), and
// a hold on it is carried across with it. Its contacts in the room it left end there on the next
// pass (EXIT events) — or are suspended, if that room has just gone dormant. Simulation: call it
// from a game command or on_tick; every peer moves the same object at the same tick. The drawn
// object does not slide across the world from where it was: the frame after arrives there.
bool world_teleport(int e, int dest, const Vec3fp& pos, const Quatfp& rot, bool keep_velocity) {
    if (!g_entities.is_object(e)) return false;
    if (dest < 0) dest = EntityPool::ROOT;
    if (dest != EntityPool::ROOT && (!g_entities.is_object(dest) || entity_under(dest, e))) return false;
    const Transform from = g_entities.world(e);
    if (g_entities.parent(e) != dest && !g_entities.reparent(e, dest)) return false;
    Transform& lt = g_entities.local(e);
    if (dest == EntityPool::ROOT) {
        lt.pos = pos; lt.rot = rot; lt.scale = from.scale;
    } else {
        const Transform& pw = g_entities.world(dest);
        lt.pos = world_to_parent_local(dest, pos);
        lt.rot = q_normalize(q_mul(q_conjugate(pw.rot), rot));
        lt.scale = pw.scale.raw != 0 ? from.scale / pw.scale : from.scale;
    }
    g_entities.update_world();
    const Quatfp dq = q_normalize(q_mul(rot, q_conjugate(from.rot)));
    auto carry = [&](i64* p) {                 // a world point carried rigidly with the object
        const Vec3fp w = pos + q_rotate(dq, v3raw(p[0], p[1], p[2]) - from.pos);
        p[0] = w.x.raw; p[1] = w.y.raw; p[2] = w.z.raw;
    };
    auto turn = [&](i64* p) {                  // a world direction turned with it
        const Vec3fp w = q_rotate(dq, v3raw(p[0], p[1], p[2]));
        p[0] = w.x.raw; p[1] = w.y.raw; p[2] = w.z.raw;
    };
    auto turn_q = [&](i64* q) {
        const Quatfp w = q_normalize(q_mul(dq, qraw(q[0], q[1], q[2], q[3])));
        q[0] = w.x.raw; q[1] = w.y.raw; q[2] = w.z.raw; q[3] = w.w.raw;
    };
    rb_edit(e, [&](RigidBodyState* r) {        // (a body in a stored room too: its record)
        r->has_last = 0;                       // where it lands is not a move
        if (keep_velocity) { turn(&r->vx); turn(&r->wx); }
        else { r->vx = r->vy = r->vz = r->wx = r->wy = r->wz = 0; }
        if (r->kinematic <= 500) { r->awake = 1; r->sleep_ticks = 0; r->wake = 1; }
        if (r->hold_on) { carry(&r->htx); carry(&r->hpx); turn_q(&r->hqx); turn_q(&r->hpqx); }
    });
    if (T_COLLIDER >= 0)
        if (ColliderState* c = collider_of(e)) c->has_prev = 0;   // the simple model: no trajectory
    // presentation: no blend from where it left (meshes at the next cache, sprites and lights now)
    if (g_snap_n < 32) g_snap_roots[g_snap_n++] = e;
    else g_snap_roots[31] = EntityPool::ROOT;  // more than a tick's worth: snap everything once
    if (g_spr_stamp) {
        u32 sp = 0;
        g_frozen_stack[sp++] = e;              // (the walk's scratch: region_gate is not running)
        while (sp) {
            const i32 x = g_frozen_stack[--sp];
            if (u32(x) < ENTITY_CAP) g_spr_stamp[x] = 0;
            for (i32 c = g_entities.first_child(x); c != ENTITY_NONE; c = g_entities.next_sibling(c))
                if (sp < ENTITY_CAP) g_frozen_stack[sp++] = c;
        }
    }
    return true;
}
bool world_rb_asleep(int e) {
    RigidBodyState r;
    return rb_look(e, r, RES_WHY_ASLEEP) && !r.awake;
}
void world_rb_wake(int e) { rb_edit(e, [](RigidBodyState* r) { r->wake = 1; }); }

bool world_rb_hold(int e, const Vec3fp& grab, const Vec3fp& target, const Quatfp* rot, const WorldHold& h) {
    if (g_physics_model != 1 || !g_entities.is_object(e)) return false;
    RigidBodyState* r = rigidbody_of(e);
    if (!r || r->kinematic > 500 || r->mass <= 0) return false;
    const Transform& w = g_entities.world(e);
    const Vec3fp gl = q_rotate(q_conjugate(w.rot), grab - w.pos);   // the grab point, object frame
    r->hrx = gl.x.raw; r->hry = gl.y.raw; r->hrz = gl.z.raw;
    r->htx = r->hpx = target.x.raw; r->hty = r->hpy = target.y.raw; r->htz = r->hpz = target.z.raw;
    const Quatfp q = rot ? *rot : w.rot;
    r->hqx = r->hpqx = q.x.raw; r->hqy = r->hpqy = q.y.raw; r->hqz = r->hpqz = q.z.raw; r->hqw = r->hpqw = q.w.raw;
    r->h_compliance = h.stiffness.raw > 0 ? (fp_one / h.stiffness).raw : 0;
    r->h_ang_compliance = h.angular_stiffness.raw > 0 ? (fp_one / h.angular_stiffness).raw : 0;
    r->h_damping = h.damping.raw;
    r->h_max_force = h.max_force.raw;
    r->hold_rot = (h.rotate && rot) ? 1 : 0;
    r->hold_on = 1;
    r->wake = 1;
    return true;
}
void world_rb_hold_move(int e, const Vec3fp& target, const Quatfp* rot) {
    RigidBodyState* r = g_entities.is_object(e) ? rigidbody_of(e) : nullptr;
    if (!r || !r->hold_on) return;
    r->htx = target.x.raw; r->hty = target.y.raw; r->htz = target.z.raw;
    if (rot) { r->hqx = rot->x.raw; r->hqy = rot->y.raw; r->hqz = rot->z.raw; r->hqw = rot->w.raw; }
}
// A LET-GO LEAVES WITH THE HAND (2026-12-03, late-join's drop probe: a body flung 33 m and under the
// floor). The hold is a stiff spring: a body pulled up off a heap chases the hand at up to 26 m/s for a
// few ticks before it settles, and a drop in those ticks let it go with the spring's speed. Let go, a
// held body keeps the hand's velocity (the target's move this tick, at most HAND_MAX: a teleport of the
// player is not a swing) and at most LET_GO_SLIP more, and a gentle spin. A throw sets its own velocity
// after this (world_rb_throw).
void world_rb_release(int e) {
    RigidBodyState* r = g_entities.is_object(e) ? rigidbody_of(e) : nullptr;
    if (!r) return;
    if (r->hold_on) {
        static const fp HAND_MAX = fp::from_int(6), LET_GO_SLIP = fp_one, SPIN_MAX = fp::from_int(3);
        const int hz = g_engine.sim_hz() > 0 ? g_engine.sim_hz() : 30;
        auto cap = [](Vec3fp v, fp most) { const fp m = fp_length(v); return m > most ? v * (most / m) : v; };
        const Vec3fp hand = cap((v3raw(r->htx, r->hty, r->htz) - v3raw(r->hpx, r->hpy, r->hpz)) * fp::from_int(hz), HAND_MAX);
        const Vec3fp v = hand + cap(v3raw(r->vx, r->vy, r->vz) - hand, LET_GO_SLIP);
        const Vec3fp w = cap(v3raw(r->wx, r->wy, r->wz), SPIN_MAX);
        r->vx = v.x.raw; r->vy = v.y.raw; r->vz = v.z.raw;
        r->wx = w.x.raw; r->wy = w.y.raw; r->wz = w.z.raw;
    }
    r->hold_on = 0; r->hold_rot = 0; r->wake = 1;
}
void world_rb_throw(int e, const Vec3fp& v) { world_rb_release(e); world_rb_set_velocity(e, v); }
bool world_rb_held(int e) {
    const RigidBodyState* r = g_entities.is_object(e) ? rigidbody_c(e) : nullptr;
    return r && r->hold_on;
}
fp world_rb_hold_error(int e) {
    const RigidBodyState* r = g_entities.is_object(e) ? rigidbody_c(e) : nullptr;
    if (!r || !r->hold_on) return fp_zero;
    const Transform& w = g_entities.world(e);
    const Vec3fp gp = w.pos + q_rotate(w.rot, v3raw(r->hrx, r->hry, r->hrz));
    return fp_length(v3raw(r->htx, r->hty, r->htz) - gp);
}

// Queries read the solver's colliders. When this tick's pass has not run (or the scene changed
// since), gather the scene first — the same function of the scene, so still deterministic.
static bool phys_query_world() {
    if (!physics_alloc()) return false;
    if (!g_phys_fresh) {
        physics_gather(g_physics_model == 1, false);       // the query world, posed
        g_phys_fresh = true;
    }
    return true;
}
static i32 phys_ignore(int body_entity) {
    return (body_entity >= 0 && u32(body_entity) < ENTITY_CAP) ? g_qb_of_entity[body_entity] : -1;
}
static void phys_hit_out(const RbHit& h, WorldPhysHit* out) {
    if (!out) return;
    out->collider = h.collider >= 0 ? g_q_ent[h.collider] : -1;
    const i32 b = h.collider >= 0 ? g_rbq.cols[h.collider].body : -1;
    out->body = b >= 0 ? g_qb_ent[b] : -1;
    out->t = h.t; out->point = h.point; out->normal = h.normal;
}
bool world_phys_raycast(const Vec3fp& o, const Vec3fp& d, fp max, unsigned mask, WorldPhysHit* out,
                        int ignore_body, bool triggers) {
    if (out) *out = WorldPhysHit{};
    if (!phys_query_world()) return false;
    RbHit h;
    if (!rb_raycast(g_rbq, o, d, max, mask, triggers, phys_ignore(ignore_body), &h)) return false;
    phys_hit_out(h, out);
    return true;
}
static bool phys_sweep(const RbShape& s, const Vec3fp& from, const Quatfp& rot, const Vec3fp& to,
                       unsigned mask, WorldPhysHit* out, int ignore_body, bool leaving_free) {
    if (out) *out = WorldPhysHit{};
    if (!phys_query_world()) return false;
    RbPose p; p.p = from; p.q = rot;
    RbHit h;
    if (!rb_sweep(g_rbq, s, p, to, mask, phys_ignore(ignore_body), &h, leaving_free)) return false;
    phys_hit_out(h, out);
    return true;
}
bool world_phys_sweep_sphere(const Vec3fp& from, const Vec3fp& to, fp radius, unsigned mask,
                             WorldPhysHit* out, int ignore_body, bool leaving_free) {
    RbShape s; s.kind = RB_SPHERE; s.radius = radius;
    return phys_sweep(s, from, Quatfp::identity(), to, mask, out, ignore_body, leaving_free);
}
bool world_phys_sweep_box(const Vec3fp& from, const Quatfp& rot, const Vec3fp& half, const Vec3fp& to,
                          unsigned mask, WorldPhysHit* out, int ignore_body, bool leaving_free) {
    RbShape s; s.kind = RB_BOX; s.half = half;
    return phys_sweep(s, from, rot, to, mask, out, ignore_body, leaving_free);
}
bool world_phys_sweep_capsule(const Vec3fp& from, const Quatfp& rot, fp radius, fp half_segment,
                              const Vec3fp& to, unsigned mask, WorldPhysHit* out, int ignore_body, bool leaving_free) {
    RbShape s; s.kind = RB_CAPSULE; s.radius = radius; s.half = { fp_zero, half_segment, fp_zero };
    return phys_sweep(s, from, rot, to, mask, out, ignore_body, leaving_free);
}
static int phys_overlap(const RbShape& s, const RbPose& p, unsigned mask, int* out, int cap,
                        int ignore_body, bool triggers) {
    if (!phys_query_world()) return 0;
    static i32 idx[256];
    const u32 n = rb_overlap(g_rbq, s, p, mask, triggers, phys_ignore(ignore_body), idx, 256);
    const u32 m = n < 256 ? n : 256;
    for (u32 i = 0; i < m && out && int(i) < cap; ++i) out[i] = g_q_ent[idx[i]];
    return int(n);
}
int world_phys_overlap_sphere(const Vec3fp& c, fp radius, unsigned mask, int* out, int cap,
                              int ignore_body, bool triggers) {
    RbShape s; s.kind = RB_SPHERE; s.radius = radius;
    RbPose p; p.p = c;
    return phys_overlap(s, p, mask, out, cap, ignore_body, triggers);
}
int world_phys_overlap_box(const Vec3fp& c, const Quatfp& rot, const Vec3fp& half, unsigned mask,
                           int* out, int cap, int ignore_body, bool triggers) {
    RbShape s; s.kind = RB_BOX; s.half = half;
    RbPose p; p.p = c; p.q = rot;
    return phys_overlap(s, p, mask, out, cap, ignore_body, triggers);
}
} // namespace game

// SAVES (both builds): slots, write-verify-swap, export / import, the flush handshake
#include "save_slots.inc"
// THE DATA PACK (both builds): a game's data files beside the wasm, loaded before bliss_init
#include "data_pack.inc"
// ACCESSIBILITY (both builds): captions, reduced motion, readable text
#include "accessibility.inc"
// A SYNTHETIC WORLD AT 120k OBJECTS, test code: bliss_smoke --scale, and tests/e2e_scale.js in a fixture web build
#if !defined(__EMSCRIPTEN__) || defined(BLISS_TEST_FIXTURES)
#include "scale_world.inc"
#endif
// THE DOCUMENT VIEW (both builds): a page background with the text laid into it
#include "docview.inc"

#if !defined(__EMSCRIPTEN__) && !defined(BLISS_NO_SMOKE_MAIN)
// ---- native smoke ------------------------------------------------------------
// Boot, drive the default scene, then prove every serialized contract:
// movement, combat, respawn, direct flight, .bsb byte-stability, hash-exact
// save/resume, the game command wire, and the full strategic loop on a
// scene built entirely from objects + attached components.
// ---- smoke fixtures: test-only, no game in them ------------------------------
// A MOVER: an object the harness walks toward a target at a fixed speed, through the engine's
// motion hook (game_register_motion_tick), so the physics pass sees the move in the same tick —
// exactly how a game moves its bodies. Positions live in the transforms (saved, hashed); the
// targets are the harness's own statics, set before the frames that use them.
struct SmokeMover { i32 e; Vec3fp target; fp step; };
static SmokeMover g_movers[256];
static int g_mover_count = 0;
static void smoke_motion(unsigned long long) {
    for (int i = 0; i < g_mover_count; ++i) {
        SmokeMover& m = g_movers[i];
        if (!g_entities.is_object(m.e)) continue;
        if (game::world_region_frozen(m.e)) continue;   // a game's own system skips dormant rooms
        Transform& t = g_entities.local(m.e);
        const Vec3fp d = m.target - t.pos;
        const fp len = fp_length(d);
        if (len <= m.step) t.pos = m.target;
        else t.pos = t.pos + d * (m.step / len);
    }
}
static void smoke_mover_add(i32 e) {
    static bool hooked = false;
    if (!hooked) {   // a new scene forgets the movers (entity ids are reused)
        game::game_register_motion_tick(&smoke_motion);
        game::game_register_scene_hooks([] { g_mover_count = 0; }, nullptr);
        hooked = true;
    }
    for (int i = 0; i < g_mover_count; ++i) if (g_movers[i].e == e) return;
    if (g_mover_count < 256) g_movers[g_mover_count++] = { e, g_entities.local(e).pos, fp::from_ratio(1, 2) };
}
static void smoke_move(i32 e, int xm, int ym, int zm) {
    for (int i = 0; i < g_mover_count; ++i)
        if (g_movers[i].e == e) g_movers[i].target = { fp::from_ratio(xm, 1000), fp::from_ratio(ym, 1000), fp::from_ratio(zm, 1000) };
}
// A SNAPSHOT RESTORE brings the objects back under the same ids but tears the scene down first,
// which clears the movers; the movers are the harness's own state (a game would keep them in its
// own components), so a restore in the harness carries them across.
static bool smoke_load(int len) {
    static SmokeMover keep[256];
    const int n = g_mover_count;
    std::memcpy(keep, g_movers, sizeof(SmokeMover) * usize(n));
    if (!bliss_snapshot_restore(len)) return false;
    std::memcpy(g_movers, keep, sizeof(SmokeMover) * usize(n));
    g_mover_count = n;
    return true;
}
// THE FIXTURE SCENE: a grid of 64 sprite objects, 16 of them colliders walking to the far side
// of the grid, so a scene has content, motion and contacts to save, hash and reload.
static void smoke_scene() {
    g_mover_count = 0;
    scene_new("Smoke Scene");
    int k = 0;
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c, ++k) {
            const i32 e = g_entities.create(EntityPool::ROOT);
            char nm[24]; std::snprintf(nm, sizeof(nm), "Item %d", k);
            g_entities.set_name_idx(e, g_table.add_str(nm));
            g_entities.local(e).pos = { fp::from_int(c * 6), fp_zero, fp::from_int(r * 6) };
            g_comps.attach(u32(T_SPRITE), e);
            g_comps.set_field(u32(T_SPRITE), e, 4, 30000);
            if (k % 4 == 0) {
                g_comps.attach(u32(T_COLLIDER), e);
                g_comps.set_field(u32(T_COLLIDER), e, 0, 1500);
                smoke_mover_add(e);
                smoke_move(e, (42 - c * 6) * 1000, 0, (42 - r * 6) * 1000);
            }
        }
    scene_finish();
}

// ---- REGIONS: WHAT A SLEEPING ROOM COSTS (bliss_smoke --regions-perf) -------------------------
// Its own process, because it needs caps the smoke's other lanes do not (caps are fixed at boot):
// eleven regions of 300 bodies, each body a rigid body with a mesh, 60 m apart. Measured:
// the tick and the render list with every region awake (bodies asleep on their racks), with ten
// rooms dormant and one occupied, and with that one room alone in the scene — the difference
// between the last two is what ten dormant rooms cost.
static int regions_perf() {
    using namespace game;
    bliss_set_cap("entities", 16384);
    bliss_set_cap("colliders", 4096);
    bliss_set_cap("collider_pairs", 16384);
    bliss_set_cap("renders", 8192);
    if (!bliss_init_config(16, 256, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "init failed\n"); return 1; }
    bliss_set_physics_model(1);
    bliss_set_sim_hz(10);
    static i32 regions[11];
    i32 player = -1;
    auto build = [&](int nregions) {
        scene_new("Scene regions");
        const i32 body_mesh = i32(g_table.add_str("slab"));
        for (int r = 0; r < nregions; ++r) {
            regions[r] = g_entities.create(EntityPool::ROOT);
            g_entities.local(regions[r]).pos = { fp::from_int(r * 60), fp_zero, fp_zero };
            g_comps.attach(u32(T_REGION), regions[r]);
            g_comps.set_field(u32(T_REGION), regions[r], 4, 25000);
            g_comps.set_field(u32(T_REGION), regions[r], 6, 25000);
            auto box = [&](int x, int y, int z, int hx, int hy, int hz) {
                const i32 e = g_entities.create(regions[r]);
                g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
                g_comps.attach(u32(T_COLLIDER), e);
                g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
                g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
                g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
                g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
                return e;
            };
            box(0, -50, 0, 20000, 50, 20000);
            for (int s = 0; s < 10; ++s) {
                const int sx = (s % 5) * 1500 - 3000, sy = 300 + (s / 5) * 600;
                box(sx, sy, 0, 600, 10, 150);
                for (int k = 0; k < 30; ++k) {
                    const i32 b = box(sx - 580 + k * 34, sy + 10 + 110, 0, 15, 110, 80);
                    g_comps.attach(u32(T_RIGIDBODY), b);
                    g_comps.set_field(u32(T_RIGIDBODY), b, 0, 450);
                    g_comps.set_field(u32(T_RIGIDBODY), b, 9, k >= 2 ? 1000 : 0);   // two loose per rack
                    g_comps.attach(u32(T_MESH), b);
                    g_comps.set_field(u32(T_MESH), b, 0, body_mesh);
                }
            }
        }
        player = g_entities.create(EntityPool::ROOT);
        g_entities.local(player).pos = { fp_zero, fp_one, fp::from_int(2) };
        world_region_set_occupant(player, true);
        scene_finish();
        g_engine.reset_sim();
    };
    auto measure = [&](int ticks, double* render_ms) {
        double tick_ms = 0, rend = 0;
        for (int t = 0; t < ticks; ++t) {
            const double a = bliss_now_ms();
            bliss_frame(100.0);
            const double b = bliss_now_ms();
            bliss_render_instances();
            rend += bliss_now_ms() - b;
            tick_ms += b - a;
        }
        *render_ms = rend / ticks;
        return tick_ms / ticks;
    };
    // 1. every room awake (held), the loose bodies settled first
    build(11);
    for (int r = 0; r < 11; ++r) world_region_set_control(regions[r], REGION_AWAKE);
    double r_all = 0, r_ten = 0, r_one = 0, r_settle = 0;
    const double settle = measure(60, &r_settle);
    const double all_awake = measure(40, &r_all);
    const int drawn_all = bliss_rendered_instances(), bodies_all = bliss_physics_stat(0);
    // 2. ten rooms let go to auto with nobody in them: dormant from the next boundary
    for (int r = 1; r < 11; ++r) world_region_set_control(regions[r], REGION_AUTO);
    world_region_set_control(regions[0], REGION_AUTO);
    bliss_frame(100.0);
    const double ten_dormant = measure(40, &r_ten);
    const int drawn_ten = bliss_rendered_instances(), bodies_ten = bliss_physics_stat(0);
    if (std::getenv("BLISS_REGIONS_PROF")) { bliss_set_profiling(1); bliss_frame(100.0); std::printf("%s\n", bliss_stats_json()); bliss_set_profiling(0); }
    int dormant = 0;
    for (int r = 0; r < 11; ++r) dormant += world_region_awake(regions[r]) ? 0 : 1;
    // 3. the occupied room alone
    build(1);
    world_region_set_control(regions[0], REGION_AWAKE);
    measure(60, &r_one);
    world_region_set_control(regions[0], REGION_AUTO);
    const double one_region = measure(40, &r_one);
    if (dormant != 10 || bodies_ten != 300 || drawn_ten != 300) {
        std::fprintf(stderr, "regions perf: %d dormant, %d bodies stepped, %d drawn\n", dormant, bodies_ten, drawn_ten);
        return 1;
    }
    std::printf("regions perf: 11 regions x 300 bodies (%d bodies, %d meshes): settling %.3f ms/tick; all awake and "
                "asleep %.3f ms/tick, render list %.3f ms; 10 dormant + 1 occupied %.3f ms/tick (%d bodies "
                "stepped), render list %.3f ms (%d drawn); the occupied region alone %.3f ms/tick, render list %.3f ms "
                "-> ten dormant regions cost %.3f ms/tick and %.3f ms of render list\n",
                bodies_all, drawn_all, settle, all_awake, r_all, ten_dormant, bodies_ten, r_ten, drawn_ten, one_region,
                r_one, ten_dormant - one_region, r_ten - r_one);
    return 0;
}

// ---- ONE SCENE, EVERY ROOM (bliss_smoke --scene-capacity; ctest scene_capacity) ---------------
// Its own process, for the same reason as --regions-perf: caps are fixed at boot. A game whose
// rooms are regions of ONE scene (31 of them here) needs more strings, colliders
// and object references than the engine's defaults. This boots with the project caps such a
// game sets (project.json "caps" + "heaps") and proves the scene fits, round-trips byte for
// byte, loads additively, ticks under the ADVANCED physics model, and replays to the same hash.
static int scene_capacity() {
    using namespace game;
    const int REGIONS = 31, RACKS = 9, BODIES = 260, LINKED = 160, LOOSE = 20;
    bliss_set_cap("entities", 32768);
    bliss_set_cap("colliders", 16384);
    bliss_set_cap("collider_pairs", 32768);
    bliss_set_cap("strings", 16384);
    bliss_set_cap("strings_kb", 1024);
    bliss_set_cap("strings_max", 16384);         // the table may grow; this run proves it full at a limit
    bliss_set_cap("strings_max_kb", 1024);
    bliss_set_cap("scene_kb", 8192);
    bliss_set_cap("save_kb", 16384);
    bliss_set_cap("component:Joint", 8192);
    const int sim_mb = std::getenv("BLISS_CAPACITY_SIM_MB") ? std::atoi(std::getenv("BLISS_CAPACITY_SIM_MB")) : 96;
    if (!bliss_init_config(16, sim_mb, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "init failed\n"); return 1; }
    if (bliss_get_cap("strings") != 16384 || bliss_get_cap("colliders") != 16384) {
        std::fprintf(stderr, "scene capacity: the raised caps were not applied\n");
        return 1;
    }
    bliss_set_physics_model(1);
    bliss_set_sim_hz(10);
    const char* why = nullptr;
    auto fail = [&](const char* w) { why = w; std::fprintf(stderr, "scene capacity: %s\n", w); return 1; };
    static i32 regions[64];
    // 31 regions: a floor, 9 racks, 260 bodies each; every object named uniquely; 160 bodies a
    // room joined to the one before (an object reference each, disabled joints: the solver is
    // not the point), 20 bodies a region loose rigid bodies
    scene_new("All regions");
    char nm[48];
    for (int r = 0; r < REGIONS; ++r) {
        regions[r] = g_entities.create(EntityPool::ROOT);
        std::snprintf(nm, sizeof(nm), "Region %02d", r);
        g_entities.set_name_idx(regions[r], g_table.add_str(nm));
        g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), regions[r]);
        g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
        g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
        auto box = [&](const char* name, int x, int y, int z, int hx, int hy, int hz) {
            const i32 e = g_entities.create(regions[r]);
            g_entities.set_name_idx(e, g_table.add_str(name));
            g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
            g_comps.attach(u32(T_COLLIDER), e);
            g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
            g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
            g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
            g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
            return e;
        };
        std::snprintf(nm, sizeof(nm), "Region %02d floor", r);
        box(nm, 0, -50, 0, 25000, 50, 25000);
        i32 prev = -1;
        for (int s = 0; s < RACKS; ++s) {
            const int sx = (s % 3) * 7000 - 7000, sz = (s / 3) * 6000 - 6000;
            std::snprintf(nm, sizeof(nm), "Region %02d rack %d", r, s);
            box(nm, sx, 300, sz, 3000, 10, 300);
            for (int k = 0; k < BODIES / RACKS + (s < BODIES % RACKS ? 1 : 0); ++k) {
                const int idx = s * (BODIES / RACKS) + (s < BODIES % RACKS ? s : BODIES % RACKS) + k;
                std::snprintf(nm, sizeof(nm), "Region %02d rack %d body %03d", r, s, k);
                const i32 b = box(nm, sx - 2900 + k * 200, 430, sz, 15, 110, 80);
                if (idx < LINKED && prev >= 0) {
                    g_comps.attach(u32(T_JOINT), b);
                    g_comps.set_field(u32(T_JOINT), b, 1, prev);      // connected: the body before
                    g_comps.set_field(u32(T_JOINT), b, 8, 0);         // disabled
                }
                if (idx >= BODIES - LOOSE) {
                    g_comps.attach(u32(T_RIGIDBODY), b);
                    g_comps.set_field(u32(T_RIGIDBODY), b, 0, 450);
                }
                prev = b;
            }
        }
    }
    scene_finish();
    g_engine.reset_sim();
    for (int r = 0; r < REGIONS; ++r) world_region_set_control(regions[r], REGION_AWAKE);
    const u32 strings = g_table.count(), colliders = g_comps.instance_count(u32(T_COLLIDER));
    const u32 joints = g_comps.instance_count(u32(T_JOINT)), objects = g_entities.object_count();
    auto linked = [&]() {
        u32 n = 0;
        for (u32 i = 0; i < g_comps.instance_count(u32(T_JOINT)); ++i) {
            const i32 e = g_comps.instance_entity(u32(T_JOINT), i);
            const i32 c = g_comps.get_field(u32(T_JOINT), e, 1);
            if (c >= 0 && g_entities.is_object(c)) ++n;
        }
        return n;
    };
    if (strings <= 8000 || colliders <= 8000 || joints <= 4096 || linked() != joints) return fail("the scene was not built");

    // write; read back REPLACING; write again: the bytes must be identical
    const int n1 = bliss_bsb_write();
    if (n1 <= 0) return fail("the scene did not write (scene_kb / strings too small?)");
    std::vector<u8> a(g_bsb, g_bsb + n1);
    if (!bliss_bsb_load(n1)) return fail("the written scene did not load back");
    if (g_table.count() < strings - 64 || g_comps.instance_count(u32(T_COLLIDER)) != colliders ||
        g_entities.object_count() != objects || linked() != joints)
        return fail("the reloaded scene lost strings, colliders, objects or references");
    std::snprintf(nm, sizeof(nm), "Region %02d rack %d body %03d", 30, 8, 27);
    bool named = false;
    for (u32 i = 0; i < g_comps.instance_count(u32(T_COLLIDER)) && !named; ++i)
        named = !std::strcmp(g_table.get_str(g_entities.name_idx(g_comps.instance_entity(u32(T_COLLIDER), i))), nm);
    if (!named) return fail("the last region's names did not survive the round trip");
    const int n2 = bliss_bsb_write();
    if (n2 != n1 || std::memcmp(a.data(), g_bsb, usize(n1)) != 0) return fail("write -> load -> write is not byte-stable");

    // tick it under the advanced model, then replay from the same bytes: the same hash
    auto run = [&](u64* hash) -> bool {
        std::memcpy(g_bsb, a.data(), usize(n1));
        if (!bliss_bsb_load(n1)) return false;
        g_engine.reset_sim();
        for (u32 i = 0; i < g_comps.instance_count(u32(T_REGION)); ++i)
            world_region_set_control(g_comps.instance_entity(u32(T_REGION), i), REGION_AWAKE);
        for (int t = 0; t < 30; ++t) bliss_frame(100.0);
        *hash = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
        return true;
    };
    u64 h1 = 0, h2 = 0;
    const double t0 = bliss_now_ms();
    if (!run(&h1)) return fail("first run did not load");
    const double ms = (bliss_now_ms() - t0) / 30.0;
    if (!g_rb_ready || bliss_physics_stat(0) <= 0) return fail("the advanced model did not run (sim heap too small?)");
    if (!run(&h2) || h1 != h2) return fail("replaying the same scene gave a different hash");

    // A FULL TABLE STILL SAVES A WHOLE SCENE: fill it, then write an object whose component
    // type's name is not in it yet. That name once went through the live table, came back as ""
    // and the load skipped the component, so the write was refused (2026-11-26). Since
    // 2026-11-28 a write puts type names straight into the file's own table and never adds to
    // the live one, so the scene saves, and loads with its Collider.
    scene_new("Full");
    g_comps.attach(u32(T_COLLIDER), g_entities.create(EntityPool::ROOT));
    int junk = 0;
    for (char s[24]; ; ++junk) {
        std::snprintf(s, sizeof(s), "junk %06d", junk);
        if (bliss_table_add_str(s) < 0) break;
    }
    scene_finish();
    const u32 full_count = g_table.count();
    const int nfull = junk < 16000 ? 0 : bliss_bsb_write();
    if (nfull <= 0) return fail("a full string table refused to save a scene it can write whole");
    if (g_table.count() != full_count) return fail("writing a scene added to the live string table");
    if (!bliss_bsb_load(nfull) || g_comps.instance_count(u32(T_COLLIDER)) != 1)
        return fail("the scene saved from a full table lost its component");

    // ADDITIVE: the whole scene merged into an empty one (its strings remapped one by one)
    scene_new("Empty");
    scene_finish();
    std::memcpy(g_bsb, a.data(), usize(n1));
    if (!bliss_bsb_load_additive(n1, "all-regions")) return fail("the additive load was refused");
    if (g_comps.instance_count(u32(T_COLLIDER)) != colliders || linked() != joints || g_table.count() < strings - 64)
        return fail("the additive load lost colliders, references or strings");

    if (why) return 1;
    std::printf("scene capacity OK: %d regions in one scene, %u objects, %u strings, %u colliders, %u object "
                "references; %d-byte .bsb byte-stable across write/load/write; additive load; a scene saved whole from "
                "a full live table; advanced model "
                "%.1f ms/tick with %d bodies, its buffers %.1f MB of a %d MB sim heap (%.1f MB used); "
                "replay hash %016llx twice\n",
                REGIONS, objects, strings, colliders, joints, n1, ms, bliss_physics_stat(0),
                bliss_physics_heap_bytes() / double(MB), sim_mb,
                double(usize(sim_mb) * MB - g_engine.heaps().sim().remaining()) / double(MB),
                (unsigned long long)h1);
    return 0;
}

// ---- A WHOLE WORLD OF SMALL BODIES (bliss_smoke --scale-stress; ctest scale_stress) ---------
// The scale target (2026-11-26): 200-1000 items a region, 32 regions, ~20,000 items, every one a
// small DYNAMIC body on a rack (an item with a RigidBody, the ADVANCED model), drawn from one
// mesh with a per-item material variant (the fixture's one mesh and its
// cover variants). Its own process: caps are fixed at boot.
// Two scenes, each measured for what a session pays: the sim step (and its physics and hash
// zones), the snapshot and the world save, the late joiner's package, the render list and its
// draw calls, the sim heap.
//   A  one region, 1000 bodies, placed AWAKE (the worst case: everything settles at once), then at rest
//   B  the dense scene: BLISS_STRESS_REGIONS (32) regions x BLISS_STRESS_BODIES (625) bodies, one occupied
//      region awake and the rest dormant, then every region held awake for comparison
// It checks only what must hold (the scenes build; dormant regions step and draw nothing; a replay
// of the same bytes gives the same hash) and PRINTS the numbers; docs/scale.md keeps them.
static int scale_stress(bool budget) {
    using namespace game;
    auto envi = [](const char* k, int d) { const char* v = std::getenv(k); return v ? std::atoi(v) : d; };
    const int REGIONS = envi("BLISS_STRESS_REGIONS", 32), BODIES = envi("BLISS_STRESS_BODIES", 625);
    const int ONE_REGION = envi("BLISS_STRESS_ONE_REGION", 1000), HZ = envi("BLISS_STRESS_HZ", 30);
    const int PER_RACK = 50, RACK_TIERS = 4, RACK_COLS = 5;
    const int max_bodies = REGIONS * BODIES > ONE_REGION ? REGIONS * BODIES : ONE_REGION;
    const int racks_per_region = (BODIES + PER_RACK - 1) / PER_RACK + 1;
    const int objects = max_bodies + REGIONS * (racks_per_region + 2) + 64;
    auto pow2 = [](int v) { int p = 1024; while (p < v) p <<= 1; return p; };
    bliss_set_cap("entities", pow2(objects + objects / 4));
    bliss_set_cap("colliders", pow2(objects));
    bliss_set_cap("collider_pairs", pow2(objects * 2));
    bliss_set_cap("renders", pow2(max_bodies + 256));
    // the string table is left at the engine's boot size (4096 entries, 256 KB): the dense scene's
    // 20,482 names GROW it (datatable.h ▸ THE TABLE GROWS)
    bliss_set_cap("scene_kb", 65536);
    bliss_set_cap("save_kb", envi("BLISS_STRESS_SAVE_KB", 65536));
    bliss_set_cap("component:RigidBody", pow2(max_bodies + 64));
    bliss_set_cap("component:MeshRenderer", pow2(max_bodies + 64));
    // `budget`: the advanced model sized for what can be awake at once (four players in four
    // regions of 1000 bodies), not for the whole dense scene (caps physics_bodies / _colliders / _pairs)
    if (budget) {
        bliss_set_cap("physics_bodies", envi("BLISS_STRESS_PHYS_BODIES", 4096));
        bliss_set_cap("physics_colliders", envi("BLISS_STRESS_PHYS_COLLIDERS", 8192));
        bliss_set_cap("physics_pairs", envi("BLISS_STRESS_PHYS_PAIRS", 16384));
    }
    const int sim_mb = envi("BLISS_STRESS_SIM_MB", 512);
    if (!bliss_init_config(16, sim_mb, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "scale stress: init failed\n"); return 1; }
    bliss_set_physics_model(1);
    bliss_set_sim_hz(HZ);
    const double dt = 1000.0 / HZ;
    if (std::getenv("BLISS_STRESS_POOLS")) {      // where the sim heap goes: every pool over 256 KB
        double total = 0, lookup = 0;
        for (u32 t = 0; t < g_comps.type_count(); ++t) {
            const auto& d = g_comps.type(t);
            const double b = double(d.capacity) * (d.state_size + 4 + 1 + 1 + 8), l = 4.0 * ENTITY_CAP;
            total += b; lookup += l;
            if (b + l > 256 * 1024) std::printf("  pool %-16s %6u x %4u B = %6.2f MB (+ %.2f MB lookup)\n", d.name, d.capacity,
                                                unsigned(d.state_size), b / MB, l / MB);
        }
        std::printf("  pools %.1f MB, per-entity lookups %.1f MB (%u types x %u entities x 4 B)\n", total / MB, lookup / MB,
                    g_comps.type_count(), ENTITY_CAP);
    }
    auto fail = [](const char* w) { std::fprintf(stderr, "scale stress: %s\n", w); return 1; };

    static i32 regions[256];
    i32 player = -1;
    char nm[48];
    // a region: a floor, RACK_COLS x RACK_TIERS racks a rack row, PER_RACK bodies a rack;
    // every body named, a collider, a dynamic RigidBody and the one body mesh with its cover variant
    auto build = [&](const char* scene, int nregions, int bodies, bool asleep) {
        scene_new(scene);
        const i32 body_mesh = i32(g_table.add_str("SM_Slab_S"));
        for (int r = 0; r < nregions; ++r) {
            regions[r] = g_entities.create(EntityPool::ROOT);
            std::snprintf(nm, sizeof(nm), "Region %02d", r);
            g_entities.set_name_idx(regions[r], g_table.add_str(nm));
            g_entities.local(regions[r]).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
            g_comps.attach(u32(T_REGION), regions[r]);
            g_comps.set_field(u32(T_REGION), regions[r], 4, 30000);
            g_comps.set_field(u32(T_REGION), regions[r], 6, 30000);
            auto box = [&](int x, int y, int z, int hx, int hy, int hz) {
                const i32 e = g_entities.create(regions[r]);
                g_entities.set_name_idx(e, g_table.add_str(nm));
                g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
                g_comps.attach(u32(T_COLLIDER), e);
                g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
                g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
                g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
                g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
                return e;
            };
            std::snprintf(nm, sizeof(nm), "Region %02d floor", r);
            box(0, -50, 0, 25000, 50, 25000);
            for (int b = 0, s = 0; b < bodies; ++s) {
                const int col = s % RACK_COLS, tier = (s / RACK_COLS) % RACK_TIERS, row = s / (RACK_COLS * RACK_TIERS);
                const int sx = col * 2200 - 4400, sy = 300 + tier * 400, sz = row * 1500 - 6000;
                std::snprintf(nm, sizeof(nm), "Region %02d rack %02d", r, s);
                box(sx, sy, sz, 900, 10, 120);
                for (int k = 0; k < PER_RACK && b < bodies; ++k, ++b) {
                    std::snprintf(nm, sizeof(nm), "Region %02d rack %02d body %02d", r, s, k);
                    const i32 e = box(sx - 850 + k * 34, sy + 10 + 110 + 1, sz, 15, 110, 80);
                    g_comps.attach(u32(T_RIGIDBODY), e);
                    g_comps.set_field(u32(T_RIGIDBODY), e, 0, 450);
                    g_comps.set_field(u32(T_RIGIDBODY), e, 9, asleep ? 1000 : 0);
                    g_comps.attach(u32(T_MESH), e);
                    g_comps.set_field(u32(T_MESH), e, 0, body_mesh);
                    g_comps.set_field(u32(T_MESH), e, 8, ((b * 7) % 1000) * 1000);     // its cover
                }
            }
        }
        player = g_entities.create(EntityPool::ROOT);
        g_entities.local(player).pos = { fp_zero, fp_one, fp::from_int(2) };
        world_region_set_occupant(player, true);
        scene_finish();
        g_engine.reset_sim();
    };
    struct Run { double tick, phys, hash, regions, render, pg, ps, pc, walk; int draws, drawn, awake, bodies; };
    auto zone = [](const char* name) {
        static ProfZoneStat zs[Profiler::MAX_ZONES];
        const u32 n = Profiler::instance().snapshot(zs, Profiler::MAX_ZONES);
        for (u32 i = 0; i < n; ++i) if (!std::strcmp(zs[i].name, name)) return zs[i].total_ms;
        return 0.0;
    };
    auto run = [&](int frames) {
        Run m{};
        bliss_set_profiling(1);
        for (int f = 0; f < frames; ++f) {
            const double a = bliss_now_ms();
            bliss_frame(dt);
            const double b = bliss_now_ms();
            bliss_render_instances();
            m.render += bliss_now_ms() - b;
            m.tick += b - a;
            m.phys += zone("sim.physics"); m.hash += zone("sim.hash"); m.regions += zone("sim.regions");
            m.pg += zone("phys.gather"); m.ps += zone("phys.step"); m.pc += zone("phys.contacts");
            // the per-object walks outside physics and the hash: the composes, the render floats, the lifecycle
            m.walk += zone("scene.update_world") + zone("scene.compose_after_tick") + zone("scene.cache_world") + zone("comps.tick");
        }
        bliss_set_profiling(0);
        m.tick /= frames; m.render /= frames; m.phys /= frames; m.hash /= frames; m.regions /= frames;
        m.pg /= frames; m.ps /= frames; m.pc /= frames; m.walk /= frames;
        m.draws = bliss_render_draw_list()[0]; m.drawn = bliss_rendered_instances();
        m.awake = bliss_physics_stat(1); m.bodies = bliss_physics_stat(0);
        return m;
    };
    // what a session moves: the snapshot (save slots, resync), the world save, a joiner's package
    struct Bytes { int snap, save, pkg; };
    auto bytes = [&]() {
        Bytes b{};
        b.snap = bliss_snapshot_write();
        b.save = serialize_world();
        if (bliss_net_host(2)) {
            for (int i = 0; i < 3 && b.pkg <= 0; ++i) { b.pkg = bliss_net_package_write(1, 0); if (b.pkg <= 0) bliss_frame(dt); }
            bliss_net_stop();
        }
        return b;
    };
    auto heap_used = [&]() { return double(usize(sim_mb) * MB - g_engine.heaps().sim().remaining()) / double(MB); };
    auto print_run = [](const char* what, const Run& m) {
        std::printf("  %-34s %7.3f ms/tick (physics %7.3f = gather %.3f + step %.3f + contacts %.3f; hash %6.3f, "
                    "regions %6.3f; composes, floats and lifecycle %.3f) | render list %6.3f ms, %d draw calls, %d drawn | "
                    "bodies %d, awake %d\n",
                    what, m.tick, m.phys, m.pg, m.ps, m.pc, m.hash, m.regions, m.walk, m.render, m.draws, m.drawn, m.bodies,
                    m.awake);
    };

    // ---- A: one region, 1000 bodies ----
    build("One region", 1, ONE_REGION, false);
    world_region_set_control(regions[0], REGION_AWAKE);
    std::printf("scale stress, %d Hz, advanced physics%s\nA. one region, %d dynamic bodies placed awake on %d racks:\n",
                HZ, budget ? ", the solver sized for what is awake (physics_bodies/_colliders/_pairs)" : "",
                ONE_REGION, (ONE_REGION + PER_RACK - 1) / PER_RACK);
    const Run a_settle = run(30);
    print_run("first 30 ticks (settling)", a_settle);
    int a_ticks = 30;
    while (bliss_physics_stat(1) > 0 && a_ticks < 600) { bliss_frame(dt); ++a_ticks; }
    const int a_asleep_at = bliss_physics_stat(1) == 0 ? a_ticks : -1;
    const Run a_rest = run(60);
    print_run("at rest", a_rest);
    const Bytes a_b = bytes();
    std::printf("  all asleep after %d ticks; snapshot %d B (%.1f KB/body), save %d B, join package %d B; sim heap %.1f MB "
                "used, physics buffers %.1f MB\n",
                a_asleep_at, a_b.snap, a_b.snap / 1024.0 / ONE_REGION, a_b.save, a_b.pkg, heap_used(),
                bliss_physics_heap_bytes() / double(MB));
    if (a_rest.bodies != ONE_REGION || a_rest.drawn != ONE_REGION) return fail("region A did not build whole");

    // ---- B: the dense scene ----
    build("Many regions", REGIONS, BODIES, true);
    for (int r = 0; r < REGIONS; ++r) world_region_set_control(regions[r], REGION_AUTO);
    std::printf("B. the dense scene: %d regions x %d bodies = %d dynamic bodies (placed asleep), %u objects, %u strings "
                "(the table booted at %u, grew %u times to %u), %u colliders\n", REGIONS, BODIES, REGIONS * BODIES,
                g_entities.object_count(), g_table.count(), TABLE_ENTRIES, g_table.grown(), g_table.capacity(),
                g_comps.instance_count(u32(T_COLLIDER)));
    if (g_table.refused() || g_table.count() <= TABLE_ENTRIES) return fail("the string table did not grow to the dense scene");
    bliss_frame(dt);
    const Run b_one = run(60);
    print_run("1 region occupied, the rest dormant", b_one);
    std::printf("  the query world: %d gathers rebuilt whole, %d brought up to date (%d colliders re-posed in all)\n",
                bliss_physics_stat(20), bliss_physics_stat(21), bliss_physics_stat(22));
    if (std::getenv("BLISS_STRESS_ZONES")) {     // every zone of one more tick, the costliest first
        bliss_set_profiling(1); bliss_frame(dt); bliss_frame(dt);
        static ProfZoneStat zs[Profiler::MAX_ZONES];
        const u32 n = Profiler::instance().snapshot(zs, Profiler::MAX_ZONES);
        for (u32 a = 0; a < n; ++a) for (u32 b = a + 1; b < n; ++b) if (zs[b].total_ms > zs[a].total_ms) std::swap(zs[a], zs[b]);
        for (u32 i = 0; i < n && i < 16; ++i) std::printf("    zone %-28s %.3f ms (%u calls)\n", zs[i].name, zs[i].total_ms, zs[i].calls);
        bliss_set_profiling(0);
    }
    int dormant = 0;
    for (int r = 0; r < REGIONS; ++r) dormant += world_region_awake(regions[r]) ? 0 : 1;
    // THE WRITE BARRIER (EntityPool ▸ SEALED SUBTREES): the composes skip the sleeping regions, and
    // every world transform is still what a full pass gives
    std::printf("  the compose visited %u objects and skipped %u sleeping regions (of %u objects)\n",
                g_entities.last_composed(), g_entities.last_skipped(), g_entities.object_count());
    if (!g_entities.worlds_match_full()) return fail("a skipped compose left a world transform behind");
    if (REGIONS > 1 && g_entities.last_skipped() < u32(REGIONS - 1)) return fail("the sleeping regions were composed anyway");
    // a write INTO a sleeping region still lands: a body there moved by hand (a game's teleport,
    // an editor op) has its world, and its render row, the next tick
    // (BLISS_STRESS_NO_TOUCH=1 leaves it out: the same ticks as a build before the barrier, for
    // comparing replay hashes across the change)
    if (REGIONS > 1 && !std::getenv("BLISS_STRESS_NO_TOUCH")) {
        i32 far_body = -1;
        for (u32 i = 0; i < g_comps.instance_count(u32(T_RIGIDBODY)) && far_body < 0; ++i) {
            const i32 e = g_comps.instance_entity(u32(T_RIGIDBODY), i);
            if (world_region_of(e) == regions[REGIONS - 1]) far_body = e;
        }
        const fp y0 = g_entities.world(far_body).pos.y;
        g_entities.local(far_body).pos.y = g_entities.local_c(far_body).pos.y + fp::from_int(1);
        bliss_frame(dt);
        bliss_render_instances();
        if (g_entities.world(far_body).pos.y != y0 + fp::from_int(1) || !g_entities.worlds_match_full())
            return fail("a write into a sleeping region did not reach its world transform");
        g_entities.local(far_body).pos.y = g_entities.local_c(far_body).pos.y - fp::from_int(1);   // put it back
        bliss_frame(dt);
        if (g_entities.world(far_body).pos.y != y0 || !g_entities.worlds_match_full())
            return fail("putting the body back did not reach its world transform");
        std::printf("  a body moved by hand in a sleeping region reached its world transform and went back\n");
    }
    const Bytes b_b = bytes();
    if (const char* dump = std::getenv("BLISS_STRESS_DUMP")) {       // the dense scene's snapshot, for a look at its bytes
        const int n = bliss_snapshot_write();
        if (FILE* f = std::fopen(dump, "wb")) { std::fwrite(g_bsav, 1, usize(n), f); std::fclose(f); }
    }
    std::printf("  %d regions dormant; snapshot %d B (%.1f KB/body), save %d B, join package %d B; sim heap %.1f MB used, "
                "physics buffers %.1f MB\n", dormant, b_b.snap, b_b.snap / 1024.0 / (REGIONS * BODIES), b_b.save, b_b.pkg,
                heap_used(), bliss_physics_heap_bytes() / double(MB));
    // a nudge wakes the occupied region's bodies: a whole region settling while the rest sleep
    for (u32 i = 0; i < g_comps.instance_count(u32(T_RIGIDBODY)); ++i) {
        const i32 e = g_comps.instance_entity(u32(T_RIGIDBODY), i);
        if (world_region_of(e) == regions[0]) world_rb_add_impulse(e, { fp_zero, fp::from_ratio(1, 1000), fp_zero });
    }
    const Run b_wake = run(30);
    print_run("the occupied region's bodies woken", b_wake);
    if (!g_entities.worlds_match_full()) return fail("after the region settled, a world transform was left behind");
    for (int r = 0; r < REGIONS; ++r) world_region_set_control(regions[r], REGION_AWAKE);
    bliss_frame(dt);
    const Run b_all = run(20);
    print_run("every region held awake (asleep)", b_all);
    // the budget is what MOVES (2026-11-28, physics_gather ▸ THE QUERY WORLD AND THE SOLVER'S): every region's
    // bodies asleep in awake regions are all in the world, and none of them is stepped, so 20,000 of them stay
    // well inside a physics_bodies of 4096 (before, the gather stopped at the budget and left the rest out)
    if (budget && (bliss_physics_stat(10) & 1) != 0) return fail("20,000 sleeping bodies ran into physics_bodies");
    if (b_all.bodies != REGIONS * BODIES) return fail("a live body was left out of the world");
    if (bliss_physics_stat(15) > 64) return fail("the sleeping regions' bodies were stepped");
    if (dormant != REGIONS - 1 || b_one.drawn != BODIES) return fail("the dormant regions were not left out");

    // replay: the same bytes, the same hash
    bliss_snapshot_write();
    const int sn = bliss_snapshot_write();
    std::vector<u8> snap(g_bsav, g_bsav + sn);
    auto replay = [&]() {
        std::memcpy(g_bsav, snap.data(), usize(sn));
        if (!bliss_snapshot_restore(sn)) return u64(0);
        for (int t = 0; t < 10; ++t) bliss_frame(dt);
        return (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
    };
    const u64 h1 = replay(), h2 = replay();
    if (!h1 || h1 != h2) return fail("replaying the dense scene's snapshot gave a different hash");
    std::printf("scale stress OK: replay hash %016llx twice\n", (unsigned long long)h1);
    return 0;
}
static const char* g_argv0 = "bliss_smoke";   // the lanes that run themselves as a child process
#include "physics_scale.inc"     // bliss_smoke --physics-scale (and its lane below)
#include "dense_physics.inc"     // bliss_smoke --dense-physics: a dense scene of 40 regions x 1,000 bodies
#include "residency_test.inc"     // bliss_smoke --residency: only occupied rooms keep their physics
#include "web_perf.inc"          // bliss_smoke --web-perf
#include "input_settings.inc"    // bliss_smoke --input-settings
#include "saves_test.inc"        // bliss_smoke --saves
#include "uid_keys_test.inc"     // bliss_smoke --uid-keys
#include "data_pack_test.inc"    // bliss_smoke --data-pack <file> name=path ...
#include "accessibility_test.inc" // bliss_smoke --accessibility
#include "ui_text_area_test.inc"  // bliss_smoke --ui-text-area
#include "scale_test.inc"         // bliss_smoke --scale
#include "docview_test.inc"       // bliss_smoke --docview
#include "material_prefetch_test.inc"   // bliss_smoke --material-prefetch
#include "view_ready_test.inc"          // bliss_smoke --view-ready
#include "outline_test.inc"             // bliss_smoke --outline
#include "leap_test.inc"                // bliss_smoke --leap
#include "frame_moved_test.inc"         // bliss_smoke --frame-moved

int main(int argc, char** argv) {
    using namespace game;
    // proves engine/core/no_dialogs.h: an abort prints its reason and exits 3, with no dialog to
    // click away (ctest no_dialogs; a debug build used to stop at "Debug Error! abort() has been called")
    if (argc > 1 && !std::strcmp(argv[1], "--abort-test")) { std::fprintf(stderr, "aborting on purpose\n"); std::abort(); }
    if (argc > 1 && !std::strcmp(argv[1], "--regions-perf")) return regions_perf();
    if (argc > 1 && !std::strcmp(argv[1], "--scale-stress")) return scale_stress(argc > 2 && !std::strcmp(argv[2], "budget"));
    g_argv0 = argv[0];
    if (argc > 1 && !std::strcmp(argv[1], "--physics-scale")) return physics_scale();
    if (argc > 1 && !std::strcmp(argv[1], "--dense-physics")) return dense_physics();
    if (argc > 1 && !std::strcmp(argv[1], "--residency")) return residency_test();
    if (argc > 2 && !std::strcmp(argv[1], "--save-size")) return save_size_tool(argv[2], argc > 3 ? std::atoi(argv[3]) : 150);
    if (argc > 1 && !std::strcmp(argv[1], "--wake-scale")) return wake_scale();
    if (argc > 1 && !std::strcmp(argv[1], "--web-perf")) return web_perf();
    if (argc > 1 && !std::strcmp(argv[1], "--input-settings")) return input_settings();
    if (argc > 1 && !std::strcmp(argv[1], "--saves")) return saves_test();
    if (argc > 1 && !std::strcmp(argv[1], "--uid-keys")) return uid_keys_test();
    if (argc > 1 && !std::strcmp(argv[1], "--data-pack")) return data_pack_test(argc, argv);
    if (argc > 1 && !std::strcmp(argv[1], "--accessibility")) return accessibility_test();
    if (argc > 1 && !std::strcmp(argv[1], "--ui-text-area")) return ui_text_area_test();
    if (argc > 1 && !std::strcmp(argv[1], "--scale")) return scale_test();
    if (argc > 1 && !std::strcmp(argv[1], "--docview")) return docview_test();
    if (argc > 1 && !std::strcmp(argv[1], "--material-prefetch")) return material_prefetch_test();
    if (argc > 1 && !std::strcmp(argv[1], "--view-ready")) return view_ready_test();
    if (argc > 1 && !std::strcmp(argv[1], "--outline")) return outline_test();
    if (argc > 1 && !std::strcmp(argv[1], "--leap")) return leap_test();
    if (argc > 1 && !std::strcmp(argv[1], "--frame-moved")) return frame_moved_test();
    if (argc > 1 && !std::strcmp(argv[1], "--scene-capacity")) {
        const int rc = scene_capacity();
        if (rc) std::fprintf(stderr, "scene capacity: FAILED\n");
        return rc;
    }
    if (!bliss_init()) { std::fprintf(stderr, "init failed\n"); return 1; }
    // A game that sets no caps boots on the engine's defaults, and the scene string table's are
    // the old compile-time sizes (2026-11-26: they became caps, not a change in what a game gets)
    if (bliss_get_cap("strings") != 4096 || bliss_get_cap("strings_kb") != 256 || bliss_get_cap("colliders") != 1024) {
        std::fprintf(stderr, "caps: a default moved (strings %d, strings_kb %d, colliders %d)\n",
                     bliss_get_cap("strings"), bliss_get_cap("strings_kb"), bliss_get_cap("colliders"));
        return 1;
    }
    // The engine boots empty; this harness builds its own fixture scene
    // (smoke_scene) — the same call the later resets make.
    smoke_scene();
    bliss_set_profiling(1);
    g_hash_engine_only = true;               // the simple-model pins below: engine types only
    for (int i = 0; i < 600; ++i) bliss_frame(16.6667);
    std::printf("%s\n", bliss_stats_json());
    {
        // THE STATS JSON IS WHOLE (2026-11-28): it fits its buffer and closes, whatever the zones.
        // A page parses it every frame (e2e_scale_stress); cut at 4096 it threw and the loop died.
        const char* s = bliss_stats_json();
        const usize len = std::strlen(s);
        if (len < 2 || len >= sizeof(g_stats_json) - 1 || s[len - 1] != '}' || !std::strstr(s, "\"prof_dropped\":0}")) {
            std::fprintf(stderr, "stats json: %zu bytes, not whole (or zones dropped): ...%s\n", len, len > 60 ? s + len - 60 : s);
            return 1;
        }
        std::printf("stats json OK: %zu bytes, every profiler zone in, closed\n", len);
    }
    std::printf("hash after scripted run: %08x%08x\n", bliss_state_hash_hi(), bliss_state_hash_lo());

    // ---- THE SIMPLE PHYSICS MODEL IS PINNED (2026-11-25) --------------------------------------
    // project.json "physics_model" defaults to "simple", and simple must stay BYTE-IDENTICAL to
    // the engine before the advanced model existed: same contacts, same pushes, same tick hash.
    // Both numbers below were recorded on engine main 5400f82, before any advanced-model code
    // landed. They are NOT to be updated to make a change pass: a change that moves them changed
    // every existing Bliss game's simulation (decisions.md ▸ Physics ▸ the two models).
    {
        // A GAME COMPILED IN (a game repository's CI builds this smoke with its src/) registers
        // hashed types of its own, and an empty hashed pool still mixes its count, so these pins
        // are taken over the ENGINE's types only (hash_engine_only, set from the first frame of
        // the scripted run). With no game it is the same hash; the numbers are unchanged.
        const u64 SIMPLE_SCRIPTED = 0xa553acd14b9df767ULL;
        const u64 SIMPLE_RANGE = 0xd161fdef18a6112fULL;
        if (g_state_hash != SIMPLE_SCRIPTED) {
            std::fprintf(stderr, "simple model: the scripted-run hash moved (%016llx, pinned %016llx)\n",
                         (unsigned long long)g_state_hash, (unsigned long long)SIMPLE_SCRIPTED);
            return 1;
        }
        // Every simple-model branch at once: sphere-sphere and sphere-box pushes, a trigger, a
        // collision group, and a box wall + rider on a MOVING parent. Every tick's hash folds into
        // one digest, so a difference on any tick shows.
        scene_new("Simple Pin");
        auto put = [&](const char* nm, i32 parent, int x, int z, int shape, int r, int hx, int hz,
                       int overlap, int group, bool mover) {
            const i32 e = g_entities.create(parent);
            g_entities.set_name_idx(e, g_table.add_str(nm));
            g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp_zero, fp::from_ratio(z, 1000) };
            g_comps.attach(u32(T_COLLIDER), e);
            g_comps.set_field(u32(T_COLLIDER), e, 0, r);
            g_comps.set_field(u32(T_COLLIDER), e, 1, overlap);
            g_comps.set_field(u32(T_COLLIDER), e, 2, shape);
            g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
            g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
            g_comps.set_field(u32(T_COLLIDER), e, 6, group);
            if (mover) smoke_mover_add(e);
            return e;
        };
        const i32 wall = put("Wall", EntityPool::ROOT, 0, 0, 1000, 1000, 500, 4000, 0, 0, false);
        const i32 ram = put("Ram", EntityPool::ROOT, 20000, 1000, 0, 1500, 0, 0, 0, 0, true);
        const i32 ball = put("Ball", EntityPool::ROOT, 6000, -3000, 0, 1000, 0, 0, 0, 0, true);
        const i32 gate = put("Gate", EntityPool::ROOT, 0, 20000, 0, 3000, 0, 0, 1000, 0, false);
        const i32 probe = put("Probe", EntityPool::ROOT, 20000, 20000, 0, 1000, 0, 0, 0, 0, true);
        const i32 g1 = put("Crowd A", EntityPool::ROOT, -20000, 0, 0, 1000, 0, 0, 0, 7, true);
        const i32 g2 = put("Crowd B", EntityPool::ROOT, -10000, 0, 0, 1000, 0, 0, 0, 7, true);
        const i32 deck = g_entities.create(EntityPool::ROOT);
        g_entities.local(deck).pos = { fp::from_int(0), fp_zero, fp::from_int(-30) };
        smoke_mover_add(deck);
        put("Deck Wall", deck, -2000, 0, 1000, 1000, 500, 3000, 0, 0, false);
        const i32 rider = put("Rider", deck, 3000, 0, 0, 500, 0, 0, 0, 0, true);
        (void)gate; (void)wall;
        scene_finish();
        g_engine.reset_sim();
        smoke_move(ram, -3000, 0, 1000);
        smoke_move(ball, -6000, 0, 2000);
        smoke_move(probe, -20000, 0, 20000);
        smoke_move(g1, -10000, 0, 0);
        smoke_move(g2, -20000, 0, 0);
        smoke_move(deck, 30000, 0, -30000);
        smoke_move(rider, -9000, 0, 0);
        u64 d = HASH_SEED, last = g_engine.current_tick();
        for (int i = 0; i < 1800; ++i) {
            bliss_frame(16.6667);
            if (g_engine.current_tick() != last) { last = g_engine.current_tick(); d = (d ^ g_state_hash) * 1099511628211ULL; }
        }
        if (d != SIMPLE_RANGE) {
            std::fprintf(stderr, "simple model: the collider range's hash stream moved (%016llx, pinned %016llx)\n",
                         (unsigned long long)d, (unsigned long long)SIMPLE_RANGE);
            return 1;
        }
        std::printf("simple pin OK: scripted run %016llx, collider range %016llx over %llu ticks "
                    "(both recorded on engine main before the advanced model)\n",
                    (unsigned long long)SIMPLE_SCRIPTED, (unsigned long long)d,
                    (unsigned long long)g_engine.current_tick());
        g_hash_engine_only = false;          // everything after this hashes the whole world
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- THE ADVANCED PHYSICS MODEL (project.json "physics_model": "advanced") -----------------
    // engine/sim/rigid.h is proved on its own in bliss_tests; this proves the PASS: RigidBody and
    // Collider as ordinary components, compounds, the gather and the write-back through the
    // transforms, the joints, the hold and the queries through world_api.h — and that all of it
    // is lockstep state: a replay is identical, and a snapshot or a save taken MID-SETTLE, while
    // twenty bodies are still finding their places, resumes hash-exact.
    {
        using namespace game;
        bliss_set_physics_model(1);
        auto M = [](i64 milli) { return fp::from_ratio(milli, 1000); };
        auto mkbox = [&](const char* nm, i32 parent, int x, int y, int z, int hx, int hy, int hz,
                         u32 yaw_bam) {
            const i32 e = g_entities.create(parent);
            g_entities.set_name_idx(e, g_table.add_str(nm));
            g_entities.local(e).pos = { M(x), M(y), M(z) };
            g_entities.local(e).rot = q_from_axis_angle({ fp_zero, fp_one, fp_zero }, yaw_bam);
            g_comps.attach(u32(T_COLLIDER), e);
            g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
            g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
            g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
            g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
            return e;
        };
        static i32 bodies[20];
        // THE RACK (the same one bliss_tests settles, now made of scene objects): a floor, a
        // two-level rack, five bodies standing and a pile of five lying on each level, dropped
        // 2 mm with seeded jitter.
        auto build = [&](u64 seed) {
            scene_new("Rack");
            Pcg32 rng; rng.seed(seed, 7);
            auto jit = [&](int span) { return int(rng.next_bounded(u32(span * 2 + 1))) - span; };
            auto yaw = [&](int mdeg) { return u32(i64(mdeg) * 4294967296LL / 360000); };
            mkbox("Floor", EntityPool::ROOT, 0, -50, 0, 2000, 50, 2000, 0);
            const i32 tops[2] = { 310, 810 };
            mkbox("Rack Low", EntityPool::ROOT, 0, 300, 0, 500, 10, 150, 0);
            mkbox("Rack High", EntityPool::ROOT, 0, 800, 0, 500, 10, 150, 0);
            mkbox("Side L", EntityPool::ROOT, -510, 500, 0, 10, 500, 150, 0);
            mkbox("Side R", EntityPool::ROOT, 510, 500, 0, 10, 500, 150, 0);
            mkbox("Back", EntityPool::ROOT, 0, 500, -160, 520, 500, 10, 0);
            int n = 0;
            for (int s = 0; s < 2; ++s) {
                for (int k = 0; k < 5; ++k, ++n) {
                    char nm[24]; std::snprintf(nm, sizeof(nm), "Body %d", n);
                    // one draw a statement: argument order is unspecified (decisions.md ▸ the two models)
                    const int x = -420 + k * 34 + jit(2), z = jit(3), yw = jit(3000), mass = 400 + jit(150);
                    bodies[n] = mkbox(nm, EntityPool::ROOT, x, tops[s] + 112, z, 15, 110, 80, yaw(yw));
                    g_comps.attach(u32(T_RIGIDBODY), bodies[n]);
                    g_comps.set_field(u32(T_RIGIDBODY), bodies[n], 0, mass);
                }
                for (int k = 0; k < 5; ++k, ++n) {
                    char nm[24]; std::snprintf(nm, sizeof(nm), "Body %d", n);
                    const int x = 150 + jit(4), z = jit(4), yw = jit(4000), mass = 500 + jit(200);
                    bodies[n] = mkbox(nm, EntityPool::ROOT, x, tops[s] + 17 + k * 32, z, 75, 15, 105, yaw(yw));
                    g_comps.attach(u32(T_RIGIDBODY), bodies[n]);
                    g_comps.set_field(u32(T_RIGIDBODY), bodies[n], 0, mass);
                }
            }
            scene_finish();
            g_engine.reset_sim();
        };
        auto all_asleep = [&]() {
            for (int i = 0; i < 20; ++i) if (!world_rb_asleep(bodies[i])) return false;
            return true;
        };
        // 1. SETTLE
        build(42);
        static u64 stream[200];
        int asleep_at = -1;
        double settle_ms = 0;
        for (int t = 0; t < 200; ++t) {
            const double a = bliss_now_ms();
            bliss_frame(100.0);                                        // one tick at 10 Hz
            if (asleep_at < 0) settle_ms += bliss_now_ms() - a;
            stream[t] = g_state_hash;
            if (asleep_at < 0 && all_asleep()) asleep_at = t + 1;
        }
        if (asleep_at < 0 || asleep_at > 60) {
            std::fprintf(stderr, "advanced: the rack did not settle to sleep (%d)\n", asleep_at); return 1;
        }
        for (int i = 0; i < 20; ++i) {
            const Transform& w = g_entities.world(bodies[i]);
            const Vec3fp up = q_rotate(w.rot, { fp_zero, fp_one, fp_zero });
            if (up.y < M(995) || w.pos.y < M(300) || w.pos.y > M(1000)) {
                std::fprintf(stderr, "advanced: body %d did not stay on its rack (y %d milli, up.y %d milli)\n",
                             i, fp_to_milli(w.pos.y), fp_to_milli(up.y));
                return 1;
            }
        }
        // 2. REPLAY: the same scene and the same ticks, the same hash every tick
        build(42);
        for (int t = 0; t < 200; ++t) {
            bliss_frame(100.0);
            if (g_state_hash != stream[t]) {
                std::fprintf(stderr, "advanced: a replay diverged at tick %d\n", t); return 1;
            }
        }
        // 3. A SNAPSHOT MID-SETTLE (tick 3: everything still moving), resumed against the run
        build(42);
        for (int t = 0; t < 3; ++t) bliss_frame(100.0);
        int awake_at_save = 0;
        for (int i = 0; i < 20; ++i) awake_at_save += world_rb_asleep(bodies[i]) ? 0 : 1;
        const int slen = bliss_snapshot_write();
        static u8* asnap = static_cast<u8*>(std::malloc(g_bsav_cap));
        if (slen <= 0) { std::fprintf(stderr, "advanced: snapshot failed\n"); return 1; }
        std::memcpy(asnap, g_bsav, u32(slen));
        for (int t = 3; t < 60; ++t) bliss_frame(100.0);
        std::memcpy(g_bsav, asnap, u32(slen));
        if (!smoke_load(slen)) { std::fprintf(stderr, "advanced: snapshot restore failed\n"); return 1; }
        for (int t = 3; t < 60; ++t) {
            bliss_frame(100.0);
            if (g_state_hash != stream[t]) {
                std::fprintf(stderr, "advanced: the snapshot resumed off the run at tick %d\n", t); return 1;
            }
        }
        // 4. A SAVE MID-SETTLE (world_serialize: what a game keeps), laid over a freshly built
        //    rack. The tick counter is not part of a save, so the comparison is every
        //    sim_hashed component byte plus every body's transform.
        auto digest = [&]() {
            u64 h = g_comps.hash(HASH_SEED);
            for (int i = 0; i < 20; ++i) {
                const Transform& t = g_entities.local(bodies[i]);
                const i64 raw[7] = { t.pos.x.raw, t.pos.y.raw, t.pos.z.raw, t.rot.x.raw, t.rot.y.raw, t.rot.z.raw, t.rot.w.raw };
                for (i64 v : raw) h = (h ^ u64(v)) * 1099511628211ULL;
            }
            return h;
        };
        build(42);
        for (int t = 0; t < 3; ++t) bliss_frame(100.0);
        const int sl = serialize_world();
        static std::vector<u8> save;
        save.assign(g_ser.begin(), g_ser.end());
        if (sl <= 0) { std::fprintf(stderr, "advanced: serialize failed\n"); return 1; }
        static u64 dstream[60];
        for (int t = 3; t < 60; ++t) { bliss_frame(100.0); dstream[t] = digest(); }
        build(42);
        if (!bliss_deserialize_now(save.data(), sl)) { std::fprintf(stderr, "advanced: deserialize refused: %s\n", g_ser_error); return 1; }
        for (int t = 3; t < 60; ++t) {
            bliss_frame(100.0);
            if (digest() != dstream[t]) {
                std::fprintf(stderr, "advanced: a save resumed off the run at tick %d\n", t); return 1;
            }
        }
        // 5. THE GAME'S CONSTRAINTS through the components and world_api.h: a door hinged to the
        //    world by a Joint on a hinge object, limited 0..100°, pushed open (turning about +Y); a drawer on a
        //    slider pulled out to its stop; a body picked off the floor by the hold, carried into
        //    a wall (pinned, never through), and thrown.
        scene_new("Constraints");
        mkbox("Floor", EntityPool::ROOT, 0, -50, 0, 4000, 50, 4000, 0);
        mkbox("Wall", EntityPool::ROOT, -2000, 1000, 0, 50, 1000, 2000, 0);
        const i32 door = mkbox("Door", EntityPool::ROOT, 400, 1010, 1000, 400, 1000, 20, 0);
        g_comps.attach(u32(T_RIGIDBODY), door);
        g_comps.set_field(u32(T_RIGIDBODY), door, 0, 20000);
        const i32 hinge = g_entities.create(door);                     // on the hinge line, local Y up
        g_entities.local(hinge).pos = { M(-400), fp_zero, fp_zero };
        g_comps.attach(u32(T_JOINT), hinge);
        g_comps.set_field(u32(T_JOINT), hinge, 2, 1000);               // axis: Y
        g_comps.set_field(u32(T_JOINT), hinge, 3, 1000);               // limited
        g_comps.set_field(u32(T_JOINT), hinge, 4, 0);
        g_comps.set_field(u32(T_JOINT), hinge, 5, 100000);             // 0..100°
        g_comps.set_field(u32(T_JOINT), hinge, 7, 2000);               // damping
        const i32 drawer = mkbox("Drawer", EntityPool::ROOT, 1500, 400, -1000, 200, 60, 200, 0);
        g_comps.attach(u32(T_RIGIDBODY), drawer);
        g_comps.set_field(u32(T_RIGIDBODY), drawer, 0, 2000);
        g_comps.set_field(u32(T_RIGIDBODY), drawer, 6, 0);             // no gravity: it rides runners
        g_comps.attach(u32(T_JOINT), drawer);
        g_comps.set_field(u32(T_JOINT), drawer, 0, 1000);              // slider along local X
        g_comps.set_field(u32(T_JOINT), drawer, 3, 1000);
        g_comps.set_field(u32(T_JOINT), drawer, 4, 0);
        g_comps.set_field(u32(T_JOINT), drawer, 5, 350);               // 0..0.35 m
        const i32 body = mkbox("Carried", EntityPool::ROOT, -1000, 15, 0, 75, 15, 105, 0);
        g_comps.attach(u32(T_RIGIDBODY), body);
        g_comps.set_field(u32(T_RIGIDBODY), body, 0, 500);
        scene_finish();
        g_engine.reset_sim();
        bliss_frame(100.0);
        int max_door_deg = 0;
        for (int t = 0; t < 30; ++t) {
            // push the door's free edge open (+Z), pull the drawer out (+X)
            world_rb_add_force_at(door, { fp_zero, fp_zero, fp::from_int(-80) },
                                  g_entities.world(door).pos + Vec3fp{ M(350), fp_zero, fp_zero });
            world_rb_add_force(drawer, { fp::from_int(30), fp_zero, fp_zero });
            bliss_frame(100.0);
            const Vec3fp dx = q_rotate(g_entities.world(door).rot, { fp_one, fp_zero, fp_zero });
            const int deg = int(fp_to_milli(fp_atan2(-dx.z, dx.x)) * 180 / 3142);
            if (deg > max_door_deg) max_door_deg = deg;
        }
        const Vec3fp hinge_w = g_entities.world(hinge).pos;
        const int drawer_x = fp_to_milli(g_entities.world(drawer).pos.x);
        // the hold: grab the body where a ray from above meets it, lift it to 1 m, drag it into the wall
        WorldPhysHit hit;
        const bool ray = world_phys_raycast({ M(-1000), fp::from_int(3), fp_zero }, { fp_zero, -fp_one, fp_zero },
                                            fp::from_int(10), ~0u, &hit);
        if (!ray || hit.body != body || hit.collider != body || fp_to_milli(hit.point.y) < 28 || fp_to_milli(hit.point.y) > 31) {
            std::fprintf(stderr, "advanced: the raycast did not find the body's top (%d, body %d, y %d)\n",
                         ray ? 1 : 0, hit.body, fp_to_milli(hit.point.y)); return 1;
        }
        WorldHold hold;
        Vec3fp target = { M(-1000), fp_one, fp_zero };
        const Quatfp level = Quatfp::identity();
        if (!world_rb_hold(body, hit.point, target, &level, hold)) { std::fprintf(stderr, "advanced: hold refused\n"); return 1; }
        for (int t = 0; t < 20; ++t) { world_rb_hold_move(body, target, &level); bliss_frame(100.0); }
        const int lift_err = fp_to_milli(world_rb_hold_error(body));
        for (int t = 0; t < 20; ++t) { target.x -= M(100); world_rb_hold_move(body, target, &level); bliss_frame(100.0); }
        const int pinned_x = fp_to_milli(g_entities.world(body).pos.x);     // wall face at -1.95
        world_rb_throw(body, { fp::from_int(3), fp::from_int(2), fp_zero });
        bliss_frame(100.0);
        const int thrown_vx = fp_to_milli(world_rb_velocity(body).x);
        // a sweep: a 0.1 m sphere dropped onto the floor stops with its centre 0.1 m up
        const bool swept = world_phys_sweep_sphere({ M(500), fp::from_int(2), M(-2500) }, { M(500), fp_zero, M(-2500) },
                                                   M(100), ~0u, &hit);
        const int sweep_y = swept ? fp_to_milli(fp::from_int(2) - fp::from_int(2) * hit.t) : -1;
        const char* why = nullptr;
        if (max_door_deg < 95 || max_door_deg > 104) why = "the door did not open to its 100° stop";
        else if (fp_to_milli(fp_length(hinge_w - Vec3fp{ fp_zero, M(1010), fp::from_int(1) })) > 5) why = "the door left its hinge";
        else if (drawer_x < 1840 || drawer_x > 1860) why = "the drawer did not slide to its stop";
        else if (lift_err > 30) why = "the hold did not lift the body to the hand";
        else if (pinned_x < -1950 + 60) why = "the held body went into the wall";
        else if (thrown_vx < 2500) why = "the throw did not throw";
        else if (sweep_y < 95 || sweep_y > 106) why = "the sweep did not stop on the floor";
        if (why) {
            std::fprintf(stderr, "advanced: %s (door %d°, drawer %d, lift err %d, pinned %d, thrown %d, sweep %d)\n",
                         why, max_door_deg, drawer_x, lift_err, pinned_x, thrown_vx, sweep_y);
            return 1;
        }
        // 6. FREEZE / THAW (2026-11-25): a body in its slot is collidable but not movable. Twelve
        //    bodies are frozen into the slots of a board; one is thawed, carried out by the hold,
        //    dropped on the floor and snapped back. Its neighbours must never move a bit, nothing
        //    but it may ever be awake (no wake cascade), the snap must land it EXACTLY on the slot,
        //    and a snapshot and a save taken mid-carry must resume exactly.
        static i32 slot[12];
        auto slot_pos = [&](int k) { return Vec3fp{ M(-500 + k * 46), M(627), fp_zero }; };
        auto rack_build = [&]() {
            scene_new("Rack");
            mkbox("Floor", EntityPool::ROOT, 0, -50, 0, 3000, 50, 3000, 0);
            mkbox("Board", EntityPool::ROOT, 0, 500, 0, 600, 12, 180, 0);          // top at 0.512
            for (int k = 0; k < 12; ++k) {
                char nm[24]; std::snprintf(nm, sizeof(nm), "Slotted %d", k);
                slot[k] = mkbox(nm, EntityPool::ROOT, -500 + k * 46, 640, 0, 20, 115, 75, 0);
                g_comps.attach(u32(T_RIGIDBODY), slot[k]);
                g_comps.set_field(u32(T_RIGIDBODY), slot[k], 0, 450);
            }
            scene_finish();
            g_engine.reset_sim();
            for (int k = 0; k < 12; ++k) world_rb_freeze(slot[k], slot_pos(k), Quatfp::identity());
        };
        auto rack_script = [&](int t) {
            const Vec3fp top = slot_pos(6) + Vec3fp{ fp_zero, M(100), fp_zero };
            if (t == 3) {
                world_rb_unfreeze(slot[6]);
                WorldHold hh;
                const Quatfp lv = Quatfp::identity();
                world_rb_hold(slot[6], top, top, &lv, hh);
            }
            if (t > 3 && t < 16) {
                const Quatfp lv = Quatfp::identity();
                world_rb_hold_move(slot[6], top + Vec3fp{ fp_zero, M(20 * (t - 3)), M(30 * (t - 3)) }, &lv);
            }
            if (t == 16) world_rb_release(slot[6]);
            if (t == 45) world_rb_freeze(slot[6], slot_pos(6), Quatfp::identity());
        };
        auto rack_digest = [&]() {
            u64 h = g_comps.hash(HASH_SEED);
            for (int k = 0; k < 12; ++k) {
                const Transform& tr = g_entities.local(slot[k]);
                const i64 raw[7] = { tr.pos.x.raw, tr.pos.y.raw, tr.pos.z.raw, tr.rot.x.raw, tr.rot.y.raw, tr.rot.z.raw, tr.rot.w.raw };
                for (i64 v : raw) h = (h ^ u64(v)) * 1099511628211ULL;
            }
            return h;
        };
        rack_build();
        static Transform held_still[12];
        static u64 sdig[60];
        int rack_max_awake = 0, rack_snap_len = 0, rack_save_len = 0;
        bool neighbours_still = true;
        int floor_y = 0;
        static u8* rack_snap = static_cast<u8*>(std::malloc(g_bsav_cap));
        static std::vector<u8> rack_save;
        for (int t = 0; t < 60; ++t) {
            rack_script(t);
            bliss_frame(100.0);
            sdig[t] = rack_digest();
            if (bliss_physics_stat(1) > rack_max_awake) rack_max_awake = bliss_physics_stat(1);
            if (t == 2) for (int k = 0; k < 12; ++k) held_still[k] = g_entities.local(slot[k]);
            if (t > 2)
                for (int k = 0; k < 12; ++k)
                    if (k != 6 && !(g_entities.local(slot[k]).pos == held_still[k].pos &&
                                    g_entities.local(slot[k]).rot.w == held_still[k].rot.w &&
                                    g_entities.local(slot[k]).rot.y == held_still[k].rot.y)) neighbours_still = false;
            if (t == 44) floor_y = fp_to_milli(g_entities.world(slot[6]).pos.y);
            if (t == 10) {                                   // mid-carry
                rack_snap_len = bliss_snapshot_write();
                std::memcpy(rack_snap, g_bsav, u32(rack_snap_len));
                rack_save_len = serialize_world();
                rack_save.assign(g_ser.begin(), g_ser.end());
            }
        }
        const bool snapped = g_entities.local(slot[6]).pos == slot_pos(6) && world_rb_frozen(slot[6]);
        // the snapshot, resumed against the run
        std::memcpy(g_bsav, rack_snap, u32(rack_snap_len));
        if (rack_snap_len <= 0 || !smoke_load(rack_snap_len)) { std::fprintf(stderr, "racking: snapshot failed\n"); return 1; }
        bool snap_exact = true;
        for (int t = 11; t < 60; ++t) { rack_script(t); bliss_frame(100.0); snap_exact = snap_exact && rack_digest() == sdig[t]; }
        // the save, laid over a freshly built (and frozen) rack
        rack_build();
        bool save_exact = rack_save_len > 0 && bliss_deserialize_now(rack_save.data(), rack_save_len);
        for (int t = 11; t < 60 && save_exact; ++t) { rack_script(t); bliss_frame(100.0); save_exact = rack_digest() == sdig[t]; }
        const char* swhy = nullptr;
        if (!neighbours_still) swhy = "a frozen neighbour moved";
        else if (rack_max_awake > 1) swhy = "thawing one body woke others";
        else if (floor_y > 200) swhy = "the carried body did not end up on the floor";
        else if (!snapped) swhy = "the snap back did not land exactly on the slot, frozen";
        else if (!snap_exact) swhy = "the snapshot taken mid-carry resumed off the run";
        else if (!save_exact) swhy = "the save taken mid-carry resumed off the run";
        if (swhy) {
            std::fprintf(stderr, "racking: %s (max awake %d, floor y %d)\n", swhy, rack_max_awake, floor_y); return 1;
        }
        // 7. THE RACK AT 30 Hz, the rate a first-person project runs: the substeps drop to 7
        bliss_set_sim_hz(30);
        build(42);
        int asleep30 = -1;
        for (int t = 0; t < 180 && asleep30 < 0; ++t) { bliss_frame(1000.0 / 30.0); if (all_asleep()) asleep30 = t + 1; }
        const int sub30 = bliss_physics_stat(7);
        bool shelved30 = true;
        for (int i = 0; i < 20; ++i) {
            const Transform& w = g_entities.world(bodies[i]);
            const Vec3fp up = q_rotate(w.rot, { fp_zero, fp_one, fp_zero });
            if (up.y < M(995) || w.pos.y < M(300) || w.pos.y > M(1000)) shelved30 = false;
        }
        bliss_set_sim_hz(10);
        if (asleep30 < 0 || sub30 != 7 || !shelved30) {
            std::fprintf(stderr, "advanced at 30 Hz: asleep at %d, %d substeps, bodies racked %d\n", asleep30, sub30, shelved30 ? 1 : 0);
            return 1;
        }
        // 8. CONVEX HULLS through the components: a Collider with shape 3000 and a ConvexHull on
        //    the same object. A static ramp hull (20°, friction 1) and a dynamic octagonal-prism
        //    hull set on it must stay put; a ray from above must land on the prism's top face.
        {
            auto prism_text = [](int n, int r_um, int hh_um) {
                static char buf[2048];
                int o = 0;
                for (int i = 0; i < n; ++i) {
                    const bam32 a = bam32(u64(i) * 4294967296ULL / u64(n));
                    const int x = fp_to_milli(fp_cos(a) * fp::from_int(r_um)) / 1000, z = fp_to_milli(fp_sin(a) * fp::from_int(r_um)) / 1000;
                    o += std::snprintf(buf + o, sizeof(buf) - o, "%d %d %d ", x, -hh_um, z);
                }
                for (int i = 0; i < n; ++i) {
                    const bam32 a = bam32(u64(i) * 4294967296ULL / u64(n));
                    const int x = fp_to_milli(fp_cos(a) * fp::from_int(r_um)) / 1000, z = fp_to_milli(fp_sin(a) * fp::from_int(r_um)) / 1000;
                    o += std::snprintf(buf + o, sizeof(buf) - o, "%d %d %d ", x, hh_um, z);
                }
                o += std::snprintf(buf + o, sizeof(buf) - o, "|");
                for (int i = 0; i < n; ++i) o += std::snprintf(buf + o, sizeof(buf) - o, " %d", i);
                o += std::snprintf(buf + o, sizeof(buf) - o, ",");
                for (int i = 0; i < n; ++i) o += std::snprintf(buf + o, sizeof(buf) - o, " %d", n + i);
                for (int i = 0; i < n; ++i)
                    o += std::snprintf(buf + o, sizeof(buf) - o, ", %d %d %d %d", i, (i + 1) % n, n + (i + 1) % n, n + i);
                return buf;
            };
            scene_new("Hulls");
            mkbox("Floor", EntityPool::ROOT, 0, -50, 0, 3000, 50, 3000, 0);
            auto hull_obj = [&](const char* nm, int x, int y, int z, const char* text, int hx, int hy, int hz) {
                const i32 e = mkbox(nm, EntityPool::ROOT, x, y, z, hx, hy, hz, 0);
                g_comps.set_field(u32(T_COLLIDER), e, 2, 3000);
                g_comps.attach(u32(T_CONVEXHULL), e);
                g_comps.set_field(u32(T_CONVEXHULL), e, 0, i32(g_table.add_str(text)));
                return e;
            };
            const i32 ramp = hull_obj("Ramp", 0, 0, 0,
                "-500000 0 -500000 500000 0 -500000 500000 364000 -500000 -500000 0 500000 500000 0 500000 500000 364000 500000"
                " | 0 1 2, 3 5 4, 0 3 4 1, 1 4 5 2, 0 2 5 3", 500, 182, 500);
            g_comps.attach(u32(T_RIGIDBODY), ramp);
            g_comps.set_field(u32(T_RIGIDBODY), ramp, 0, 0);            // mass 0: immovable, friction its own
            g_comps.set_field(u32(T_RIGIDBODY), ramp, 2, 1000);
            const i32 prism = hull_obj("Prism", 0, 0, 0, prism_text(8, 100000, 50000), 100, 50, 100);
            // standing on the slope's middle (x 0, height 0.182), tilted with it, 2 mm proud
            const Quatfp tilt = q_from_axis_angle({ fp_zero, fp_zero, fp_one }, fp_rad_to_bam(fp_atan2(M(364), fp_one)));
            g_entities.local(prism).pos = Vec3fp{ fp_zero, M(182), fp_zero } + q_rotate(tilt, Vec3fp{ fp_zero, M(52), fp_zero });
            g_entities.local(prism).rot = tilt;
            g_comps.attach(u32(T_RIGIDBODY), prism);
            g_comps.set_field(u32(T_RIGIDBODY), prism, 0, 800);
            g_comps.set_field(u32(T_RIGIDBODY), prism, 2, 1000);        // friction 1 > tan 20°
            const i32 drop = hull_obj("Dropped", 1500, 400, 0, prism_text(6, 120000, 40000), 120, 40, 120);
            g_comps.attach(u32(T_RIGIDBODY), drop);
            scene_finish();
            g_engine.reset_sim();
            const Vec3fp start = g_entities.local(prism).pos;
            for (int t = 0; t < 60; ++t) bliss_frame(100.0);
            const int slid = fp_to_milli(fp_length(g_entities.local(prism).pos - start));
            const int drop_y = fp_to_milli(g_entities.world(drop).pos.y);
            WorldPhysHit hh;
            const bool hit = world_phys_raycast({ M(1500), fp::from_int(2), fp_zero }, { fp_zero, -fp_one, fp_zero },
                                                fp::from_int(5), ~0u, &hh);
            const char* hwhy = nullptr;
            if (slid > 6) hwhy = "the prism hull slid on the hull ramp";
            else if (drop_y < 38 || drop_y > 42) hwhy = "the dropped hexagonal hull did not land flat on the floor";
            else if (!hit || hh.collider != drop || std::abs(fp_to_milli(hh.point.y) - 80) > 2) hwhy = "the ray missed the hull's top face";
            if (hwhy) { std::fprintf(stderr, "hulls: %s (slid %d mm, dropped at y %d, ray y %d)\n", hwhy, slid, drop_y, fp_to_milli(hh.point.y)); return 1; }
            std::printf("hulls OK: a prism hull held on a 20° hull ramp (moved %d mm), a hexagonal hull dropped and lay flat "
                        "(y %d milli), a ray met its top face\n", slid, drop_y);
        }
        // 9. COST through the whole engine path: many bodies on racks (start_asleep), twenty of
        //    them knocked loose
        scene_new("Many regions");
        mkbox("Floor", EntityPool::ROOT, 0, -50, 0, 20000, 50, 20000, 0);
        const int racks = 10, per = 30;
        for (int s = 0; s < racks; ++s) {
            char nm[24]; std::snprintf(nm, sizeof(nm), "Board %d", s);
            mkbox(nm, EntityPool::ROOT, (s % 5) * 1500 - 3000, 300 + (s / 5) * 600, 0, 600, 10, 150, 0);
            for (int k = 0; k < per; ++k) {
                std::snprintf(nm, sizeof(nm), "Vol %d.%d", s, k);
                const i32 b = mkbox(nm, EntityPool::ROOT, (s % 5) * 1500 - 3000 - 580 + k * 34, 310 + (s / 5) * 600 + 110, 0,
                                    15, 110, 80, 0);
                g_comps.attach(u32(T_RIGIDBODY), b);
                g_comps.set_field(u32(T_RIGIDBODY), b, 0, 450);
                g_comps.set_field(u32(T_RIGIDBODY), b, 9, k >= 2 ? 1000 : 0);   // two loose per rack
            }
        }
        scene_finish();
        g_engine.reset_sim();
        double lib_ms = 0, lib_max = 0; int lib_ticks = 0, lib_awake_max = 0;
        for (int t = 0; t < 60; ++t) {
            const double a = bliss_now_ms();
            bliss_frame(100.0);
            const double d = bliss_now_ms() - a;
            lib_ms += d; if (d > lib_max) lib_max = d; ++lib_ticks;
            if (bliss_physics_stat(1) > lib_awake_max) lib_awake_max = bliss_physics_stat(1);
        }
        const double a = bliss_now_ms();
        for (int t = 0; t < 20; ++t) bliss_frame(100.0);
        const double asleep_ms = (bliss_now_ms() - a) / 20;
        // ...and the same scene RACKED: every body frozen into its place, as a game keeps them
        int nfrozen = 0;
        for (u32 i = 0; i < g_comps.instance_count(u32(T_RIGIDBODY)); ++i) {
            const i32 b = g_comps.instance_entity(u32(T_RIGIDBODY), i);
            world_rb_freeze(b, g_entities.world(b).pos, g_entities.world(b).rot);
            ++nfrozen;
        }
        bliss_frame(100.0);
        const double af = bliss_now_ms();
        for (int t = 0; t < 20; ++t) bliss_frame(100.0);
        const double frozen_ms = (bliss_now_ms() - af) / 20;
        std::printf("advanced physics OK: 20 bodies asleep after %d ticks (%.2f ms/tick settling), replay identical "
                    "over 200 ticks, snapshot taken with %d of 20 awake resumed hash-exact, save (%d bytes) resumed "
                    "exact; door opened to %d° on its hinge, drawer stopped at %d milli, hold lifted within %d mm, "
                    "pinned at x=%d by the wall, thrown at %d mm/s, sweep stopped at y=%d; %d bodies on %d racks: "
                    "%.2f ms/tick avg (%.2f max, %d awake at most), %.3f ms/tick asleep, %.3f ms/tick with all %d "
                    "frozen; racking: a thawed body carried out, dropped and snapped back exactly, its 11 neighbours "
                    "bit-still, at most %d body awake, snapshot (%d bytes) and save (%d bytes) mid-carry resumed "
                    "exact; at 30 Hz %d substeps, the rack asleep after %d ticks\n",
                    asleep_at, settle_ms / (asleep_at > 0 ? asleep_at : 1), awake_at_save, sl, max_door_deg, drawer_x, lift_err, pinned_x,
                    thrown_vx, sweep_y, racks * per, racks, lib_ms / lib_ticks, lib_max, lib_awake_max, asleep_ms,
                    frozen_ms, nfrozen, rack_max_awake, rack_snap_len, rack_save_len, sub30, asleep30);
        bliss_set_physics_model(0);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- PHYSICS ------------------------------------------------------------
    // The unit tests pin the MATHS. This pins the PASS: that a collider is a
    // scene component like any other, that the asymmetric rule survives the
    // trip through transforms and back, that AllowOverlap on one side really
    // does mean "report, do not move", and — the part that matters for
    // lockstep — that contact state is real sim state which snapshots exactly
    // and replays to the same hash.
    {
        scene_new("Collision Range");
        static i32 ev_enter, ev_stay, ev_exit, ev_resolved;
        ev_enter = ev_stay = ev_exit = ev_resolved = 0;
        g_engine.sim_bus().subscribe(CH_COLLISION, [](void*, const void* p) {
            const auto* ev = static_cast<const CollisionEvent*>(p);
            if (ev->phase == CONTACT_ENTER) ++ev_enter;
            else if (ev->phase == CONTACT_STAY) ++ev_stay;
            else ++ev_exit;
            if (ev->resolved) ++ev_resolved;
        }, nullptr);

        auto put = [&](const char* nm, i32 x, i32 z, i32 r_milli,
                       bool overlap, bool mover) {
            i32 e = g_entities.create(EntityPool::ROOT);
            g_entities.set_name_idx(e, g_table.add_str(nm));
            g_entities.local(e).pos = { fp::from_int(x), fp_zero, fp::from_int(z) };
            g_comps.attach(u32(T_COLLIDER), e);
            g_comps.set_field(u32(T_COLLIDER), e, 0, r_milli);
            g_comps.set_field(u32(T_COLLIDER), e, 1, overlap ? 1000 : 0);
            if (mover) smoke_mover_add(e);
            return e;
        };
        // Lane 1: a solid wall and a mover driving straight into it.
        // Lane 2: a trigger volume and a mover that must pass straight through.
        i32 wall  = put("Wall",  0, 0, 3000, false, false);
        i32 ram   = put("Ram",  40, 0, 2000, false, true);
        i32 gate  = put("Gate",  0, 60, 3000, true,  false);
        i32 probe = put("Probe", 40, 60, 2000, false, true);
        (void)gate;
        const Vec3fp wall_at = g_entities.local(wall).pos;
        scene_finish();
        g_engine.reset_sim();

        smoke_move(ram, 0, 0, 0);
        smoke_move(probe, -40000, 0, 60000);
        int max_pairs = 0;
        for (int i = 0; i < 1200; ++i) {
            bliss_frame(16.6667);
            if (bliss_collision_pairs() > max_pairs) max_pairs = bliss_collision_pairs();
        }

        // THE ASYMMETRIC RULE. The wall never moved, so it must not have been
        // shoved by the thing that hit it — and "must not" means its position
        // compares EQUAL, not merely close.
        if (!(g_entities.local(wall).pos == wall_at)) {
            std::fprintf(stderr, "collision: the stationary wall was pushed\n");
            return 1;
        }
        i32 ram_x = bliss_object_get_pos_milli(ram, 0);
        if (ram_x < 4990 || ram_x > 5010) {       // radii 3 + 2, so contact at 5
            std::fprintf(stderr, "collision: ram not held at contact (x=%d)\n", ram_x);
            return 1;
        }
        // EITHER side allowing overlap means report-only: the probe is solid,
        // the gate is not, and the probe sails through to its destination.
        i32 probe_x = bliss_object_get_pos_milli(probe, 0);
        if (probe_x > -39000) {
            std::fprintf(stderr, "collision: trigger volume blocked the probe "
                         "(x=%d)\n", probe_x);
            return 1;
        }
        if (max_pairs < 1 || ev_enter < 2 || ev_stay < 1 || ev_exit < 1 ||
            ev_resolved < 1) {
            std::fprintf(stderr, "collision: events wrong (enter=%d stay=%d "
                         "exit=%d resolved=%d pairs=%d)\n",
                         ev_enter, ev_stay, ev_exit, ev_resolved, max_pairs);
            return 1;
        }

        // Contact state is sim state. Save while the ram is pressed against the
        // wall — mid-contact, prev-positions and contact lists live — then keep
        // playing, reload, replay the same ticks, and demand the same hash. If
        // contacts were module-level scratch instead of component runtime
        // state, this is where it would show.
        int slen = bliss_snapshot_write();
        if (slen <= 0) { std::fprintf(stderr, "collision: save failed\n"); return 1; }
        static u8* csnap = static_cast<u8*>(std::malloc(g_bsav_cap));
        std::memcpy(csnap, g_bsav, u32(slen));
        u64 t_at_save = g_engine.current_tick();
        for (int i = 0; i < 300; ++i) bliss_frame(16.6667);
        u64 h_cont = g_state_hash;
        u64 t_cont = g_engine.current_tick();
        std::memcpy(g_bsav, csnap, u32(slen));
        if (!smoke_load(slen)) {
            std::fprintf(stderr, "collision: save load failed\n"); return 1;
        }
        while (g_engine.current_tick() < t_cont) bliss_frame(16.6667);
        if (g_state_hash != h_cont) {
            std::fprintf(stderr, "collision: resumed hash diverged "
                         "(%016llx vs %016llx)\n",
                         (unsigned long long)g_state_hash,
                         (unsigned long long)h_cont);
            return 1;
        }
        // …and the authored half round-trips through .bsb untouched, because
        // radius and allow_overlap are the only fields a scene stores.
        std::memcpy(g_bsav, csnap, u32(slen));
        if (!smoke_load(slen)) {
            std::fprintf(stderr, "collision: save reload failed\n"); return 1;
        }
        int b1 = bliss_bsb_write();
        static u8* bsnap = static_cast<u8*>(std::malloc(g_bsb_cap));
        if (b1 <= 0) { std::fprintf(stderr, "collision: bsb write failed\n"); return 1; }
        std::memcpy(bsnap, g_bsb, u32(b1));
        if (!bliss_bsb_load(b1)) {
            std::fprintf(stderr, "collision: bsb load failed\n"); return 1;
        }
        int b2 = bliss_bsb_write();
        if (b2 != b1 || std::memcmp(bsnap, g_bsb, u32(b1)) != 0) {
            std::fprintf(stderr, "collision: bsb round-trip not byte-identical "
                         "(%d vs %d)\n", b1, b2);
            return 1;
        }
        std::printf("collision OK: wall unmoved bit-exact, ram held at %d milli, "
                    "probe through the trigger, %d enter / %d stay / %d exit "
                    "events, save/resume hash-exact over %llu ticks, .bsb "
                    "byte-identical\n", ram_x, ev_enter, ev_stay, ev_exit,
                    (unsigned long long)(t_cont - t_at_save));
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- PHYSICS GRIDS (moving frames, boxes, reparent) ------------------------------------
    // A deck that moves, with a box wall and a sphere rider as CHILDREN. The
    // rider walks toward the wall while the deck drives the other way, so in
    // WORLD terms the rider barely moves and the wall comes at it: the old
    // world-space trajectory would have charged the WALL with the collision and
    // shoved the deck's own wall out of the deck. In the parent frame the wall
    // is stationary and the rider is the mover, so the rider is held at the
    // wall and the wall keeps its authored local position bit-exact.
    {
        scene_new("Deck Range");
        auto put = [&](const char* nm, i32 parent, fp x, fp z) {
            i32 e = g_entities.create(parent);
            g_entities.set_name_idx(e, g_table.add_str(nm));
            g_entities.local(e).pos = { x, fp_zero, z };
            return e;
        };
        i32 deck = put("Deck", EntityPool::ROOT, fp_zero, fp_zero);
        smoke_mover_add(deck);
        i32 wall = put("Wall", deck, fp::from_int(-2), fp_zero);
        g_comps.attach(u32(T_COLLIDER), wall);
        g_comps.set_field(u32(T_COLLIDER), wall, 2, 1000);          // box
        g_comps.set_field(u32(T_COLLIDER), wall, 3, 500);           // half 0.5
        g_comps.set_field(u32(T_COLLIDER), wall, 4, 1000);
        g_comps.set_field(u32(T_COLLIDER), wall, 5, 3000);
        i32 rider = put("Rider", deck, fp_zero, fp_zero);
        g_comps.attach(u32(T_COLLIDER), rider);
        g_comps.set_field(u32(T_COLLIDER), rider, 0, 500);          // r 0.5
        // a second grid to hand the rider to: turned a quarter turn so the
        // local frame is genuinely different from the world's
        i32 dock = put("Dock", EntityPool::ROOT, fp::from_int(10), fp::from_int(10));
        g_entities.local(dock).rot = q_from_axis_angle({ fp_zero, fp_one, fp_zero }, 0x40000000u);
        const Vec3fp wall_local = g_entities.local(wall).pos;
        scene_finish();
        g_engine.reset_sim();

        smoke_move(deck, 40000, 0, 0);                          // deck: +X
        const fp step = fp::from_ratio(3, 10);
        for (int i = 0; i < 40; ++i) {
            g_entities.local(rider).pos.x -= step;                  // rider: -X
            bliss_frame(100.0);                                     // one tick
        }
        if (!(g_entities.local(wall).pos == wall_local)) {
            std::fprintf(stderr, "grid: the deck's own wall was moved\n"); return 1;
        }
        const i64 rx = g_entities.local(rider).pos.x.raw;            // held at -1
        if (rx < fp::from_ratio(-101, 100).raw || rx > fp::from_ratio(-99, 100).raw) {
            std::fprintf(stderr, "grid: rider not held at the wall (local x raw %lld)\n",
                         (long long)rx);
            return 1;
        }
        if (g_entities.world(deck).pos.x < fp::from_int(5)) {
            std::fprintf(stderr, "grid: the deck did not move\n"); return 1;
        }
        // HAND-OFF. A walker out on its own, far from the deck, is reparented
        // to the dock keeping its world pose: the world position must not
        // change (to the fp grain), and the local position must now be
        // expressed in the dock's rotated frame.
        i32 walker = put("Walker", EntityPool::ROOT, fp::from_int(60), fp::from_int(60));
        g_comps.attach(u32(T_COLLIDER), walker);
        g_comps.set_field(u32(T_COLLIDER), walker, 0, 500);
        g_entities.update_world();
        bliss_frame(100.0);                                         // has_prev
        const Vec3fp before = g_entities.world(walker).pos;
        if (!bliss_object_reparent_keep_world(walker, dock)) {
            std::fprintf(stderr, "grid: reparent refused\n"); return 1;
        }
        Vec3fp after = g_entities.world(walker).pos;
        auto near3 = [](const Vec3fp& a, const Vec3fp& b) {
            const i64 s = 1 << 16;
            auto n = [&](fp x, fp y) { i64 d = x.raw - y.raw; return (d < 0 ? -d : d) <= s; };
            return n(a.x, b.x) && n(a.y, b.y) && n(a.z, b.z);
        };
        if (!near3(before, after) || g_entities.parent(walker) != dock) {
            std::fprintf(stderr, "grid: reparent moved the walker in the world\n"); return 1;
        }
        // and the frame is really the dock's: a local +X step is a world -Z
        // step under a quarter turn about +Y
        const Vec3fp w0 = g_entities.world(walker).pos;
        g_entities.local(walker).pos.x += fp_one;
        g_entities.update_world();
        const Vec3fp w1 = g_entities.world(walker).pos;
        if (!near3(w1 - w0, Vec3fp{ fp_zero, fp_zero, -fp_one })) {
            std::fprintf(stderr, "grid: local axes are not the dock's\n"); return 1;
        }
        // back to the root, still in place, with this tick's step carried
        // across as its trajectory
        if (!bliss_object_reparent_keep_world(walker, -1) ||
            !near3(g_entities.world(walker).pos, w1) ||
            g_entities.parent(walker) != EntityPool::ROOT) {
            std::fprintf(stderr, "grid: reparent to root moved the walker\n"); return 1;
        }
        // the hand-off itself was not a trajectory: with nothing near it, a
        // tick leaves the walker exactly where it is
        const Vec3fp rest = g_entities.world(walker).pos;
        bliss_frame(100.0);
        if (!(g_entities.world(walker).pos == rest)) {
            std::fprintf(stderr, "grid: the hand-off was mistaken for motion\n"); return 1;
        }
        // and a walker that walked into the dock's wall AFTER the hand-off is
        // held by it in the dock's frame: a box wall on the dock, the walker
        // reparented in beside it, stepping into it in dock-local X
        i32 dwall = put("DockWall", dock, fp::from_int(3), fp_zero);
        g_comps.attach(u32(T_COLLIDER), dwall);
        g_comps.set_field(u32(T_COLLIDER), dwall, 2, 1000);
        g_comps.set_field(u32(T_COLLIDER), dwall, 3, 500);
        g_comps.set_field(u32(T_COLLIDER), dwall, 4, 1000);
        g_comps.set_field(u32(T_COLLIDER), dwall, 5, 3000);
        g_entities.update_world();
        bliss_object_reparent_keep_world(walker, dock);
        g_entities.local(walker).pos = { fp_zero, fp_zero, fp_zero };
        g_entities.update_world();
        bliss_frame(100.0);
        for (int i = 0; i < 20; ++i) {
            g_entities.local(walker).pos.x += step;
            bliss_frame(100.0);
        }
        const i64 wx = g_entities.local(walker).pos.x.raw;              // held at 2
        if (wx < fp::from_ratio(199, 100).raw || wx > fp::from_ratio(201, 100).raw ||
            !(g_entities.local(dwall).pos == Vec3fp{ fp::from_int(3), fp_zero, fp_zero })) {
            std::fprintf(stderr, "grid: walker not held at the dock wall (local x raw %lld)\n",
                         (long long)wx);
            return 1;
        }
        std::printf("grid OK: wall bit-exact on a moving deck, rider held at the wall "
                    "(local x raw %lld), hand-off to a rotated grid and back keeps "
                    "the world pose, walker held at the dock's wall in its frame\n",
                    (long long)rx);
        smoke_scene();
        g_engine.reset_sim();
    }

    // Object model: runtime create/reparent/destroy with components attached
    {
        int a = bliss_object_new(-1);
        int b = bliss_object_new(a);
        int c = bliss_object_new(b);
        bliss_attach(int(u32(T_MESH)), c);
        if (bliss_object_parent(b) != a || bliss_object_parent(c) != b) {
            std::fprintf(stderr, "objects: hierarchy wrong\n"); return 1;
        }
        if (bliss_object_reparent(a, c) != 0) {           // cycle must be refused
            std::fprintf(stderr, "objects: cycle accepted\n"); return 1;
        }
        int before = bliss_object_count();
        bliss_object_destroy(a);                          // subtree + components
        if (bliss_object_count() != before - 3 || bliss_comp_has(int(u32(T_MESH)), c)) {
            std::fprintf(stderr, "objects: subtree destroy leaked\n"); return 1;
        }
        smoke_scene();
    }

    // ---- BE-54 / BE-58: what is under this screen point, and in what order --
    // The unit tests pin the ARITHMETIC with no world at all. This pins the
    // two things only a real scene can show: that the pick agrees with the
    // camera the renderer is actually using, and that SpriteRenderer.order
    // decides the sequence the shells composite in.
    {
        world_scene_new("pick_probe");
        // Look STRAIGHT DOWN at the origin from a known viewport, so the
        // screen point of a world point is arithmetic rather than a guess:
        // the centre of the viewport is (0, ?, 0) and nothing else has to be
        // solved. 800x600 because a non-square viewport would also catch an
        // aspect-ratio mistake in the ray.
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(0.f, 0.f, 10.f, 10.f);

        // Three sprites in ONE place, attached in this sequence. Their orders
        // are deliberately not their attach order and include a negative.
        struct Probe { i32 e; i32 order; };
        Probe probes[3] = { { -1, 5 }, { -1, -3 }, { -1, 0 } };
        for (int i = 0; i < 3; ++i) {
            const i32 e = bliss_object_new(-1);
            probes[i].e = e;
            world_set_pos_milli(e, 0, 0, 0);
            bliss_attach(int(u32(T_SPRITE)), e);
            g_comps.set_field(u32(T_SPRITE), e, 4, 60000);       // 60 px wide
            g_comps.set_field(u32(T_SPRITE), e, 5, 1000);        // visible
            g_comps.set_field(u32(T_SPRITE), e, 7, probes[i].order);
        }
        world_scene_finish();
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);

        // 1. DRAW ORDER. Lowest order first, i.e. underneath.
        build_sprite_list();
        if (bliss_render_sprite_count() != 3) {
            std::fprintf(stderr, "pick: expected 3 sprites, got %d\n",
                         bliss_render_sprite_count());
            return 1;
        }
        const i32 want[3] = { probes[1].e, probes[2].e, probes[0].e };  // -3, 0, 5
        for (int k = 0; k < 3; ++k) {
            const i32 got = i32(g_sprite_buf[k * SPRITE_FLOATS + 8]);
            if (got != want[k]) {
                std::fprintf(stderr, "pick: draw order slot %d is %d, want %d\n",
                             k, got, want[k]);
                return 1;
            }
        }

        // 2. THE PICK follows that order: the TOP sprite is the one clicked.
        WorldPick hit{};
        if (!world_pick_sprite(400.f, 300.f, &hit) || hit.entity != probes[0].e) {
            std::fprintf(stderr, "pick: centre click hit %d, want the top sprite %d\n",
                         hit.entity, probes[0].e);
            return 1;
        }
        // Send the top sprite to the BACK and the answer changes, which is the
        // whole point of the field: what you see on top is what you pick.
        g_comps.set_field(u32(T_SPRITE), probes[0].e, 7, -10);
        if (!world_pick_sprite(400.f, 300.f, &hit) || hit.entity != probes[2].e) {
            std::fprintf(stderr, "pick: after reorder hit %d, want %d\n",
                         hit.entity, probes[2].e);
            return 1;
        }
        // A click well outside a 60 px sprite hits nothing rather than the
        // nearest thing — a pick is not a proximity search.
        if (world_pick_sprite(400.f, 40.f, &hit)) {
            std::fprintf(stderr, "pick: a click 260 px away hit %d\n", hit.entity);
            return 1;
        }

        // 3. STABILITY. Two sprites at the same order keep attach order, and
        //    keep it after the sort has run on the same list.
        g_comps.set_field(u32(T_SPRITE), probes[0].e, 7, 0);
        g_comps.set_field(u32(T_SPRITE), probes[1].e, 7, 0);
        g_comps.set_field(u32(T_SPRITE), probes[2].e, 7, 0);
        build_sprite_list();
        for (int k = 0; k < 3; ++k) {
            if (i32(g_sprite_buf[k * SPRITE_FLOATS + 8]) != probes[k].e) {
                std::fprintf(stderr, "pick: equal orders did not keep attach order\n");
                return 1;
            }
        }

        // 4. THE GROUND QUERY, round-tripped through the renderer's own
        //    projection: cast a screen point to y = 0, project the answer back,
        //    and it must land where it started. That is the check that catches
        //    a flipped axis, which no single-point test can.
        const float pts[4][2] = { { 400.f, 300.f }, { 120.f, 90.f },
                                  { 700.f, 500.f }, { 400.f, 120.f } };
        for (int k = 0; k < 4; ++k) {
            float w[3];
            if (!world_screen_to_plane(pts[k][0], pts[k][1], 0.f, w)) {
                std::fprintf(stderr, "pick: plane cast %d missed\n", k);
                return 1;
            }
            float sx = 0, sy = 0;
            if (!player_project_css(w[0], w[1], w[2], &sx, &sy)) {
                std::fprintf(stderr, "pick: plane point %d is behind the camera\n", k);
                return 1;
            }
            if (std::fabs(sx - pts[k][0]) > 0.5f || std::fabs(sy - pts[k][1]) > 0.5f) {
                std::fprintf(stderr, "pick: plane round trip %d: (%.1f,%.1f) -> "
                             "(%.1f,%.1f)\n", k, double(pts[k][0]), double(pts[k][1]),
                             double(sx), double(sy));
                return 1;
            }
        }

        // 5. THE PHYSICS QUERY. A collider under the centre of the screen is
        //    found by a ray built from that screen point, at the distance the
        //    camera actually is minus the sphere's radius. An object with no
        //    collider is invisible to it, exactly as in Unity.
        const i32 solid = bliss_object_new(-1);
        world_set_pos_milli(solid, 0, 0, 0);
        bliss_attach(int(u32(T_COLLIDER)), solid);
        g_comps.set_field(u32(T_COLLIDER), solid, 0, 2000);    // radius 2 units
        for (int i = 0; i < 2; ++i) bliss_frame(16.6667);
        float ro[3], rd[3];
        if (!world_screen_ray(400.f, 300.f, ro, rd)) {
            std::fprintf(stderr, "pick: no camera for a screen ray\n"); return 1;
        }
        WorldPick rc{};
        if (!world_raycast(ro, rd, 0.f, &rc) || rc.entity != solid) {
            std::fprintf(stderr, "pick: raycast hit %d, want %d\n", rc.entity, solid);
            return 1;
        }
        // Straight down, so the hit is directly above the origin at the
        // sphere's top, and the distance is the eye height less the radius.
        if (std::fabs(rc.y - 2.f) > 0.05f ||
            std::fabs(rc.x) > 0.05f || std::fabs(rc.z) > 0.05f) {
            std::fprintf(stderr, "pick: raycast point (%.3f,%.3f,%.3f) is not the "
                         "top of the sphere\n", double(rc.x), double(rc.y), double(rc.z));
            return 1;
        }
        if (std::fabs(rc.distance - (ro[1] - 2.f)) > 0.05f) {
            std::fprintf(stderr, "pick: raycast distance %.3f, eye at %.3f\n",
                         double(rc.distance), double(ro[1]));
            return 1;
        }
        // A ray aimed away from everything finds nothing, and says so rather
        // than returning a stale entity.
        const float away[3] = { 0.f, 1.f, 0.f };
        WorldPick miss{};
        if (world_raycast(ro, away, 0.f, &miss) || miss.entity != -1) {
            std::fprintf(stderr, "pick: an upward ray hit %d\n", miss.entity);
            return 1;
        }
        std::printf("pick OK: 3 sprites drawn -3/0/5 and picked topmost-first, "
                    "order reversed the answer, equal orders kept attach order, "
                    "4 screen points round-tripped through the ground plane, "
                    "collider raycast hit at y=%.2f d=%.2f\n",
                    double(rc.y), double(rc.distance));

        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- 2026-11-26: A .BSB KEEPS "" AT STRING INDEX 0 ------------------------------------------
    // Every `idx ? named : empty` test in the engine relies on index 0 being the empty string. The
    // writer used to compact the table starting with the first string referenced (the first
    // object's name), and a replacing load took the file's table as it was — so after loading a
    // compiled scene (every published game), "" sat elsewhere: MeshRenderer.material "" read as a
    // material named "", the mesh's own material drew plain white and its maps never streamed.
    // Now the writer reserves index 0, and a file written the old way is remapped on load.
    {
        const u32 MR = u32(T_MESH);
        auto build = [&]() {
            world_scene_new("strings");
            const i32 a = bliss_object_new(-1);
            g_entities.set_name_idx(a, g_table.add_str("Alpha"));
            bliss_attach(int(MR), a);
            g_comps.set_field(MR, a, 0, i32(g_table.add_str("crate")));     // material "": its own
            const i32 b = bliss_object_new(-1);
            g_entities.set_name_idx(b, g_table.add_str("Beta"));
            bliss_attach(int(MR), b);
            g_comps.set_field(MR, b, 0, i32(g_table.add_str("crate")));
            g_comps.set_field(MR, b, 6, i32(g_table.add_str("oak")));
            world_scene_finish();
        };
        auto check = [&](const char* what) -> bool {
            if (std::strcmp(g_table.get_str(0), "") != 0) {
                std::fprintf(stderr, "bsb strings (%s): index 0 is \"%s\", not \"\"\n", what, g_table.get_str(0)); return false;
            }
            const u32 n = g_comps.instance_count(MR);
            int seen = 0;
            for (u32 i = 0; i < n; ++i) {
                const i32 e = g_comps.instance_entity(MR, i);
                const char* nm = g_table.get_str(g_entities.name_idx(e));
                const i32 mat = g_comps.get_field(MR, e, 6), mesh = g_comps.get_field(MR, e, 0);
                if (std::strcmp(g_table.get_str(u32(mesh)), "crate") != 0) {
                    std::fprintf(stderr, "bsb strings (%s): %s's mesh reads \"%s\"\n", what, nm, g_table.get_str(u32(mesh))); return false;
                }
                if (!std::strcmp(nm, "Alpha")) { ++seen; if (mat != 0) {
                    std::fprintf(stderr, "bsb strings (%s): Alpha's empty material is index %d (\"%s\"), want 0\n", what, mat, g_table.get_str(u32(mat))); return false; } }
                if (!std::strcmp(nm, "Beta")) { ++seen; if (std::strcmp(g_table.get_str(u32(mat)), "oak") != 0) {
                    std::fprintf(stderr, "bsb strings (%s): Beta's material reads \"%s\"\n", what, g_table.get_str(u32(mat))); return false; } }
            }
            if (seen != 2) { std::fprintf(stderr, "bsb strings (%s): %d of the 2 objects came back\n", what, seen); return false; }
            return true;
        };
        // 1. written now: "" at 0 in the file itself, loaded as is, and write -> load -> write is byte-stable
        build();
        const int n1 = bliss_bsb_write();
        static u8 first[1 << 16];
        if (n1 <= 0 || n1 > int(sizeof(first))) { std::fprintf(stderr, "bsb strings: write failed (%d)\n", n1); return 1; }
        std::memcpy(first, g_bsb, size_t(n1));
        if (!bliss_bsb_load(n1) || !check("written now")) return 1;
        if (std::strcmp(g_addtab.get_str(0), "") != 0) { std::fprintf(stderr, "bsb strings: the file's own index 0 is \"%s\"\n", g_addtab.get_str(0)); return 1; }
        const int n2 = bliss_bsb_write();
        if (n2 != n1 || std::memcmp(first, g_bsb, size_t(n1)) != 0) { std::fprintf(stderr, "bsb strings: write -> load -> write moved (%d vs %d bytes)\n", n1, n2); return 1; }
        // 2. written the old way: the file's index 0 is the first object's name; it still loads with "" at 0
        build();
        g_bsb_legacy_table = true;
        const int n3 = bliss_bsb_write();
        g_bsb_legacy_table = false;
        if (n3 <= 0 || !bliss_bsb_load(n3)) { std::fprintf(stderr, "bsb strings: the old-style file did not load\n"); return 1; }
        if (std::strcmp(g_addtab.get_str(0), "") == 0) { std::fprintf(stderr, "bsb strings: the old-style file kept \"\" at 0 (not old-style)\n"); return 1; }
        if (!check("written the old way")) return 1;
        // ...and written again, it is the new layout
        const int n4 = bliss_bsb_write();
        if (n4 <= 0 || !bliss_bsb_load(n4) || std::strcmp(g_addtab.get_str(0), "") != 0 || !check("old, written again")) return 1;
        world_scene_new("strings_done");
        world_scene_finish();
        std::printf("bsb strings OK: \"\" is index 0 in a written file and after loading one; a file "
                    "written the old way (first object's name at 0) loads with the same meaning; "
                    "write -> load -> write byte-stable\n");
        // PROJECT FONTS: a UiText's "font" family goes through a .bsb and back, an unset one stays
        // "", and the file is byte-stable (docs/project-json.md ▸ Fonts)
        {
            world_scene_new("ui font");
            const int cv = bliss_ui_add(-1, UI_CANVAS), a = bliss_ui_add(cv, UI_TEXT), b = bliss_ui_add(cv, UI_TEXT);
            g_uisys.set_text(a, "Chapter One");
            g_uisys.set_text(b, "plain");
            bliss_ui_set_font("Test Serif", a);
            bliss_ui_set(a, UIF_LETTER_SPACING, 0.08f);
            world_scene_finish();
            const int w1 = bliss_bsb_write();
            static u8 ui_first[1 << 16];
            if (w1 <= 0 || w1 > int(sizeof(ui_first))) { std::fprintf(stderr, "ui font: the scene did not write\n"); return 1; }
            std::memcpy(ui_first, g_bsb, size_t(w1));
            if (!bliss_bsb_load(w1)) { std::fprintf(stderr, "ui font: the scene did not load\n"); return 1; }
            const u32 TT = u32(g_uisys.type_text());
            int with = 0, without = 0;
            for (u32 i = 0; i < g_comps.instance_count(TT); ++i) {
                const i32 e = g_comps.instance_entity(TT, i);
                const char* fam = bliss_ui_font(e);
                if (!std::strcmp(fam, "Test Serif") && !std::strcmp(bliss_ui_text(e), "Chapter One") &&
                    std::fabs(g_uisys.get(e, UIF_LETTER_SPACING) - 0.08f) < 1e-6f) ++with;
                else if (!std::strcmp(fam, "") && !std::strcmp(bliss_ui_text(e), "plain") &&
                         g_uisys.get(e, UIF_LETTER_SPACING) == 0.f) ++without;
            }
            if (with != 1 || without != 1) { std::fprintf(stderr, "ui font: after the round trip %d labels kept their family and spacing, %d stayed \"\"\n", with, without); return 1; }
            const int w2 = bliss_bsb_write();
            if (w2 != w1 || std::memcmp(ui_first, g_bsb, size_t(w1)) != 0) { std::fprintf(stderr, "ui font: write -> load -> write moved\n"); return 1; }
            world_scene_new("ui_font_done");
            world_scene_finish();
            std::printf("ui font OK: a UiText's font family and letter spacing round-trip through a .bsb, an unset one stays \"\", byte-stable\n");
        }
        // THE PRESENTATION BAND THROUGH A REBUILD: a loader that rebuilds a scene object by object
        // (the .bscene XML loaders: scene_compiler.js, the editor) makes a ui="1" object with
        // bliss_object_new_ui, so the rebuilt world, and the .bsb written from it, match the one the
        // scene was made in: the HUD stays out of the sim band (which is hashed and saved).
        {
            world_scene_new("ui band");
            const int cv = bliss_ui_add(-1, UI_CANVAS), lab = bliss_ui_add(cv, UI_TEXT);
            const int box = bliss_object_new(-1), lid = bliss_object_new(box);
            bliss_object_set_name("Box", box); bliss_object_set_name("Lid", lid);
            bliss_object_set_name("Hud", cv); bliss_object_set_name("Label", lab);
            g_uisys.set_text(lab, "Ink 3");
            world_scene_finish();
            if (!bliss_object_is_ui(cv) || !bliss_object_is_ui(lab) || bliss_object_is_ui(box) || bliss_object_is_ui(lid)) {
                std::fprintf(stderr, "ui band: is_ui reads %d %d (want 1 1) for the HUD and %d %d (want 0 0) for the box\n",
                             bliss_object_is_ui(cv), bliss_object_is_ui(lab), bliss_object_is_ui(box), bliss_object_is_ui(lid));
                return 1;
            }
            const int w1 = bliss_bsb_write();
            static u8 band_first[1 << 16];
            if (w1 <= 0 || w1 > int(sizeof(band_first))) { std::fprintf(stderr, "ui band: the scene did not write\n"); return 1; }
            std::memcpy(band_first, g_bsb, size_t(w1));
            // the tree in document order, as an XML writer reads it: band, parent, name
            struct Rec { int ui, parent; char name[32]; };
            static Rec recs[64];
            int nrec = 0;
            static i32 order[64];
            {
                i32 st[64]; int sp = 0;
                // roots, pushed in reverse so they pop in order
                i32 roots[32]; int nr = 0;
                for (i32 c = g_entities.first_child(EntityPool::ROOT); c != ENTITY_NONE; c = g_entities.next_sibling(c)) roots[nr++] = c;
                for (int i = nr - 1; i >= 0; --i) st[sp++] = roots[i];
                while (sp) {
                    const i32 e = st[--sp];
                    Rec& r = recs[nrec]; order[nrec++] = e;
                    r.ui = bliss_object_is_ui(e);
                    r.parent = -1;
                    const i32 par = g_entities.parent(e);
                    for (int k = 0; k < nrec - 1; ++k) if (order[k] == par) r.parent = k;
                    std::snprintf(r.name, sizeof(r.name), "%s", bliss_object_name(e));
                    i32 kids[32]; int nk = 0;
                    for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c)) kids[nk++] = c;
                    for (int i = nk - 1; i >= 0; --i) st[sp++] = kids[i];
                }
            }
            // rebuild it as the XML loaders do: one object at a time, in its band
            world_scene_new("ui band");
            static i32 made[64];
            for (int k = 0; k < nrec; ++k) {
                const int par = recs[k].parent < 0 ? -1 : made[recs[k].parent];
                made[k] = recs[k].ui ? bliss_object_new_ui(par) : bliss_object_new(par);
                if (made[k] != order[k]) {
                    std::fprintf(stderr, "ui band: %s rebuilt as entity %d, was %d (band %d)\n", recs[k].name, made[k], order[k], recs[k].ui);
                    return 1;
                }
                bliss_object_set_name(recs[k].name, made[k]);
            }
            for (int k = 0; k < nrec; ++k)
                if (bliss_object_is_ui(made[k]) != recs[k].ui) { std::fprintf(stderr, "ui band: %s lost its band\n", recs[k].name); return 1; }
            // and the .bsb keeps the band too: load the first file, every object where it was
            if (!bliss_bsb_load(w1)) { std::fprintf(stderr, "ui band: the scene did not load\n"); return 1; }
            for (int k = 0; k < nrec; ++k)
                if (!g_entities.is_object(order[k]) || bliss_object_is_ui(order[k]) != recs[k].ui ||
                    std::strcmp(bliss_object_name(order[k]), recs[k].name) != 0) {
                    std::fprintf(stderr, "ui band: after the .bsb load %s is not entity %d in band %d\n", recs[k].name, order[k], recs[k].ui);
                    return 1;
                }
            const int w2 = bliss_bsb_write();
            if (w2 != w1 || std::memcmp(band_first, g_bsb, size_t(w1)) != 0) { std::fprintf(stderr, "ui band: write -> load -> write moved\n"); return 1; }
            world_scene_new("ui_band_done");
            world_scene_finish();
            std::printf("ui band OK: bliss_object_is_ui tells the HUD (2) from the sim (2); rebuilt object by object with "
                        "bliss_object_new_ui for the HUD, every object is the same entity in the same band; the .bsb keeps it, byte-stable\n");
        }
    }

    // ---- 2026-12-11: THE IMPORT OFFERED (save_slots.inc): an offer stands for the frame that made it and the presses after,
    // the shell's take succeeds once for the offered slot only, and a frame without an offer leaves none ----
    {
        bliss_frame(16.0);
        game::world_save_import_offer("import_test", "ImportSave");
        const bool shown = !std::strcmp(game::bliss_save_import_offer_slot(), "import_test") &&
                           !std::strcmp(game::bliss_save_import_offer_action(), "ImportSave");
        const bool wrong = game::bliss_save_import_take("other") == 0;
        const bool took = game::bliss_save_import_take("import_test") == 1 && game::world_save_import_taken() && !game::world_save_import_taken();
        game::world_save_import_offer("bad slot!", "ImportSave");               // not a slot name: no offer
        const bool refused = !*game::bliss_save_import_offer_slot();
        game::world_save_import_offer("import_test", "ImportSave");
        bliss_frame(16.0);                                                     // a frame in which nobody offered
        const bool lapsed = !*game::bliss_save_import_offer_slot() && game::bliss_save_import_take("import_test") == 0;
        if (!(shown && wrong && took && refused && lapsed)) {
            std::fprintf(stderr, "import offer: shown %d, wrong slot refused %d, taken once %d, bad slot refused %d, lapsed %d\n",
                         shown, wrong, took, refused, lapsed);
            return 1;
        }
        std::printf("import offer OK: it stands for its frame, is taken once for its slot, and lapses a frame later\n");
    }

    // ---- 2026-12-07: DRAW BUCKETS PAST 256 --------------------------------------
    // The buckets fill in attach order, so the instance attached LAST is the first a full table
    // turns away: the dense scene's player hands (47,096th of 47,100 meshes) and, through them, a letter
    // Attached to the hands, which fell back to its own transform. 600 kinds of mesh, the last the
    // hands with a letter at their origin: every one drawn, none turned away, the letter at the
    // hands. Then a table overfilled: exactly the excess is counted, and the cap is still the cap.
    {
        world_scene_new("buckets");
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(0.f, 0.f, 10.f, 10.f);
        const u32 TM = u32(T_MESH);
        char nm[32];
        auto kinds = [&](int count, i32* last) {
            for (int i = 0; i < count; ++i) {
                const i32 e = bliss_object_new(-1);
                world_set_pos_milli(e, (i % 40) * 100, 0, (i / 40) * 100);
                bliss_attach(int(TM), e);
                std::snprintf(nm, sizeof(nm), "kind_%d", i);
                g_comps.set_field(TM, e, 0, i32(g_table.add_str(nm)));
                *last = e;
            }
        };
        i32 hands = -1;
        kinds(599, &hands);
        hands = bliss_object_new(-1);
        world_set_pos_milli(hands, 7000, 1500, -3000);
        bliss_attach(int(TM), hands);
        g_comps.set_field(TM, hands, 0, i32(g_table.add_str("SK_Hands_Test")));
        const i32 letter = bliss_object_new(-1);                 // attached after the hands: its mesh is kind 0's
        bliss_attach(int(TM), letter);
        g_comps.set_field(TM, letter, 0, i32(g_table.add_str("kind_0")));
        game::world_attach(letter, hands, "");
        world_scene_finish();
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);
        bliss_render_instances();
        const float* li = nullptr;
        { const i32 s = attach_slot_of(letter); if (s >= 0) li = g_instances + usize(s) * INSTANCE_FLOATS; }
        if (g_draw_list[0] != 600 || bliss_render_bucket_drops() != 0 || attach_slot_of(hands) < 0 ||
            bliss_render_attach_count() != 1 || !li || std::fabs(li[0] - 7.f) > 1e-3f || std::fabs(li[1] - 1.5f) > 1e-3f) {
            std::fprintf(stderr, "buckets: 600 kinds gave %d buckets, %d turned away, hands slot %d, %d attached, letter at %.3f %.3f\n",
                         g_draw_list[0], bliss_render_bucket_drops(), attach_slot_of(hands), bliss_render_attach_count(),
                         li ? double(li[0]) : -99.0, li ? double(li[1]) : -99.0); return 1;
        }
        world_scene_new("buckets_full");
        i32 last = -1;
        kinds(int(DRAW_BUCKETS_MAX) + 7, &last);
        world_scene_finish();
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);
        bliss_render_instances();
        if (g_draw_list[0] != int(DRAW_BUCKETS_MAX) || bliss_render_bucket_drops() != 7 || attach_slot_of(last) >= 0) {
            std::fprintf(stderr, "buckets: %u + 7 kinds gave %d buckets, %d turned away\n", DRAW_BUCKETS_MAX,
                         g_draw_list[0], bliss_render_bucket_drops()); return 1;
        }
        world_scene_new("buckets_done");
        world_scene_finish();
        bliss_render_instances();
        std::printf("buckets OK: 600 kinds of mesh all drawn, the last-attached hands and the letter on them too; past %u, the excess counted\n",
                    DRAW_BUCKETS_MAX);
    }

    // ---- 2026-11-25: THE LIGHT LIST (the advanced lighting model) ------------------
    // What only a real scene can show: culling to the camera the renderer uses, the shadow
    // budget and the stability of its slots, the dirty test that lets a still room skip its
    // cube shadows, flicker on the wall clock, and draw buckets split by material.
    {
        world_scene_new("light_probe");
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(0.f, 0.f, 10.f, 10.f);
        bliss_set_lighting_model(1);
        if (bliss_lighting_model() != 1 || world_lighting_model() != 1) {
            std::fprintf(stderr, "lights: model flag did not stick\n"); return 1;
        }
        const u32 PT = u32(game::TYPES.point_light), ST = u32(game::TYPES.spot_light);
        const u32 LT = u32(game::TYPES.light);
        const i32 sun = bliss_object_new(-1);
        bliss_attach(int(LT), sun);
        i32 pts[6];
        for (int i = 0; i < 6; ++i) {                    // six that want shadows, nearest = x 1..4
            pts[i] = bliss_object_new(-1);
            world_set_pos_milli(pts[i], (i + 1) * 1000, 0, 0);
            bliss_attach(int(PT), pts[i]);
            g_comps.set_field(PT, pts[i], 5, 1000);       // range 1 m
            g_comps.set_field(PT, pts[i], 8, 1000);       // shadows
        }
        g_comps.set_field(PT, pts[5], 6, 800);            // the farthest one flickers
        const i32 spot = bliss_object_new(-1);
        world_set_pos_milli(spot, -3000, 0, 0);
        bliss_attach(int(ST), spot);
        bliss_object_set_rot_milli(spot, 0, 383, 0, 924);                 // turned 45° about Y: its direction must follow
        bliss_object_set_rot_milli(sun, -259, 0, 0, 966);                 // tipped 30° down
        const i32 far_away = bliss_object_new(-1);        // out of view: culled
        world_set_pos_milli(far_away, 500000, 0, 0);
        bliss_attach(int(PT), far_away);
        const i32 off = bliss_object_new(-1);
        bliss_attach(int(PT), off);
        g_comps.set_field(PT, off, 0, 0);
        // meshes: two share a material, a third has another, a fourth names none
        const i32 crate = i32(g_table.add_str("crate"));
        const i32 oak = i32(g_table.add_str("oak")), iron = i32(g_table.add_str("iron"));
        i32 meshes[4];
        const i32 mats[4] = { oak, oak, iron, 0 };
        for (int i = 0; i < 4; ++i) {
            meshes[i] = bliss_object_new(-1);
            world_set_pos_milli(meshes[i], -1000, 0, 500 * i - 750);
            bliss_attach(int(u32(T_MESH)), meshes[i]);
            g_comps.set_field(u32(T_MESH), meshes[i], 0, crate);
            g_comps.set_field(u32(T_MESH), meshes[i], 6, mats[i]);
        }
        world_scene_finish();
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);
        bliss_set_shadow_budget(4);

        bliss_render_instances();
        if (g_draw_list[0] != 3) {
            std::fprintf(stderr, "lights: %d draw buckets, want 3 (oak, iron, own)\n", g_draw_list[0]); return 1;
        }
        int seen_oak = 0;
        for (int c = 0; c < 3; ++c)
            if (bliss_render_draw_materials()[c] == oak) seen_oak = g_draw_list[3 + c * 3];
        if (seen_oak != 2) { std::fprintf(stderr, "lights: the oak bucket holds %d, want 2\n", seen_oak); return 1; }
        // the variant rides the instance record's spare float with the shadow bit: 1 + 2 * 5
        g_comps.set_field(u32(T_MESH), meshes[2], 8, 5000);                // variant 5 (milli)
        bliss_render_instances();
        for (int c = 0; c < g_draw_list[0]; ++c)
            if (bliss_render_draw_materials()[c] == iron) {
                const float packed = g_instances[usize(g_draw_list[2 + c * 3]) * INSTANCE_FLOATS + 11];
                if (packed != 11.f) { std::fprintf(stderr, "lights: variant 5 packed as %.1f, want 11\n", double(packed)); return 1; }
            }
        // the variant bits stop at 1023 (an atlas's thousand covers; above 2048, the joint palette)
        for (const i32 vm : { 1023000, 4000000 }) {
            g_comps.set_field(u32(T_MESH), meshes[2], 8, vm);
            bliss_render_instances();
            for (int c = 0; c < g_draw_list[0]; ++c)
                if (bliss_render_draw_materials()[c] == iron) {
                    const float packed = g_instances[usize(g_draw_list[2 + c * 3]) * INSTANCE_FLOATS + 11];
                    if (packed != 2047.f) {
                        std::fprintf(stderr, "lights: variant %d packed as %.1f, want 2047\n", vm / 1000, double(packed)); return 1;
                    }
                }
        }
        g_comps.set_field(u32(T_MESH), meshes[2], 8, 5000);
        // MATERIAL REGIONS (docs/lighting.md ▸ Material regions): variant2 / variant3 (fields 12, 13) ride
        // float 15, each + 1 (0 none), base 4096; exact up to 4094 each
        {
            struct Case { i32 v2, v3; float want; };
            const Case cases[] = { { -1000, -1000, 0.f }, { 3000, -1000, 4.f }, { 0, 6000, 1.f + 4096.f * 7.f },
                                   { 4094000, 4094000, 4095.f + 4096.f * 4095.f } };
            for (const Case& k : cases) {
                g_comps.set_field(u32(T_MESH), meshes[2], 12, k.v2);
                g_comps.set_field(u32(T_MESH), meshes[2], 13, k.v3);
                bliss_render_instances();
                for (int c = 0; c < g_draw_list[0]; ++c)
                    if (bliss_render_draw_materials()[c] == iron) {
                        const float packed = g_instances[usize(g_draw_list[2 + c * 3]) * INSTANCE_FLOATS + 15];
                        if (packed != k.want) {
                            std::fprintf(stderr, "lights: regions %d / %d packed as %.1f, want %.1f\n",
                                         k.v2 / 1000, k.v3 / 1000, double(packed), double(k.want)); return 1;
                        }
                    }
            }
            g_comps.set_field(u32(T_MESH), meshes[2], 12, -1000);
            g_comps.set_field(u32(T_MESH), meshes[2], 13, -1000);
        }

        const float* L = bliss_render_lights(1000.0);
        const int n = bliss_render_light_count(), S = bliss_render_light_stride();
        if (n != 8 || L[0] != 0.f) {                       // sun + 6 points + spot
            std::fprintf(stderr, "lights: %d in the list (sun first?) want 8\n", n); return 1;
        }
        int slots = 0, flick_rec = -1;
        for (int i = 0; i < n; ++i) {
            const float* o = L + i * S;
            const i32 e = i32(o[15]);
            if (e == far_away || e == off) { std::fprintf(stderr, "lights: a culled/off light is listed\n"); return 1; }
            if (o[0] != 0.f && o[13] >= 0.f) {
                ++slots;
                if (o[1] > 4.5f) { std::fprintf(stderr, "lights: a far light (x %.1f) took a shadow slot\n", o[1]); return 1; }
                if (o[16] != 1.f) { std::fprintf(stderr, "lights: a new slot was not dirty\n"); return 1; }
            }
            if (e == pts[5]) flick_rec = i;
        }
        if (slots != 4) { std::fprintf(stderr, "lights: %d shadow slots, budget 4\n", slots); return 1; }
        // every directional record points where its object's rotation says, q · (0,0,-1)
        // (2026-11-26: both callers had passed pose + 3, reading past the pose)
        for (int i = 0; i < n; ++i) {
            const float* o = L + i * S;
            if (o[0] == 1.f) continue;                            // a point light has no direction
            float p[7]; pose_floats(g_entities.world(i32(o[15])), p);
            const float x = p[3], y = p[4], z = p[5], w = p[6];
            const float f[3] = { -2.f * (x * z + w * y), -2.f * (y * z - w * x), -(1.f - 2.f * (x * x + y * y)) };
            for (int k = 0; k < 3; ++k)
                if (std::fabs(f[k] - o[8 + k]) > 1e-4f) {
                    std::fprintf(stderr, "lights: kind %d points (%.3f %.3f %.3f), its rotation says (%.3f %.3f %.3f)\n",
                                 int(o[0]), double(o[8]), double(o[9]), double(o[10]), double(f[0]), double(f[1]), double(f[2]));
                    return 1;
                }
        }
        const float c0 = L[flick_rec * S + 19];
        // BEAMS (2026-11-26, docs/lighting.md ▸ Beams): a spot's record carries SpotLight.beam / 1000
        // in float 20; a point light (which has no such field) carries 0; the stride says 21
        {
            auto beam_of = [&](const float* LL, i32 ent) -> float {
                for (int i = 0; i < bliss_render_light_count(); ++i) if (i32(LL[i * S + 15]) == ent) return LL[i * S + 20];
                return -1.f;
            };
            if (S < 21 || beam_of(L, spot) != 0.f) { std::fprintf(stderr, "lights: stride %d, a spot's default beam %.2f\n", S, double(beam_of(L, spot))); return 1; }
            g_comps.set_field(ST, spot, 12, 1500);
            const float* LB = bliss_render_lights(1000.0);
            if (beam_of(LB, spot) != 1.5f || beam_of(LB, pts[0]) != 0.f) {
                std::fprintf(stderr, "lights: the spot's beam reads %.3f (want 1.5), a point's %.3f\n",
                             double(beam_of(LB, spot)), double(beam_of(LB, pts[0]))); return 1;
            }
            g_comps.set_field(ST, spot, 12, 0);
        }
        L = bliss_render_lights(1237.0);
        const float c1 = L[flick_rec * S + 19];
        if (c0 == c1) { std::fprintf(stderr, "lights: a flickering light did not flicker\n"); return 1; }
        for (int i = 0; i < n; ++i)
            if (L[i * S] != 0.f && L[i * S + 13] >= 0.f && L[i * S + 16] != 0.f) {
                std::fprintf(stderr, "lights: nothing moved but a shadow slot is dirty\n"); return 1;
            }
        // move a crate within reach of the light at x = 1: that slot redraws, the one at x = 4 does not
        world_set_pos_milli(meshes[0], -800, 0, -750);
        for (int i = 0; i < 7; ++i) bliss_frame(16.6667);   // mesh instances refresh on a sim tick
        bliss_render_instances();
        L = bliss_render_lights(1300.0);
        int dirty_near = -1, dirty_far = -1;
        for (int i = 0; i < n; ++i) {
            const float* o = L + i * S;
            if (i32(o[15]) == pts[0]) dirty_near = int(o[16]);
            if (i32(o[15]) == pts[3]) dirty_far = int(o[16]);
        }
        if (dirty_near != 1 || dirty_far != 0) {
            std::fprintf(stderr, "lights: dirty near %d far %d, want 1 and 0\n", dirty_near, dirty_far); return 1;
        }
        // BIG ROOMS (2026-11-26): at most `shadow_updates` cube maps redraw a frame. Everything
        // invalidated with a cap of 1: one a frame, nearest first, every slot still shown (a
        // stale map keeps its shadow while it waits)
        auto slots_now = [&](double t, int* shown, int* dirty) {
            L = bliss_render_lights(t); *shown = 0; *dirty = 0;
            for (int i = 0; i < n; ++i) {
                const float* o = L + i * S;
                if (o[0] != 0.f && o[13] >= 0.f) { ++*shown; if (o[16] == 1.f) ++*dirty; }
            }
        };
        bliss_set_shadow_updates(1);
        bliss_render_lights_invalidate();
        int redrawn = 0, frames = 0;
        for (; frames < 8 && redrawn < 4; ++frames) {
            int shown, d; slots_now(1400.0 + frames, &shown, &d);
            if (d != 1 || shown != 4) {
                std::fprintf(stderr, "lights: update cap 1, but %d redrew and %d slots show\n", d, shown); return 1;
            }
            redrawn += d;
        }
        if (frames != 4) { std::fprintf(stderr, "lights: 4 stale maps took %d frames at 1 a frame\n", frames); return 1; }
        // two more slots (budget 6): the new ones were never drawn, so the one waiting its turn
        // shows NO slot — never another light's old map
        bliss_set_shadow_budget(6);
        int shown, d;
        slots_now(1500.0, &shown, &d);
        if (shown != 5 || d != 1) { std::fprintf(stderr, "lights: budget 6, cap 1: %d shown %d dirty, want 5 1\n", shown, d); return 1; }
        slots_now(1501.0, &shown, &d);
        if (shown != 6 || d != 1) { std::fprintf(stderr, "lights: next frame %d shown %d dirty, want 6 1\n", shown, d); return 1; }
        slots_now(1502.0, &shown, &d);
        if (shown != 6 || d != 0) { std::fprintf(stderr, "lights: settled %d shown %d dirty, want 6 0\n", shown, d); return 1; }
        bliss_set_shadow_budget(4); bliss_set_shadow_updates(4);
        // MESH BOUNDS (2026-11-26): once the shell describes the crate mesh (its sphere 5 m along
        // +X of its origin, 0.5 m across), the dirty test uses that sphere, not a ~4.5 m guess
        // around the origin: a crate moved at x -0.8 now redraws the light at x 4 and not the one at 1
        bliss_render_mesh_bounds(crate, 5.f, 0.f, 0.f, 0.5f);
        for (int i = 0; i < 7; ++i) bliss_frame(16.6667);   // the lights' presented poses settle too
        bliss_render_instances();
        slots_now(1600.0, &shown, &d);                      // the described spheres settle in
        slots_now(1601.0, &shown, &d);
        if (d != 0) { std::fprintf(stderr, "lights: bounds described, still %d dirty a frame later\n", d); return 1; }
        world_set_pos_milli(meshes[0], -800, 0, -650);
        for (int i = 0; i < 7; ++i) bliss_frame(16.6667);
        bliss_render_instances();
        L = bliss_render_lights(1700.0);
        dirty_near = dirty_far = -1;
        for (int i = 0; i < n; ++i) {
            const float* o = L + i * S;
            if (i32(o[15]) == pts[0]) dirty_near = int(o[16]);
            if (i32(o[15]) == pts[3]) dirty_far = int(o[16]);
        }
        if (dirty_near != 0 || dirty_far != 1) {
            std::fprintf(stderr, "lights: with the mesh's own sphere, dirty x1 %d x4 %d, want 0 and 1 (scale %.2f)\n",
                         dirty_near, dirty_far, double(g_instances[7])); return 1;
        }
        // SMALL CASTERS (2026-11-28, docs/lighting.md ▸ Small props at scale): with the crate under
        // small_caster (its sphere 0.5 m < 1 m) and a reach of 0, moving it redraws no lamp's cube; with
        // the rule off, the same move redraws the cube at x 4 (the check above)
        {
            auto far_dirty_after = [&](i32 z, double t) {
                world_set_pos_milli(meshes[0], -800, 0, z);
                for (int i = 0; i < 7; ++i) bliss_frame(16.6667);
                bliss_render_instances();
                L = bliss_render_lights(t);
                int fd = -1;
                for (int i = 0; i < n; ++i) { const float* o = L + i * S; if (i32(o[15]) == pts[3]) fd = int(o[16]); }
                return fd;
            };
            bliss_set_small_caster(1000, 0);
            bliss_render_lights(1710.0); bliss_render_lights(1711.0);      // every map redrawn once, then settled
            const int small_moved = far_dirty_after(-750, 1720.0);
            bliss_set_small_caster(0, 1500);
            bliss_render_lights(1730.0); bliss_render_lights(1731.0);
            const int full_moved = far_dirty_after(-650, 1740.0);
            if (small_moved != 0 || full_moved != 1) {
                std::fprintf(stderr, "small casters: a small crate moved -> far cube dirty %d (want 0); the rule off -> %d (want 1)\n",
                             small_moved, full_moved); return 1;
            }
            if (bliss_shadow_casters() < 3) { std::fprintf(stderr, "small casters: %d casters hashed\n", bliss_shadow_casters()); return 1; }
            // settle: the crate's presented pose catches up (two still ticks), and its maps redraw
            for (int i = 0; i < 14; ++i) bliss_frame(16.6667);
            bliss_render_instances();
            bliss_render_lights(1750.0); bliss_render_lights(1751.0);
        }
        // PER-AXIS SCALE (2026-11-27): MeshRenderer.scale_x/y/z ride the record (floats 12-14, 1 =
        // none) on top of vis_scale, and the shadow cache sees them: stretching the crate along x
        // (its sphere's centre 5 m out along x goes to 10 m, its radius doubles) redraws the cube
        // the old sphere was in, and nothing else moved
        {
            if (bliss_render_instance_floats() != 16) { std::fprintf(stderr, "axis scale: the record is %d floats, want 16\n", bliss_render_instance_floats()); return 1; }
            const u32 F = INSTANCE_FLOATS;
            auto axes_of = [&](i32 ent, float* out) {
                // the slot an entity was written to: its pose is unique among the crates
                const int cnt = bliss_rendered_instances();
                const Transform& w = g_entities.world(ent);
                for (int k = 0; k < cnt; ++k) {
                    const float* in = g_instances + usize(k) * F;
                    if (std::fabs(in[0] - w.pos.x.to_float_presentation_only()) < 1e-3f &&
                        std::fabs(in[2] - w.pos.z.to_float_presentation_only()) < 1e-3f) {
                        out[0] = in[12]; out[1] = in[13]; out[2] = in[14]; return true;
                    }
                }
                return false;
            };
            float a[3] = { 0, 0, 0 };
            if (!axes_of(meshes[0], a) || a[0] != 1.f || a[1] != 1.f || a[2] != 1.f) {
                std::fprintf(stderr, "axis scale: an unscaled crate's record reads %.3f %.3f %.3f, want 1 1 1\n", double(a[0]), double(a[1]), double(a[2]));
                return 1;
            }
            g_comps.set_field(u32(T_MESH), meshes[0], 9, 2000);    // scale_x
            g_comps.set_field(u32(T_MESH), meshes[0], 11, 200);    // scale_z
            for (int i = 0; i < 7; ++i) bliss_frame(16.6667);
            bliss_render_instances();
            if (!axes_of(meshes[0], a) || std::fabs(a[0] - 2.f) > 1e-6f || a[1] != 1.f || std::fabs(a[2] - 0.2f) > 1e-6f) {
                std::fprintf(stderr, "axis scale: the stretched crate's record reads %.3f %.3f %.3f, want 2 1 0.2\n", double(a[0]), double(a[1]), double(a[2]));
                return 1;
            }
            int others_one = 1;
            for (int k = 0; k < bliss_rendered_instances(); ++k) {
                const float* in = g_instances + usize(k) * F;
                if (in[15] != 0.f) others_one = 0;
                if (in[12] == 2.f) continue;
                if (in[12] != 1.f || in[13] != 1.f || in[14] != 1.f) others_one = 0;
            }
            if (!others_one) { std::fprintf(stderr, "axis scale: another instance's axes are not 1 1 1 (or the pad is not 0)\n"); return 1; }
            L = bliss_render_lights(1800.0);
            int far_dirty = -1;
            for (int i = 0; i < n; ++i) { const float* o = L + i * S; if (i32(o[15]) == pts[3]) far_dirty = int(o[16]); }
            if (far_dirty != 1) { std::fprintf(stderr, "axis scale: stretching a caster did not redraw the cube it was in (%d)\n", far_dirty); return 1; }
            g_comps.set_field(u32(T_MESH), meshes[0], 9, 1000);
            g_comps.set_field(u32(T_MESH), meshes[0], 11, 1000);
            for (int i = 0; i < 7; ++i) bliss_frame(16.6667);
            bliss_render_instances();
            bliss_render_lights(1801.0);
        }
        bliss_render_mesh_bounds(crate, 0.f, 0.f, 0.f, -1.f);   // back to undescribed
        const float* env = bliss_render_env();
        if (env[12] != 0.f || env[11] != 1.f) { std::fprintf(stderr, "lights: env defaults wrong\n"); return 1; }
        bliss_set_lighting_model(0);
        std::printf("lights OK: culled to the view, sun first, a spot's beam in its record, budget 4 of 6 nearest with stable "
                    "slots, a still region redraws no cube, one moved crate redraws one, flicker, "
                    "material buckets, the regions' variants packed, a small caster out of reach redraws nothing, "
                    "at most shadow_updates redraws a frame (new maps first), "
                    "reach from the mesh's own bounds\n");
    }

    // ---- 2026-11-28: SHADOW REDRAWS BUDGETED BY WORK; A LOADED MESH REDRAWS ONLY ITS MAPS ----
    // (docs/lighting.md ▸ No one-time hitches.) Four shadowed lamps: two over 1500 crates each,
    // two over 10. With the work budget (12000 caster faces) the four first draws spread over
    // frames, no frame over the budget unless it is the one redraw; with no limit they all go at
    // once. Then a mesh near ONE lamp is described (it "finished loading"): that lamp's map
    // redraws and no other.
    {
        using namespace game;
        world_scene_new("shadow_work_probe");
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(15.f, 0.f, 50.f, 50.f);
        bliss_set_lighting_model(1);
        const u32 PT = u32(TYPES.point_light);
        const i32 crate = i32(g_table.add_str("crate")), shade = i32(g_table.add_str("lamp_shade"));
        i32 lamps[4];
        for (int i = 0; i < 4; ++i) {
            lamps[i] = bliss_object_new(-1);
            world_set_pos_milli(lamps[i], i * 10000, 1000, 0);
            bliss_attach(int(PT), lamps[i]);
            g_comps.set_field(PT, lamps[i], 5, 3000);       // range 3 m
            g_comps.set_field(PT, lamps[i], 8, 1000);       // shadows
            const int n = i < 2 ? 1500 : 10;
            for (int k = 0; k < n; ++k) {
                const i32 c = bliss_object_new(-1);
                world_set_pos_milli(c, i * 10000 + (k % 40) * 50 - 1000, 0, (k / 40) * 50 - 1000);
                bliss_attach(int(u32(T_MESH)), c);
                g_comps.set_field(u32(T_MESH), c, 0, crate);
            }
        }
        const i32 sh = bliss_object_new(-1);                // the lamp shade, by lamp 3 only
        world_set_pos_milli(sh, 30000, 500, 0);
        bliss_attach(int(u32(T_MESH)), sh);
        g_comps.set_field(u32(T_MESH), sh, 0, shade);
        world_scene_finish();
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);
        bliss_set_shadow_budget(4); bliss_set_shadow_updates(4);
        auto build = [&](double t, int* dirty) {
            bliss_render_instances();
            const float* L = bliss_render_lights(t);
            const int n = bliss_render_light_count(), S = bliss_render_light_stride();
            int d = 0;
            for (int i = 0; i < n; ++i) { const float* o = L + i * S; if (o[0] != 0.f && o[16] == 1.f) { ++d; if (dirty) dirty[i] = 1; } }
            return d;
        };
        auto lamp_dirty = [&](double t, int which[4]) {
            bliss_render_instances();
            const float* L = bliss_render_lights(t);
            const int n = bliss_render_light_count(), S = bliss_render_light_stride();
            for (int k = 0; k < 4; ++k) which[k] = -1;
            for (int i = 0; i < n; ++i) { const float* o = L + i * S;
                for (int k = 0; k < 4; ++k) if (i32(o[15]) == lamps[k]) which[k] = int(o[16]); }
        };
        // with the budget
        bliss_set_shadow_work(12000);
        int frames = 0, drawn = 0, worst = 0;
        for (; frames < 10 && drawn < 4; ++frames) {
            const int d = build(2000.0 + frames, nullptr);
            drawn += d;
            if (d > 1 && bliss_shadow_work_last() > 12000) {
                std::fprintf(stderr, "shadow work: %d redraws covered %d caster faces, budget 12000\n", d, bliss_shadow_work_last()); return 1;
            }
            if (bliss_shadow_work_last() > worst) worst = bliss_shadow_work_last();
        }
        if (drawn != 4 || frames < 2) {
            std::fprintf(stderr, "shadow work: with the budget %d maps drew in %d frames, want 4 over 2 or more\n", drawn, frames); return 1;
        }
        const int budget_frames = frames;
        // no limit: all four first draws in one frame
        bliss_render_lights_invalidate();
        bliss_set_shadow_work(0);
        const int all = build(2100.0, nullptr);
        if (all != 4) { std::fprintf(stderr, "shadow work: with no limit %d maps redrew at once, want 4\n", all); return 1; }
        bliss_set_shadow_work(12000);
        build(2101.0, nullptr);
        if (build(2102.0, nullptr) != 0) { std::fprintf(stderr, "shadow work: a still scene still redraws\n"); return 1; }
        // the shade's mesh lands: only lamp 3's map redraws
        bliss_render_mesh_bounds(shade, 0.f, 0.f, 0.f, 0.3f);
        int w[4];
        lamp_dirty(2200.0, w);
        if (w[0] != 0 || w[1] != 0 || w[2] != 0 || w[3] != 1) {
            std::fprintf(stderr, "shadow work: the shade's mesh landing redrew lamps %d %d %d %d, want 0 0 0 1\n", w[0], w[1], w[2], w[3]); return 1;
        }
        lamp_dirty(2201.0, w);
        if (w[3] != 0) { std::fprintf(stderr, "shadow work: lamp 3 still dirty a frame later\n"); return 1; }
        bliss_render_mesh_bounds(shade, 0.f, 0.f, 0.f, -1.f);
        bliss_set_lighting_model(0);
        world_scene_new("shadow_work_done");
        world_scene_finish();
        std::printf("shadow work OK: four first draws (two over 1500 casters) spread over %d frames under a 12000 caster-face "
                    "budget (worst %d), all at once with no limit; a mesh landing redraws only the map that reaches it\n",
                    budget_frames, worst);
    }

    // ---- 2026-11-25: ATMOSPHERE, PARTICLES, DECALS (render_atmo.inc) -------------------
    // The keyframe blend across hours and seasons, the sun it drives in both models, the time
    // a game hands over, emission on the presentation clock with bursts, the decal list.
    {
        world_scene_new("atmo_probe");
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(0.f, 0.f, 10.f, 10.f);
        const u32 AT = u32(game::TYPES.atmosphere), AK = u32(game::TYPES.atmosphere_key);
        const u32 PE = u32(game::TYPES.particle_emitter), DC = u32(game::TYPES.decal);
        const i32 sun = bliss_object_new(-1);
        bliss_attach(int(u32(game::TYPES.light)), sun);
        const i32 atmo = bliss_object_new(-1);
        bliss_attach(int(AT), atmo);
        auto key = [&](int time, int season, int intensity, int elev, int sky_r) {
            const i32 k = bliss_object_new(atmo);
            bliss_attach(int(AK), k);
            g_comps.set_field(AK, k, 0, time); g_comps.set_field(AK, k, 1, season);
            g_comps.set_field(AK, k, 5, intensity); g_comps.set_field(AK, k, 6, elev);
            g_comps.set_field(AK, k, 8, sky_r);
        };
        key(6000, -1000, 0, 0, 20);          // every season: dawn, dark, on the horizon
        key(18000, -1000, 2000, 90000, 20);  // every season: dusk, bright, overhead
        key(12000, 0, 500, 30000, 1000);     // WINTER has its own noon: a red sky
        const i32 em = bliss_object_new(-1);
        bliss_attach(int(PE), em);
        g_comps.set_field(PE, em, 1, 25000);                  // 25 a second
        const i32 dc = bliss_object_new(-1);
        bliss_attach(int(DC), dc);
        g_comps.set_field(DC, dc, 1, i32(g_table.add_str("soot")));
        world_scene_finish();
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);
        auto near = [](float a, float b) { return std::fabs(a - b) < 0.02f; };

        world_atmosphere_set(12000, 1000);                  // spring noon: the every-season keys
        bliss_render_instances();
        const float* L = bliss_render_lights(0.0);
        if (!near(L[19], 1.f) || !near(L[9], -std::sin(45.f * 3.14159265f / 180.f))) {
            std::fprintf(stderr, "atmo: spring noon sun strength %.3f dir.y %.3f, want 1 and -0.707\n", double(L[19]), double(L[9]));
            return 1;
        }
        world_atmosphere_set(12000, 0);                     // winter noon: winter's own key
        const float* E = bliss_render_env();
        if (!near(E[13], 1.f) || E[20] != 1.f) { std::fprintf(stderr, "atmo: winter sky_r %.3f, want 1\n", double(E[13])); return 1; }
        world_atmosphere_set(12000, 500);                   // half way into spring: half winter's red
        bliss_frame(16.6667);
        E = bliss_render_env();
        if (!near(E[13], 0.51f)) { std::fprintf(stderr, "atmo: mid-season sky_r %.3f, want 0.51\n", double(E[13])); return 1; }
        world_atmosphere_set(18000, 0);                     // winter names only noon: dusk is borrowed
        bliss_render_instances();
        L = bliss_render_lights(0.0);
        if (!near(L[19], 2.f)) { std::fprintf(stderr, "atmo: winter dusk strength %.3f, want the every-season 2\n", double(L[19])); return 1; }
        world_atmosphere_set(18000, 2000);
        bliss_frame(16.6667);
        const float* S = bliss_atmosphere_simple();
        if (S[0] != 1.f || !near(S[9], 2.f * 1.f) || !near(S[5], 1.f)) {
            std::fprintf(stderr, "atmo: simple export active %.0f sun %.2f up %.2f\n", double(S[0]), double(S[9]), double(S[5]));
            return 1;
        }
        // emission on the presentation clock: 25/s over 100 ms owes 2.5 → 2 now, 3 next time
        float spawn1 = bliss_render_emitters(100.0)[7], spawn2 = bliss_render_emitters(100.0)[7];
        world_particles_burst(em, 7);
        float spawn3 = bliss_render_emitters(0.0)[7];
        if (spawn1 != 2.f || spawn2 != 3.f || spawn3 != 7.f || bliss_render_emitter_count() != 1) {
            std::fprintf(stderr, "atmo: emitter spawned %.0f %.0f %.0f, want 2 3 7\n", double(spawn1), double(spawn2), double(spawn3));
            return 1;
        }
        const float* D = bliss_render_decals();
        if (bliss_render_decal_count() != 1 || D[13] != float(g_table.add_str("soot"))) {
            std::fprintf(stderr, "atmo: %d decals\n", bliss_render_decal_count()); return 1;
        }
        std::printf("atmosphere OK: keys blend across hours and seasons, the sun follows (both "
                    "models), emission owes and pays, bursts, decals listed\n");
    }

    // ---- 2026-11-26: SKELETAL ANIMATION (render_anim.inc, docs/animation.md) -----------------
    // The Animator's clock on the display frames: a clip plays from 0, speed scales it, a new
    // clip crossfades from the old one (which runs on under it), restart starts it again, a
    // dormant room's animator stands still, every drawn animated instance is listed with its
    // palette in its record's spare float — and none of it reaches the tick hash.
    {
        const u32 AN = u32(T_ANIMATOR);
        if (T_ANIMATOR < 0) { std::fprintf(stderr, "anim: no Animator type\n"); return 1; }
        i32 cat = -1, region = -1;
        auto build = [&](bool animate) {
            world_scene_new("anim_probe");
            player_set_viewport(800.f, 600.f, 1.f);
            player_camera_top_down(0.f, 0.f, 10.f, 10.f);
            region = bliss_object_new(-1);
            bliss_attach(int(u32(T_REGION)), region);
            cat = bliss_object_new(region);
            bliss_attach(int(u32(T_MESH)), cat);
            g_comps.set_field(u32(T_MESH), cat, 0, i32(g_table.add_str("SK_Probe")));
            const i32 occ = bliss_object_new(region);
            world_region_set_occupant(occ, true);              // somebody is in: the room is awake
            world_scene_finish();
            g_engine.reset_sim();
            if (animate) game::world_anim_play(cat, "walk");
        };
        auto frames = [&](int k) { for (int i = 0; i < k; ++i) bliss_frame(16.6667); };
        auto rec = [&]() -> const float* {
            bliss_render_instances();
            return bliss_render_anim_count() == 1 ? bliss_render_anims() : nullptr;
        };
        auto near = [](float a, float b, float tol) { return std::fabs(a - b) <= tol; };
        // the tick hash: the same scene, the same frames, with and without a playing animator
        build(false); frames(45);
        const u64 h_still = g_state_hash; const u32 t_still = u32(g_engine.current_tick());
        build(true); frames(45);
        if (g_state_hash != h_still || u32(g_engine.current_tick()) != t_still) {
            std::fprintf(stderr, "anim: a playing animator moved the tick hash (%llx vs %llx at ticks %u/%u)\n",
                         (unsigned long long)g_state_hash, (unsigned long long)h_still,
                         u32(g_engine.current_tick()), t_still); return 1;
        }
        // the clips are named in the presentation side table now (world_anim_play never takes a
        // sim string index): look them up where the record's indices point, by name
        const i32 walk = i32(g_table.add_str_side("walk")), sit = i32(g_table.add_str_side("sit"));
        if (!DataTable::is_side(u32(walk)) || std::strcmp(g_table.get_str(u32(walk)), "walk")) {
            std::fprintf(stderr, "anim: the clip name \"walk\" took a sim string index (%d)\n", walk); return 1;
        }
        const float* o = rec();
        if (!o || i32(o[1]) != walk || !near(o[2], 0.75f, 0.02f) || o[5] != 1.f || o[3] != -1.f) {
            std::fprintf(stderr, "anim: after 0.75 s of walk the list says %d clip %.0f t %.3f w %.2f\n",
                         bliss_render_anim_count(), o ? double(o[1]) : -1.0, o ? double(o[2]) : -1.0, o ? double(o[5]) : -1.0);
            return 1;
        }
        const u32 slot = u32(o[0]);
        const float packed = g_instances[slot * INSTANCE_FLOATS + 11];
        if (packed < 2048.f || int(packed) / 2048 != 1 || (int(packed) & 1) != 1) {
            std::fprintf(stderr, "anim: the instance's record packs %.0f, want palette 1 over the shadow bit\n", double(packed));
            return 1;
        }
        game::world_anim_set_speed(cat, 2000);                    // twice as fast
        frames(15);
        o = rec();
        if (!o || !near(o[2], 1.25f, 0.02f)) { std::fprintf(stderr, "anim: speed 2 gave t %.3f, want 1.25\n", o ? double(o[2]) : -1.0); return 1; }
        game::world_anim_set_speed(cat, 1000);
        game::world_anim_play(cat, "sit", false, 200);            // crossfade over 0.2 s, hold at the end
        frames(6);
        o = rec();
        if (!o || i32(o[1]) != sit || i32(o[3]) != walk || !near(o[5], 0.5f, 0.06f) || !near(o[2], 0.1f, 0.01f)
            || !near(o[4], 1.35f, 0.02f) || (int(o[6]) & 1) != 0 || (int(o[6]) & 2) != 2) {
            std::fprintf(stderr, "anim: 0.1 s into a 0.2 s crossfade: clip %.0f t %.3f from %.0f t %.3f weight %.2f loop %.0f\n",
                         o ? double(o[1]) : -1.0, o ? double(o[2]) : -1.0, o ? double(o[3]) : -1.0, o ? double(o[4]) : -1.0,
                         o ? double(o[5]) : -1.0, o ? double(o[6]) : -1.0); return 1;
        }
        frames(12);
        o = rec();
        if (!o || o[3] != -1.f || o[5] != 1.f || !near(o[2], 0.3f, 0.02f)) {
            std::fprintf(stderr, "anim: after the crossfade: from %.0f weight %.2f t %.3f\n",
                         o ? double(o[3]) : -1.0, o ? double(o[5]) : -1.0, o ? double(o[2]) : -1.0); return 1;
        }
        game::world_anim_restart(cat);
        frames(1);
        o = rec();
        if (!o || !near(o[2], 0.0167f, 0.005f) || i32(o[3]) != sit) {
            std::fprintf(stderr, "anim: a restart left t %.3f (from %.0f)\n", o ? double(o[2]) : -1.0, o ? double(o[3]) : -1.0); return 1;
        }
        frames(15);
        // a held-dormant room: its animator stands still (and is not drawn, so not listed)
        const float* before = rec();
        const float t0 = before ? before[2] : -1.f;
        world_region_set_control(region, REGION_DORMANT);
        frames(12);
        const auto* A = static_cast<const AnimatorState*>(g_comps.state(AN, cat));
        if (!A || std::fabs(A->rt_time - t0) > 0.02f) {       // at most the frame before the boundary
            std::fprintf(stderr, "anim: a dormant region's animator moved from %.3f to %.3f\n", double(t0), A ? double(A->rt_time) : -1.0);
            return 1;
        }
        bliss_render_instances();
        if (bliss_render_anim_count() != 0) { std::fprintf(stderr, "anim: a dormant region's cat is still listed\n"); return 1; }
        world_region_set_control(region, REGION_AWAKE);
        frames(6);
        if (!(o = rec()) || o[2] <= t0) { std::fprintf(stderr, "anim: the woken region's animator did not go on\n"); return 1; }
        // THROUGH A COMPILED SCENE (.bsb): its string table is the file's compacted one, where ""
        // need not be index 0 - the Animator and the mesh's own material still read by their text
        {
            const int nb = bliss_bsb_write();
            if (nb <= 0 || !bliss_bsb_load(nb)) { std::fprintf(stderr, "anim: the scene did not round-trip\n"); return 1; }
            frames(6);
            bliss_render_instances();
            const float* q = bliss_render_anim_count() == 1 ? bliss_render_anims() : nullptr;
            const u32 empty_at = g_table.add_str("");
            if (!q || std::strcmp(g_table.get_str(u32(q[1])), "sit") != 0 || q[3] != -1.f) {
                std::fprintf(stderr, "anim: after a .bsb round trip the list says %d, clip \"%s\" from %.0f (\"\" at %u)\n",
                             bliss_render_anim_count(), q ? g_table.get_str(u32(q[1])) : "-", q ? double(q[3]) : -9.0, empty_at);
                return 1;
            }
            if (g_draw_list[0] < 1 || str_named(g_draw_mat[0])) {
                std::fprintf(stderr, "anim: after a .bsb round trip the cat's material reads as named (\"%s\")\n",
                             g_table.get_str(u32(g_draw_mat[0]))); return 1;
            }
        }
        world_scene_new("anim_done");
        world_scene_finish();
        std::printf("anim OK: a clip plays from 0, speed scales it, a 0.2 s crossfade blends from the "
                    "old clip, restart, a dormant region's animator holds, palettes ride the instance "
                    "record, tick hash untouched\n");
    }

    // ---- 2026-11-26: ATTACHING TO A SOCKET (render_attach.inc, docs/animation.md ▸ Attaching) --
    // A body drawn at a cat's SOCKET_Mouth: placed at the cat's drawn transform (its yaw and its
    // scale) times the socket's bind pose times the offset; listed for the shell to pose, with the
    // cat's animation record once it plays; at the cat's origin for "" or an unknown socket; at
    // its own place when detached, when the cat is not drawn, or when the cat's room sleeps; the
    // body's own (hashed) transform never moves, and the tick hash is the same with it or without.
    {
        const u32 AT = u32(T_ATTACH);
        if (T_ATTACH < 0) { std::fprintf(stderr, "attach: no Attach type\n"); return 1; }
        i32 cat = -1, body = -1, region = -1, region2 = -1;
        i32 probe = -1, bodym = -1;                       // table indices: taken after each scene reset
        auto build = [&](bool attach) {
            world_scene_new("attach_probe");
            player_set_viewport(800.f, 600.f, 1.f);
            player_camera_top_down(0.f, 0.f, 10.f, 10.f);
            probe = i32(g_table.add_str("SK_Probe")); bodym = i32(g_table.add_str("slab"));
            region = bliss_object_new(-1);
            bliss_attach(int(u32(T_REGION)), region);
            region2 = bliss_object_new(-1);
            bliss_attach(int(u32(T_REGION)), region2);
            cat = bliss_object_new(region);
            bliss_attach(int(u32(T_MESH)), cat);
            g_comps.set_field(u32(T_MESH), cat, 0, probe);
            g_comps.set_field(u32(T_MESH), cat, 4, 2000);                 // drawn twice its size
            bliss_object_set_pos_milli(cat, 1000, 0, 2000);
            bliss_object_set_rot_milli(cat, 0, 707, 0, 707);               // 90 degrees about +Y
            body = bliss_object_new(region2);
            bliss_attach(int(u32(T_MESH)), body);
            g_comps.set_field(u32(T_MESH), body, 0, bodym);
            bliss_object_set_pos_milli(body, 10000, 0, 0);
            for (i32 r : { region, region2 }) { const i32 occ = bliss_object_new(r); world_region_set_occupant(occ, true); }
            world_scene_finish();
            g_engine.reset_sim();
            if (attach) {
                game::world_attach(body, cat, "SOCKET_Mouth");
                game::world_attach_offset(body, 0.f, 0.f, 0.1f, 0.f, 0.f, 90.f);
            }
        };
        auto frames = [&](int k) { for (int i = 0; i < k; ++i) bliss_frame(16.6667); };
        // the body's drawn instance: the draw command for its mesh (one instance)
        auto body_inst = [&]() -> const float* {
            bliss_render_instances();
            for (int c = 0; c < g_draw_list[0]; ++c)
                if (g_draw_list[1 + c * 3] == bodym && g_draw_list[3 + c * 3] == 1) return g_instances + usize(g_draw_list[2 + c * 3]) * INSTANCE_FLOATS;
            return nullptr;
        };
        auto at = [](const float* o, float x, float y, float z) {
            return o && std::fabs(o[0] - x) < 2e-3f && std::fabs(o[1] - y) < 2e-3f && std::fabs(o[2] - z) < 2e-3f; };
        // the mesh's sockets, as the shell describes them: k 0 the mouth (bind: 0.5 m up, 0.2 m
        // forward (-Z), turned 90 degrees about +X), k 1 a joint "head"
        bliss_render_mesh_sockets_clear("SK_Probe");
        bliss_render_mesh_socket("SK_Probe", "SOCKET_Mouth", 0, 0.f, 0.5f, -0.2f, 0.7071068f, 0.f, 0.f, 0.7071068f);
        bliss_render_mesh_socket("SK_Probe", "head", 1, 0.f, 0.4f, 0.f, 0.f, 0.f, 0.f, 1.f);
        // the tick hash: the same scene and frames, attached or not
        build(false); frames(45);
        const u64 h_free = g_state_hash; const u32 t_free = u32(g_engine.current_tick());
        build(true); frames(45);
        if (g_state_hash != h_free || u32(g_engine.current_tick()) != t_free) {
            std::fprintf(stderr, "attach: an attachment moved the tick hash (%llx vs %llx)\n",
                         (unsigned long long)g_state_hash, (unsigned long long)h_free); return 1;
        }
        // expected: socket ∘ offset in mesh space = (0, 0.5, -0.2) + Rx90·(0, 0, 0.1) = (0, 0.4, -0.2);
        // ×2, turned 90° about +Y ((x, y, z) -> (z, y, -x)): (-0.4, 0.8, 0); + the cat (1, 0, 2)
        const float* o = body_inst();
        if (!at(o, 0.6f, 0.8f, 2.f)) {
            std::fprintf(stderr, "attach: the body is drawn at %.3f %.3f %.3f, want 0.600 0.800 2.000\n",
                         o ? double(o[0]) : -99.0, o ? double(o[1]) : -99.0, o ? double(o[2]) : -99.0); return 1;
        }
        // its rotation: the cat's (Y 90) · the socket's (X 90) · the offset's (Z 90)
        {
            const float s = 0.7071068f, qy[4] = { 0, s, 0, s }, qx[4] = { s, 0, 0, s }, qz[4] = { 0, 0, s, s };
            float t[4], w[4]; aq_mul(qy, qx, t); aq_mul(t, qz, w);
            const float d = std::fabs(o[3] * w[0] + o[4] * w[1] + o[5] * w[2] + o[6] * w[3]);
            if (d < 0.9995f) { std::fprintf(stderr, "attach: the body's rotation is off (|dot| %.4f)\n", double(d)); return 1; }
        }
        const float* r = bliss_render_attach_count() == 1 ? bliss_render_attaches() : nullptr;
        if (!r || r[2] != 0.f || r[10] != -1.f || i32(r[11]) != body || std::fabs(r[5] - 0.1f) > 1e-6f) {
            std::fprintf(stderr, "attach: the list says %d: socket %.0f anim %.0f entity %.0f\n", bliss_render_attach_count(),
                         r ? double(r[2]) : -9.0, r ? double(r[10]) : -9.0, r ? double(r[11]) : -9.0); return 1;
        }
        // its own transform is the game's, untouched
        {
            const Transform bw = g_entities.world(body);
            if (fp_to_milli(bw.pos.x) != 10000 || fp_to_milli(bw.pos.y) != 0) {
                std::fprintf(stderr, "attach: the body's own transform moved to %d %d (milli)\n",
                             fp_to_milli(bw.pos.x), fp_to_milli(bw.pos.y)); return 1;
            }
        }
        // the cat plays a clip: the record names its pose for the shell
        game::world_anim_play(cat, "walk");
        frames(3);
        o = body_inst();
        r = bliss_render_attach_count() == 1 ? bliss_render_attaches() : nullptr;
        if (!r || r[10] != 0.f || bliss_render_anim_count() != 1) {
            std::fprintf(stderr, "attach: with the cat walking the record's anim is %.0f (anims %d)\n",
                         r ? double(r[10]) : -9.0, bliss_render_anim_count()); return 1;
        }
        // a joint by name, and "" (the origin, plus the offset)
        g_comps.set_field(AT, body, 2, i32(g_table.add_str("head")));
        game::world_attach_offset(body, 0.f, 0.f, 0.f);
        o = body_inst();
        r = bliss_render_attaches();
        if (!at(o, 1.f, 0.8f, 2.f) || bliss_render_attach_count() != 1 || r[2] != 1.f) {
            std::fprintf(stderr, "attach: at the joint \"head\": %.3f %.3f %.3f k %.0f\n",
                         o ? double(o[0]) : -99.0, o ? double(o[1]) : -99.0, o ? double(o[2]) : -99.0, double(r[2])); return 1;
        }
        g_comps.set_field(AT, body, 2, i32(g_table.add_str("")));
        o = body_inst();
        if (!at(o, 1.f, 0.f, 2.f) || bliss_render_attaches()[2] != -1.f) { std::fprintf(stderr, "attach: \"\" is not the cat's origin\n"); return 1; }
        g_comps.set_field(AT, body, 2, i32(g_table.add_str("SOCKET_Nowhere")));
        o = body_inst();
        if (!at(o, 1.f, 0.f, 2.f)) { std::fprintf(stderr, "attach: an unknown socket is not the cat's origin\n"); return 1; }
        g_comps.set_field(AT, body, 2, i32(g_table.add_str("SOCKET_Mouth")));
        game::world_attach_offset(body, 0.f, 0.f, 0.1f, 0.f, 0.f, 90.f);
        // the cat's room asleep: the cat is not drawn, the body (in its own region) is, at its own place
        world_region_set_control(region, REGION_DORMANT);
        frames(12);
        o = body_inst();
        if (!at(o, 10.f, 0.f, 0.f) || bliss_render_attach_count() != 0) {
            std::fprintf(stderr, "attach: with the cat's region asleep the body is at %.3f %.3f %.3f (%d listed)\n",
                         o ? double(o[0]) : -99.0, o ? double(o[1]) : -99.0, o ? double(o[2]) : -99.0, bliss_render_attach_count()); return 1;
        }
        world_region_set_control(region, REGION_AWAKE);
        frames(6);
        if (!at(body_inst(), 0.6f, 0.8f, 2.f)) { std::fprintf(stderr, "attach: the woken cat does not carry the body again\n"); return 1; }
        // through a compiled scene: the target (an entity reference) and the socket name survive,
        // and the socket table (by mesh name, the shell's) outlives the load
        {
            const int nb = bliss_bsb_write();
            if (nb <= 0 || !bliss_bsb_load(nb)) { std::fprintf(stderr, "attach: the scene did not round-trip\n"); return 1; }
            frames(10);
            bodym = i32(g_table.add_str("slab"));               // the loaded table's index
            o = body_inst();
            if (!at(o, 0.6f, 0.8f, 2.f) || bliss_render_attach_count() != 1) {
                std::fprintf(stderr, "attach: after a .bsb round trip the body is at %.3f %.3f %.3f (%d listed)\n",
                             o ? double(o[0]) : -99.0, o ? double(o[1]) : -99.0, o ? double(o[2]) : -99.0, bliss_render_attach_count()); return 1;
            }
        }
        // detached: its own place again
        i32 bk = -1;
        { const float* rr = bliss_render_attaches(); bk = i32(rr[11]); }
        game::world_detach(bk);
        o = body_inst();
        if (!at(o, 10.f, 0.f, 0.f) || bliss_render_attach_count() != 0 || game::world_attached_to(bk) != -1) {
            std::fprintf(stderr, "attach: detached, the body is at %.3f %.3f %.3f\n",
                         o ? double(o[0]) : -99.0, o ? double(o[1]) : -99.0, o ? double(o[2]) : -99.0); return 1;
        }
        // DETACHED IS GONE (2026-12-03: every body ever held kept its Attach, and the pool filled): ten
        // thousand attaches and detaches leave the pool as it was (that none rebuilds the physics query world:
        // --dense-physics' parked check)
        {
            const u32 before = g_comps.instance_count(AT);
            if (g_comps.has(AT, bk)) { std::fprintf(stderr, "attach: world_detach left the Attach component on\n"); return 1; }
            u32 most = 0;
            for (int k = 0; k < 10000; ++k) {
                game::world_attach(bk, cat, "SOCKET_Mouth");
                if (g_comps.instance_count(AT) > most) most = g_comps.instance_count(AT);
                game::world_detach(bk);
                if ((k % 1000) == 0) frames(1);
            }
            frames(1);
            if (g_comps.instance_count(AT) != before || most > before + 1) {
                std::fprintf(stderr, "attach: 10,000 attaches and detaches left %u Attach instances (%u before, %u at most)\n",
                             g_comps.instance_count(AT), before, most); return 1;
            }
        }
        bliss_render_mesh_sockets_clear("SK_Probe");
        world_scene_new("attach_done");
        world_scene_finish();
        std::printf("attach OK: a body at the cat's SOCKET_Mouth (its yaw, scale, the socket's bind, the "
                    "offset), at a joint, at the origin, listed with the cat's pose, its own place when "
                    "detached or the cat's region sleeps, through a .bsb, tick hash untouched; 10,000 attaches and "
                    "detaches leave the Attach pool as it was\n");
    }

    // ---- 2026-11-28: GRAPHICS QUALITY (render_quality.inc, docs/lighting.md ▸ Graphics quality) ----
    // The defaults change nothing (the project's own lighting, full scale and particles); a preset (the
    // engine's lighting tier, set by the shell's auto-pick: bliss_graphics_preset) fills every setting and
    // bumps the version the shell watches; THE GAME CANNOT SET A LIGHTING KEY (2026-12-02: the lighting is the
    // engine's choice), only the display keys, which are clamped and leave the tier as it is; the engine's own
    // path (bliss_graphics_set) can, making the tier custom; an unknown key reads -2; particle density scales
    // an emitter's rate and its bursts (a burst of one stays one); restore puts a saved set back; none of it
    // moves the tick hash.
    {
        using namespace game;
        auto fail = [](const char* m) { std::fprintf(stderr, "graphics: %s\n", m); return 1; };
        if (world_graphics_get("render_scale") != 1000 || world_graphics_get("lighting_model") != -1 ||
            world_graphics_get("particles") != 1000 || world_graphics_get("preset") != -1 || world_graphics_get("frame_cap") != 0)
            return fail("the defaults are not the project's own (scale 1000, model -1, particles 1000, custom, no cap)");
        const i32 v0 = bliss_graphics_version();
        bliss_graphics_preset(0);
        if (bliss_graphics_version() == v0 || world_graphics_get("preset") != 0 || world_graphics_get("render_scale") != 500 ||
            world_graphics_get("shadow_lights") != 0 || world_graphics_get("shafts") != 0 || world_graphics_get("frame_cap") != 30 ||
            world_graphics_get("particles") != 350 || world_graphics_get("dynamic_res") != 1 || world_graphics_get("shading") != 0 ||
            world_graphics_get("wear") != 0)
            return fail("preset Low did not fill its settings");
        bliss_graphics_preset(3);
        if (world_graphics_get("shadow_lights") != 16 || world_graphics_get("cascade_size") != 4096 || world_graphics_get("frame_cap") != 0 ||
            world_graphics_get("wear") != 1)
            return fail("preset Ultra did not fill its settings");
        const i32 v1 = bliss_graphics_version();
        world_graphics_set("shadow_lights", 3);                  // the game: a lighting key is refused
        world_graphics_set("preset", 0);
        world_graphics_set("ssao", 0);
        if (world_graphics_get("shadow_lights") != 16 || world_graphics_get("preset") != 3 || world_graphics_get("ssao") != 1 ||
            bliss_graphics_version() != v1)
            return fail("the game set a lighting key (the lighting is the engine's choice)");
        world_graphics_set("render_scale", 5000);                // ...a display key it may set, clamped; the tier stays
        world_graphics_set("frame_cap", 7);
        if (world_graphics_get("render_scale") != 2000 || world_graphics_get("frame_cap") != 15 || world_graphics_get("nonsense") != -2 ||
            world_graphics_get("preset") != 3 || bliss_graphics_version() == v1)
            return fail("clamping, a display key changing the tier, or an unknown key");
        bliss_graphics_set("shadow_lights", 3);                  // the engine's own path (tests, tools) can
        if (world_graphics_get("shadow_lights") != 3 || world_graphics_get("preset") != -1)
            return fail("the engine's path did not set a lighting key, or the tier is not custom");
        if (std::strcmp(world_graphics_preset_name(1), "Medium") || std::strcmp(world_graphics_preset_name(-1), "Custom"))
            return fail("preset names");
        // particle density: an emitter at 1000 a second, a tenth of a second at a time
        world_scene_new("gfx_probe");
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(0.f, 0.f, 10.f, 10.f);
        const u32 PE = u32(TYPES.particle_emitter);
        const i32 em = bliss_object_new(-1);
        bliss_attach(int(PE), em);
        g_comps.set_field(PE, em, 1, 1000000);                 // rate: 1000 a second
        g_comps.set_field(PE, em, 22, 4096000);                // max 4096
        world_scene_finish();
        g_engine.reset_sim();
        auto spawned = [&](int frames) {
            int n = 0;
            for (int i = 0; i < frames; ++i) {
                const float* E = bliss_render_emitters(100.0);
                for (int k = 0; k < bliss_render_emitter_count(); ++k) if (i32(E[k * EMIT_FLOATS + 8]) == em) n += int(E[k * EMIT_FLOATS + 7]);
            }
            return n;
        };
        world_graphics_set("particles", 1000);
        spawned(1);
        const int full = spawned(10);
        world_graphics_set("particles", 500);
        const int half = spawned(10);
        world_particles_burst(em, 10); g_comps.set_field(PE, em, 0, 0);
        const int burst10 = spawned(1);
        world_particles_burst(em, 1);
        const int burst1 = spawned(1);
        world_graphics_set("particles", 0);
        world_particles_burst(em, 10);
        const int burst0 = spawned(1);
        if (full < 995 || full > 1005 || half < 495 || half > 505 || burst10 != 5 || burst1 != 1 || burst0 != 0) {
            std::fprintf(stderr, "graphics: particles: 1 s at 1.0 spawned %d, at 0.5 %d; bursts at 0.5: 10 -> %d, 1 -> %d; at 0: %d\n",
                         full, half, burst10, burst1, burst0); return 1;
        }
        // restore: the set as saved
        bliss_graphics_restore(1, 800, 1, 600, 1, 2, 512, 1024, 4, 700, 60, 0, 0);
        if (world_graphics_get("preset") != 1 || world_graphics_get("render_scale") != 800 || world_graphics_get("lighting_model") != 1 ||
            world_graphics_get("cascade_size") != 1024 || world_graphics_get("frame_cap") != 60 || world_graphics_get("shading") != 0 ||
            world_graphics_get("ssao") != 0)
            return fail("restore did not put the saved set back");
        // the tick hash: the same scene and frames at Low and at Ultra
        auto hash_at = [&](int preset) {
            bliss_graphics_preset(preset);
            world_scene_new("gfx_hash");
            const i32 e = bliss_object_new(-1);
            bliss_attach(int(PE), e);
            world_scene_finish();
            g_engine.reset_sim();
            for (int i = 0; i < 30; ++i) bliss_frame(16.6667);
            return g_state_hash;
        };
        if (hash_at(0) != hash_at(3)) return fail("the tick hash differs between Low and Ultra");
        // back to the defaults for whatever runs next
        bliss_graphics_restore(-1, 1000, 0, 500, -1, -1, -1, -1, -1, 1000, 0, 1, 1);
        world_scene_new("gfx_done");
        world_scene_finish();
        std::printf("graphics OK: defaults leave the project's own, presets fill every setting, the game cannot set a lighting "
                    "key (a display key is clamped and keeps the tier; the engine's path can), particle density scales rate "
                    "and bursts, restore, tick hash untouched\n");
    }

    // ---- 2026-11-28: MOMENTS (render_moment.inc, docs/lighting.md ▸ Moments) ----
    // The grade eases from where it is to its target, starting on the next frame drawn, clamped;
    // reset brings every key home. The light wave dims the far lights first and the near last on
    // its schedule (world_light_wave_delay_ms is that schedule), and clearing brings them back.
    // Neither moves the tick hash.
    {
        using namespace game;
        auto fail = [](const char* m) { std::fprintf(stderr, "moments: %s\n", m); return 1; };
        auto near = [](float a, float b) { return std::fabs(a - b) < 0.02f; };
        world_grade("saturation", 0.35f, 1000);
        const float* G = bliss_render_grade(5000.0);
        if (!near(G[0], 1.f)) return fail("the grade moved before its first frame");
        G = bliss_render_grade(5500.0);
        if (!near(G[0], 0.675f)) { std::fprintf(stderr, "moments: half way the saturation is %.3f, want 0.675\n", double(G[0])); return 1; }
        G = bliss_render_grade(6100.0);
        if (!near(G[0], 0.35f) || !near(world_grade_get("saturation"), 0.35f)) return fail("the saturation did not arrive");
        world_grade("exposure", 20.f, 0);
        G = bliss_render_grade(6200.0);
        if (!near(G[1], 8.f) || world_grade_get("nonsense") != -1.f) return fail("clamping, or an unknown key");
        world_grade_reset(0);
        G = bliss_render_grade(6300.0);
        for (int k = 0; k < bliss_render_grade_count(); ++k)
            if (!near(G[k], GRADE_DEF[k])) { std::fprintf(stderr, "moments: reset left key %d at %.3f\n", k, double(G[k])); return 1; }
        // the wave: lamps at 5, 15 and 25 m from the origin
        world_scene_new("wave_probe");
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(15.f, 0.f, 40.f, 40.f);
        bliss_set_lighting_model(1);
        const u32 PT = u32(TYPES.point_light);
        i32 L[3]; const float X[3] = { 5.f, 15.f, 25.f };
        for (int i = 0; i < 3; ++i) {
            L[i] = bliss_object_new(-1);
            world_set_pos_milli(L[i], i32(X[i] * 1000.f), 1000, 0);
            bliss_attach(int(PT), L[i]);
            g_comps.set_field(PT, L[i], 5, 4000);
        }
        world_scene_finish();
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);
        world_light_wave(0.f, 1.f, 0.f, 25.f, 5.f, 6000, 500, 0.f);
        if (world_light_wave_delay_ms(25.f, 1.f, 0.f) != 0 || world_light_wave_delay_ms(15.f, 1.f, 0.f) != 3000 ||
            world_light_wave_delay_ms(5.f, 1.f, 0.f) != 6000 || world_light_wave_delay_ms(60.f, 1.f, 0.f) != 0)
            return fail("the schedule: want 0 ms at 25 m (and beyond), 3000 at 15, 6000 at 5");
        auto levels = [&](double t, float* out) {
            bliss_render_instances(); bliss_render_lights(t);
            for (int i = 0; i < 3; ++i) out[i] = world_light_wave_level(L[i]);
        };
        float v[3];
        levels(10000.0, v);
        if (!near(v[0], 1.f) || !near(v[2], 1.f)) return fail("the wave dimmed something at its first frame");
        levels(10600.0, v);
        if (!near(v[2], 0.f) || !near(v[1], 1.f) || !near(v[0], 1.f)) {
            std::fprintf(stderr, "moments: 0.6 s in, levels near %.2f mid %.2f far %.2f, want 1 1 0\n", double(v[0]), double(v[1]), double(v[2])); return 1; }
        levels(13600.0, v);
        if (!near(v[1], 0.f) || !near(v[0], 1.f)) return fail("3.6 s in, the middle lamp should be out and the near one lit");
        levels(16600.0, v);
        if (!near(v[0], 0.f)) return fail("6.6 s in, the nearest lamp should be out");
        world_light_wave_clear(1000);
        levels(17000.0, v);
        levels(17500.0, v);
        if (!(v[0] > 0.2f && v[0] < 0.8f)) { std::fprintf(stderr, "moments: half way back the near lamp is %.2f\n", double(v[0])); return 1; }
        levels(18100.0, v);
        if (!near(v[0], 1.f) || !near(v[2], 1.f) || world_light_wave_delay_ms(5.f, 1.f, 0.f) != -1) return fail("cleared: every lamp back, the wave gone");
        // the tick hash: the same frames with the grade and a wave, and without
        auto run = [&](bool moment) {
            world_scene_new("moment_hash");
            const i32 e = bliss_object_new(-1); bliss_attach(int(PT), e);
            world_scene_finish(); g_engine.reset_sim();
            if (moment) { world_grade("saturation", 0.f, 100); world_grade("particle_time", 0.f, 0); world_light_wave(0, 0, 0, 10, 0, 100, 50, 0); }
            for (int i = 0; i < 30; ++i) { bliss_frame(16.6667); bliss_render_grade(20000.0 + i * 16.7); bliss_render_instances(); bliss_render_lights(20000.0 + i * 16.7); }
            world_grade_reset(0); world_light_wave_clear(0); bliss_render_grade(30000.0); bliss_render_lights(30000.0);
            return g_state_hash;
        };
        if (run(false) != run(true)) return fail("the tick hash differs with a moment playing");
        bliss_set_lighting_model(0);
        world_scene_new("moments_done"); world_scene_finish();
        std::printf("moments OK: the grade eases from its first frame (half way 0.675), clamps, resets; the light wave "
                    "puts out the far lamp first and the near one last on its schedule, clears back; tick hash untouched\n");
    }

    // ---- 2026-11-28: SPELL AND MAGIC EFFECTS (render_fx.inc, docs/atmosphere.md) --------------
    // A FLASH swells over its attack and dies over its decay, then frees its slot; a GUTTERED
    // lamp dips hard early and is back to full after its length; a DIRECTED BURST turns the
    // emitter's +Y onto the asked direction for that one frame (and its spread), then the emitter
    // faces its own way again; a HEAT SHIMMER is listed (its centre risen, its strength) and not
    // when off. None of it moves the tick hash.
    {
        if (T_SHIMMER < 0) { std::fprintf(stderr, "fx: no HeatShimmer type\n"); return 1; }
        const u32 PT = u32(game::TYPES.point_light), PE = u32(game::TYPES.particle_emitter), HS = u32(T_SHIMMER);
        i32 lamp = -1, em = -1, hot = -1;
        auto build = [&](bool fx) {
            world_scene_new("fx_probe");
            player_set_viewport(800.f, 600.f, 1.f);
            player_camera_top_down(0.f, 0.f, 10.f, 10.f);
            bliss_set_lighting_model(1);
            lamp = bliss_object_new(-1); world_set_pos_milli(lamp, 2000, 0, 0);
            bliss_attach(int(PT), lamp);
            g_comps.set_field(PT, lamp, 6, 0);                                   // no flicker of its own
            em = bliss_object_new(-1); world_set_pos_milli(em, -2000, 0, 0);
            bliss_attach(int(PE), em);
            g_comps.set_field(PE, em, 0, 0);                                     // off: bursts only
            hot = bliss_object_new(-1); world_set_pos_milli(hot, 0, 0, 2000);
            if (fx) { bliss_attach(int(HS), hot); g_comps.set_field(HS, hot, 3, 1500); }
            world_scene_finish();
            g_engine.reset_sim();
        };
        auto frames = [&](int k) { for (int i = 0; i < k; ++i) bliss_frame(16.6667); };
        auto near = [](float a, float b, float tol) { return std::fabs(a - b) <= tol; };
        auto rec_of = [&](float kind, float ent) -> const float* {        // a light-list record
            const float* L = g_lights; const int S = int(LIGHT_FLOATS);
            for (int i = 0; i < g_light_count; ++i) if (L[i * S] == kind && (ent > -1e8f ? L[i * S + 15] == ent : L[i * S + 15] <= -2.f)) return L + i * S;
            return nullptr;
        };
        build(false); frames(30);
        const u64 h0 = g_state_hash;
        build(true); frames(5);
        // a flash at (0, 1, 0): strength 3, reach 4 m, 100 ms up, 400 ms down
        bliss_light_flash(-1, 0.f, 1.f, 0.f, 1.f, 0.7f, 0.3f, 3.f, 4.f, 100, 400);
        bliss_render_lights(10000.0);                                           // its first frame: t 0
        bliss_render_lights(10050.0);
        const float* f = rec_of(1.f, -1e9f);
        if (!f || !near(f[19], 1.5f, 0.01f) || !near(f[2], 1.f, 1e-4f) || f[13] != -1.f) {
            std::fprintf(stderr, "fx: a flash 50 ms in reads %s strength %.3f\n", f ? "listed" : "unlisted", f ? double(f[19]) : -1.0); return 1;
        }
        bliss_render_lights(10100.0); f = rec_of(1.f, -1e9f);
        if (!f || !near(f[19], 3.f, 0.01f)) { std::fprintf(stderr, "fx: the flash's peak reads %.3f\n", f ? double(f[19]) : -1.0); return 1; }
        bliss_render_lights(10300.0); f = rec_of(1.f, -1e9f);                    // half its fall: (1 - 0.5)^2 x 3
        if (!f || !near(f[19], 0.75f, 0.01f)) { std::fprintf(stderr, "fx: half through its fall the flash reads %.3f\n", f ? double(f[19]) : -1.0); return 1; }
        bliss_render_lights(10600.0);
        if (rec_of(1.f, -1e9f) || bliss_render_flash_count() != 0) { std::fprintf(stderr, "fx: a spent flash is still listed\n"); return 1; }
        // a gutter on the lamp: down hard early, steady after
        bliss_render_lights(20000.0);
        const float* l = rec_of(1.f, float(lamp));
        const float k0 = l ? l[19] : -1.f;
        bliss_light_gutter(lamp, 0.8f, 1000);
        float lo = 1e9f;
        for (int ms = 0; ms <= 300; ms += 10) { bliss_render_lights(20000.0 + 1.0 + ms); l = rec_of(1.f, float(lamp)); if (l && l[19] < lo) lo = l[19]; }
        bliss_render_lights(21200.0); l = rec_of(1.f, float(lamp));
        if (!(k0 > 0.f) || !(lo < 0.6f * k0) || !l || !near(l[19], k0, 1e-4f)) {
            std::fprintf(stderr, "fx: a guttered lamp: steady %.3f, lowest %.3f, after %.3f\n", double(k0), double(lo), l ? double(l[19]) : -1.0); return 1;
        }
        // a directed burst: 10 along +X in a 15 degree cone, this frame only
        bliss_particles_burst_toward(em, 10, 1.f, 0.f, 0.f, 15.f);
        auto emitter_rec = [&]() -> const float* {
            const float* E = bliss_render_emitters(16.0);
            for (int i = 0; i < bliss_render_emitter_count(); ++i) if (i32(E[i * EMIT_FLOATS + 8]) == em) return E + i * EMIT_FLOATS;
            return nullptr;
        };
        const float* e = emitter_rec();
        auto up_of = [](const float* q, float* v) {                              // q . (0, 1, 0)
            const float x = q[0], y = q[1], z = q[2], w = q[3];
            v[0] = 2.f * (x * y - w * z); v[1] = 1.f - 2.f * (x * x + z * z); v[2] = 2.f * (y * z + w * x);
        };
        float up[3] = {};
        if (e) up_of(e + 3, up);
        if (!e || e[7] != 10.f || !near(up[0], 1.f, 1e-3f) || !near(up[1], 0.f, 1e-3f) || !near(e[11], 15.f * 3.14159265f / 180.f, 1e-4f)) {
            std::fprintf(stderr, "fx: a burst toward +X: spawn %.0f, +Y turned to %.3f %.3f %.3f, spread %.4f\n",
                         e ? double(e[7]) : -1.0, double(up[0]), double(up[1]), double(up[2]), e ? double(e[11]) : -1.0); return 1;
        }
        e = emitter_rec();
        if (e) up_of(e + 3, up);
        if (!e || e[7] != 0.f || !near(up[1], 1.f, 1e-3f)) { std::fprintf(stderr, "fx: the next frame the emitter still points %.3f %.3f\n", double(up[0]), double(up[1])); return 1; }
        bliss_particles_burst_toward(em, 4, 0.f, -1.f, 0.f, -1.f);                // straight down: the half turn
        e = emitter_rec(); if (e) up_of(e + 3, up);
        if (!e || !near(up[1], -1.f, 1e-3f)) { std::fprintf(stderr, "fx: a burst straight down points %.3f\n", double(up[1])); return 1; }
        // ...from a world point, toward +Z: that frame the record sits at the point; the next, home
        bliss_particles_burst_at(em, 6, 3.f, 1.f, -4.f, 0.f, 0.f, 1.f, 10.f);
        e = emitter_rec(); if (e) up_of(e + 3, up);
        if (!e || e[7] != 6.f || !near(e[0], 3.f, 1e-4f) || !near(e[2], -4.f, 1e-4f) || !near(up[2], 1.f, 1e-3f)) {
            std::fprintf(stderr, "fx: a burst at (3, 1, -4) sits at %.3f %.3f %.3f pointing %.3f\n",
                         e ? double(e[0]) : -99.0, e ? double(e[1]) : -99.0, e ? double(e[2]) : -99.0, double(up[2])); return 1;
        }
        e = emitter_rec();
        if (!e || !near(e[0], -2.f, 1e-3f)) { std::fprintf(stderr, "fx: after a burst elsewhere the emitter sits at x %.3f\n", e ? double(e[0]) : -99.0); return 1; }
        // the shimmer: listed, risen, its strength as a share of the screen
        const float* sh = bliss_render_shimmers();
        if (bliss_render_shimmer_count() != 1 || !near(sh[1], 0.25f, 1e-4f) || !near(sh[2], 2.f, 1e-4f) || !near(sh[4], 0.015f, 1e-6f) || i32(sh[6]) != hot) {
            std::fprintf(stderr, "fx: the shimmer list: %d, y %.3f, strength %.4f\n", bliss_render_shimmer_count(), double(sh[1]), double(sh[4])); return 1;
        }
        g_comps.set_field(HS, hot, 0, 0);
        bliss_render_shimmers();
        if (bliss_render_shimmer_count() != 0) { std::fprintf(stderr, "fx: a shimmer switched off is listed\n"); return 1; }
        frames(25);
        if (g_state_hash != h0) { std::fprintf(stderr, "fx: the effects moved the tick hash\n"); return 1; }
        world_scene_new("fx_done");
        world_scene_finish();
        std::printf("fx OK: a flash swells and dies (then frees its slot), a guttered lamp dips and steadies, "
                    "a burst is thrown along a direction (and from a point) for one frame, heat shimmer listed, tick hash untouched\n");
    }

    // ---- 2026-11-28: A REGION'S GRADE (render_region_grade.inc, docs/lighting.md ▸ A region's grade) -----------
    // Two rooms, each with a RegionGrade, and one in no room (the scene's). With the eye in a room, its
    // grade grades the environment the renderer reads: tint x ambient on both halves of the
    // hemisphere, the floor added, the exposure multiplied, the fog replaced (or kept at -1). With
    // the eye in no room, the scene's grade; a grade switched off, none. And under an Atmosphere (the
    // day's keys, which used to override every room's own look): the same grade on the day's values.
    // Nothing of it reaches the tick hash.
    {
        if (T_REGION_GRADE < 0) { std::fprintf(stderr, "grade: no RegionGrade type\n"); return 1; }
        const u32 MD = u32(T_REGION_GRADE);
        i32 ra = -1, rb = -1, ma = -1, mb = -1, ms = -1;
        auto build = [&](bool grades, bool atmo) {
            world_scene_new("grade_probe");
            player_set_viewport(800.f, 600.f, 1.f);
            const i32 env = bliss_object_new(-1);
            bliss_attach(game::TYPES.environment, env);            // ambient 420/440/520 x 350, exposure 1000
            ra = bliss_object_new(-1); bliss_attach(int(u32(T_REGION)), ra);
            rb = bliss_object_new(-1); bliss_attach(int(u32(T_REGION)), rb);
            world_set_pos_milli(rb, 100000, 0, 0);
            world_region_set_control(ra, REGION_AWAKE); world_region_set_control(rb, REGION_AWAKE);
            if (atmo) {
                const i32 at = bliss_object_new(-1);
                bliss_attach(game::TYPES.atmosphere, at);
                const i32 key = bliss_object_new(at);
                bliss_attach(game::TYPES.atmosphere_key, key);
                g_comps.set_field(u32(game::TYPES.atmosphere_key), key, 17, 1000);   // the day's ambient: 420/440/520 x 1
                g_comps.set_field(u32(game::TYPES.atmosphere_key), key, 22, 1500);   // ...and its exposure 1.5
            }
            if (grades) {
                ma = bliss_object_new(ra); bliss_attach(int(MD), ma);
                g_comps.set_field(MD, ma, 1, 2000); g_comps.set_field(MD, ma, 3, 500);            // tint 2, 1, 0.5
                mb = bliss_object_new(rb); bliss_attach(int(MD), mb);
                g_comps.set_field(MD, mb, 4, 0);                                                  // no day ambient...
                g_comps.set_field(MD, mb, 5, 100); g_comps.set_field(MD, mb, 6, 50); g_comps.set_field(MD, mb, 7, 200);   // ...a violet floor
                g_comps.set_field(MD, mb, 8, 2000);                                               // exposure x 2
                g_comps.set_field(MD, mb, 9, 500); g_comps.set_field(MD, mb, 10, 0); g_comps.set_field(MD, mb, 11, 0);
                g_comps.set_field(MD, mb, 12, 20);                                                // red fog, 0.02 a metre
                ms = bliss_object_new(-1); bliss_attach(int(MD), ms);
                world_set_pos_milli(ms, 500000, 0, 0);                                            // in no room (not under one, nor in its box)
                g_comps.set_field(MD, ms, 8, 500);                                                // the scene's: exposure x 0.5
            }
            world_scene_finish();
            g_engine.reset_sim();
        };
        auto frames = [&](int k) { for (int i = 0; i < k; ++i) bliss_frame(16.6667); };
        auto eye_at = [&](float x) { bliss_camera_look_at(x, 1.f, 0.f, 0.f, 0.f, 1.f); frames(2); };
        auto near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
        // the tick hash, with and without grades
        build(false, false); frames(30);
        const u64 h0 = g_state_hash;
        build(true, false); frames(30);
        if (g_state_hash != h0) { std::fprintf(stderr, "grade: a RegionGrade moved the tick hash\n"); return 1; }
        const float a0 = 0.42f * 0.35f, a2 = 0.52f * 0.35f, g0 = 0.26f * 0.35f;
        eye_at(0.f);
        const float* o = bliss_render_env();
        if (bliss_render_region_grade() != ma || !near(o[0], a0 * 2.f) || !near(o[2], a2 * 0.5f) || !near(o[3], g0 * 2.f) || !near(o[11], 1.f)) {
            std::fprintf(stderr, "grade: in region A (grade %d, want %d) the ambient reads %.4f %.4f ground %.4f exposure %.3f\n",
                         bliss_render_region_grade(), ma, double(o[0]), double(o[2]), double(o[3]), double(o[11])); return 1;
        }
        eye_at(100.f);
        o = bliss_render_env();
        if (bliss_render_region_grade() != mb || !near(o[0], 0.1f) || !near(o[1], 0.05f) || !near(o[2], 0.2f) || !near(o[4], 0.05f) ||
            !near(o[11], 2.f) || !near(o[6], 0.5f) || !near(o[7], 0.f) || !near(o[9], 0.02f)) {
            std::fprintf(stderr, "grade: in region B the ambient reads %.4f %.4f %.4f exposure %.3f fog %.3f %.3f density %.4f\n",
                         double(o[0]), double(o[1]), double(o[2]), double(o[11]), double(o[6]), double(o[7]), double(o[9])); return 1;
        }
        eye_at(50.f);                                         // between the rooms: the scene's grade
        o = bliss_render_env();
        if (bliss_render_region_grade() != ms || !near(o[0], a0) || !near(o[11], 0.5f) || !near(o[9], 0.f)) {
            std::fprintf(stderr, "grade: in no region (grade %d, want the scene's %d) exposure %.3f ambient %.4f\n",
                         bliss_render_region_grade(), ms, double(o[11]), double(o[0])); return 1;
        }
        g_comps.set_field(MD, ms, 0, 0);                       // the scene's grade off: none
        o = bliss_render_env();
        if (bliss_render_region_grade() != -1 || !near(o[11], 1.f)) { std::fprintf(stderr, "grade: a grade switched off still grades\n"); return 1; }
        // under the day's keys (an Atmosphere): the room's grade on top of the day's values
        build(true, true); frames(5);
        eye_at(0.f);
        o = bliss_render_env();
        if (o[20] != 1.f || bliss_render_region_grade() != ma || !near(o[0], 0.42f * 2.f) || !near(o[2], 0.52f * 0.5f) || !near(o[11], 1.5f)) {
            std::fprintf(stderr, "grade: under an Atmosphere, region A reads ambient %.4f %.4f exposure %.3f (atmo %.0f)\n",
                         double(o[0]), double(o[2]), double(o[11]), double(o[20])); return 1;
        }
        eye_at(100.f);
        o = bliss_render_env();
        if (!near(o[0], 0.1f) || !near(o[11], 3.f)) {
            std::fprintf(stderr, "grade: under an Atmosphere, region B reads ambient %.4f exposure %.3f\n", double(o[0]), double(o[11])); return 1;
        }
        // ITS OLD NAME (ComponentTypeDef::was): a .bsb and a save written when the type was called "RoomMood" load as
        // they did, and what is written now has the new name
        {
            ComponentTypeDef& def = const_cast<ComponentTypeDef&>(g_comps.type(MD));
            const char* now = def.name;
            if (bliss_comp_find("RoomMood") != int(MD) || bliss_comp_find("RegionGrade") != int(MD) || bliss_comp_find("RoomMoo") != -1) {
                std::fprintf(stderr, "grade: the type is not found by its old name\n"); return 1;
            }
            auto has = [](const u8* p, int n, const char* s) { const usize k = std::strlen(s); for (int i = 0; i + int(k) <= n; ++i) if (!std::memcmp(p + i, s, k)) return true; return false; };
            build(true, false);
            def.name = "RoomMood";                             // the old build writes its scene
            const int len = bliss_bsb_write();
            def.name = now;
            if (len <= 0 || !has(g_bsb, len, "RoomMood") || has(g_bsb, len, "RegionGrade")) { std::fprintf(stderr, "grade: the old scene was not made\n"); return 1; }
            if (!bliss_bsb_load(len) || g_comps.instance_count(MD) != 3) {
                std::fprintf(stderr, "grade: an old scene loaded %u of its 3 grades\n", g_comps.instance_count(MD)); return 1;
            }
            eye_at(0.f);
            o = bliss_render_env();
            if (!near(o[0], a0 * 2.f) || !near(o[2], a2 * 0.5f)) { std::fprintf(stderr, "grade: an old scene's grade reads %.4f %.4f\n", double(o[0]), double(o[2])); return 1; }
            const int again = bliss_bsb_write();
            if (again <= 0 || has(g_bsb, again, "RoomMood") || !has(g_bsb, again, "RegionGrade")) { std::fprintf(stderr, "grade: the scene is written with the old name\n"); return 1; }
            // ...and a save with a grade attached since the scene was built
            const i32 env = g_comps.instance_entity(u32(game::TYPES.environment), 0);
            g_comps.attach(MD, env);
            def.name = "RoomMood";
            const int sn = world_serialize();
            def.name = now;
            const std::vector<u8> save(world_serialized(), world_serialized() + (sn > 0 ? sn : 0));
            const bool kept = has(save.data(), int(save.size()), "RoomMood");
            g_comps.detach(MD, env);
            world_deserialize(save.data(), int(save.size()));
            frames(1);
            if (!kept || world_deserialize_status() != 1 || !g_comps.has(MD, env)) {
                std::fprintf(stderr, "grade: an old save (%d bytes, names it: %d) loads %d, its grade is %s\n", sn, kept ? 1 : 0,
                             world_deserialize_status(), g_comps.has(MD, env) ? "there" : "missing"); return 1;
            }
        }
        world_scene_new("grade_done");
        world_scene_finish();
        std::printf("grade OK: a region's grade grades the ambient (tint, strength, floor), the exposure and the fog "
                    "while the eye is in it, the scene's elsewhere, none when off, on top of an Atmosphere's day, "
                    "tick hash untouched\n");
    }

    // ---- BE-?? THE SPRITE FLICKER: count and buffer must agree --------------
    // A playtest: "sprites flicker a lot (occasionally flip invisible) as do the
    // selection circles and other parts. They don't all flicker at the same
    // times."
    //
    // This drives the exports in THE ORDER THE SHELLS DRIVE THEM — count
    // first, buffer second, which is what shell/game.html ▸ renderViewport and
    // shell/editor.html ▸ renderViewport both do — while the sprite population
    // changes every single frame. A shell paints `count` records out of the
    // buffer, so the two numbers disagreeing is not a cosmetic inconsistency:
    // it is a sprite that exists and is not drawn, or a record past the end of
    // the fresh data drawn from last frame's leftovers.
    //
    // Before ensure_sprite_list() this failed on the FIRST toggled frame,
    // every run, in both configurations — the count read was always the
    // previous build's. It is written against the exports rather than against
    // build_sprite_list() on purpose: the contract that broke is the one the
    // shells consume, and a test that reached past them could not have seen it.
    {
        world_scene_new("sprite_list_agrees");
        player_set_viewport(1280.f, 720.f, 1.f);
        player_camera_top_down(0.f, 0.f, 20.f, 20.f);
        static constexpr int N = 8;
        i32 made[N];
        for (int i = 0; i < N; ++i) {
            const i32 e = bliss_object_new(-1);
            made[i] = e;
            world_set_pos_milli(e, i * 1000 - 4000, 0, 0);
            bliss_attach(int(u32(T_SPRITE)), e);
            g_comps.set_field(u32(T_SPRITE), e, 4, 8000);
            g_comps.set_field(u32(T_SPRITE), e, 5, 1000);       // visible
        }
        world_scene_finish();
        bliss_frame(16.6667);

        int checked = 0;
        for (int f = 0; f < 240; ++f) {
            // Move the population BETWEEN frames, the way a script does: two of
            // the eight blink on a 2- and a 3-frame cycle, so the total goes up
            // and down and is a different number most frames.
            world_sprite_shown(made[3], (f % 2) == 0);
            world_sprite_shown(made[6], (f % 3) != 0);
            bliss_frame(16.6667);

            // THE SHELL'S OWN SEQUENCE. Nothing between these two lines.
            const int drawn = bliss_render_sprite_count();
            const float* buf = bliss_render_sprites();

            // What the buffer the shell just took actually describes.
            const int present = bliss_render_sprite_count();
            if (drawn != present) {
                std::fprintf(stderr,
                    "sprite list: frame %d — the shell would paint %d records "
                    "out of a buffer holding %d. The count and the buffer are "
                    "different builds.\n", f, drawn, present);
                return 1;
            }
            // …and the records it would paint really are this frame's sprites:
            // every entity whose SpriteRenderer is shown and effectively
            // active, exactly once, and nothing else.
            int want = 0;
            for (int i = 0; i < N; ++i) {
                const auto* sr = static_cast<const SpriteRendererState*>(
                    g_comps.state_c(u32(T_SPRITE), made[i]));
                if (sr && sr->shown > 500 && g_entities.active_world(made[i])) ++want;
            }
            if (drawn != want) {
                std::fprintf(stderr,
                    "sprite list: frame %d — %d sprites are shown but the shell "
                    "would paint %d\n", f, want, drawn);
                return 1;
            }
            for (int i = 0; i < N; ++i) {
                const auto* sr = static_cast<const SpriteRendererState*>(
                    g_comps.state_c(u32(T_SPRITE), made[i]));
                const bool shown = sr && sr->shown > 500 &&
                                   g_entities.active_world(made[i]);
                int seen = 0;
                for (int k = 0; k < drawn; ++k)
                    if (i32(buf[k * SPRITE_FLOATS + 8]) == made[i]) ++seen;
                if (seen != (shown ? 1 : 0)) {
                    std::fprintf(stderr,
                        "sprite list: frame %d — entity %d is %s but appears %d "
                        "times in the %d records the shell would paint\n",
                        f, made[i], shown ? "shown" : "hidden", seen, drawn);
                    return 1;
                }
            }
            ++checked;
        }
        std::printf("sprite list OK: %d frames of a changing population, the "
                    "count a shell reads and the buffer it then pulls agreed "
                    "every time\n", checked);

        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- the sprite pass, timed ---------------------------------------------
    // WHY THIS IS HERE AND THE 2000-FRAME BENCHMARK BELOW IS NOT ENOUGH:
    // bliss_benchmark drives bliss_frame, and bliss_frame does not build the
    // sprite list. The sprite list is an EXPORT a shell pulls, so the frame
    // rate that harness prints says nothing at all about what a change to
    // bliss_render_sprites costs. Timing the pass directly is the only way the
    // claim "draw order is free for a scene that does not use it" is a
    // measurement rather than an assertion.
    //
    // 2000 sprites is roughly four times a busy board game and well inside
    // RENDER_CAP; 400 passes takes the run out of timer noise.
    {
        world_scene_new("sprite_bench");
        player_set_viewport(1280.f, 720.f, 1.f);
        player_camera_top_down(0.f, 0.f, 40.f, 40.f);
        static constexpr int N = 2000, PASSES = 400;
        static i32 made[N];
        for (int i = 0; i < N; ++i) {
            const i32 e = bliss_object_new(-1);
            made[i] = e;
            world_set_pos_milli(e, (i % 50) * 1000 - 25000, 0,
                                (i / 50) * 1000 - 20000);
            bliss_attach(int(u32(T_SPRITE)), e);
            g_comps.set_field(u32(T_SPRITE), e, 4, 8000);
            g_comps.set_field(u32(T_SPRITE), e, 5, 1000);
            g_comps.set_field(u32(T_SPRITE), e, 7, 0);
        }
        world_scene_finish();
        for (int i = 0; i < 2; ++i) bliss_frame(16.6667);
        // build_sprite_list() rather than the export, here and in every timed
        // loop below: the export is frame-gated now (ensure_sprite_list), and a
        // benchmark that measures a function deciding it has nothing to do is
        // worse than no benchmark. This is the unconditional pass, which is the
        // one whose cost anybody wants to know.
        build_sprite_list();
        if (bliss_render_sprite_count() != N) {
            std::fprintf(stderr, "sprite bench: %d sprites emitted, want %d\n",
                         bliss_render_sprite_count(), N);
            return 1;
        }
        build_sprite_list();                       // warm the caches
        const double t0 = bliss::prof_now_ms();
        for (int k = 0; k < PASSES; ++k) build_sprite_list();
        const double flat_ms = (bliss::prof_now_ms() - t0) / PASSES;
        std::printf("sprite pass: %d sprites, %d passes — default order "
                    "%.4f ms/pass\n", N, PASSES, flat_ms);

        // ---- and the same list with the field ACTUALLY USED ----------------
        // Orders drawn from a seeded PRNG across the field's full range, so the
        // list is thoroughly out of order and the sort really runs. This is the
        // cost a scene PAYS for layering, which is the number worth knowing --
        // "free when unused" is only half a claim without it.
        {
            Pcg32 rng; rng.seed(0xbe58, 1);
            for (int i = 0; i < N; ++i)
                g_comps.set_field(u32(T_SPRITE), made[i],
                                  7, i32(rng.next() % 8193) - 4096);
        }
        build_sprite_list();
        const double t2 = bliss::prof_now_ms();
        for (int k = 0; k < PASSES; ++k) build_sprite_list();
        const double sorted_ms = (bliss::prof_now_ms() - t2) / PASSES;
        std::printf("sprite pass: %d sprites, %d passes — shuffled order "
                    "%.4f ms/pass\n", N, PASSES, sorted_ms);

        smoke_scene();
        g_engine.reset_sim();
    }

    // .bsb round trip: write → load → write must be byte-identical.
    int len1 = bliss_bsb_write();
    if (len1 <= 0) { std::fprintf(stderr, "bsb write failed\n"); return 1; }
    static u8* snap = static_cast<u8*>(std::malloc(g_bsb_cap));
    std::memcpy(snap, g_bsb, u32(len1));
    if (!bliss_bsb_load(len1)) { std::fprintf(stderr, "bsb load failed\n"); return 1; }
    int len2 = bliss_bsb_write();
    if (len2 != len1 || std::memcmp(snap, g_bsb, u32(len1)) != 0) {
        std::fprintf(stderr, "bsb round-trip NOT byte-identical (%d vs %d)\n",
                     len1, len2);
        return 1;
    }
    std::printf("bsb round-trip OK: %d bytes, byte-identical after reload "
                "(%u objects)\n", len1, g_entities.object_count());

    // SNAPSHOT: take one mid-run, keep playing, restore it, replay the same
    // wall time — the hash sequence must be IDENTICAL to the uninterrupted run
    // (a snapshot is an exact resumable point, not an approximation).
    {
        smoke_scene();
        g_engine.reset_sim();
        for (int i = 0; i < 300; ++i) bliss_frame(16.6667);   // movers under way, contacts live
        int slen = bliss_snapshot_write();
        if (slen <= 0) { std::fprintf(stderr, "save write failed\n"); return 1; }
        static u8* save_snap = static_cast<u8*>(std::malloc(g_bsav_cap));
        std::memcpy(save_snap, g_bsav, u32(slen));
        u64 tick_at_save = g_engine.current_tick();

        for (int i = 0; i < 300; ++i) bliss_frame(16.6667);   // play on
        u64 h_continued = g_state_hash;
        u64 tick_continued = g_engine.current_tick();

        std::memcpy(g_bsav, save_snap, u32(slen));
        if (!smoke_load(slen)) { std::fprintf(stderr, "save load failed\n"); return 1; }
        if (g_engine.current_tick() != tick_at_save) {
            std::fprintf(stderr, "save: tick not restored\n"); return 1;
        }
        while (g_engine.current_tick() < tick_continued) bliss_frame(16.6667);
        if (g_state_hash != h_continued) {
            std::fprintf(stderr, "save: resumed hash diverged (%016llx vs %016llx)\n",
                         (unsigned long long)g_state_hash,
                         (unsigned long long)h_continued);
            return 1;
        }
        std::memcpy(g_bsav, save_snap, u32(slen));
        if (!smoke_load(slen)) { std::fprintf(stderr, "save reload failed\n"); return 1; }
        int slen3 = bliss_snapshot_write();
        if (slen3 != slen || std::memcmp(save_snap, g_bsav, u32(slen)) != 0) {
            std::fprintf(stderr, "save round-trip NOT byte-identical (%d vs %d)\n",
                         slen, slen3);
            return 1;
        }
        std::printf("snapshot/resume OK: %d bytes, tick %llu restored, hash matched "
                    "after %llu replayed ticks, round-trip byte-identical\n",
                    slen, (unsigned long long)tick_at_save,
                    (unsigned long long)(tick_continued - tick_at_save));
        smoke_scene();
    }

    // A SNAPSHOT THAT CANNOT BE RESTORED CHANGES NOTHING: one from another build and a truncated
    // one are refused by the check, and the running world is untouched (same tick, hash, objects).
    {
        smoke_scene();
        g_engine.reset_sim();
        for (int i = 0; i < 120; ++i) bliss_frame(16.6667);
        const int slen = bliss_snapshot_write();
        static u8* snap = static_cast<u8*>(std::malloc(g_bsav_cap));
        std::memcpy(snap, g_bsav, u32(slen));
        const u64 h0 = g_state_hash, t0 = g_engine.current_tick();
        const u32 n0 = g_entities.high_index();
        auto untouched = [&]() { return g_state_hash == h0 && g_engine.current_tick() == t0 && g_entities.high_index() == n0; };
        std::memcpy(g_bsav, snap, u32(slen));
        g_bsav[4] = 99; g_bsav[5] = 0;                               // the format version: another build's
        if (bliss_snapshot_check(slen) || bliss_snapshot_restore(slen) || !untouched() || !std::strstr(bliss_snapshot_error(), "another build")) {
            std::fprintf(stderr, "snapshot refusal: another build's snapshot was not refused cleanly (%s)\n", bliss_snapshot_error()); return 1;
        }
        std::memcpy(g_bsav, snap, u32(slen));
        if (bliss_snapshot_restore(slen / 2) || !untouched()) { std::fprintf(stderr, "snapshot refusal: a truncated snapshot touched the world (%s)\n", bliss_snapshot_error()); return 1; }
        std::printf("snapshot refusal OK: another build's and a truncated one refused, the world untouched\n");
    }

    // SERIALIZATION (engine/scene/serialize.h): what a session changed, laid over a freshly built
    // world. The fixture changes things of every kind — a marked field, a string, an object
    // removed, one renamed and hidden, one moved, a copy made and moved — serializes, builds the
    // scene again from nothing, deserializes, and finds every change back; an unchanged world
    // serializes to nothing but its header.
    {
        smoke_scene();
        g_engine.reset_sim();
        const int empty = serialize_world();
        SerData d0;
        if (empty <= 0 || !ser_parse(g_ser.data(), u32(empty), d0) || !d0.removed.empty() || !d0.spawned.empty() ||
            !d0.placed.empty() || !d0.types.empty()) {
            std::fprintf(stderr, "serialize: an unchanged world wrote changes (%d bytes)\n", empty); return 1;
        }
        auto named = [](const char* n) -> i32 {
            for (u32 e = 1; e < g_entities.high_index(); ++e)
                if (g_entities.is_object(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), n)) return i32(e);
            return -1;
        };
        for (int i = 0; i < 90; ++i) bliss_frame(16.6667);            // the movers move: placements change
        const i32 trig = named("Item 4"), gone = named("Item 2"), renamed = named("Item 3"), src = named("Item 8");
        static_cast<ColliderState*>(g_comps.state(u32(T_COLLIDER), trig))->allow_overlap = 1000;   // a SERIALIZED field
        bliss_object_destroy(gone);
        g_entities.set_name_idx(renamed, g_table.add_str("Renamed Item"));
        g_entities.set_active(renamed, false);
        const i32 copy = bliss_instantiate(src, -1);
        g_entities.local(copy).pos = { fp::from_int(-30), fp_zero, fp::from_int(7) };
        g_entities.set_name_idx(copy, g_table.add_str("The Copy"));
        static_cast<ColliderState*>(g_comps.state(u32(T_COLLIDER), copy))->allow_overlap = 1000;
        static_cast<SpriteRendererState*>(g_comps.state(u32(T_SPRITE), copy))->rt_g = 123;          // presentation: not kept
        g_entities.update_world();
        const i32 mover = named("Item 0");
        const Transform moved = g_entities.local(mover);
        const u64 tick = g_engine.current_tick();
        const int n = serialize_world();
        static std::vector<u8> bytes;
        bytes.assign(g_ser.begin(), g_ser.end());
        if (n <= 0) { std::fprintf(stderr, "serialize failed\n"); return 1; }
        // a fresh world, built from nothing
        smoke_scene();
        g_engine.reset_sim();
        if (!world_deserialize_check(bytes.data(), n) || !bliss_deserialize_now(bytes.data(), n)) {
            std::fprintf(stderr, "deserialize refused: %s\n", g_ser_error); return 1;
        }
        const i32 t2 = named("Item 4"), r2 = named("Renamed Item"), c2 = named("The Copy"), m2 = named("Item 0");
        const auto* tc2 = t2 >= 0 ? static_cast<const ColliderState*>(g_comps.state(u32(T_COLLIDER), t2)) : nullptr;
        const auto* cc2 = c2 >= 0 ? static_cast<const ColliderState*>(g_comps.state(u32(T_COLLIDER), c2)) : nullptr;
        const auto* cs2 = c2 >= 0 ? static_cast<const SpriteRendererState*>(g_comps.state(u32(T_SPRITE), c2)) : nullptr;
        const char* why = nullptr;
        if (!tc2 || tc2->allow_overlap != 1000) why = "a SERIALIZED field (Collider.allow_overlap) did not come back";
        else if (named("Item 2") >= 0) why = "a removed object came back";
        else if (r2 < 0 || g_entities.active_self(r2)) why = "a renamed, hidden object did not come back so";
        else if (!cc2 || cc2->allow_overlap != 1000 || g_entities.local(c2).pos.x != fp::from_int(-30)) why = "the copy did not come back where it was, as it was";
        else if (!cs2 || cs2->rt_g != 1000) why = "an unmarked (presentation) field was kept: it should be the build's";
        else if (g_entities.origin(c2) != g_entities.uid(named("Item 8"))) why = "the copy forgot what it copies";
        else if (m2 < 0 || !t_same(g_entities.local(m2), moved)) why = "a moved object is not where it was";
        else if (g_engine.current_tick() != tick) why = "the tick did not come back";
        if (why) { std::fprintf(stderr, "deserialize: %s\n", why); return 1; }
        // a newer format is refused by the check
        bytes[4] = 99;
        if (world_deserialize_check(bytes.data(), n)) { std::fprintf(stderr, "deserialize: a newer format passed the check\n"); return 1; }
        std::printf("serialization OK: %d bytes for a world changed in five ways (an unchanged one: %d), "
                    "laid over a freshly built world and every change found back\n", n, empty);
        smoke_scene();
    }

    // ---- 2026-12-11: A GAME'S OWN KEYS FOR ITS OBJECTS' STABLE IDS (world_set_uid_key_fn; b2e031c) --------
    // A rack of same-named "Body"s (keyed) and "Slot"s (not): a keyed body's id is its key's; an unkeyed sibling's numbering
    // is what it was with no key function; a key two siblings share falls back to the name and count for both; a keyed save
    // finds each body by its key across a reorder (and does NOT hand an unkeyed sibling's record to a keyed one); a save
    // from before the keys (format 1) still finds the bodies and its references (a slot re-parented under one)
    {
        static std::unordered_map<i32, std::string> keys;
        auto key_fn = [](int e) -> const char* { const auto f = keys.find(i32(e)); return f == keys.end() ? "" : f->second.c_str(); };
        struct Rack { std::vector<i32> bodies; i32 slot0 = -1, slot1 = -1; };
        auto name_of = [](i32 e, const char* n) { g_entities.set_name_idx(e, g_table.add_str(n)); };
        auto build = [&](const std::vector<std::string>& order) {
            Rack b;
            keys.clear();
            scene_new("Key Scene");
            const i32 rack = g_entities.create(EntityPool::ROOT);
            name_of(rack, "Rack");
            for (const std::string& k : order) {
                const i32 e = g_entities.create(rack);
                name_of(e, "Body");
                if (!k.empty()) keys[e] = k;
                b.bodies.push_back(e);
            }
            b.slot0 = g_entities.create(rack); name_of(b.slot0, "Slot");
            b.slot1 = g_entities.create(rack); name_of(b.slot1, "Slot");
            scene_finish();
            g_engine.reset_sim();
            return b;
        };
        auto key_at = [&](const Rack& b, const char* k) -> i32 { for (i32 e : b.bodies) { const auto f = keys.find(e); if (f != keys.end() && f->second == k) return e; } return -1; };
        auto save = [](std::vector<u8>& out) { const int n = serialize_world(); out.assign(g_ser.begin(), g_ser.begin() + (n > 0 ? n : 0)); return n; };
        auto fmt_of = [](const std::vector<u8>& v) { SerData D; return ser_parse(v.data(), u32(v.size()), D) ? int(D.format) : -1; };   // (a save is packed: read it)
        const char* why = nullptr;
        // (a build that links a game has its key function set at static init: kept, and put back at the end)
        const auto game_key_fn = g_uid_key_fn;
        // 1. no key function: the old ids
        game::world_set_uid_key_fn(nullptr);
        Rack a = build({ "a", "b", "c" });
        const u64 named_bodies[3] = { g_entities.uid(a.bodies[0]), g_entities.uid(a.bodies[1]), g_entities.uid(a.bodies[2]) };
        const u64 slot_uids[2] = { g_entities.uid(a.slot0), g_entities.uid(a.slot1) };
        // 2. keyed: the bodies' ids are their keys', the slots' unchanged
        game::world_set_uid_key_fn(key_fn);
        Rack k = build({ "a", "b", "c" });
        if (g_entities.uid(k.slot0) != slot_uids[0] || g_entities.uid(k.slot1) != slot_uids[1]) why = "an unkeyed sibling's id changed with keys on";
        else if (g_entities.uid(k.bodies[0]) == named_bodies[0] || g_entities.uid(k.bodies[1]) == named_bodies[1]) why = "a keyed body kept its name-and-count id";
        // 3. a key two siblings share: both fall back
        Rack d = build({ "a", "dup", "dup" });
        if (!why && (g_entities.uid(d.bodies[1]) != named_bodies[1] || g_entities.uid(d.bodies[2]) != named_bodies[2] || g_entities.uid(d.bodies[0]) == named_bodies[0]))
            why = "a shared key did not fall back to the name and count for both (or the unique one did)";
        // 4. a keyed save across a reorder: b found by its key; an unkeyed sibling's record not handed to a keyed one
        static std::vector<u8> kb;
        Rack r1 = build({ "a", "", "b" });
        g_entities.local(key_at(r1, "b")).pos.x = fp::from_int(5);
        g_entities.local(r1.bodies[1]).pos.x = fp::from_int(9);                 // the unkeyed Body (count 1)
        g_entities.update_world();
        if (!why && (save(kb) <= 0 || fmt_of(kb) != 2)) why = "a world saved with a key function is not format 2";
        // reordered: keyed "a" (no record of its own) now sits at count 1, where the unkeyed Body's record was made
        Rack r2 = build({ "", "a", "b" });
        if (!why && !bliss_deserialize_now(kb.data(), int(kb.size()))) why = "the keyed save did not load";
        if (!why && g_entities.local(key_at(r2, "b")).pos.x != fp::from_int(5)) why = "the keyed save did not find body b after a reorder";
        if (!why && (g_entities.local(key_at(r2, "a")).pos.x == fp::from_int(9) || g_entities.local(key_at(r2, "b")).pos.x == fp::from_int(9)))
            why = "an unkeyed sibling's record was handed to a keyed body (the legacy ids applied to a keyed save)";
        // 5. a save from before the keys (format 1), with a reference: slot1 re-parented under body b
        static std::vector<u8> lb;
        game::world_set_uid_key_fn(nullptr);
        Rack l1 = build({ "a", "b", "c" });
        g_entities.local(l1.bodies[1]).pos.x = fp::from_int(7);
        if (!why && bliss_object_reparent(l1.slot1, l1.bodies[1]) != 1) why = "the legacy setup's re-parent was refused";
        g_entities.update_world();
        if (!why && (save(lb) <= 0 || fmt_of(lb) != 1)) why = "a world saved with no key function is not format 1";
        game::world_set_uid_key_fn(key_fn);
        Rack l2 = build({ "a", "b", "c" });
        if (!why && !bliss_deserialize_now(lb.data(), int(lb.size()))) why = "the pre-key save did not load with keys on";
        if (!why && g_entities.local(key_at(l2, "b")).pos.x != fp::from_int(7)) why = "the pre-key save did not find body b by its old id";
        if (!why && g_entities.parent(l2.slot1) != key_at(l2, "b")) why = "the pre-key save's reference (slot1's parent, body b) did not resolve";
        game::world_set_uid_key_fn(game_key_fn);
        keys.clear();
        if (why) { std::fprintf(stderr, "uid keys: %s\n", why); return 1; }
        std::printf("uid keys OK: a keyed body's id is its key's, an unkeyed sibling's unchanged, a shared key falls back for both; "
                    "a keyed save (format 2) finds each body across a reorder and gives no keyed body an unkeyed one's record; "
                    "a pre-key save (format 1) finds the bodies and its references\n");
        smoke_scene();
    }

    // A LOAD WAITS FOR ITS SCENE (2026-11-28, the co-op soak: a game's quick load gave the scene
    // as built, every change gone). The documented load is world_scene_go then world_deserialize,
    // in one frame. A shell that fetches the scene takes the request after that frame and builds
    // it frames later; the deserialize must wait for it, or it is laid over the old world and the
    // build replaces it.
    {
        smoke_scene();
        g_engine.reset_sim();
        auto named = [](const char* n) -> i32 {
            for (u32 e = 1; e < g_entities.high_index(); ++e)
                if (g_entities.is_object(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), n)) return i32(e);
            return -1;
        };
        for (int i = 0; i < 30; ++i) bliss_frame(16.6667);
        bliss_object_destroy(named("Item 2"));                     // the change the save keeps
        const int n = serialize_world();
        static std::vector<u8> save;
        save.assign(g_ser.begin(), g_ser.end());
        const u64 tick = g_engine.current_tick();
        for (int i = 0; i < 30; ++i) bliss_frame(16.6667);          // play on past the save
        game::world_scene_go("Smoke Scene");                        // the game's load: the scene...
        game::world_deserialize(save.data(), n);                    // ...and the bytes, one frame
        bliss_frame(16.6667);
        const int waited_pending = game::world_deserialize_status();
        bliss_scene_request_clear();                                // the shell takes the request...
        bliss_frame(16.6667);
        bliss_frame(16.6667);
        const int waited_building = game::world_deserialize_status();
        smoke_scene();                                              // ...and builds it, frames later
        g_engine.reset_sim();
        bliss_scene_requests_settled();
        bliss_frame(16.6667);
        const int applied = game::world_deserialize_status();
        if (waited_pending != 0 || waited_building != 0 || applied != 1 || named("Item 2") >= 0 || g_engine.current_tick() < tick) {
            std::fprintf(stderr, "load after scene: status while the request was pending %d, while it was being built %d, "
                         "after %d; Item 2 %s; tick %llu (saved at %llu)\n", waited_pending, waited_building, applied,
                         named("Item 2") >= 0 ? "back (the build replaced the load)" : "gone",
                         (unsigned long long)g_engine.current_tick(), (unsigned long long)tick);
            return 1;
        }
        std::printf("load after scene OK: a deserialize asked with its scene waited while the request was pending and "
                    "while the shell built it, then applied over the new build (the save's change kept, tick %llu)\n",
                    (unsigned long long)g_engine.current_tick());
        // ...and when the shell's build FAILS (late-join's soak A: the save was laid over the world that had
        // played on, keeping every change since that the save does not name): refused, the world untouched
        for (int i = 0; i < 10; ++i) bliss_frame(16.6667);
        const i32 item3 = named("Item 3");
        bliss_object_destroy(item3);                                  // a change made after the save
        game::world_scene_go("Smoke Scene");
        game::world_deserialize(save.data(), n);
        bliss_frame(16.6667);
        bliss_scene_request_clear();                                  // the shell takes the request...
        bliss_scene_requests_settled();                               // ...and its build fails: nothing built
        bliss_frame(16.6667);
        if (item3 < 0 || game::world_deserialize_status() != -1 || named("Item 3") >= 0) {
            std::fprintf(stderr, "load after a failed scene build: status %d (want -1: refused, not laid over the world that played on); Item 3 %s\n",
                         game::world_deserialize_status(), item3 < 0 ? "not in the scene" : named("Item 3") >= 0 ? "back" : "gone (as it was)");
            return 1;
        }
        std::printf("load after a failed scene build OK: refused (%s), the world as it was\n", game::world_serial_error());
        smoke_scene();
        g_engine.reset_sim();
    }

    // COPIES OUTLIVED: a copy's part taken out of it before the copy is destroyed (a crate out of a
    // ship that is then shot down), and a copy of a copy whose source is destroyed. A load must make
    // the part again on its own, with the same id and the ids under it, and the copy of a copy from
    // what its source was a copy of.
    {
        auto tree_scene = []() {
            g_mover_count = 0;
            scene_new("Tree Scene");
            const i32 t = g_entities.create(EntityPool::ROOT);
            g_entities.set_name_idx(t, g_table.add_str("Template"));
            const i32 part = g_entities.create(t);
            g_entities.set_name_idx(part, g_table.add_str("Part"));
            const i32 bit = g_entities.create(part);
            g_entities.set_name_idx(bit, g_table.add_str("Bit"));
            g_comps.attach(u32(T_COLLIDER), part);
            scene_finish();
            return t;
        };
        auto named = [](const char* n) -> i32 {
            for (u32 e = 1; e < g_entities.high_index(); ++e)
                if (g_entities.is_object(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), n)) return i32(e);
            return -1;
        };
        const i32 tmpl = tree_scene();
        g_engine.reset_sim();
        const i32 a = bliss_instantiate(tmpl, -1);
        g_entities.set_name_idx(a, g_table.add_str("Copy A"));
        // another copy's part comes aboard the Template, and the Template is copied with it aboard:
        // a load's copy of the Template (as built) has no such part, so it must come back on its own
        const i32 c = bliss_instantiate(tmpl, -1);
        const i32 cpart = g_entities.first_child(c);
        g_entities.set_name_idx(cpart, g_table.add_str("Boarder"));
        g_entities.reparent(cpart, tmpl);
        const i32 d = bliss_instantiate(tmpl, -1);
        g_entities.set_name_idx(d, g_table.add_str("Copy D"));
        u64 d_boarder = 0;
        for (i32 x = g_entities.first_child(d); x != ENTITY_NONE; x = g_entities.next_sibling(x))
            if (!std::strcmp(g_table.get_str(g_entities.name_idx(x)), "Boarder")) d_boarder = g_entities.uid(x);
        const i32 b = bliss_instantiate(a, -1);
        g_entities.set_name_idx(b, g_table.add_str("Copy B"));
        const i32 apart = g_entities.first_child(a);
        g_entities.set_name_idx(apart, g_table.add_str("Rescued Part"));
        g_entities.reparent(apart, EntityPool::ROOT);
        g_entities.local(apart).pos = { fp::from_int(9), fp_zero, fp_zero };
        static_cast<ColliderState*>(g_comps.state(u32(T_COLLIDER), apart))->allow_overlap = 1000;
        const u64 part_uid = g_entities.uid(apart), bit_uid = g_entities.uid(g_entities.first_child(apart));
        bliss_object_destroy(a);
        g_entities.update_world();
        const int n = serialize_world();
        static std::vector<u8> bytes;
        bytes.assign(g_ser.begin(), g_ser.end());
        tree_scene();
        g_engine.reset_sim();
        const bool ok_load = n > 0 && bliss_deserialize_now(bytes.data(), n);
        const i32 p2 = named("Rescued Part"), b2 = named("Copy B");
        const char* why = nullptr;
        if (!ok_load) why = g_ser_error;
        else if (named("Copy A") >= 0) why = "the destroyed copy came back";
        else if (p2 < 0 || g_entities.uid(p2) != part_uid || g_entities.parent(p2) != EntityPool::ROOT || g_entities.local(p2).pos.x != fp::from_int(9)) why = "the rescued part is not back as it was";
        else if (g_entities.first_child(p2) == ENTITY_NONE || g_entities.uid(g_entities.first_child(p2)) != bit_uid) why = "the rescued part's own part has another id";
        else if (!g_comps.has(u32(T_COLLIDER), p2) || static_cast<const ColliderState*>(g_comps.state(u32(T_COLLIDER), p2))->allow_overlap != 1000) why = "the rescued part's serialized field is not back";
        else if (b2 < 0 || g_entities.first_child(b2) == ENTITY_NONE) why = "the copy of the destroyed copy was not made";
        else if (!d_boarder) why = "the copy D did not take the boarder along";
        else {
            const i32 d2 = named("Copy D");
            bool found = false;
            for (i32 x = d2 >= 0 ? g_entities.first_child(d2) : ENTITY_NONE; x != ENTITY_NONE; x = g_entities.next_sibling(x))
                if (g_entities.uid(x) == d_boarder && !std::strcmp(g_table.get_str(g_entities.name_idx(x)), "Boarder")) found = true;
            if (!found) why = "a part another copy had put aboard the source did not come back in the copy";
        }
        if (why) { std::fprintf(stderr, "copies outlived: %s\n", why); return 1; }
        std::printf("copies outlived OK: a part rescued from a destroyed copy, a copy of that copy, and a copy taken with another copy's part aboard, all made again, ids and all\n");
        smoke_scene();
    }

    // Game command channel: a type-4 command must survive the wire exactly.
    {
        PendingCmd c{ 1234, -50000, 60000, -70000, 42, 0, 0, 1000, 4, 7 };
        u8 buf[64];   // widest is a game command: 5 (type, entity) + op + 7 ints
        u32 n = cmd_serialize(c, buf);
        PendingCmd d; u32 used = 0;
        if (!cmd_deserialize(buf, n, d, &used) || used != n ||
            d.type != 4 || d.op != 7 || d.entity != 1234 ||
            d.x != -50000 || d.y != 60000 || d.z != -70000 || d.qx != 42) {
            std::fprintf(stderr, "game cmd wire round-trip failed\n");
            return 1;
        }
        std::printf("game cmd channel OK: %u-byte wire round-trip exact\n", n);
    }

    // ---- DROP-IN: A LATE JOINER'S WORLD IS THE HOST'S, TICK FOR TICK ----------------
    // The real sim, the real snapshot, the real package. One process holds one world, so the
    // peers take turns: the HOST plays a session — opened over a game already running, with a
    // peer admitted, vanishing, and the same slot admitted and vanishing again (an avatar
    // spawned and removed by a peer hook each time) — and records every packet it sends and
    // every tick's hash. Then the process BECOMES the joiner: it loads the join package the
    // host wrote early on, is fed the recorded stream exactly as the host relayed it, catches
    // up faster than real time, and must produce the host's hash at every tick it runs. Then
    // its world is corrupted and a resync package (written by the host later) repairs it.
    // tests/test_main.cpp ▸ test_lockstep_dropin is the protocol across live peers.
    {
        static int ns_joins = 0, ns_leaves = 0;
        // ROOMS: small scenes loaded and unloaded BESIDE the base, by game code, inside ticks —
        // "one scene, many rooms". In a session each request holds the peer's next tick until
        // its shell has performed it, so every peer applies it between the same two ticks.
        static const char* const REGIONS[3] = { "region_a", "region_b", "region_c" };
        static std::vector<u8> region_bytes[3];
        struct NetSmoke {
            static i32 find_named(const char* nm) {
                for (u32 e = 0; e < g_entities.high_index(); ++e)
                    if (g_entities.alive(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), nm)) return i32(e);
                return -1;
            }
            static void cmd(int op, int e, int a, int b, int c, int, int, int, int) {
                if (op == 230 && g_entities.alive(e)) game::world_set_pos_milli(e, a, b, c);
                if (op == 231 && a >= 0 && a < 3) game::world_scene_load(REGIONS[a]);     // in a tick, every peer
                if (op == 232 && a >= 0 && a < 3) game::world_scene_unload(REGIONS[a]);
            }
            // what a game does at a join: an avatar, made INSIDE the tick, so its id is the same
            // on every peer; at a leave, the same avatar found by name and removed
            static void peer(int slot, bool joined, unsigned long long) {
                char nm[24]; std::snprintf(nm, sizeof(nm), "Avatar %d", slot);
                if (joined) {
                    const i32 e = g_entities.create(EntityPool::ROOT);
                    g_entities.set_name_idx(e, g_table.add_str(nm));
                    g_entities.local(e).pos = { fp::from_int(slot * 10), fp_zero, fp_zero };
                    g_comps.attach(u32(T_COLLIDER), e);
                    g_comps.set_field(u32(T_COLLIDER), e, 0, 1000 + slot * 100);
                    ++ns_joins;
                } else {
                    const i32 e = find_named(nm);
                    if (e >= 0) { bliss_object_destroy(e); ++ns_leaves; }
                }
            }
        };
        game::game_register_cmd_range(230, 233, &NetSmoke::cmd);
        game::game_register_peer_hook(&NetSmoke::peer);

        g_mover_count = 0;                     // nothing moves but what the commands move
        for (int r = 0; r < 3; ++r) {          // each room: four hashed objects of its own
            scene_new(REGIONS[r]);
            for (int k = 0; k < 4; ++k) {
                const i32 e = g_entities.create(EntityPool::ROOT);
                char nm[32]; std::snprintf(nm, sizeof(nm), "%s thing %d", REGIONS[r], k);
                g_entities.set_name_idx(e, g_table.add_str(nm));
                g_entities.local(e).pos = { fp::from_int(100 + r * 20 + k * 3), fp_zero, fp::from_int(50) };
                g_comps.attach(u32(T_COLLIDER), e);
                g_comps.set_field(u32(T_COLLIDER), e, 0, 1200 + r * 100);
            }
            scene_finish();
            const int n = bliss_bsb_write();
            if (n <= 0) { std::fprintf(stderr, "drop-in: region bsb write failed\n"); return 1; }
            region_bytes[r].assign(g_bsb, g_bsb + n);
        }
        // THE HARNESS IS THE SHELL: take the scene requests the frame left, perform them, settle.
        auto shell_drain = [&]() {
            const int n = bliss_scene_request_count();
            int ops[8]; char names[8][64];
            for (int i = 0; i < n && i < 8; ++i) {
                ops[i] = bliss_scene_request_op(i);
                std::snprintf(names[i], sizeof(names[i]), "%s", bliss_scene_request_name(i));
            }
            bliss_scene_request_clear();
            for (int i = 0; i < n && i < 8; ++i) {
                if (ops[i] == SCENE_REQ_UNLOAD) { bliss_scene_unload(names[i]); continue; }
                for (int r = 0; r < 3; ++r) if (!std::strcmp(names[i], REGIONS[r])) {
                    std::memcpy(g_bsb, region_bytes[r].data(), region_bytes[r].size());
                    bliss_bsb_load_additive(int(region_bytes[r].size()), names[i]);
                }
            }
            bliss_scene_requests_settled();
        };
        auto regions_are = [&](bool a, bool b, bool c) {
            return game::world_scene_loaded("region_a") == a && game::world_scene_loaded("region_b") == b &&
                   game::world_scene_loaded("region_c") == c;
        };
        scene_new("Drop-in");
        i32 props[12];
        for (int k = 0; k < 12; ++k) {
            const i32 e = g_entities.create(EntityPool::ROOT);
            char nm[24]; std::snprintf(nm, sizeof(nm), "Prop %d", k);
            g_entities.set_name_idx(e, g_table.add_str(nm));
            g_entities.local(e).pos = { fp::from_int(k * 4), fp_zero, fp_zero };
            g_comps.attach(u32(T_COLLIDER), e);
            g_comps.set_field(u32(T_COLLIDER), e, 0, 1500);
            props[k] = e;
        }
        scene_finish();
        g_engine.reset_sim();
        auto order = [&](int f) {               // the host's player, doing things
            const i32 e = props[f % 12];
            bliss_cmd_game(230, e, (f * 37) % 9000, 0, (f * 53) % 7000, 0);
        };
        for (int f = 0; f < 120; ++f) { if (f % 5 == 0) order(f); bliss_frame(16.6667); }   // solo play, no session

        // THE HOST OPENS ITS RUNNING GAME: the tick does not reset, nothing reloads
        const u64 opened_at = g_engine.current_tick();
        // the input delay is the PROJECT's (project.json net_input_delay_ticks): host(0) takes it
        bliss_set_net_input_delay(9);
        if (bliss_net_delay() != 6) { std::fprintf(stderr, "drop-in: input delay not clamped to 6\n"); return 1; }
        bliss_set_net_input_delay(2);
        if (!bliss_net_host(0) || bliss_net_delay() != 2 || g_engine.current_tick() != opened_at || !bliss_net_is_host()) {
            std::fprintf(stderr, "drop-in: hosting did not open over the running game\n"); return 1;
        }
        static std::vector<std::vector<u8>> sent;   // everything the host broadcast, in order
        static u64 host_hash[8192];
        std::memset(host_hash, 0, sizeof(host_hash));
        std::vector<u8> join_pkg, resync_pkg;
        u64 join_base = 0, resync_base = 0;
        size_t resync_at = 0;                  // where in the stream the resync package was sent
        int f = 0, admits = 0;
        const u64 end_tick = opened_at + 400;
        while (g_engine.current_tick() < end_tick) {
            ++f;
            if (f % 5 == 0) order(f);
            // two rooms are loaded by the host's game, in ticks…
            if (f == 10) bliss_cmd_game(231, 0, 0, 0, 0, 0);
            if (f == 14) bliss_cmd_game(231, 0, 1, 0, 0, 0);
            // …and a room asked for OUTSIDE a tick, during a session, is refused (only this peer
            // asked: it would be a different world here than everywhere else)
            if (f == 40) {
                game::world_scene_load("region_c");
                if (bliss_scene_request_count() != 0 || bliss_net_scene_hold()) {
                    std::fprintf(stderr, "drop-in: a scene load from outside the sim was taken in a session\n"); return 1;
                }
            }
            // a joiner connects once both rooms are in: its package, then the stream. Never
            // mid-request (the write refuses, and is tried again next frame).
            if (f >= 60 && join_pkg.empty() && regions_are(true, true, false)) {
                const int n = bliss_net_package_write(3, 0);
                if (n > 0) {
                    join_pkg.assign(bliss_net_package_ptr(), bliss_net_package_ptr() + n);
                    join_base = g_engine.current_tick();
                } else if (!bliss_net_scene_hold()) { std::fprintf(stderr, "drop-in: join package write failed\n"); return 1; }
            }
            // after the join: a third room comes in, and the first goes
            if (f == 120) bliss_cmd_game(231, 0, 2, 0, 0, 0);
            if (f == 130) bliss_cmd_game(232, 0, 0, 0, 0, 0);
            // a peer in slot 1 is admitted, and vanishes a few frames later — twice. The host
            // covers for it, so the host never waits on a peer that is not there.
            if ((f == 200 || f == 900) && !bliss_net_member(1) && !bliss_net_pending()) { if (bliss_net_admit(1)) ++admits; }
            if (f == 204 || f == 904) bliss_net_drop(1);
            if (f == 1500) {
                const int n = bliss_net_package_write(3, 1);
                resync_pkg.assign(bliss_net_package_ptr(), bliss_net_package_ptr() + n);
                resync_base = g_engine.current_tick();
                resync_at = sent.size();       // it goes down the channel between these packets
            }
            const u64 before = g_engine.current_tick();
            bliss_frame(16.6667);
            shell_drain();
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) host_hash[t] = g_hash_ring_val[t % 64];
            if (!join_pkg.empty()) {
                for (int i = 0; i < bliss_net_out_count(); ++i)
                    sent.emplace_back(bliss_net_out_ptr(i), bliss_net_out_ptr(i) + bliss_net_out_len(i));
            }
            bliss_net_out_clear();
            if (f > 20000) { std::fprintf(stderr, "drop-in: the host stalled at tick %llu\n", (unsigned long long)g_engine.current_tick()); return 1; }
        }
        if (join_pkg.empty() || !regions_are(false, true, true)) {
            std::fprintf(stderr, "drop-in: host regions (joined %d; a %d b %d c %d)\n", int(!join_pkg.empty()),
                         int(game::world_scene_loaded("region_a")), int(game::world_scene_loaded("region_b")),
                         int(game::world_scene_loaded("region_c"))); return 1;
        }
        if (admits != 2 || ns_joins != 2 || ns_leaves != 2 || bliss_net_generation(1) != 2 ||
            bliss_net_member(1) || NetSmoke::find_named("Avatar 1") >= 0) {
            std::fprintf(stderr, "drop-in: host membership (admits %d, joins %d, leaves %d, generation %d)\n",
                         admits, ns_joins, ns_leaves, bliss_net_generation(1)); return 1;
        }
        const u64 host_end_hash = g_state_hash;
        const int host_frames = f;
        bliss_net_stop();

        // ---- now this process is the JOINER -----------------------------------------
        ns_joins = ns_leaves = 0;
        scene_new("Somewhere else entirely");           // a joiner has a world of its own first
        std::memcpy(bliss_net_package_reserve(int(join_pkg.size())), join_pkg.data(), join_pkg.size());
        if (!bliss_net_package_load(int(join_pkg.size())) || g_engine.current_tick() != join_base ||
            bliss_net_local_slot() != 3 || bliss_net_local_member() || !bliss_net_foreign_world()) {
            std::fprintf(stderr, "drop-in: join package did not load (%s)\n", bliss_snapshot_error()); return 1;
        }
        // a pause holds only alone, and a joiner never is: its hold is refused (it would stall every peer)
        game::world_set_sim_paused(true);
        if (game::world_sim_paused()) { std::fprintf(stderr, "drop-in: a joiner held the session's sim\n"); return 1; }
        if (!regions_are(true, true, false)) {   // the snapshot carried the rooms and their registry
            std::fprintf(stderr, "drop-in: the joiner did not arrive with the host's two regions\n"); return 1;
        }
        if (game::world_file_write("saves/slot1.bin", reinterpret_cast<const unsigned char*>("x"), 1)) {
            std::fprintf(stderr, "drop-in: a joiner wrote a save over the host's world\n"); return 1;
        }
        // A GAME'S TICK-TIME SOUNDS DURING THE CATCH-UP: a footstep from inside every tick.
        // The frames that run several ticks back to back (the replay) must queue none of
        // them — the past, played at once, is a burst — and a frame that is live again must.
        static bool ns_sound = false;
        game::game_register_sim_tick([](unsigned long long) {
            if (ns_sound) game::world_audio_play_clip("smoke_step", 0, 0, 0, 0);
        });
        ns_sound = true;
        bliss_audio_events_clear();
        const u32 skipped0 = bliss_audio_replay_skipped();
        u32 burst_frames = 0, burst_clips = 0, burst_max = 0, live_clips = 0;
        size_t next = 0;
        u32 compared = 0;
        int frames = 0, deferred = 0;
        bool corrupted = false, resynced = false;
        u64 first_bad = 0;
        auto feed = [&]() {                    // the transport: in order, stopping at a deferral
            while (next < sent.size()) {
                if (!resynced && next == resync_at) return;   // the package is next on the channel
                std::memcpy(bliss_net_in_buffer(), sent[next].data(), sent[next].size());
                if (bliss_net_packet_in(int(sent[next].size())) < 0) { ++deferred; return; }
                ++next;
            }
        };
        while (g_engine.current_tick() < end_tick) {
            ++frames;
            feed();
            const u64 before = g_engine.current_tick();
            bliss_frame(16.6667);
            shell_drain();                     // the joiner's shell performs the same room requests
            bliss_net_out_clear();             // its hashes would go to the host; nobody here
            {
                u32 clips = 0;
                for (u32 k = 0; k < g_audio_event_count; ++k)
                    if (g_audio_events[k * AUDIO_EVENT_FLOATS + 8] == AUDIO_OP_CLIP) ++clips;
                // a frame runs at most two ticks at the live pace (the accumulator); everything past
                // that is the catch-up, and none of those may have queued a one-shot
                if (g_engine.current_tick() >= before + 4) { ++burst_frames; burst_clips += clips; if (clips > burst_max) burst_max = clips; }
                else live_clips += clips;
                bliss_audio_events_clear();
            }
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) {
                const u64 h = g_hash_ring_val[t % 64];
                if (h == host_hash[t]) { ++compared; continue; }
                if (!corrupted || resynced) {
                    std::fprintf(stderr, "drop-in: joiner hash differs at tick %llu (%016llx vs %016llx)\n",
                                 (unsigned long long)t, (unsigned long long)h, (unsigned long long)host_hash[t]); return 1;
                }
                if (!first_bad) first_bad = t;
            }
            // halfway: the joiner's world goes wrong (a stand-in for a desync bug)…
            if (!corrupted && g_engine.current_tick() >= join_base + 150) {
                corrupted = true;
                g_comps.set_field(u32(T_COLLIDER), props[3], 0, 2222);
            }
            // …and the host's resync package, arriving where it was sent in the stream, puts it
            // right. Everything after it on the channel carries on from it.
            if (!resynced && next == resync_at && first_bad) {
                std::memcpy(bliss_net_package_reserve(int(resync_pkg.size())), resync_pkg.data(), resync_pkg.size());
                if (!bliss_net_package_load(int(resync_pkg.size())) || g_engine.current_tick() != resync_base) {
                    std::fprintf(stderr, "drop-in: resync package did not load (%s)\n", bliss_snapshot_error()); return 1;
                }
                resynced = true;
            }
            if (frames > 20000) { std::fprintf(stderr, "drop-in: the joiner stalled at tick %llu\n", (unsigned long long)g_engine.current_tick()); return 1; }
        }
        ns_sound = false;
        const u32 skipped = bliss_audio_replay_skipped() - skipped0;
        if (!burst_frames || burst_max > 2 || !skipped || !live_clips) {
            std::fprintf(stderr, "drop-in: catch-up sounds (%u burst frames carried %u one-shots, at most %u in one; %u skipped, %u live)\n",
                         burst_frames, burst_clips, burst_max, skipped, live_clips); return 1;
        }
        std::printf("drop-in audio OK: %u catch-up frames queued no one-shot from a catch-up tick (%u skipped "
                    "as the past; %u from live-pace ticks), %u played once live\n", burst_frames, skipped, burst_clips, live_clips);
        if (!regions_are(false, true, true)) {
            std::fprintf(stderr, "drop-in: the joiner's regions differ from the host's\n"); return 1;
        }
        if (g_state_hash != host_end_hash || !first_bad || !resynced || ns_joins != 2 || ns_leaves != 2) {
            std::fprintf(stderr, "drop-in: joiner ended %016llx, host %016llx (bad from %llu, resynced %d, joins %d, leaves %d)\n",
                         (unsigned long long)g_state_hash, (unsigned long long)host_end_hash,
                         (unsigned long long)first_bad, int(resynced), ns_joins, ns_leaves); return 1;
        }
        if (frames >= host_frames || !deferred) {
            std::fprintf(stderr, "drop-in: the joiner did not catch up (%d frames vs the host's %d, %d deferrals)\n",
                         frames, host_frames, deferred); return 1;
        }
        bliss_net_stop();
        scene_new("Mine again");
        if (bliss_net_foreign_world() || !game::world_file_write("saves/smoke_net.bin", reinterpret_cast<const unsigned char*>("x"), 1)) {
            std::fprintf(stderr, "drop-in: a world of its own did not give the joiner its saves back\n"); return 1;
        }
        game::world_file_delete("saves/smoke_net.bin");
        std::printf("drop-in OK: joined at tick %llu (%zu KB package), replayed %llu ticks in %d frames "
                    "(host took %d), %u hashes equal, joined with 2 regions loaded then a 3rd loaded and "
                    "the 1st unloaded, avatars spawned/removed twice, corrupted world resynced at %llu, "
                    "joiner saves refused\n",
                    (unsigned long long)join_base, join_pkg.size() / 1024,
                    (unsigned long long)(end_tick - join_base), frames, host_frames, compared,
                    (unsigned long long)resync_base);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- DROP-IN WITH AN ORDER IN FLIGHT (2026-11-28, e2e_coop4 in the dense scene) ----------------
    // The first joiner opens the session: bliss_net_host runs between frames, and an order the
    // host's player gave solo since the last tick is still pending. It used to run on the host's
    // next tick and nowhere else (in no blob, so in no package and no stream), and the joiner's
    // first ticks differed until a resync. Here: an order, the session opened and the package
    // written in that same moment, then the joiner must have the host's hash at every tick.
    {
        g_mover_count = 0;                     // nothing moves but the order
        scene_new("Order in flight");
        i32 props[4];
        for (int k = 0; k < 4; ++k) {
            const i32 e = g_entities.create(EntityPool::ROOT);
            char nm[24]; std::snprintf(nm, sizeof(nm), "Prop %d", k);
            g_entities.set_name_idx(e, g_table.add_str(nm));
            g_entities.local(e).pos = { fp::from_int(k * 4), fp_zero, fp_zero };
            g_comps.attach(u32(T_COLLIDER), e);
            props[k] = e;
        }
        scene_finish();
        g_engine.reset_sim();
        for (int f = 0; f < 30; ++f) bliss_frame(16.6667);          // solo play
        const i32 before_x = i32(g_entities.local(props[1]).pos.x.raw >> 32);
        bliss_cmd_game(230, props[1], 7000, 0, 3000, 0);            // an order, and no tick since
        const u64 base = g_engine.current_tick();
        if (!bliss_net_host(0)) { std::fprintf(stderr, "order in flight: host did not open\n"); return 1; }
        const int n = bliss_net_package_write(1, 0);                // the first joiner's, that moment
        if (n <= 0) { std::fprintf(stderr, "order in flight: package write failed\n"); return 1; }
        const std::vector<u8> pkg(bliss_net_package_ptr(), bliss_net_package_ptr() + n);
        std::vector<std::vector<u8>> stream;
        static u64 hh[256];
        std::memset(hh, 0, sizeof(hh));
        const u64 end = base + 60;
        for (int f = 0; g_engine.current_tick() < end; ++f) {
            const u64 t0 = g_engine.current_tick();
            bliss_frame(16.6667);
            for (u64 t = t0 + 1; t <= g_engine.current_tick(); ++t) hh[t - base] = g_hash_ring_val[t % 64];
            for (int i = 0; i < bliss_net_out_count(); ++i) stream.emplace_back(bliss_net_out_ptr(i), bliss_net_out_ptr(i) + bliss_net_out_len(i));
            bliss_net_out_clear();
            if (f > 2000) { std::fprintf(stderr, "order in flight: the host stalled\n"); return 1; }
        }
        const i32 host_x = i32(g_entities.local(props[1]).pos.x.raw >> 32);
        if (host_x == before_x) { std::fprintf(stderr, "order in flight: the order never ran on the host\n"); return 1; }
        bliss_net_stop();
        scene_new("Elsewhere");                                      // the joiner
        std::memcpy(bliss_net_package_reserve(n), pkg.data(), pkg.size());
        if (!bliss_net_package_load(n) || g_engine.current_tick() != base) {
            std::fprintf(stderr, "order in flight: package did not load (%s)\n", bliss_snapshot_error()); return 1;
        }
        size_t next = 0;
        u32 equal = 0;
        for (int f = 0; g_engine.current_tick() < end; ++f) {
            while (next < stream.size()) {
                std::memcpy(bliss_net_in_buffer(), stream[next].data(), stream[next].size());
                if (bliss_net_packet_in(int(stream[next].size())) < 0) break;
                ++next;
            }
            const u64 t0 = g_engine.current_tick();
            bliss_frame(16.6667);
            bliss_net_out_clear();
            for (u64 t = t0 + 1; t <= g_engine.current_tick(); ++t) {
                if (g_hash_ring_val[t % 64] != hh[t - base]) {
                    std::fprintf(stderr, "order in flight: the joiner's hash differs at tick %llu (base %llu): an order "
                                 "given before the session opened ran on the host only\n", (unsigned long long)t, (unsigned long long)base);
                    return 1;
                }
                ++equal;
            }
            if (f > 2000) { std::fprintf(stderr, "order in flight: the joiner stalled\n"); return 1; }
        }
        const i32 joiner_x = i32(g_entities.local(props[1]).pos.x.raw >> 32);
        if (joiner_x != host_x) { std::fprintf(stderr, "order in flight: prop at x %d on the joiner, %d on the host\n", joiner_x, host_x); return 1; }
        bliss_net_stop();
        std::printf("drop-in with an order in flight OK: an order given solo as the session opened ran on every peer "
                    "(prop x %d -> %d), %u joiner ticks hash-equal\n", before_x, host_x, equal);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- A DELTA JOIN (2026-11-28; docs/networking.md ▸ The package ▸ Delta) -------------------
    // The host's world as what play changed since the scene was built. The host takes its baseline
    // when the scene is built, plays on, and writes both packages; the joiner has the same baseline
    // (here: restored from its bytes, as a joiner that built the published scene has it), loads the
    // delta, and must have the host's hash at every tick. A joiner with another baseline is refused
    // cleanly, before anything is touched.
    {
        smoke_scene();
        g_mover_count = 0;                     // the smoke's movers are a static of its own, in no snapshot
        g_engine.reset_sim();
        bliss_net_baseline_take();
        const std::vector<u8> baseline = g_net_baseline;
        const std::string base_id = bliss_net_baseline_id();
        auto named = [](const char* n) -> i32 {
            for (u32 e = 1; e < g_entities.high_index(); ++e)
                if (g_entities.is_object(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), n)) return i32(e);
            return -1;
        };
        for (int f = 0; f < 90; ++f) {
            if (f % 9 == 0) bliss_cmd_game(230, named("Item 1"), f * 100, 0, 3000, 0);
            bliss_frame(16.6667);
        }
        bliss_object_destroy(named("Item 5"));                     // an object gone: everything after it shifts
        bliss_frame(16.6667);
        if (!bliss_net_host(0)) { std::fprintf(stderr, "delta join: host did not open\n"); return 1; }
        const u64 base_tick = g_engine.current_tick();
        const int nfull = bliss_net_package_write(1, 0);
        const std::vector<u8> full(bliss_net_package_ptr(), bliss_net_package_ptr() + nfull);
        const int nd = bliss_net_package_write_delta(1, 0, 1);
        const std::vector<u8> delta_pkg(bliss_net_package_ptr(), bliss_net_package_ptr() + nd);
        const bool was_delta = bliss_net_package_delta() == 1;
        const u32 raw = bliss_net_package_raw_bytes(), ops = bliss_net_package_ops_bytes();
        if (nfull <= 0 || nd <= 0 || !was_delta || nd >= nfull) {
            std::fprintf(stderr, "delta join: full %d bytes, delta %d bytes (a delta: %d)\n", nfull, nd, int(was_delta)); return 1;
        }
        std::vector<std::vector<u8>> stream;
        static u64 hh[512];
        std::memset(hh, 0, sizeof(hh));
        const u64 end = base_tick + 60;
        for (int f = 0; g_engine.current_tick() < end; ++f) {
            if (f % 7 == 0) bliss_cmd_game(230, named("Item 1"), 9000 - f * 50, 0, 1000, 0);
            const u64 t0 = g_engine.current_tick();
            bliss_frame(16.6667);
            for (u64 t = t0 + 1; t <= g_engine.current_tick(); ++t) hh[t - base_tick] = g_hash_ring_val[t % 64];
            for (int i = 0; i < bliss_net_out_count(); ++i) stream.emplace_back(bliss_net_out_ptr(i), bliss_net_out_ptr(i) + bliss_net_out_len(i));
            bliss_net_out_clear();
            if (f > 2000) { std::fprintf(stderr, "delta join: the host stalled\n"); return 1; }
        }
        const u64 host_end = g_state_hash;
        bliss_net_stop();
        // a joiner with ANOTHER baseline: refused, untouched
        scene_new("Somewhere else");
        bliss_net_baseline_take();
        const u64 before = g_state_hash;
        std::memcpy(bliss_net_package_reserve(nd), delta_pkg.data(), delta_pkg.size());
        if (bliss_net_package_load(nd) || !std::strstr(bliss_snapshot_error(), "did not build") || g_state_hash != before) {
            std::fprintf(stderr, "delta join: a joiner with another baseline was not refused cleanly (%s)\n", bliss_snapshot_error()); return 1;
        }
        // the joiner: the scene as built (the host's baseline bytes), then the delta
        std::memcpy(g_bsav, baseline.data(), baseline.size());
        if (!bliss_snapshot_restore(int(baseline.size()))) { std::fprintf(stderr, "delta join: the baseline did not restore\n"); return 1; }
        g_net_baseline = baseline; g_net_baseline_hashed = false;
        if (base_id != bliss_net_baseline_id()) { std::fprintf(stderr, "delta join: baseline ids differ\n"); return 1; }
        std::memcpy(bliss_net_package_reserve(nd), delta_pkg.data(), delta_pkg.size());
        if (!bliss_net_package_load(nd) || g_engine.current_tick() != base_tick || bliss_net_package_delta() != 1) {
            std::fprintf(stderr, "delta join: the delta did not load (%s)\n", bliss_snapshot_error()); return 1;
        }
        size_t next = 0;
        u32 equal = 0;
        for (int f = 0; g_engine.current_tick() < end; ++f) {
            while (next < stream.size()) {
                std::memcpy(bliss_net_in_buffer(), stream[next].data(), stream[next].size());
                if (bliss_net_packet_in(int(stream[next].size())) < 0) break;
                ++next;
            }
            const u64 t0 = g_engine.current_tick();
            bliss_frame(16.6667);
            bliss_net_out_clear();
            for (u64 t = t0 + 1; t <= g_engine.current_tick(); ++t) {
                if (g_hash_ring_val[t % 64] != hh[t - base_tick]) {
                    std::fprintf(stderr, "delta join: the joiner's hash differs at tick %llu\n", (unsigned long long)t); return 1;
                }
                ++equal;
            }
            if (f > 2000) { std::fprintf(stderr, "delta join: the joiner stalled\n"); return 1; }
        }
        if (g_state_hash != host_end) { std::fprintf(stderr, "delta join: the joiner ended elsewhere\n"); return 1; }
        bliss_net_stop();
        std::printf("delta join OK: a %u-byte snapshot as a %d-byte package (ops %u bytes) instead of %d whole; "
                    "%u joiner ticks hash-equal; another baseline refused untouched\n", raw, nd, ops, nfull, equal);
        bliss_net_baseline_drop();
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- CO-OP BY ROOM CODE: the build's fingerprint and the shell's account for the game ----
    // (docs/signaling.md) The fingerprint is what a join package must match, said before any
    // WebRTC: 16 hex digits, the same every time it is asked. What shell/bliss_net.js writes
    // (status, error, code, text) is what the game reads (world_net_status / _error / _room_code
    // / _error_text), and none of it touches the simulation.
    {
        const std::string fp = bliss_build_fingerprint();
        bool hex = fp.size() == 16;
        for (char ch : fp) hex = hex && std::isxdigit(static_cast<unsigned char>(ch));
        if (!hex || fp != bliss_build_fingerprint()) { std::fprintf(stderr, "room code: fingerprint \"%s\"\n", fp.c_str()); return 1; }
        const u64 h0 = g_state_hash;
        bliss_net_shell_state(2, 0);
        std::snprintf(bliss_net_shell_code_buffer(), 16, "%s", "K7QW2M");
        if (game::world_net_status() != game::NET_HOSTING || std::strcmp(game::world_net_room_code(), "K7QW2M") ||
            game::world_net_error() != game::NET_OK) { std::fprintf(stderr, "room code: the game does not see the host's code\n"); return 1; }
        bliss_net_shell_state(5, 3);
        std::snprintf(bliss_net_shell_text_buffer(), 160, "%s", "That game is full (4 players)");
        if (game::world_net_status() != game::NET_FAILED || game::world_net_error() != game::NET_ERR_FULL ||
            std::strcmp(game::world_net_error_text(), "That game is full (4 players)")) {
            std::fprintf(stderr, "room code: the game does not see the error\n"); return 1;
        }
        if (g_state_hash != h0) { std::fprintf(stderr, "room code: the shell's account moved the sim hash\n"); return 1; }
        bliss_net_shell_state(0, 0); bliss_net_shell_code_buffer()[0] = 0; bliss_net_shell_text_buffer()[0] = 0;
        std::printf("room code OK: build fingerprint %s; the shell's status, error, code and text reach the game "
                    "(world_net_status / _error / _room_code / _error_text)\n", fp.c_str());
    }

    // ---- A COMMAND ON THE WIRE: entities past 16 bits (the re-cut dense scene: 172k objects) ----------
    // Solo commands are never serialized, so only a session ever showed it: every command for a body
    // above 65,535 went to a truncated id on every peer, agreed by all, and nothing a player did worked.
    {
        const i32 ents[] = { 0, 1, 65535, 65536, 171234, 1 << 24, -1 };
        for (const i32 e : ents) {
            PendingCmd c{}; c.type = 4; c.entity = e; c.op = 120; c.x = 1500; c.y = -2; c.z = 3; c.qx = 4; c.qw = 1000;
            u8 buf[64]; const u32 n = cmd_serialize(c, buf);
            PendingCmd d{}; u32 used = 0;
            if (!cmd_deserialize(buf, n, d, &used) || used != n || d.entity != e || d.op != 120 || d.x != 1500 ||
                d.y != -2 || d.z != 3 || d.qx != 4 || d.qw != 1000) {
                std::fprintf(stderr, "command wire: a game command for entity %d came back as %d (op %d)\n", e, d.entity, int(d.op)); return 1;
            }
            PendingCmd m{}; m.type = CMD_NET_MEMBER; m.op = LockstepSession::MEMBER_JOIN; m.entity = e;
            u8 mb[8]; const u32 mn = cmd_serialize(m, mb);
            PendingCmd md{}; u32 mu = 0;
            if (mn > sizeof(mb) || !cmd_deserialize(mb, mn, md, &mu) || mu != mn || md.entity != e || md.op != m.op) {
                std::fprintf(stderr, "command wire: a membership command for %d came back as %d\n", e, md.entity); return 1;
            }
        }
        std::printf("command wire OK: game and membership commands keep entities 65536, 171234, 2^24 and -1 (32-bit ids)\n");
    }

    // ---- SESSION RULES (docs/networking.md ▸ Session rules) ---------------------------------
    // A leave carries WHY (a goodbye, a lost connection) in its command, so the host and a joiner
    // replaying the stream see the same reason at the same tick in their peer hooks. A pause holds
    // only alone (a join releases it; with a peer it is refused); a joiner may not save, the host may.
    {
        struct Seen { int slot, joined, reason; u64 tick; };
        static Seen seen[16];
        static int nseen = 0;
        struct Rules { static void peer(int slot, bool joined, unsigned long long tick) {
            if (nseen < 16) seen[nseen++] = Seen{ slot, joined ? 1 : 0, joined ? -1 : game::world_net_leave_reason(slot), tick };
        } };
        game::game_register_peer_hook(&Rules::peer);
        g_mover_count = 0;
        scene_new("Session rules");
        for (int k = 0; k < 3; ++k) {
            const i32 e = g_entities.create(EntityPool::ROOT);
            g_entities.local(e).pos = { fp::from_int(k * 3), fp_zero, fp_zero };
            g_comps.attach(u32(T_COLLIDER), e);
        }
        scene_finish();
        g_engine.reset_sim();
        for (int f = 0; f < 10; ++f) bliss_frame(16.6667);
        // the shell's save button (docs/shipping.md ▸ A page open across a release): offered with a page hook, not to a joiner
        game::game_register_page_hook([](int) {});
        if (!bliss_page_save_offered()) { std::fprintf(stderr, "rules: solo is not offered a save\n"); return 1; }
        if (game::world_net_host_paused() || !game::world_net_may_save()) { std::fprintf(stderr, "rules: solo is paused or may not save\n"); return 1; }
        if (!bliss_net_host(0)) { std::fprintf(stderr, "rules: host did not open\n"); return 1; }
        const u64 base = g_engine.current_tick();
        const int n = bliss_net_package_write(2, 0);
        const std::vector<u8> pkg(bliss_net_package_ptr(), bliss_net_package_ptr() + n);
        std::vector<std::vector<u8>> stream;
        static u64 hh[1024];
        std::memset(hh, 0, sizeof(hh));
        nseen = 0;
        const u64 end = base + 160;
        bool paused_seen = false;
        bool alone_held = false, join_released = false, shared_refused = false;
        for (int f = 0; g_engine.current_tick() < end; ++f) {
            // a peer in slot 1 comes and goes twice: once saying goodbye, once lost
            if ((f == 20 || f == 120) && !bliss_net_member(1) && !bliss_net_pending()) bliss_net_admit(1);
            if (f == 24) bliss_net_drop_reason(1, 0);
            if (f == 124) bliss_net_drop_reason(1, 1);
            // A PAUSE HOLDS ONLY ALONE: hosting with nobody joined, the hold is real...
            if (f == 16) { game::world_set_sim_paused(true); alone_held = game::world_sim_paused() && game::world_sim_hold_allowed(); }
            // ...and someone joining (admitted at f 20) releases it at that frame's start
            if (f == 21) join_released = !game::world_sim_paused();
            // with the peer in the session the host's hold is refused: its menu sits over a running world
            if (f == 22) { game::world_set_sim_paused(true); shared_refused = !game::world_sim_paused() && !game::world_sim_hold_allowed(); }
            // alone again (both visits over), a pause stops every tick
            if (f == 200) { game::world_set_sim_paused(true); paused_seen = game::world_net_host_paused(); }
            if (f == 230) game::world_set_sim_paused(false);
            const u64 t0 = g_engine.current_tick();
            bliss_frame(16.6667);
            if (((f > 16 && f < 20) || (f > 200 && f < 230)) && g_engine.current_tick() != t0) { std::fprintf(stderr, "rules: a held host ticked\n"); return 1; }
            if (f >= 20 && f < 24 && g_sim_held) { std::fprintf(stderr, "rules: the host held with a peer present (f %d)\n", f); return 1; }
            for (u64 t = t0 + 1; t <= g_engine.current_tick(); ++t) hh[t - base] = g_hash_ring_val[t % 64];
            for (int i = 0; i < bliss_net_out_count(); ++i) stream.emplace_back(bliss_net_out_ptr(i), bliss_net_out_ptr(i) + bliss_net_out_len(i));
            bliss_net_out_clear();
            if (f > 4000) { std::fprintf(stderr, "rules: the host stalled\n"); return 1; }
        }
        const std::vector<Seen> host_seen(seen, seen + nseen);
        bool reasons = host_seen.size() == 4 && host_seen[1].joined == 0 && host_seen[1].reason == game::NET_LEFT_GOODBYE &&
                       host_seen[3].joined == 0 && host_seen[3].reason == game::NET_LEFT_LOST;
        if (!reasons || !paused_seen || game::world_net_host_paused() || !game::world_net_may_save()) {
            std::fprintf(stderr, "rules: host saw %d peer events (reasons ok %d), paused flag %d\n", nseen, int(reasons), int(paused_seen)); return 1;
        }
        if (!alone_held || !join_released || !shared_refused) {
            std::fprintf(stderr, "rules: pause alone %d, released by a join %d, refused with a peer %d\n", int(alone_held), int(join_released), int(shared_refused)); return 1;
        }
        bliss_net_stop();
        // the joiner: the same events, the same reasons, the same ticks; its hold is refused
        scene_new("Elsewhere");
        std::memcpy(bliss_net_package_reserve(n), pkg.data(), pkg.size());
        if (!bliss_net_package_load(n)) { std::fprintf(stderr, "rules: package did not load (%s)\n", bliss_snapshot_error()); return 1; }
        nseen = 0;
        size_t next = 0;
        if (game::world_net_may_save()) { std::fprintf(stderr, "rules: a joiner may save the host's world\n"); return 1; }
        if (bliss_page_save_offered()) { std::fprintf(stderr, "rules: a joiner is offered a save it may not make\n"); return 1; }
        game::world_net_allow_joiner_files(true);
        const bool opted = game::world_net_may_save();
        game::world_net_allow_joiner_files(false);
        game::world_set_sim_paused(true);
        if (game::world_sim_paused() || game::world_net_host_paused()) { std::fprintf(stderr, "rules: a joiner held the session\n"); return 1; }
        bliss_net_shell_host_paused(1);                              // what its shell says when the host holds
        const bool banner = game::world_net_host_paused();
        bliss_net_shell_host_paused(0);
        for (int f = 0; g_engine.current_tick() < end; ++f) {
            while (next < stream.size()) {
                std::memcpy(bliss_net_in_buffer(), stream[next].data(), stream[next].size());
                if (bliss_net_packet_in(int(stream[next].size())) < 0) break;
                ++next;
            }
            const u64 t0 = g_engine.current_tick();
            bliss_frame(16.6667);
            bliss_net_out_clear();
            for (u64 t = t0 + 1; t <= g_engine.current_tick(); ++t)
                if (g_hash_ring_val[t % 64] != hh[t - base]) { std::fprintf(stderr, "rules: the joiner's hash differs at tick %llu\n", (unsigned long long)t); return 1; }
            if (f > 4000) { std::fprintf(stderr, "rules: the joiner stalled\n"); return 1; }
        }
        bool same = int(host_seen.size()) == nseen;
        for (int i = 0; same && i < nseen; ++i)
            same = seen[i].slot == host_seen[i].slot && seen[i].joined == host_seen[i].joined &&
                   seen[i].reason == host_seen[i].reason && seen[i].tick == host_seen[i].tick;
        if (!same || !opted || !banner) {
            std::fprintf(stderr, "rules: the joiner saw %d peer events (same as the host: %d), opt-in save %d, banner %d\n",
                         nseen, int(same), int(opted), int(banner)); return 1;
        }
        bliss_net_stop();
        std::printf("session rules OK: leaves carry their reason (goodbye at tick %llu, lost at %llu) to every peer's hook; "
                    "a pause holds only alone (the host's alone stopped every tick, a join released it, with a peer it was refused, a joiner's refused); a joiner may not save "
                    "(unless the game opts in), the host may\n",
                    (unsigned long long)host_seen[1].tick, (unsigned long long)host_seen[3].tick);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- CROSS-FEATURE: A LATE JOINER ARRIVES MID-SETTLE ---------------------
    // mp-latejoin's join package x physics-advanced's rigid bodies. The host's rack is still
    // falling into place when the package is written (most bodies awake, velocities and contacts
    // live), a peer hook drops a rigid "visitor" onto the bodies at a deterministic tick, and the
    // host's player keeps poking bodies by game command. The joiner loads the package, replays the
    // stream, and must produce the host's hash at EVERY tick, and the host's final world. Any
    // solver state kept outside the snapshot (a C++ static, a warm-start cache) fails this.
    {
        using namespace game;
        bliss_set_physics_model(1);
        static i32 xbodies[16];
        static int x_visits = 0;
        struct XJoin {
            static i32 box(const char* nm, i32 x, i32 y, i32 z, int hx, int hy, int hz) {
                const i32 e = g_entities.create(EntityPool::ROOT);
                g_entities.set_name_idx(e, g_table.add_str(nm));
                g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
                g_comps.attach(u32(T_COLLIDER), e);
                g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
                g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
                g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
                g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
                return e;
            }
            static i32 named(const char* nm) {
                for (u32 e = 0; e < g_entities.high_index(); ++e)
                    if (g_entities.alive(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), nm)) return i32(e);
                return -1;
            }
            // the host's player pokes a body (a, b, c = impulse, milli N s)
            static void cmd(int op, int e, int a, int b, int c, int, int, int, int) {
                if (op == 234 && g_entities.alive(e))
                    world_rb_add_impulse(e, { fp::from_ratio(a, 1000), fp::from_ratio(b, 1000), fp::from_ratio(c, 1000) });
            }
            // a joining peer's visitor: a rigid body made INSIDE the tick, dropped on the bodies.
            // It stays when the peer leaves (an object the peer brought, now part of the world).
            static void peer(int slot, bool joined, unsigned long long) {
                if (!joined || T_RIGIDBODY < 0 || !g_physics_model) return;
                char nm[24]; std::snprintf(nm, sizeof(nm), "Visitor %d", slot);
                const i32 e = box(nm, -200 + slot * 60, 1150, 0, 60, 60, 60);
                // ...a WEDGE: a convex hull (physics-colliders), the ramp's shape at 12 cm, so the
                // hull path and its per-scene cache are in the join test too
                if (T_CONVEXHULL >= 0) {
                    g_comps.set_field(u32(T_COLLIDER), e, 2, 3000);
                    g_comps.attach(u32(T_CONVEXHULL), e);
                    g_comps.set_field(u32(T_CONVEXHULL), e, 0, i32(g_table.add_str(
                        "-60000 -60000 -60000 60000 -60000 -60000 60000 60000 -60000"
                        " -60000 -60000 60000 60000 -60000 60000 60000 60000 60000"
                        " | 0 1 2, 3 5 4, 0 3 4 1, 1 4 5 2, 0 2 5 3")));
                }
                g_comps.attach(u32(T_RIGIDBODY), e);
                g_comps.set_field(u32(T_RIGIDBODY), e, 0, 1500);
                ++x_visits;
            }
        };
        game_register_cmd_range(234, 235, &XJoin::cmd);
        game_register_peer_hook(&XJoin::peer);

        scene_new("Late rack");
        XJoin::box("Floor", 0, -50, 0, 2000, 50, 2000);
        XJoin::box("Rack", 0, 300, 0, 500, 10, 150);
        XJoin::box("Side L", -510, 500, 0, 10, 500, 150);
        XJoin::box("Side R", 510, 500, 0, 10, 500, 150);
        XJoin::box("Back", 0, 500, -160, 520, 500, 10);
        {
            Pcg32 rng; rng.seed(91, 7);
            for (int k = 0; k < 16; ++k) {
                char nm[24]; std::snprintf(nm, sizeof(nm), "Late body %d", k);
                // one draw a statement (argument order is unspecified: decisions.md)
                const int x = -400 + (k % 8) * 100 + int(rng.next_bounded(21)) - 10;
                const int y = 450 + (k / 8) * 260 + int(rng.next_bounded(41));
                const int mass = 350 + int(rng.next_bounded(300));
                xbodies[k] = XJoin::box(nm, x, y, 0, 30, 110, 80);    // dropped onto the rack, a row on a row
                g_comps.attach(u32(T_RIGIDBODY), xbodies[k]);
                g_comps.set_field(u32(T_RIGIDBODY), xbodies[k], 0, mass);
            }
        }
        scene_finish();
        g_engine.reset_sim();
        auto awake = [&]() { int n = 0; for (int k = 0; k < 16; ++k) n += world_rb_asleep(xbodies[k]) ? 0 : 1; return n; };
        for (int f = 0; f < 8; ++f) bliss_frame(16.6667);     // a tick in: everything falling

        bliss_set_net_input_delay(2);
        const u64 opened_at = g_engine.current_tick();
        if (!bliss_net_host(0)) { std::fprintf(stderr, "late join x physics: host did not open\n"); return 1; }
        static std::vector<std::vector<u8>> xsent;
        static u64 xhash[4096];
        std::memset(xhash, 0, sizeof(xhash));
        std::vector<u8> pkg;
        u64 base = 0;
        int awake_at_join = 0, f = 0;
        const u64 end_tick = opened_at + 160;
        while (g_engine.current_tick() < end_tick) {
            ++f;
            if (pkg.empty() && g_engine.current_tick() >= opened_at + 2) {
                const int n = bliss_net_package_write(3, 0);
                if (n <= 0) { std::fprintf(stderr, "late join x physics: package write failed\n"); return 1; }
                pkg.assign(bliss_net_package_ptr(), bliss_net_package_ptr() + n);
                base = g_engine.current_tick();
                awake_at_join = awake();
            }
            if (f == 30 && !bliss_net_member(1)) bliss_net_admit(1);   // the visitor drops in...
            if (f == 34) bliss_net_drop(1);                            // ...its peer vanishes, the body stays
            if (f > 40 && f % 23 == 0) {
                const int k = (f / 23) % 16;
                bliss_cmd_game(234, xbodies[k], (k % 3 - 1) * 400, 300, 0, 0);
            }
            const u64 before = g_engine.current_tick();
            bliss_frame(16.6667);
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) xhash[t] = g_hash_ring_val[t % 64];
            if (!pkg.empty())
                for (int i = 0; i < bliss_net_out_count(); ++i)
                    xsent.emplace_back(bliss_net_out_ptr(i), bliss_net_out_ptr(i) + bliss_net_out_len(i));
            bliss_net_out_clear();
            if (f > 20000) { std::fprintf(stderr, "late join x physics: the host stalled\n"); return 1; }
        }
        const u64 host_end = g_state_hash;
        const int host_visits = x_visits;
        const int awake_host_end = awake();
        auto hull_live = [&]() { for (u32 i = 0; i < g_hull_n; ++i) if (g_hull_keys[i].ok) return true; return false; };
        if (T_CONVEXHULL >= 0 && !hull_live()) {
            std::fprintf(stderr, "late join x physics: the host's visitor never became a hull\n"); return 1;
        }
        if (pkg.empty() || awake_at_join < 12 || host_visits != 1 || XJoin::named("Visitor 1") < 0) {
            std::fprintf(stderr, "late join x physics: host run (package %d, awake at join %d of 16, visits %d)\n",
                         int(!pkg.empty()), awake_at_join, host_visits); return 1;
        }
        bliss_net_stop();

        // ---- the JOINER ----
        x_visits = 0;
        scene_new("Elsewhere");
        std::memcpy(bliss_net_package_reserve(int(pkg.size())), pkg.data(), pkg.size());
        if (!bliss_net_package_load(int(pkg.size())) || g_engine.current_tick() != base) {
            std::fprintf(stderr, "late join x physics: package did not load (%s)\n", bliss_snapshot_error()); return 1;
        }
        const int awake_joiner = awake();
        if (awake_joiner != awake_at_join) {
            std::fprintf(stderr, "late join x physics: the joiner arrived with %d bodies awake, the host had %d\n",
                         awake_joiner, awake_at_join); return 1;
        }
        size_t next = 0;
        u32 compared = 0;
        int frames = 0;
        while (g_engine.current_tick() < end_tick) {
            ++frames;
            while (next < xsent.size()) {
                std::memcpy(bliss_net_in_buffer(), xsent[next].data(), xsent[next].size());
                if (bliss_net_packet_in(int(xsent[next].size())) < 0) break;
                ++next;
            }
            const u64 before = g_engine.current_tick();
            bliss_frame(16.6667);
            bliss_net_out_clear();
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) {
                const u64 h = g_hash_ring_val[t % 64];
                if (h != xhash[t]) {
                    std::fprintf(stderr, "late join x physics: joiner hash differs at tick %llu (%d after the join; %016llx vs %016llx)\n",
                                 (unsigned long long)t, int(t - base), (unsigned long long)h, (unsigned long long)xhash[t]);
                    return 1;
                }
                ++compared;
            }
            if (frames > 20000) { std::fprintf(stderr, "late join x physics: the joiner stalled\n"); return 1; }
        }
        if (T_CONVEXHULL >= 0 && !hull_live()) {
            std::fprintf(stderr, "late join x physics: the joiner's visitor never became a hull\n"); return 1;
        }
        if (g_state_hash != host_end || x_visits != 1 || awake() != awake_host_end) {
            std::fprintf(stderr, "late join x physics: joiner ended %016llx vs host %016llx (visits %d)\n",
                         (unsigned long long)g_state_hash, (unsigned long long)host_end, x_visits); return 1;
        }
        bliss_net_stop();
        bliss_set_physics_model(0);
        std::printf("late join x advanced physics OK: joined at tick %llu with %d of 16 bodies still settling "
                    "(%zu KB package), a peer's rigid hull visitor dropped on them and bodies poked by command, "
                    "%u joiner tick hashes equal the host's, final world identical\n",
                    (unsigned long long)base, awake_at_join, pkg.size() / 1024, compared);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- ROOMS x DROP-IN (docs/portals.md): co-op across portal doors ---------------------
    // Three big rooms 250 m apart in ONE scene (docs/decisions.md ▸ Regions), joined by Portal doors. Only occupied
    // rooms are awake; a dormant room's clock stops where it was. The host is in A, a second
    // player in B (two awake rooms; real peers in real browsers are e2e_regions_coop's); the
    // second goes B -> C by the engine's portal command, from the stream; a late joiner arrives
    // while B is dormant; the host carries a body A -> B (the body changes region); the peer comes
    // back C -> B. The joiner must hash like the host at every tick and end on the host's world.
    {
        using namespace game;
        static i32 rm_region[3], rm_clock[3], rm_door[4], rm_body = -1, rm_cat = -1;
        struct Regions {
            static i32 obj(const char* nm, i32 parent, int xm, int ym, int zm) {
                const i32 e = g_entities.create(parent);
                g_entities.set_name_idx(e, g_table.add_str(nm));
                g_entities.local(e).pos = { fp::from_ratio(xm, 1000), fp::from_ratio(ym, 1000), fp::from_ratio(zm, 1000) };
                return e;
            }
            static i32 named(const char* nm) {
                for (u32 e = 0; e < g_entities.high_index(); ++e)
                    if (g_entities.alive(i32(e)) && !std::strcmp(g_table.get_str(g_entities.name_idx(i32(e))), nm)) return i32(e);
                return -1;
            }
            // a GAME SYSTEM with its own pool: each room's clock creeps 1 mm a tick, unless its
            // room is dormant (world_region_frozen) — time has stopped in there
            static void tick(unsigned long long) {
                for (int r = 0; r < 3; ++r) {
                    const i32 c = rm_clock[r];
                    if (c < 0 || !g_entities.alive(c) || world_region_frozen(c)) continue;
                    world_set_pos_milli(c, world_get_pos_milli(c, 0) + 1, 0, 0);
                }
                // THE PET (a game's companion, its own motion): pads after its leader at 2 m/s on the
                // floor plane until 1.2 m away. Integer milli maths only, so every peer agrees.
                if (rm_cat >= 0 && g_entities.alive(rm_cat) && !world_region_frozen(rm_cat)) {
                    const int lead = world_follower_leader(rm_cat);
                    if (lead < 0) return;
                    const long long dx = world_get_world_pos_milli(lead, 0) - world_get_world_pos_milli(rm_cat, 0);
                    const long long dz = world_get_world_pos_milli(lead, 2) - world_get_world_pos_milli(rm_cat, 2);
                    const long long d2 = dx * dx + dz * dz;
                    long long len = (long long)std::sqrt(double(d2));   // a guess, corrected exactly
                    while (len > 0 && len * len > d2) --len;
                    while ((len + 1) * (len + 1) <= d2) ++len;
                    const long long step = 2000 / world_sim_hz(), stop = 1200;
                    if (len <= stop) return;
                    const long long go = len - stop < step ? len - stop : step;
                    world_set_world_pos_milli(rm_cat, int(world_get_world_pos_milli(rm_cat, 0) + dx * go / len),
                                              world_get_world_pos_milli(rm_cat, 1),
                                              int(world_get_world_pos_milli(rm_cat, 2) + dz * go / len));
                }
            }
        };
        for (int r = 0; r < 3; ++r) rm_region[r] = rm_clock[r] = -1;
        game_register_sim_tick(&Regions::tick);

        scene_new("Regions");
        static const char* const RN[3] = { "Region A", "Region B", "Region C" };
        for (int r = 0; r < 3; ++r) {
            rm_region[r] = Regions::obj(RN[r], EntityPool::ROOT, r * 250000, 0, 0);
            g_comps.attach(u32(T_REGION), rm_region[r]);
            g_comps.set_field(u32(T_REGION), rm_region[r], 4, 12000);   // a 24 x 10 x 24 m room
            g_comps.set_field(u32(T_REGION), rm_region[r], 6, 12000);
            char nm[24]; std::snprintf(nm, sizeof(nm), "Clock %c", 'A' + r);
            rm_clock[r] = Regions::obj(nm, rm_region[r], 0, 3000, 0);
            // each room's acoustics: A parametric, B a longer tail, C an authored impulse
            g_comps.attach(u32(T_REVERB), rm_region[r]);
            g_comps.set_field(u32(T_REVERB), rm_region[r], 2, 800 + r * 1200);
            if (r == 2) g_comps.set_field(u32(T_REVERB), rm_region[r], 0, i32(g_table.add_str("ir_vault")));
        }
        // a carrel inside A with its own (smaller) zone: it wins where it holds the ears
        const i32 carrel = Regions::obj("Carrel", rm_region[0], -8000, 1500, -8000);
        g_comps.attach(u32(T_REVERB), carrel);
        g_comps.set_field(u32(T_REVERB), carrel, 5, 1500); g_comps.set_field(u32(T_REVERB), carrel, 6, 1500);
        g_comps.set_field(u32(T_REVERB), carrel, 7, 1500);
        // doors on each room's +Z wall, facing in (-Z): A<->B, B<->C
        rm_door[0] = Regions::obj("Door A to B", rm_region[0], 0, 0, 11000);
        rm_door[1] = Regions::obj("Door B to A", rm_region[1], 0, 0, 11000);
        rm_door[2] = Regions::obj("Door B to C", rm_region[1], 6000, 0, 11000);
        rm_door[3] = Regions::obj("Door C to B", rm_region[2], 0, 0, 11000);
        const int pair[4] = { 1, 0, 3, 2 };
        for (int d = 0; d < 4; ++d) {
            g_comps.attach(u32(T_PORTAL), rm_door[d]);
            g_comps.set_field(u32(T_PORTAL), rm_door[d], 0, rm_door[pair[d]]);
        }
        const i32 host = Regions::obj("Host", EntityPool::ROOT, 0, 1600, 0);
        g_comps.attach(u32(T_OCCUPANT), host);
        g_comps.attach(u32(T_LISTENER), host);
        // the host's cat, 4 m off: it walks to the host, then comes through the door with it
        rm_cat = Regions::obj("Pet", EntityPool::ROOT, 3000, 300, 3000);
        world_set_follower(rm_cat, host);
        rm_body = Regions::obj("Body", rm_region[0], 2000, 1000, 3000);
        const i32 avatar = Regions::obj("Player 2", EntityPool::ROOT, 250000, 1600, 0);
        world_region_set_occupant(avatar, true);
        scene_finish();
        g_engine.reset_sim();
        auto awake = [&](int r) { return world_region_awake(rm_region[r]); };
        auto clock = [&](int r) { return world_get_pos_milli(rm_clock[r], 0); };
        auto regions_now = [&]() { return (awake(0) ? 1 : 0) | (awake(1) ? 2 : 0) | (awake(2) ? 4 : 0); };
        for (int f = 0; f < 20; ++f) bliss_frame(16.6667);
        if (regions_now() != 3 || clock(2) != 0 || clock(0) <= 0 || clock(1) <= 0) {
            std::fprintf(stderr, "regions: A and B should be awake, C not (regions %d, clocks %d %d %d)\n",
                         regions_now(), clock(0), clock(1), clock(2)); return 1;
        }
        // the ears pick their room's zone, and a smaller zone inside it where it holds them
        if (bliss_audio_listener_region() != rm_region[0] || bliss_audio_reverb_zone() != rm_region[0]) {
            std::fprintf(stderr, "regions: listener region %d zone %d, want region A %d\n",
                         bliss_audio_listener_region(), bliss_audio_reverb_zone(), rm_region[0]); return 1;
        }
        world_set_world_pos_milli(host, -8000, 1600, -8000);
        g_entities.update_world();
        const bool carrel_ok = bliss_audio_reverb_zone() == carrel;
        world_set_world_pos_milli(host, 0, 1600, 0);
        g_entities.update_world();
        if (!carrel_ok) { std::fprintf(stderr, "regions: the carrel's zone did not win inside it\n"); return 1; }

        bliss_set_net_input_delay(2);
        if (!bliss_net_host(0)) { std::fprintf(stderr, "regions: hosting failed\n"); return 1; }
        static std::vector<std::vector<u8>> rsent;
        static u64 rhash[4096], rregions[4096];
        std::memset(rhash, 0, sizeof(rhash)); std::memset(rregions, 0, sizeof(rregions));
        std::vector<u8> pkg;
        u64 base = 0, peer_through = 0, host_through = 0, back_through = 0;
        i32 clock_b_at_join = -1;
        const u64 opened = g_engine.current_tick();
        int f = 0;
        u32 dormant_before = 0;
        bool dormant_checked = false;
        while (g_engine.current_tick() < opened + 260) {
            ++f;
            // the peer goes B -> C (the engine's own portal command, from the stream)
            if (f == 30) world_cmd_portal(avatar, rm_door[2]);
            // a late joiner, while B is dormant (its clock stopped mid-count)
            if (pkg.empty() && f >= 50 && !awake(1)) {
                const int n = bliss_net_package_write(3, 0);
                if (n > 0) {
                    pkg.assign(bliss_net_package_ptr(), bliss_net_package_ptr() + n);
                    base = g_engine.current_tick();
                    clock_b_at_join = clock(1);
                }
            }
            // a sound asked for in a dormant room is not heard (B, nobody there)
            if (f == 70 && !awake(1)) {
                dormant_before = bliss_audio_dormant_skipped();
                world_audio_play_clip("smoke_step", 0, 250000, 1000, 0);
                dormant_checked = bliss_audio_dormant_skipped() == dormant_before + 1;
            }
            // the host carries the body A -> B
            if (f == 90) { const int carried[1] = { rm_body }; world_cmd_portal(host, rm_door[0], carried, 1); }
            // and the peer comes back C -> B
            if (f == 140) world_cmd_portal(avatar, rm_door[3]);
            const u64 before = g_engine.current_tick();
            const int was = regions_now();
            bliss_frame(16.6667);
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) { rhash[t % 4096] = g_hash_ring_val[t % 64]; }
            rregions[g_engine.current_tick() % 4096] = u64(regions_now());
            if (was != regions_now()) {
                if (!peer_through && regions_now() == (1 | 4)) peer_through = g_engine.current_tick();
                if (!host_through && peer_through && regions_now() == (2 | 4)) host_through = g_engine.current_tick();
                if (!back_through && host_through && regions_now() == 2) back_through = g_engine.current_tick();
            }
            if (!pkg.empty())
                for (int i = 0; i < bliss_net_out_count(); ++i)
                    rsent.emplace_back(bliss_net_out_ptr(i), bliss_net_out_ptr(i) + bliss_net_out_len(i));
            bliss_net_out_clear();
            if (f > 5000) { std::fprintf(stderr, "regions: the host stalled\n"); return 1; }
        }
        // where things are: the peer arrived 1.6 m in front of C's door, at its height above B's
        // door, facing into C; the body went with the host and now belongs to region B
        const int ax = world_get_world_pos_milli(avatar, 0), ay = world_get_world_pos_milli(avatar, 1),
                  az = world_get_world_pos_milli(avatar, 2);
        const int hx = world_get_world_pos_milli(host, 0), hz = world_get_world_pos_milli(host, 2);
        // the cat came through with the host: 0.6 m to its right, 0.8 m behind, at its own height
        // (0.3 m), in room B — and it had walked to the host first (deterministic game motion)
        const int cx = world_get_world_pos_milli(rm_cat, 0), cy = world_get_world_pos_milli(rm_cat, 1),
                  cz = world_get_world_pos_milli(rm_cat, 2);
        if (cx != 250600 || cy != 300 || cz != 10200 || world_region_containing(rm_cat) != rm_region[1]) {
            std::fprintf(stderr, "regions: the cat is at %d %d %d (region %d), want 250600 300 10200 in B\n",
                         cx, cy, cz, world_region_containing(rm_cat)); return 1;
        }
        const int bx = world_get_world_pos_milli(rm_body, 0), bz = world_get_world_pos_milli(rm_body, 2);
        if (!peer_through || !host_through || !back_through) {
            std::fprintf(stderr, "regions: transitions (peer %llu host %llu back %llu, regions now %d)\n",
                         (unsigned long long)peer_through, (unsigned long long)host_through,
                         (unsigned long long)back_through, regions_now()); return 1;
        }
        // the peer: C -> B arrives in front of "Door B to C" (6, 0, 11) of B: z = 11 - 1.6
        if (ax != 256000 || ay != 1600 || az != 9400 || hx != 250000 || hz != 9400 ||
            world_region_of(rm_body) != rm_region[1] || bx != 252000 || bz != 12400) {   // the body kept its place relative to the host: (2, -0.6, 3) from it
            std::fprintf(stderr, "regions: poses (avatar %d %d %d, host %d %d, body %d %d in region %d)\n",
                         ax, ay, az, hx, hz, bx, bz, world_region_of(rm_body)); return 1;
        }
        if (!dormant_checked) { std::fprintf(stderr, "regions: a one-shot in a dormant region was queued\n"); return 1; }
        if (bliss_audio_listener_region() != rm_region[1] || bliss_audio_reverb_zone() != rm_region[1]) {
            std::fprintf(stderr, "regions: after the door the ears are in %d (zone %d), want B %d\n",
                         bliss_audio_listener_region(), bliss_audio_reverb_zone(), rm_region[1]); return 1;
        }
        const u64 host_end = g_state_hash;
        const i32 host_clock_c = clock(2);
        bliss_net_stop();

        // ---- the JOINER --------------------------------------------------------------------
        scene_new("Elsewhere");
        std::memcpy(bliss_net_package_reserve(int(pkg.size())), pkg.data(), pkg.size());
        if (!bliss_net_package_load(int(pkg.size())) || g_engine.current_tick() != base) {
            std::fprintf(stderr, "regions: join package did not load (%s)\n", bliss_snapshot_error()); return 1;
        }
        // ids are the host's: the package carried them
        if (world_region_awake(rm_region[1]) || clock(1) != clock_b_at_join || u64(regions_now()) != rregions[base % 4096]) {
            std::fprintf(stderr, "regions: the joiner did not arrive with B dormant and its clock at %d (has %d, regions %d)\n",
                         clock_b_at_join, clock(1), regions_now()); return 1;
        }
        size_t next = 0;
        u32 compared = 0;
        int frames = 0;
        while (g_engine.current_tick() < opened + 260) {
            ++frames;
            while (next < rsent.size()) {
                std::memcpy(bliss_net_in_buffer(), rsent[next].data(), rsent[next].size());
                if (bliss_net_packet_in(int(rsent[next].size())) < 0) break;
                ++next;
            }
            const u64 before = g_engine.current_tick();
            bliss_frame(16.6667);
            bliss_net_out_clear();
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) {
                if (g_hash_ring_val[t % 64] != rhash[t % 4096]) {
                    std::fprintf(stderr, "regions: joiner hash differs at tick %llu (%d after the join)\n",
                                 (unsigned long long)t, int(t - base)); return 1;
                }
                ++compared;
            }
            if (frames > 5000) { std::fprintf(stderr, "regions: the joiner stalled\n"); return 1; }
        }
        if (g_state_hash != host_end || clock(2) != host_clock_c || world_region_of(rm_body) != rm_region[1]) {
            std::fprintf(stderr, "regions: joiner ended %016llx vs host %016llx\n",
                         (unsigned long long)g_state_hash, (unsigned long long)host_end); return 1;
        }
        bliss_net_stop();
        std::printf("regions x drop-in OK: peer B->C at tick %llu, joined at %llu with B dormant (clock held at %d), "
                    "host carried a body A->B at %llu (the body now B's), peer C->B at %llu; %u joiner hashes "
                    "equal; the host's cat walked to it and came through the door beside it; ears and reverb "
                    "zone follow the door, carrel zone wins inside it, a dormant region's one-shot dropped\n",
                    (unsigned long long)peer_through, (unsigned long long)base, clock_b_at_join,
                    (unsigned long long)host_through, (unsigned long long)back_through, compared);
        for (int r = 0; r < 3; ++r) rm_region[r] = rm_clock[r] = -1;
        rm_cat = -1;
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- REGIONS (2026-11-26, the design ruling: ONLY OCCUPIED ROOMS SIMULATE AND RENDER) -----------
    // engine/scene/region.h. Three rooms 100 m apart in one scene, a rack of twenty bodies in
    // each. What must hold: a room that goes dormant mid-settle is frozen to the bit and, woken,
    // carries on exactly as if no time had passed in it — its hash stream is the uninterrupted
    // run's, shifted by the sleep — while the room beside it never notices; the simple model's
    // contacts sleep the same way; a teleport is exact and turns the motion with it; a late
    // joiner arriving while a room sleeps agrees with the host on every tick, through portals
    // and wakes; and nothing of a dormant room is drawn, lit, shadowed, emitted, painted or heard.
    {
        using namespace game;
        bliss_set_physics_model(1);
        auto M = [](i64 milli) { return fp::from_ratio(milli, 1000); };
        static i32 regions[3], rbodies[3][20], rplayer = -1;
        static int region_events[3][2];        // [room][went dormant, woke] (CH_REGION)
        bliss_set_sim_hz(10);
        bliss_set_shadow_budget(4);
        struct RZ {
            static i32 box(const char* nm, i32 parent, int x, int y, int z, int hx, int hy, int hz, u32 yaw) {
                const i32 e = g_entities.create(parent);
                g_entities.set_name_idx(e, g_table.add_str(nm));
                g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
                g_entities.local(e).rot = q_from_axis_angle({ fp_zero, fp_one, fp_zero }, yaw);
                g_comps.attach(u32(T_COLLIDER), e);
                g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
                g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
                g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
                g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
                return e;
            }
            // a room: a Region 100 m along X per index, with the rack bliss_tests settles in it
            static void region(int r) {
                char nm[32]; std::snprintf(nm, sizeof(nm), "Region %c", 'A' + r);
                regions[r] = g_entities.create(EntityPool::ROOT);
                g_entities.set_name_idx(regions[r], g_table.add_str(nm));
                g_entities.local(regions[r]).pos = { fp::from_int(r * 100), fp_zero, fp_zero };
                g_comps.attach(u32(T_REGION), regions[r]);
                const i32 R = regions[r];
                Pcg32 rng; rng.seed(u64(42 + r), 7);
                auto jit = [&](int span) { return int(rng.next_bounded(u32(span * 2 + 1))) - span; };
                auto yaw = [&](int mdeg) { return u32(i64(mdeg) * 4294967296LL / 360000); };
                box("Floor", R, 0, -50, 0, 4000, 50, 4000, 0);
                box("Rack Low", R, 0, 300, 0, 500, 10, 150, 0);
                box("Rack High", R, 0, 800, 0, 500, 10, 150, 0);
                box("Side L", R, -510, 500, 0, 10, 500, 150, 0);
                box("Side R", R, 510, 500, 0, 10, 500, 150, 0);
                box("Back", R, 0, 500, -160, 520, 500, 10, 0);
                const int tops[2] = { 310, 810 };
                int n = 0;
                for (int s = 0; s < 2; ++s) {
                    for (int k = 0; k < 5; ++k, ++n) {
                        std::snprintf(nm, sizeof(nm), "Body %c%d", 'A' + r, n);
                        // one draw a statement: argument order is unspecified (decisions.md)
                        const int x = -420 + k * 34 + jit(2), z = jit(3), yw = jit(3000), mass = 400 + jit(150);
                        rbodies[r][n] = box(nm, R, x, tops[s] + 112, z, 15, 110, 80, yaw(yw));
                        g_comps.attach(u32(T_RIGIDBODY), rbodies[r][n]);
                        g_comps.set_field(u32(T_RIGIDBODY), rbodies[r][n], 0, mass);
                    }
                    for (int k = 0; k < 5; ++k, ++n) {
                        std::snprintf(nm, sizeof(nm), "Body %c%d", 'A' + r, n);
                        const int x = 150 + jit(4), z = jit(4), yw = jit(4000), mass = 500 + jit(200);
                        rbodies[r][n] = box(nm, R, x, tops[s] + 17 + k * 32, z, 75, 15, 105, yaw(yw));
                        g_comps.attach(u32(T_RIGIDBODY), rbodies[r][n]);
                        g_comps.set_field(u32(T_RIGIDBODY), rbodies[r][n], 0, mass);
                    }
                }
            }
            // Rooms A, B and C; the occupant stands in B. A is held awake (it is the room this
            // test puts to sleep), B is awake because someone is in it, C is dormant from the
            // first boundary because nobody is.
            static void build() {
                scene_new("Regions");
                for (int r = 0; r < 3; ++r) region(r);
                rplayer = g_entities.create(EntityPool::ROOT);
                g_entities.set_name_idx(rplayer, g_table.add_str("Player"));
                g_entities.local(rplayer).pos = { fp::from_int(100), fp_one, fp::from_ratio(1500, 1000) };
                world_region_set_occupant(rplayer, true);
                world_region_set_control(regions[0], REGION_AWAKE);
                scene_finish();
                g_engine.reset_sim();
            }
            // Everything UNDER a room (its Region excluded): every transform, active flag and
            // sim_hashed component byte, in tree order. What "the room's state" means here.
            // `contacts` false leaves out the Collider's runtime half (who it touched last tick):
            // that is not save data — a loaded save rebuilds it at its first physics pass, so a
            // dormant room loaded from a save waits with empty lists until it wakes.
            static u64 hash(i32 root, bool contacts = true) {
                u64 h = HASH_SEED;
                auto mix = [&h](u64 v) { h = (h ^ v) * 1099511628211ULL; };
                static i32 st[4096];
                u32 sp = 0;
                for (i32 c = g_entities.first_child(root); c != ENTITY_NONE; c = g_entities.next_sibling(c)) st[sp++] = c;
                while (sp) {
                    const i32 e = st[--sp];
                    mix(u64(u32(e))); mix(g_entities.active_world(e) ? 1 : 0);
                    const Transform& t = g_entities.local(e);
                    const i64 raw[7] = { t.pos.x.raw, t.pos.y.raw, t.pos.z.raw, t.rot.x.raw, t.rot.y.raw, t.rot.z.raw, t.rot.w.raw };
                    for (i64 v : raw) mix(u64(v));
                    for (u32 ty = 0; ty < g_comps.type_count(); ++ty) {
                        const ComponentTypeDef& d = g_comps.type(ty);
                        if (!d.sim_hashed) continue;
                        const u8* s = static_cast<const u8*>(g_comps.state(ty, e));
                        if (!s) continue;
                        u32 nb = (d.hashed_bytes && d.hashed_bytes < d.state_size) ? d.hashed_bytes : d.state_size;
                        if (!contacts && int(ty) == T_COLLIDER) nb = u32(offsetof(ColliderState, contact_count));
                        for (u32 b = 0; b < nb; ++b) mix(s[b]);
                    }
                    for (i32 c = g_entities.first_child(e); c != ENTITY_NONE; c = g_entities.next_sibling(c))
                        if (sp < 4096) st[sp++] = c;
                }
                return h;
            }
            static int awake(int r) { int n = 0; for (int i = 0; i < 20; ++i) n += world_rb_asleep(rbodies[r][i]) ? 0 : 1; return n; }
            static void on_region(void*, const void* p) {
                const RegionEvent& ev = *static_cast<const RegionEvent*>(p);
                for (int r = 0; r < 3; ++r) if (ev.region == regions[r]) ++region_events[r][ev.awake ? 1 : 0];
            }
        };
        static bool region_subscribed = false;
        if (!region_subscribed) { g_engine.sim_bus().subscribe(CH_REGION, &RZ::on_region, nullptr); region_subscribed = true; }
        auto tick1 = [&]() {                     // exactly one sim tick
            const u64 t0 = g_engine.current_tick();
            while (g_engine.current_tick() == t0) bliss_frame(100.0);
            return g_engine.current_tick() == t0 + 1;
        };

        // 1. THE UNINTERRUPTED RUN: room A awake throughout
        const int T0 = 3, NSLEEP = 40, MAFTER = 90;
        static u64 refA[200], refB[200], refA_nc = 0;  // refA_nc: A at T0 without its contact lists
        RZ::build();
        const u64 c_built = RZ::hash(regions[2]);
        for (int t = 1; t <= T0 + NSLEEP + MAFTER; ++t) {
            if (!tick1()) { std::fprintf(stderr, "regions: a frame ran more than one tick\n"); return 1; }
            refA[t] = RZ::hash(regions[0]); refB[t] = RZ::hash(regions[1]);
            if (t == T0) refA_nc = RZ::hash(regions[0], false);
        }
        if (RZ::hash(regions[2]) != c_built || world_region_awake(regions[2]) || !world_region_awake(regions[1]) ||
            RZ::awake(0) != 0 || RZ::awake(1) != 0) {
            std::fprintf(stderr, "regions: the reference run (C untouched %d, C awake %d, B awake %d, A/B bodies awake %d/%d)\n",
                         int(RZ::hash(regions[2]) == c_built), int(world_region_awake(regions[2])),
                         int(world_region_awake(regions[1])), RZ::awake(0), RZ::awake(1));
            return 1;
        }
        // 2. THE SAME, WITH A SLEEP: A goes dormant after tick T0, mid-settle, for NSLEEP ticks
        RZ::build();
        std::memset(region_events, 0, sizeof(region_events));
        for (int t = 1; t <= T0; ++t) tick1();
        const int awake_at_sleep = RZ::awake(0);
        if (RZ::hash(regions[0]) != refA[T0] || awake_at_sleep < 10) {
            std::fprintf(stderr, "regions: the second run is not the first before the sleep (%d bodies awake)\n", awake_at_sleep);
            return 1;
        }
        world_region_set_control(regions[0], REGION_DORMANT);
        int bodies_dormant = 0;
        for (int t = T0 + 1; t <= T0 + NSLEEP; ++t) {
            tick1();
            if (RZ::hash(regions[0]) != refA[T0]) { std::fprintf(stderr, "regions: region A changed while dormant (tick %d)\n", t); return 1; }
            if (RZ::hash(regions[1]) != refB[t]) { std::fprintf(stderr, "regions: region B noticed A's sleep (tick %d)\n", t); return 1; }
            bodies_dormant = bliss_physics_stat(0);
        }
        // what froze is in the tick hash as A's digest, taken at the boundary it went dormant
        const i64 a_digest = static_cast<const RegionState*>(g_comps.state(u32(T_REGION), regions[0]))->digest;
        if (world_region_awake(regions[0]) || !world_region_frozen(rbodies[0][0]) || world_region_frozen(rbodies[1][0]) ||
            RZ::awake(0) != awake_at_sleep || bodies_dormant != 20 || a_digest == 0) {
            std::fprintf(stderr, "regions: A asleep %d, frozen %d/%d, bodies awake %d (was %d), bodies stepped %d (want B's 20)\n",
                         int(!world_region_awake(regions[0])), int(world_region_frozen(rbodies[0][0])),
                         int(world_region_frozen(rbodies[1][0])), RZ::awake(0), awake_at_sleep, bodies_dormant);
            return 1;
        }
        world_region_set_control(regions[0], REGION_AWAKE);
        for (int k = 1; k <= MAFTER; ++k) {
            tick1();
            if (RZ::hash(regions[0]) != refA[T0 + k]) {
                std::fprintf(stderr, "regions: region A woke off the uninterrupted run (%d ticks after waking)\n", k); return 1;
            }
            if (RZ::hash(regions[1]) != refB[T0 + NSLEEP + k]) { std::fprintf(stderr, "regions: region B diverged after A woke\n"); return 1; }
        }
        if (static_cast<const RegionState*>(g_comps.state(u32(T_REGION), regions[0]))->digest != 0) {
            std::fprintf(stderr, "regions: A kept its digest after waking\n"); return 1;
        }
        if (region_events[0][0] != 1 || region_events[0][1] != 1 || region_events[2][0] != 1 || region_events[2][1] != 0 ||
            region_events[1][0] + region_events[1][1] != 0 || RZ::awake(0) != 0) {
            std::fprintf(stderr, "regions: events A %d/%d B %d/%d C %d/%d, A bodies awake %d\n", region_events[0][0], region_events[0][1],
                         region_events[1][0], region_events[1][1], region_events[2][0], region_events[2][1], RZ::awake(0));
            return 1;
        }

        // 2b. A SAVE TAKEN WHILE A SLEEPS (world_serialize: what a game keeps), laid over a freshly
        //     built world: A comes back dormant with its bodies frozen mid-fall, B where it was,
        //     and both carry on onto the same streams (the tick counter is not part of a save).
        //     Contact lists are not save data: B's come back at its first pass, A's when it wakes.
        RZ::build();
        for (int t = 1; t <= T0; ++t) tick1();
        world_region_set_control(regions[0], REGION_DORMANT);
        for (int t = T0 + 1; t <= T0 + 10; ++t) tick1();
        const int rsl = serialize_world();
        static std::vector<u8> rsave;
        rsave.assign(g_ser.begin(), g_ser.end());
        RZ::build();
        if (rsl <= 0 || !bliss_deserialize_now(rsave.data(), rsl)) {
            std::fprintf(stderr, "regions: a save taken while A slept did not load (%s)\n", g_ser_error); return 1;
        }
        if (world_region_awake(regions[0]) || world_region_control(regions[0]) != REGION_DORMANT ||
            RZ::hash(regions[0], false) != refA_nc) {
            std::fprintf(stderr, "regions: the save came back different (A awake %d, control %d, A same %d, B same %d)\n",
                         int(world_region_awake(regions[0])), world_region_control(regions[0]),
                         int(RZ::hash(regions[0], false) == refA_nc), 1);
            return 1;
        }
        for (int j = 1; j <= 5; ++j) {
            tick1();
            if (RZ::hash(regions[0], false) != refA_nc || RZ::hash(regions[1]) != refB[T0 + 10 + j]) {
                std::fprintf(stderr, "regions: the loaded save drifted while A still slept (%d)\n", j); return 1;
            }
        }
        world_region_set_control(regions[0], REGION_AWAKE);
        for (int k = 1; k <= 30; ++k) {
            tick1();
            if (RZ::hash(regions[0]) != refA[T0 + k] || RZ::hash(regions[1]) != refB[T0 + 15 + k]) {
                std::fprintf(stderr, "regions: the loaded save woke off the run (%d after)\n", k); return 1;
            }
        }

        // 3. A TELEPORT is exact: the pose lands bit for bit in the new room, the motion turns
        //    with the object, and the body arrives awake with no trajectory charged for the jump
        RZ::build();
        world_region_set_control(regions[2], REGION_AWAKE);
        for (int t = 0; t < 30; ++t) tick1();
        const i32 tb = rbodies[1][4];
        world_rb_set_velocity(tb, { fp_one, fp_zero, fp_zero });
        const Quatfp qa = g_entities.world(tb).rot;
        const Quatfp qturn = q_normalize(q_mul(q_from_axis_angle({ fp_zero, fp_one, fp_zero }, 0x40000000u), qa));
        const Vec3fp dest = { fp::from_int(201), M(1800), M(1200) };
        const bool tp = world_teleport(tb, regions[2], dest, qturn, true);
        const Vec3fp v1 = world_rb_velocity(tb);
        const RigidBodyState* tr = rigidbody_c(tb);
        const Vec3fp wpos = g_entities.world(tb).pos;
        i64 dpos = 0;
        for (i64 d : { wpos.x.raw - dest.x.raw, wpos.y.raw - dest.y.raw, wpos.z.raw - dest.z.raw }) dpos = std::max(dpos, d < 0 ? -d : d);
        const bool tp_ok = tp && world_region_of(tb) == regions[2] && dpos <= 4 && tr->has_last == 0 && tr->awake &&
                           std::llabs(v1.x.raw) < 1000 && std::llabs(v1.z.raw + fp_one.raw) < 1000 && std::llabs(v1.y.raw) < 1000 &&
                           !world_teleport(regions[2], tb, dest, qturn, false);   // into itself: refused
        tick1();
        const Vec3fp p1 = g_entities.world(tb).pos;
        if (!tp_ok || p1.z >= dest.z || p1.x.raw - dest.x.raw > M(5).raw) {
            std::fprintf(stderr, "regions: teleport (ok %d, region %d, off %lld raw, v %d,%d,%d milli, then z %d)\n", int(tp),
                         world_region_of(tb), (long long)dpos, fp_to_milli(v1.x), fp_to_milli(v1.y), fp_to_milli(v1.z), fp_to_milli(p1.z));
            return 1;
        }

        // 4. THE SIMPLE MODEL SLEEPS THE SAME WAY: a ram pushing a wall, a rider on a moving deck,
        //    contact lists and remembered positions intact through the sleep
        bliss_set_physics_model(0);
        static i32 sregion = -1;
        auto sbuild = [&]() {
            scene_new("Simple Region");
            sregion = g_entities.create(EntityPool::ROOT);
            g_comps.attach(u32(T_REGION), sregion);
            world_region_set_control(sregion, REGION_AWAKE);
            auto put = [&](i32 parent, int x, int z, int shape, int r, int hx, int hz, bool mover) {
                const i32 e = g_entities.create(parent);
                g_entities.local(e).pos = { M(x), fp_zero, M(z) };
                g_comps.attach(u32(T_COLLIDER), e);
                g_comps.set_field(u32(T_COLLIDER), e, 0, r);
                g_comps.set_field(u32(T_COLLIDER), e, 2, shape);
                g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
                g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
                if (mover) smoke_mover_add(e);
                return e;
            };
            put(sregion, 0, 0, 1000, 1000, 500, 4000, false);
            const i32 ram = put(sregion, 20000, 1000, 0, 1500, 0, 0, true);
            const i32 deck = g_entities.create(sregion);
            smoke_mover_add(deck);
            put(deck, -2000, 0, 1000, 1000, 500, 3000, false);
            const i32 rider = put(deck, 3000, 0, 0, 500, 0, 0, true);
            scene_finish();
            g_engine.reset_sim();
            smoke_move(ram, -3000, 0, 1000);
            smoke_move(deck, 30000, 0, -30000);
            smoke_move(rider, -9000, 0, 0);
        };
        static u64 sref[160];
        sbuild();
        for (int t = 1; t <= 150; ++t) { tick1(); sref[t] = RZ::hash(sregion); }
        sbuild();
        for (int t = 1; t <= 10; ++t) tick1();
        world_region_set_control(sregion, REGION_DORMANT);
        tick1();                                       // tick 11: the movers moved, physics slept
        const u64 s_frozen = RZ::hash(sregion);
        for (int t = 12; t <= 40; ++t) {
            tick1();
            if (RZ::hash(sregion) != s_frozen) { std::fprintf(stderr, "regions: the simple region changed while dormant\n"); return 1; }
        }
        world_region_set_control(sregion, REGION_AWAKE);
        for (int k = 1; k <= 100; ++k) {               // tick 40+k is the reference's 10+k
            tick1();
            if (RZ::hash(sregion) != sref[10 + k]) {
                std::fprintf(stderr, "regions: the simple region woke off its uninterrupted run (%d after)\n", k); return 1;
            }
        }
        bliss_set_physics_model(1);

        // 5. NOTHING OF A DORMANT ROOM IS PRESENTED. Two rooms in one view, each with a mesh, a
        //    sprite, three shadow-casting point lights, a particle emitter, a decal, an
        //    Environment and a looping sound; then room P goes dormant.
        scene_new("Region presentation");
        player_set_viewport(800.f, 600.f, 1.f);
        player_camera_top_down(0.f, 0.f, 12.f, 12.f);
        bliss_set_lighting_model(1);
        i32 pres[2], plight[2][3], psound[2];
        const i32 hum = i32(g_table.add_str("hum")), crate = i32(g_table.add_str("crate"));
        for (int r = 0; r < 2; ++r) {
            pres[r] = g_entities.create(EntityPool::ROOT);
            g_entities.local(pres[r]).pos = { fp::from_int(r ? 3 : -3), fp_zero, fp_zero };
            g_comps.attach(u32(T_REGION), pres[r]);
            world_region_set_control(pres[r], REGION_AWAKE);
            auto child = [&](int x, int z) {
                const i32 e = g_entities.create(pres[r]);
                g_entities.local(e).pos = { M(x), fp_zero, M(z) };
                return e;
            };
            const i32 mesh = child(0, 0);
            g_comps.attach(u32(T_MESH), mesh);
            g_comps.set_field(u32(T_MESH), mesh, 0, crate);
            const i32 spr = child(0, 500);
            g_comps.attach(u32(T_SPRITE), spr);
            g_comps.set_field(u32(T_SPRITE), spr, 5, 1000);
            for (int k = 0; k < 3; ++k) {
                plight[r][k] = child(-800 + k * 800, -800);
                g_comps.attach(u32(TYPES.point_light), plight[r][k]);
                g_comps.set_field(u32(TYPES.point_light), plight[r][k], 5, 1000);   // range 1 m
                g_comps.set_field(u32(TYPES.point_light), plight[r][k], 8, 1000);   // shadows
            }
            g_comps.attach(u32(TYPES.particle_emitter), child(0, 800));
            g_comps.attach(u32(TYPES.decal), child(500, 0));
            const i32 env = child(0, 0);
            g_comps.attach(u32(TYPES.environment), env);
            g_comps.set_field(u32(TYPES.environment), env, 7, r ? 500 : 1000);      // ambient_r
            psound[r] = child(0, 0);
            g_comps.attach(u32(T_AUDIO), psound[r]);
            g_comps.set_field(u32(T_AUDIO), psound[r], 0, hum);
            g_comps.set_field(u32(T_AUDIO), psound[r], 3, 1000);                    // loop
            g_comps.set_field(u32(T_AUDIO), psound[r], 5, 1000);                    // play on start
        }
        scene_finish();
        g_engine.reset_sim();
        auto audio_ops = [&](i32 e, float op) {
            int n = 0;
            for (int k = 0; k < bliss_audio_event_count(); ++k) {
                const float* o = bliss_audio_events() + k * bliss_audio_event_stride();
                if (int(o[0]) == e && o[8] == op) ++n;
            }
            return n;
        };
        struct Presented { int meshes, sprites, lights, shadowed, emitters, decals; float ambient; bool dormant_lit; };
        auto presented = [&]() {
            Presented p{};
            bliss_render_instances();
            p.meshes = bliss_rendered_instances();
            p.sprites = bliss_render_sprite_count();
            const float* L = bliss_render_lights(0.0);
            p.lights = bliss_render_light_count();
            for (int k = 0; k < p.lights; ++k) {
                const float* o = L + k * bliss_render_light_stride();
                if (o[0] != 0.f && o[13] >= 0.f) ++p.shadowed;
                for (int j = 0; j < 3; ++j) if (i32(o[15]) == plight[0][j]) p.dormant_lit = true;
            }
            bliss_render_emitters(16.0);
            p.emitters = bliss_render_emitter_count();
            bliss_render_decals();
            p.decals = bliss_render_decal_count();
            p.ambient = bliss_render_env()[0];
            return p;
        };
        bliss_audio_events_clear();
        tick1();
        const int started = audio_ops(psound[0], AUDIO_OP_PLAY) + audio_ops(psound[1], AUDIO_OP_PLAY);
        const Presented both = presented();
        bliss_audio_events_clear();
        world_region_set_control(pres[0], REGION_DORMANT);
        tick1();
        const int stopped = audio_ops(psound[0], AUDIO_OP_STOP), kept = audio_ops(psound[1], AUDIO_OP_STOP);
        bliss_audio_events_clear();
        bliss_audio_replay_loops();                   // the autoplay gate's re-ask skips the dormant one
        const int replayed = audio_ops(psound[0], AUDIO_OP_PLAY) + audio_ops(psound[1], AUDIO_OP_PLAY);
        const Presented one = presented();
        bliss_audio_events_clear();
        world_region_set_control(pres[0], REGION_AWAKE);
        tick1();
        const int resumed = audio_ops(psound[0], AUDIO_OP_PLAY);
        const Presented again = presented();
        const char* pwhy = nullptr;
        if (both.meshes != 2 || both.sprites != 2 || both.lights != 6 || both.shadowed != 4 || both.emitters != 2 ||
            both.decals != 2 || std::fabs(both.ambient - 0.35f) > 1e-4f || started != 2) pwhy = "with both regions awake";
        else if (one.meshes != 1 || one.sprites != 1 || one.lights != 3 || one.shadowed != 3 || one.dormant_lit ||
                 one.emitters != 1 || one.decals != 1 || std::fabs(one.ambient - 0.175f) > 1e-4f) pwhy = "with region P dormant";
        else if (stopped != 1 || kept != 0 || replayed != 1) pwhy = "the dormant region's loop was not stopped (or was replayed)";
        else if (again.meshes != 2 || again.lights != 6 || again.shadowed != 4 || resumed != 1) pwhy = "after region P woke";
        if (pwhy) {
            std::fprintf(stderr, "regions: presentation %s (meshes %d/%d/%d, sprites %d/%d, lights %d/%d/%d, shadowed %d/%d/%d, "
                         "emitters %d/%d, decals %d/%d, ambient %.3f/%.3f, audio start %d stop %d kept %d replay %d resume %d)\n",
                         pwhy, both.meshes, one.meshes, again.meshes, both.sprites, one.sprites, both.lights, one.lights,
                         again.lights, both.shadowed, one.shadowed, again.shadowed, both.emitters, one.emitters, both.decals,
                         one.decals, double(both.ambient), double(one.ambient), started, stopped, kept, replayed, resumed);
            return 1;
        }
        bliss_set_lighting_model(0);

        // 6. A LATE JOINER ARRIVES WHILE ROOM A SLEEPS MID-SETTLE, and then the occupant walks
        //    through portals by game command: a body thrown into the sleeping region (it hangs
        //    there), the player into A (A wakes, B sleeps, the body falls), then on to C (whose
        //    bodies, untouched since the scene began, finally drop). Every tick hash the joiner
        //    makes must be the host's.
        struct RJoin {
            static void cmd(int op, int e, int a, int b, int c, int d, int, int, int) {
                const Vec3fp p = { fp::from_ratio(a, 1000), fp::from_ratio(b, 1000), fp::from_ratio(c, 1000) };
                if (op == 236) world_region_set_control(e, a);
                else if (op == 237 && g_entities.alive(e)) world_teleport(e, d, p, Quatfp::identity(), true);
                else if (op == 238 && g_entities.alive(e))
                    world_teleport(e, d, p, q_from_axis_angle({ fp_zero, fp_one, fp_zero }, 0x40000000u), true);
            }
        };
        game_register_cmd_range(236, 238, &RJoin::cmd);
        RZ::build();
        for (int f = 0; f < 8; ++f) bliss_frame(16.6667);
        bliss_set_net_input_delay(2);
        const u64 ropened = g_engine.current_tick();
        if (!bliss_net_host(0)) { std::fprintf(stderr, "regions x late join: host did not open\n"); return 1; }
        static std::vector<std::vector<u8>> rsent;
        rsent.clear();
        static u64 rhash_at[4096];
        std::memset(rhash_at, 0, sizeof(rhash_at));
        std::vector<u8> rpkg;
        u64 rbase = 0;
        int rf = 0, awake_join = -1;
        const i32 thrown = rbodies[1][7];
        const u64 rend = ropened + 60;
        while (g_engine.current_tick() < rend) {
            ++rf;
            if (rf == 1) bliss_cmd_game(236, regions[0], REGION_DORMANT, 0, 0, 0);
            if (rpkg.empty() && !world_region_awake(regions[0])) {
                const int n = bliss_net_package_write(3, 0);
                if (n <= 0) { std::fprintf(stderr, "regions x late join: package write failed\n"); return 1; }
                rpkg.assign(bliss_net_package_ptr(), bliss_net_package_ptr() + n);
                rbase = g_engine.current_tick();
                awake_join = RZ::awake(0);
            }
            if (rf == 60) bliss_cmd_game(238, thrown, 1200, 1500, 900, regions[0]);
            if (rf == 90) bliss_cmd_game(236, regions[0], REGION_AUTO, 0, 0, 0);
            if (rf == 110) bliss_cmd_game(237, rplayer, 0, 1000, 1500, regions[0]);
            if (rf == 200) bliss_cmd_game(237, rplayer, 200000, 1000, 1500, -1);
            const u64 before = g_engine.current_tick();
            bliss_frame(16.6667);
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) rhash_at[t] = g_hash_ring_val[t % 64];
            if (!rpkg.empty())
                for (int i = 0; i < bliss_net_out_count(); ++i)
                    rsent.emplace_back(bliss_net_out_ptr(i), bliss_net_out_ptr(i) + bliss_net_out_len(i));
            bliss_net_out_clear();
            if (rf > 20000) { std::fprintf(stderr, "regions x late join: the host stalled\n"); return 1; }
        }
        const u64 rhost_end = g_state_hash;
        const bool host_regions_ok = !world_region_awake(regions[0]) && !world_region_awake(regions[1]) && world_region_awake(regions[2]) &&
                                   world_region_of(thrown) == regions[0] && world_region_occupants(regions[2]) == 1;
        const i64 thrown_y_end = g_entities.world(thrown).pos.y.raw;
        if (rpkg.empty() || awake_join < 5 || !host_regions_ok || thrown_y_end >= M(1500).raw) {
            std::fprintf(stderr, "regions x late join: host run (package %d, A bodies awake at join %d, regions %d, body y %d milli)\n",
                         int(!rpkg.empty()), awake_join, int(host_regions_ok), fp_to_milli(fp::from_raw(thrown_y_end)));
            return 1;
        }
        bliss_net_stop();
        scene_new("Elsewhere");
        std::memcpy(bliss_net_package_reserve(int(rpkg.size())), rpkg.data(), rpkg.size());
        if (!bliss_net_package_load(int(rpkg.size())) || g_engine.current_tick() != rbase) {
            std::fprintf(stderr, "regions x late join: package did not load (%s)\n", bliss_snapshot_error()); return 1;
        }
        if (world_region_awake(regions[0]) || RZ::awake(0) != awake_join) {
            std::fprintf(stderr, "regions x late join: the joiner arrived with A awake %d, %d bodies moving (host %d)\n",
                         int(world_region_awake(regions[0])), RZ::awake(0), awake_join);
            return 1;
        }
        size_t rnext = 0;
        u32 rcompared = 0;
        int rframes = 0;
        while (g_engine.current_tick() < rend) {
            ++rframes;
            while (rnext < rsent.size()) {
                std::memcpy(bliss_net_in_buffer(), rsent[rnext].data(), rsent[rnext].size());
                if (bliss_net_packet_in(int(rsent[rnext].size())) < 0) break;
                ++rnext;
            }
            const u64 before = g_engine.current_tick();
            bliss_frame(16.6667);
            bliss_net_out_clear();
            for (u64 t = before + 1; t <= g_engine.current_tick(); ++t) {
                if (g_hash_ring_val[t % 64] != rhash_at[t]) {
                    std::fprintf(stderr, "regions x late join: joiner hash differs at tick %llu (%d after the join)\n",
                                 (unsigned long long)t, int(t - rbase));
                    return 1;
                }
                ++rcompared;
            }
            if (rframes > 20000) { std::fprintf(stderr, "regions x late join: the joiner stalled\n"); return 1; }
        }
        if (g_state_hash != rhost_end || g_entities.world(thrown).pos.y.raw != thrown_y_end) {
            std::fprintf(stderr, "regions x late join: the joiner ended elsewhere\n"); return 1;
        }
        bliss_net_stop();
        bliss_set_physics_model(0);
        std::printf("regions OK: region A slept %d ticks mid-settle (%d of 20 bodies moving) frozen to the bit while B "
                    "ran on untouched (%d bodies stepped), then woke onto the uninterrupted run for %d ticks; a save "
                    "taken while it slept loaded dormant and woke onto the same run; the "
                    "simple model's region did the same; a teleport landed exact with its motion turned; a dormant "
                    "region drew, lit, shadowed, emitted, painted and sounded nothing (lights %d -> %d, shadow slots "
                    "%d -> %d) and its loop stopped and resumed; a late joiner arrived while A slept (%d bodies "
                    "frozen moving) and matched the host on %u ticks through a body thrown into the sleeping region "
                    "and two portal walks\n",
                    NSLEEP, awake_at_sleep, bodies_dormant, MAFTER, both.lights, one.lights, both.shadowed,
                    one.shadowed, awake_join, rcompared);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- DENSE SCALE (2026-11-26): a thousand resting bodies cost (almost) nothing; a pull wakes
    //      only what it touches (shell/physics_scale.inc)
    if (physics_scale_lane()) return 1;
    smoke_scene();
    g_engine.reset_sim();

    // ---- AUDIO IS PRESENTATION: the audio gaps (G1–G10), engine half ------------------
    // What the browser does with these is e2e_audio_gaps's; here, the promises the engine
    // makes. A fire-and-forget one-shot allocates NOTHING in the sim (no object, no
    // component, no string-table entry) and no audio call moves the tick hash; each op
    // lands in the record where the shells read it.
    {
        smoke_scene();
        g_engine.reset_sim();
        auto ev = [](u32 k, u32 f) { return g_audio_events[k * AUDIO_EVENT_FLOATS + f]; };
        // a control run, then the same run with audio calls from inside every tick
        static bool noisy = false;
        static i32 src_e = -1;
        game::game_register_sim_tick([](unsigned long long t) {
            if (!noisy) return;
            game::world_audio_play_clip("smoke_step", 0, int(t % 7) * 1000, 0, 3000, 900, 1000);
            game::world_audio_play_clip_2d("smoke_blip", 2);
            if (src_e >= 0) game::world_audio_set_volume(src_e, int(t % 1000), 50);
            game::world_audio_duck_bus(game::BUS_MUSIC, 0.4f, 120);
            static int loop_h = 0;                       // a looping clip, asked by handle
            if (t % 10 == 0) loop_h = game::world_audio_loop_clip("smoke_step", 0, 0, 0, 0, 700);
            else if (t % 10 == 5) game::world_audio_stop_clip(loop_h, 100);
            else game::world_audio_move_clip(loop_h, int(t % 10) * 500, 0, 1000);
        });
        const i32 a0 = g_entities.create(EntityPool::ROOT);
        g_comps.attach(u32(T_AUDIO), a0);
        g_comps.set_field(u32(T_AUDIO), a0, 4, 4000);        // bus: ambience (G1)
        g_comps.set_field(u32(T_AUDIO), a0, 3, 1000);        // loop
        g_comps.set_field(u32(T_AUDIO), a0, 6, 1500);        // loop_start 1.5 s (G5)
        g_comps.set_field(u32(T_AUDIO), a0, 7, 9000);        // loop_end 9 s
        g_comps.set_field(u32(T_AUDIO), a0, 11, 1000);       // rolloff (G6)
        const i32 a1 = g_entities.create(EntityPool::ROOT);
        g_comps.attach(u32(T_AUDIO), a1);
        src_e = a0;
        const u32 hi0 = g_entities.high_index(), strs0 = g_table.count();
        for (int i = 0; i < 120; ++i) { bliss_frame(16.6667); bliss_audio_events_clear(); }
        const u64 h_quiet = g_state_hash, t_quiet = g_engine.current_tick();
        // the same again with sound
        smoke_scene();
        g_engine.reset_sim();
        const i32 b0 = g_entities.create(EntityPool::ROOT);
        g_comps.attach(u32(T_AUDIO), b0);
        g_comps.set_field(u32(T_AUDIO), b0, 4, 4000);
        g_comps.set_field(u32(T_AUDIO), b0, 3, 1000);
        g_comps.set_field(u32(T_AUDIO), b0, 6, 1500);
        g_comps.set_field(u32(T_AUDIO), b0, 7, 9000);
        g_comps.set_field(u32(T_AUDIO), b0, 11, 1000);
        const i32 b1 = g_entities.create(EntityPool::ROOT);
        g_comps.attach(u32(T_AUDIO), b1);
        src_e = b0;
        noisy = true;
        u32 clips = 0;
        for (int i = 0; i < 120; ++i) {
            bliss_frame(16.6667);
            for (u32 k = 0; k < g_audio_event_count; ++k) if (ev(k, 8) == AUDIO_OP_CLIP && ev(k, 0) == -1.f) ++clips;
            bliss_audio_events_clear();
        }
        noisy = false;
        if (g_engine.current_tick() != t_quiet || g_state_hash != h_quiet) {
            std::fprintf(stderr, "audio: sound moved the sim (%016llx vs %016llx)\n",
                         (unsigned long long)g_state_hash, (unsigned long long)h_quiet); return 1;
        }
        if (g_entities.high_index() != hi0 || g_table.count() != strs0 || clips != 2 * u32(t_quiet)) {   // two a tick
            std::fprintf(stderr, "audio: one-shots allocated in the sim (objects %u→%u, strings %u→%u, %u clips)\n",
                         hi0, g_entities.high_index(), strs0, g_table.count(), clips); return 1;
        }
        // the record, op by op
        bliss_audio_events_clear();
        game::world_audio_play_clip("smoke_step", 0, 1500, 2500, -3500, 800, 1100, 2000, 40000, 1000);
        game::world_audio_play(b0);
        const int grp[2] = { b0, b1 };
        if (game::world_audio_play_group(grp, 2, 0) != 2) { std::fprintf(stderr, "audio: group did not start both\n"); return 1; }
        game::world_audio_set_volume(b0, 250, 400);
        game::world_audio_duck_bus(game::BUS_AMBIENCE, 0.25f, 300);
        // a source nobody set a volume on plays at its AUTHORED volume, not 0 (the attach
        // zero-fill once made every authored source silent)
        g_comps.set_field(u32(T_AUDIO), b1, 1, 700);
        game::world_audio_play(b1);
        const bool ok_authored = ev(6, 8) == AUDIO_OP_PLAY && ev(6, 0) == float(b1) && ev(6, 2) == 0.7f;
        const bool ok_clip = ev(0, 8) == AUDIO_OP_CLIP && ev(0, 0) == -1.f && !std::strcmp(bliss_audio_event_name(0), "smoke_step") &&
                             ev(0, 6) == 1.5f && ev(0, 10) == 2.5f && ev(0, 7) == -3.5f && ev(0, 14) == 1.f &&
                             ev(0, 15) == 2.f && ev(0, 16) == 40.f && ev(0, 17) == 1.f;
        const bool ok_play = ev(1, 8) == AUDIO_OP_PLAY && ev(1, 4) == 4.f && ev(1, 11) == 1.5f && ev(1, 12) == 9.f &&
                             ev(1, 13) == 0.f && ev(1, 17) == 1.f && bliss_audio_event_name(1)[0] == 0;
        const bool ok_group = ev(2, 13) > 0.f && ev(2, 13) == ev(3, 13) && ev(3, 0) == float(b1);
        const bool ok_vol = ev(4, 8) == AUDIO_OP_VOLUME && ev(4, 2) == 0.25f && ev(4, 9) == 0.4f;
        const bool ok_duck = ev(5, 8) == AUDIO_OP_DUCK && ev(5, 4) == float(game::BUS_AMBIENCE) && ev(5, 2) == 0.25f && ev(5, 9) == 0.3f;
        // a replay starts at the live volume, not the authored one (G2)
        bliss_audio_events_clear();
        bliss_audio_replay_loops();
        const bool ok_live = g_audio_event_count >= 1 && ev(0, 2) == 0.25f;
        if (!ok_clip || !ok_play || !ok_group || !ok_vol || !ok_duck || !ok_live || !ok_authored) {
            std::fprintf(stderr, "audio record: clip %d play %d group %d volume %d duck %d live %d authored %d\n",
                         ok_clip, ok_play, ok_group, ok_vol, ok_duck, ok_live, ok_authored); return 1;
        }
        // LOOPING CLIPS WITH A HANDLE: started, carried, re-asked and stopped by handle, filed
        // under -1 - handle; nothing in the sim; capped; forgotten with the world
        {
            auto key = [](int h) { return float(-1 - h); };
            auto find = [&](float k) { for (u32 i = 0; i < g_audio_event_count; ++i) if (ev(i, 0) == k) return int(i); return -1; };
            while (g_audio_clip_loop_count) game::world_audio_stop_clip(g_audio_clip_loops[0].handle, 0);   // the noisy run's last
            bliss_audio_events_clear();
            const u32 hiL = g_entities.high_index(), strsL = g_table.count();
            const int h1 = game::world_audio_loop_clip("smoke_step", 4, 1000, 2000, 3000, 600, 1000, 2000, 30000, 1000, 250);
            const int h2 = game::world_audio_loop_clip_2d("smoke_blip", 2, 900, 1000, 0);
            const bool ok_start = h1 > 0 && h2 > 0 && h1 != h2 && g_audio_event_count == 2 &&
                ev(0, 8) == AUDIO_OP_CLIP && ev(0, 5) == 1.f && ev(0, 0) == key(h1) &&
                !std::strcmp(bliss_audio_event_name(0), "smoke_step") && ev(0, 4) == 4.f && ev(0, 2) == 0.6f &&
                ev(0, 9) == 0.25f && ev(0, 6) == 1.f && ev(0, 10) == 2.f && ev(0, 7) == 3.f && ev(0, 14) == 1.f &&
                ev(0, 15) == 2.f && ev(0, 16) == 30.f && ev(1, 0) == key(h2) && ev(1, 5) == 1.f && ev(1, 14) == 0.f &&
                !std::strcmp(bliss_audio_event_name(1), "smoke_blip") &&
                game::world_audio_clip_playing(h1) && game::world_audio_clip_playing(h2) &&
                g_entities.high_index() == hiL && g_table.count() == strsL;
            bliss_audio_events_clear();
            game::world_audio_move_clip(h1, 4000, 2000, 3000);
            game::world_audio_move_clip(h1, 4000, 2000, 3000);   // unchanged: no record
            game::world_audio_move_clip(h2, 1, 2, 3);            // an unplaced loop: no record
            const bool ok_move = g_audio_event_count == 1 && ev(0, 8) == AUDIO_OP_MOVE && ev(0, 0) == key(h1) &&
                                 ev(0, 6) == 4.f && ev(0, 10) == 2.f && ev(0, 7) == 3.f;
            bliss_audio_events_clear();
            game::world_audio_set_clip_volume(h1, 300, 100);
            const bool ok_vol = g_audio_event_count == 1 && ev(0, 8) == AUDIO_OP_VOLUME && ev(0, 0) == key(h1) &&
                                ev(0, 2) == 0.3f && ev(0, 9) == 0.1f;
            // the autoplay gate's re-ask: both loops again, h1 where it was carried, at its live volume, no fade
            bliss_audio_events_clear();
            bliss_audio_replay_loops();
            const int r1 = find(key(h1)), r2 = find(key(h2));
            const bool ok_replay = r1 >= 0 && r2 >= 0 && ev(r1, 8) == AUDIO_OP_CLIP && ev(r1, 5) == 1.f &&
                                   ev(r1, 6) == 4.f && ev(r1, 2) == 0.3f && ev(r1, 9) == 0.f &&
                                   !std::strcmp(bliss_audio_event_name(u32(r1)), "smoke_step") &&
                                   !std::strcmp(bliss_audio_event_name(u32(r2)), "smoke_blip");
            bliss_audio_events_clear();
            game::world_audio_stop_clip(h1, 500);
            game::world_audio_stop_clip(h1, 500);                // a dead handle: nothing
            game::world_audio_stop_clip(0, 0);
            const bool ok_stop = g_audio_event_count == 1 && ev(0, 8) == AUDIO_OP_STOP && ev(0, 0) == key(h1) &&
                                 ev(0, 9) == 0.5f && !game::world_audio_clip_playing(h1) &&
                                 game::world_audio_clip_playing(h2) && g_audio_clip_loop_count == 1;
            // refused: no name, a name too long, and past the cap
            char longname[80]; std::memset(longname, 'a', 79); longname[79] = 0;
            bool ok_cap = game::world_audio_loop_clip_2d("", 0) == 0 && game::world_audio_loop_clip_2d(longname, 0) == 0;
            int started = 0;
            while (game::world_audio_loop_clip_2d("smoke_blip", 2) > 0) { ++started; bliss_audio_events_clear(); }
            ok_cap = ok_cap && started == int(AUDIO_CLIP_LOOP_CAP) - 1 && g_audio_clip_loop_count == AUDIO_CLIP_LOOP_CAP;
            bliss_audio_events_clear();
            // the world rebuilt: every handle is dead
            smoke_scene();
            g_engine.reset_sim();
            const bool ok_reset = g_audio_clip_loop_count == 0 && !game::world_audio_clip_playing(h2);
            if (!ok_start || !ok_move || !ok_vol || !ok_replay || !ok_stop || !ok_cap || !ok_reset) {
                std::fprintf(stderr, "audio loop clips: start %d move %d volume %d replay %d stop %d cap %d reset %d\n",
                             ok_start, ok_move, ok_vol, ok_replay, ok_stop, ok_cap, ok_reset); return 1;
            }
            bliss_audio_events_clear();
            std::printf("audio loop clips OK: started, carried, re-asked and stopped by handle (filed under -1 - handle), "
                        "looped from inside every tick of the noisy run with the hash unmoved, capped at %u, "
                        "forgotten with the world\n", AUDIO_CLIP_LOOP_CAP);
        }
        // ONE LONG SOUND BY ITS HANDLE: asked, told how it stands by the shell, held, taken up again from a point,
        // stopped, ended; refused past 8; forgotten with the world
        {
            using namespace game;
            auto key = [](int h) { return float(-1 - h); };
            const int a = world_audio_shot_2d("smoke_step", 3, 800, 100), b = world_audio_shot_2d("smoke_blip", 1);
            const bool ok_start = a > 0 && b > a && g_audio_event_count == 2 && ev(0, 8) == AUDIO_OP_SHOT && ev(0, 0) == key(a) &&
                ev(0, 4) == 3.f && ev(0, 2) == 0.8f && ev(0, 9) == 0.1f && !std::strcmp(bliss_audio_event_name(0), "smoke_step") &&
                !std::strcmp(bliss_audio_event_name(1), "smoke_blip") && world_audio_shot_state(a) == SHOT_WAITING;
            bliss_audio_events_clear();
            bliss_audio_shot_note(a, SHOT_SOUNDING, 2500);
            const bool ok_note = world_audio_shot_state(a) == SHOT_SOUNDING && world_audio_shot_ms(a) == 2500 && world_audio_shot_state(b) == SHOT_WAITING;
            world_audio_shot_pause(a, true, 200);
            world_audio_shot_pause(a, true, 200);                // held already: no record
            const bool ok_pause = g_audio_event_count == 1 && ev(0, 8) == AUDIO_OP_PAUSE && ev(0, 0) == key(a) && world_audio_shot_state(a) == SHOT_PAUSED;
            bliss_audio_events_clear();
            world_audio_shot_pause(a, false, 0, 1500);
            const bool ok_resume = g_audio_event_count == 1 && ev(0, 8) == AUDIO_OP_RESUME && ev(0, 11) == 1.5f && world_audio_shot_ms(a) == 1500;
            bliss_audio_events_clear();
            world_audio_shot_stop(a, 300);
            world_audio_shot_stop(a, 300);                       // dead: nothing
            const bool ok_stop = g_audio_event_count == 1 && ev(0, 8) == AUDIO_OP_STOP && ev(0, 9) == 0.3f && world_audio_shot_state(a) == SHOT_DEAD;
            bliss_audio_shot_note(b, SHOT_FAILED, 0);
            const bool ok_fail = world_audio_shot_state(b) == SHOT_FAILED;
            bliss_audio_shot_note(b, 0, 0);
            bool ok_cap = world_audio_shot_state(b) == SHOT_DEAD && world_audio_shot_2d("", 3) == 0;
            int held = 0, last = 0;
            while (const int h = world_audio_shot_2d("smoke_blip", 3)) { last = h; ++held; }
            ok_cap = ok_cap && held == int(AUDIO_SHOT_CAP);
            smoke_scene();
            g_engine.reset_sim();
            const bool ok_reset = world_audio_shot_state(last) == SHOT_DEAD;
            bliss_audio_events_clear();
            if (!ok_start || !ok_note || !ok_pause || !ok_resume || !ok_stop || !ok_fail || !ok_cap || !ok_reset) {
                std::fprintf(stderr, "audio shots: start %d note %d pause %d resume %d stop %d fail %d cap %d reset %d\n",
                             ok_start, ok_note, ok_pause, ok_resume, ok_stop, ok_fail, ok_cap, ok_reset); return 1;
            }
            std::printf("audio shots OK: one long sound by its handle, held and taken up again from a point, stopped, ended, "
                        "refused past %u, forgotten with the world\n", AUDIO_SHOT_CAP);
        }
        // the player's mix and the game's duck are different things: a ramped set is saved
        // into the mix, a duck never is
        game::world_audio_set_bus_volume(game::BUS_AMBIENCE, 0.6f, 250);
        if (game::world_audio_bus_volume(game::BUS_AMBIENCE) != 0.6f) { std::fprintf(stderr, "audio: ambience bus not in the mixer\n"); return 1; }
        bliss_audio_events_clear();
        bliss_shell_req_clear();
        std::printf("audio OK: %u fire-and-forget one-shots over 120 frames (two a tick) allocated nothing and left the "
                    "tick hash alone; clip/play/group/volume/duck records exact; ambience bus, loop points, "
                    "falloff and live volume carried\n", clips);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- PRESENTATION STRINGS NEVER MOVE THE SIM (2026-11-28) ---------------------------------
    // Two peers run the same ticks, but each draws its own UI (its own labels, fonts and images),
    // plays its own animation clips, attaches to its own sockets and swaps its own materials and
    // sprites, every frame, with names the other never uses. One of them also writes a snapshot
    // mid-run, as a host does for a late joiner's package. Between frames the sim interns new
    // strings of its own into a HASHED field (ConvexHull.points), as a room loaded mid-session
    // does. Every tick hash and every sim string index must be the same on both peers, and on a
    // third that draws nothing. Before the presentation table, a presentation name took the next
    // sim index, the hashed field held different numbers on each peer, and the hashes parted.
    {
        bliss_set_sim_hz(10);
        static u64 hs[3][61];
        static i32 sim_idx[3][7];
        static u32 sim_count[3];
        i32 last_text = -1, last_anim = -1, last_hull = -1;
        auto run = [&](int peer) -> bool {
            g_engine.reset_sim();
            world_scene_new("presentation strings");
            const int cv = bliss_ui_add(-1, UI_CANVAS), label = bliss_ui_add(cv, UI_TEXT), panel = bliss_ui_add(cv, UI_PANEL);
            const i32 mesh = bliss_object_new(-1), rider = bliss_object_new(-1), spr = bliss_object_new(-1), hull = bliss_object_new(-1);
            bliss_attach(int(u32(T_MESH)), mesh);
            bliss_attach(int(u32(T_MESH)), rider);
            bliss_attach(int(u32(T_SPRITE)), spr);
            bliss_attach(int(u32(T_CONVEXHULL)), hull);
            world_scene_finish();
            for (int t = 0; t <= 60; ++t) {
                if (peer < 2) {                      // this peer's own presentation, every frame
                    char nm[48];
                    const char P = peer ? 'B' : 'A';
                    std::snprintf(nm, sizeof(nm), "%c score %d", P, t);    g_uisys.set_text(label, nm);
                    std::snprintf(nm, sizeof(nm), "%c Font %d", P, t);     game::world_ui_set_font(label, nm);
                    std::snprintf(nm, sizeof(nm), "%c icon %d", P, t);     game::world_ui_set_image(panel, nm);
                    std::snprintf(nm, sizeof(nm), "%c clip %d", P, t);     game::world_anim_play(mesh, nm);
                    std::snprintf(nm, sizeof(nm), "SOCKET_%c%d", P, t);    game::world_attach(rider, mesh, nm);
                    std::snprintf(nm, sizeof(nm), "%c mat %d", P, t);      game::world_mesh_material(mesh, nm);
                    std::snprintf(nm, sizeof(nm), "%c frame %d", P, t);    game::world_sprite_set(spr, nm);
                    if (peer == 0 && t == 30) bliss_snapshot_write();       // a host writing a join package
                    if (t == 45) bliss_ui_sync_strings();                    // what the editor's inspector calls
                }
                if (t % 10 == 0) {                   // the sim's own new string, into hashed state
                    char nm[32]; std::snprintf(nm, sizeof(nm), "hull %d", t);
                    const i32 si = i32(g_table.add_str(nm));
                    g_comps.set_field(u32(T_CONVEXHULL), hull, 0, si);
                    sim_idx[peer][t / 10] = si;
                }
                bliss_frame(100.0);
                hs[peer][t] = g_state_hash;
            }
            sim_count[peer] = g_table.count();
            if (peer == 1) { last_text = label; last_anim = mesh; last_hull = hull; }
            return true;
        };
        run(0); run(2); run(1);                      // B last: its world is checked below
        for (int t = 0; t <= 60; ++t)
            if (hs[0][t] != hs[1][t] || hs[0][t] != hs[2][t]) {
                std::fprintf(stderr, "presentation strings: tick hashes part at frame %d (A %016llx, B %016llx, none %016llx)\n",
                             t, (unsigned long long)hs[0][t], (unsigned long long)hs[1][t], (unsigned long long)hs[2][t]);
                return 1;
            }
        for (int k = 0; k < 7; ++k)
            if (sim_idx[0][k] != sim_idx[1][k] || sim_idx[0][k] != sim_idx[2][k]) {
                std::fprintf(stderr, "presentation strings: the sim's string %d got index %d / %d / %d\n",
                             k, sim_idx[0][k], sim_idx[1][k], sim_idx[2][k]);
                return 1;
            }
        if (sim_count[0] != sim_count[1] || sim_count[0] != sim_count[2]) {
            std::fprintf(stderr, "presentation strings: the sim table holds %u / %u / %u strings\n", sim_count[0], sim_count[1], sim_count[2]);
            return 1;
        }
        // ...and every presentation name still reads back, through a snapshot and a .bsb too
        auto reads = [&](const char* when) -> bool {
            const auto* A = static_cast<const AnimatorState*>(g_comps.state(u32(T_ANIMATOR), last_anim));
            const char* font = game::world_ui_font(last_text);
            const char* clip = A ? g_table.get_str(u32(A->clip)) : "";
            if (std::strcmp(font, "B Font 60") || std::strcmp(clip, "B clip 60") ||
                std::strcmp(g_table.get_str(u32(g_comps.get_field(u32(T_CONVEXHULL), last_hull, 0))), "hull 60")) {
                std::fprintf(stderr, "presentation strings: %s, font \"%s\" clip \"%s\"\n", when, font, clip);
                return false;
            }
            return true;
        };
        if (!reads("live")) return 1;
        const u64 h_live = g_state_hash;
        const int sn = bliss_snapshot_write();
        if (sn <= 0 || !bliss_snapshot_restore(sn) || g_state_hash != h_live || !reads("after a snapshot")) {
            std::fprintf(stderr, "presentation strings: the snapshot round trip (%d bytes, hash %016llx vs %016llx)\n",
                         sn, (unsigned long long)g_state_hash, (unsigned long long)h_live);
            return 1;
        }
        const int bn = bliss_bsb_write();
        if (bn <= 0 || !bliss_bsb_load(bn)) { std::fprintf(stderr, "presentation strings: the .bsb did not write and load\n"); return 1; }
        {
            int fonts = 0;
            const u32 TT = u32(g_uisys.type_text());
            for (u32 i = 0; i < g_comps.instance_count(TT); ++i)
                if (!std::strcmp(bliss_ui_font(g_comps.instance_entity(TT, i)), "B Font 60")) ++fonts;
            if (fonts != 1) { std::fprintf(stderr, "presentation strings: after a .bsb the label's font is gone\n"); return 1; }
        }
        std::printf("presentation strings OK: two peers drawing different labels, fonts, images, clips, sockets, "
                    "materials and sprites every frame (one writing a snapshot mid-run) match a peer drawing "
                    "nothing on all 61 tick hashes and every sim string index (%u sim strings each); the names "
                    "read back live, through a snapshot and through a .bsb\n", sim_count[0]);
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- ROOM-BY-ROOM STREAMING: WHAT THE ROOMS WANT, AND THE SIM NEVER NOTICES (2026-11-28) -----
    // Three rooms in a row, A <-> B <-> C by Portals, a mesh and a clip in each, the player in A.
    // The wants list (bliss_render_asset_wants) names A's assets at priority 0 and B's (one portal
    // away) at 1, and nothing of C; once the player is in B, B's at 0 and both A's and C's at 1.
    // The same 80 ticks run twice, once asking for every streaming list each frame, once never:
    // every tick hash is the same (the lists only read), and so is the tools' room list.
    {
        bliss_set_sim_hz(10);
        static u64 hs[2][81];
        static i32 R[3], player = -1;
        auto build = [&]() {
            g_engine.reset_sim();
            scene_new("Streaming regions");
            static const char* const RN[3] = { "Stream A", "Stream B", "Stream C" };
            static const char* const MN[3] = { "mesh_a", "mesh_b", "mesh_c" };
            static const char* const CN[3] = { "clip_a", "clip_b", "clip_c" };
            i32 door[4];
            for (int r = 0; r < 3; ++r) {
                R[r] = g_entities.create(EntityPool::ROOT);
                g_entities.set_name_idx(R[r], g_table.add_str(RN[r]));
                g_entities.local(R[r]).pos = { fp::from_int(r * 100), fp_zero, fp_zero };
                g_comps.attach(u32(T_REGION), R[r]);
                g_comps.set_field(u32(T_REGION), R[r], 4, 10000);
                g_comps.set_field(u32(T_REGION), R[r], 6, 10000);
                const i32 m = g_entities.create(R[r]);
                g_comps.attach(u32(T_MESH), m);
                g_comps.set_field(u32(T_MESH), m, 0, i32(g_table.add_str(MN[r])));
                const i32 a = g_entities.create(R[r]);
                g_comps.attach(u32(T_AUDIO), a);
                g_comps.set_field(u32(T_AUDIO), a, 0, i32(g_table.add_str(CN[r])));
            }
            // A's door to B, and B's other door to C (each pair joined both ways)
            const int in_region[4] = { 0, 1, 1, 2 };
            for (int d = 0; d < 4; ++d) {
                door[d] = g_entities.create(R[in_region[d]]);
                g_entities.local(door[d]).pos = { fp::from_int(d % 2 ? -5 : 5), fp_zero, fp_zero };
            }
            const i32 pairs[2][2] = { { door[0], door[1] }, { door[2], door[3] } };
            for (const auto& pr : pairs)
                for (int k = 0; k < 2; ++k) {
                    g_comps.attach(u32(T_PORTAL), pr[k]);
                    g_comps.set_field(u32(T_PORTAL), pr[k], 0, pr[1 - k]);
                }
            player = g_entities.create(EntityPool::ROOT);
            g_comps.attach(u32(T_OCCUPANT), player);
            scene_finish();
        };
        // the list, as name -> prio, for the kinds asked
        auto wants = [&](int kind, const char* name) -> int {
            const i32* w = bliss_render_asset_wants();
            for (i32 k = 0; k < w[0]; ++k)
                if (w[3 + 3 * k] == kind && !std::strcmp(g_table.get_str(u32(w[1 + 3 * k])), name)) return w[2 + 3 * k];
            return -1;
        };
        for (int pass = 0; pass < 2; ++pass) {
            build();
            for (int t = 0; t <= 80; ++t) {
                if (t == 40) game::world_set_world_pos_milli(player, 100000, 0, 0);   // into B, the same in both passes
                if (pass == 0) {                     // every streaming list, every frame
                    bliss_render_asset_wants(); bliss_render_material_wants(); bliss_render_asset_regions();
                    bliss_render_region_links();
                    for (int r = 0; r < 3; ++r) { bliss_render_region_wanted(R[r]); bliss_render_region_will_wake(R[r]); }
                    if (t == 20) {
                        if (wants(1, "mesh_a") != 0 || wants(1, "mesh_b") != 1 || wants(1, "mesh_c") != -1 ||
                            wants(2, "clip_a") != 0 || wants(2, "clip_b") != 1 || wants(2, "clip_c") != -1 || wants(0, "mesh_a") != 0) {
                            std::fprintf(stderr, "streaming: in A the wants are mesh %d/%d/%d clip %d/%d/%d (want 0/1/-1)\n",
                                         wants(1, "mesh_a"), wants(1, "mesh_b"), wants(1, "mesh_c"),
                                         wants(2, "clip_a"), wants(2, "clip_b"), wants(2, "clip_c"));
                            return 1;
                        }
                    }
                    if (t == 70 && (wants(1, "mesh_a") != 1 || wants(1, "mesh_b") != 0 || wants(1, "mesh_c") != 1)) {
                        std::fprintf(stderr, "streaming: in B the meshes are wanted %d/%d/%d (want 1/0/1)\n",
                                     wants(1, "mesh_a"), wants(1, "mesh_b"), wants(1, "mesh_c"));
                        return 1;
                    }
                }
                bliss_frame(100.0);
                hs[pass][t] = g_state_hash;
            }
        }
        for (int t = 0; t <= 80; ++t)
            if (hs[0][t] != hs[1][t]) {
                std::fprintf(stderr, "streaming: asking for the lists moved the tick hash at frame %d\n", t);
                return 1;
            }
        const i32* l = bliss_render_region_links();
        if (l[0] != 4) { std::fprintf(stderr, "streaming: %d region links, want 4 (two doors each way)\n", l[0]); return 1; }
        std::printf("streaming OK: in A, A's mesh and clip are wanted at 0 and B's (one portal) at 1, C's not at all; "
                    "in B, B's at 0 and A's and C's at 1; 81 tick hashes identical with and without every list asked "
                    "each frame; 4 region links\n");
        smoke_scene();
        g_engine.reset_sim();
    }

    // ---- SCENE FLOW, AND WHAT SURVIVES ONE ---------------------------------
    // Three claims, each with a negative control, because all three are the
    // kind that look true until the day they are not:
    //
    //   1. the persistence store is not scene data (world_persist_*),
    //   2. an ordinary C++ static outlives a scene load — it is not a thing
    //      the engine has to provide, but it IS a thing a game relies on, and
    //      the way it breaks is a scene's own start hook resetting the record
    //      rather than anything in teardown,
    //   3. a scene can be loaded BESIDE another and unloaded again, taking its
    //      own objects and nothing else.
    //
    // Written here rather than in tests/test_main.cpp because all three are
    // about the SHELL's world — bsb_load, the persist mirror, the scene
    // registry — which is what this binary is.
    {
        // Two scenes to play with. The fixture is the base; "Manager" stands in
        // for the always-loaded scene an additive game keeps under everything.
        smoke_scene();
        static u8* base_bytes = static_cast<u8*>(std::malloc(g_bsb_cap));
        const int base_len = bliss_bsb_write();
        if (base_len <= 0) { std::fprintf(stderr, "scene: base write failed\n"); return 1; }
        std::memcpy(base_bytes, g_bsb, usize(base_len));

        scene_new("Manager");
        const i32 mroot = g_entities.create(EntityPool::ROOT);
        g_entities.set_name_idx(mroot, i32(g_table.add_str("Manager Root")));
        const i32 mkid = g_entities.create(mroot);
        g_entities.set_name_idx(mkid, i32(g_table.add_str("Manager Child")));
        scene_finish();
        static u8* mgr_bytes = static_cast<u8*>(std::malloc(g_bsb_cap));
        const int mgr_len = bliss_bsb_write();
        if (mgr_len <= 0) { std::fprintf(stderr, "scene: manager write failed\n"); return 1; }
        std::memcpy(mgr_bytes, g_bsb, usize(mgr_len));
        const int mgr_objects = 2;

        const auto load_replace = [&](const u8* b, int n, const char* id) {
            std::memcpy(g_bsb, b, usize(n));
            return bliss_bsb_load_as(n, id);
        };
        const auto load_additive = [&](const u8* b, int n, const char* id) {
            std::memcpy(g_bsb, b, usize(n));
            return bliss_bsb_load_additive(n, id);
        };

        // ---- 1. the save survives a scene load ----------------------------
        world_persist_set("smoke:profile", "coins=42;hero=pip");
        // The negative control comes FIRST, so a has() that answers yes for
        // every name — which is how this assertion would fail open — is caught
        // before the positive one can be believed.
        if (world_persist_has("smoke:never-written")) {
            std::fprintf(stderr, "persist: a slot nobody wrote reports as held\n");
            return 1;
        }
        if (!load_replace(base_bytes, base_len, "base")) {
            std::fprintf(stderr, "scene: base load failed\n"); return 1;
        }
        char pbuf[64] = {};
        if (world_persist_get("smoke:profile", pbuf, int(sizeof(pbuf))) <= 0 ||
            std::strcmp(pbuf, "coins=42;hero=pip") != 0) {
            std::fprintf(stderr, "persist: a scene load lost the store (%s)\n", pbuf);
            return 1;
        }
        // The store is enumerable, which is what lets a shell or a tool export
        // a profile without knowing whose it is. Asked while the slot still has
        // something in it, so the walk is over a store that is not empty.
        bool listed = false;
        for (int i = 0; i < world_persist_count(); ++i)
            if (std::strcmp(world_persist_name(i), "smoke:profile") == 0) listed = true;
        if (!listed) {
            std::fprintf(stderr, "persist: the store does not enumerate\n"); return 1;
        }
        // …and clearing really clears, rather than leaving the old bytes to be
        // read back after a reload.
        world_persist_clear("smoke:profile");
        if (world_persist_has("smoke:profile") ||
            world_persist_get("smoke:profile", pbuf, int(sizeof(pbuf))) != 0) {
            std::fprintf(stderr, "persist: clear did not clear\n"); return 1;
        }

        // ---- 2. a static outlives a scene ---------------------------------
        // Not an engine feature: destroying objects is not a program restart,
        // so this would be a silly thing to assert — except that a game's save
        // record is often one of these, and the way it
        // gets lost is a component's on_start assigning a fresh one. So what
        // this really pins is that nothing in the load path reaches into game
        // statics, and it is here to fail the day something does.
        static int survives = 0;
        survives = 1234;
        if (!load_replace(base_bytes, base_len, "base")) {
            std::fprintf(stderr, "scene: base reload failed\n"); return 1;
        }
        if (survives != 1234) {
            std::fprintf(stderr, "scene: a static did not survive a load\n"); return 1;
        }

        // ---- 3. additive load and unload ----------------------------------
        const int base_objects = bliss_object_count();
        if (bliss_scene_loaded_count() != 1 || !bliss_scene_is_loaded("base")) {
            std::fprintf(stderr, "scene: the registry does not hold the base\n");
            return 1;
        }
        if (!load_additive(mgr_bytes, mgr_len, "manager")) {
            std::fprintf(stderr, "scene: additive load failed\n"); return 1;
        }
        if (bliss_object_count() != base_objects + mgr_objects) {
            std::fprintf(stderr, "scene: additive load changed the count to %d, "
                         "expected %d\n", bliss_object_count(),
                         base_objects + mgr_objects);
            return 1;
        }
        if (bliss_scene_loaded_count() != 2 || !bliss_scene_is_loaded("manager")) {
            std::fprintf(stderr, "scene: the registry lost the additive scene\n");
            return 1;
        }
        // THE STRING TABLE MERGE, checked from the far end. An additive load
        // remaps every index in the incoming file into the live table; get it
        // wrong and every object arrives named after whatever occupied that
        // index in the OTHER scene, which is a bug that renders perfectly.
        int named = 0;
        for (int e = 0; e < int(ENTITY_CAP); ++e)
            if (bliss_object_alive(e) &&
                std::strcmp(bliss_object_name(e), "Manager Root") == 0) ++named;
        if (named != 1) {
            std::fprintf(stderr, "scene: %d objects named \"Manager Root\" after "
                         "an additive load, expected 1\n", named);
            return 1;
        }
        // Loading the same id twice is refused rather than silently doubled —
        // two scenes under one id could not be told apart by an unload.
        if (load_additive(mgr_bytes, mgr_len, "manager")) {
            std::fprintf(stderr, "scene: a duplicate id was accepted\n"); return 1;
        }
        if (!bliss_scene_unload("manager")) {
            std::fprintf(stderr, "scene: unload failed\n"); return 1;
        }
        if (bliss_object_count() != base_objects) {
            std::fprintf(stderr, "scene: unload left %d objects, expected %d\n",
                         bliss_object_count(), base_objects);
            return 1;
        }
        if (bliss_scene_is_loaded("manager") || bliss_scene_loaded_count() != 1) {
            std::fprintf(stderr, "scene: the registry still holds an unloaded "
                         "scene\n");
            return 1;
        }
        // Unloading what is not loaded says so rather than doing something.
        if (bliss_scene_unload("manager")) {
            std::fprintf(stderr, "scene: unloading nothing reported success\n");
            return 1;
        }

        // ---- 3b. it does not leak, over many cycles ------------------------
        // The worry a merged string table earns: navigate menu to shop to menu
        // to shop for an hour and the table fills. DataTable::add deduplicates
        // by content, so the second cycle adds nothing; this is what says so.
        const u32 table_after_first = g_table.count();
        for (int cycle = 0; cycle < 32; ++cycle) {
            if (!load_additive(mgr_bytes, mgr_len, "manager") ||
                bliss_object_count() != base_objects + mgr_objects ||
                !bliss_scene_unload("manager") ||
                bliss_object_count() != base_objects) {
                std::fprintf(stderr, "scene: load/unload cycle %d diverged\n", cycle);
                return 1;
            }
        }
        if (g_table.count() != table_after_first) {
            std::fprintf(stderr, "scene: the string table grew from %u to %u over "
                         "32 load/unload cycles\n", table_after_first, g_table.count());
            return 1;
        }

        // ---- 3c. a snapshot carries the registry ---------------------------
        // a snapshot is an exact machine copy; before this pass it restored the
        // composed world and left the engine believing nothing was loaded, so
        // the next unload found no scene under that id and quietly did nothing.
        if (!load_additive(mgr_bytes, mgr_len, "manager")) {
            std::fprintf(stderr, "scene: additive load before save failed\n");
            return 1;
        }
        const int save_len = bliss_snapshot_write();
        if (save_len <= 0) { std::fprintf(stderr, "scene: save failed\n"); return 1; }
        static u8* snap = static_cast<u8*>(std::malloc(g_bsav_cap));
        std::memcpy(snap, g_bsav, usize(save_len));
        if (!load_replace(base_bytes, base_len, "base")) {
            std::fprintf(stderr, "scene: reload before restore failed\n"); return 1;
        }
        std::memcpy(g_bsav, snap, usize(save_len));
        if (!bliss_snapshot_restore(save_len)) {
            std::fprintf(stderr, "scene: restore failed\n"); return 1;
        }
        if (!bliss_scene_is_loaded("manager") || bliss_scene_loaded_count() != 2) {
            std::fprintf(stderr, "scene: a restored snapshot forgot what was "
                         "loaded\n");
            return 1;
        }
        if (!bliss_scene_unload("manager") ||
            bliss_object_count() != base_objects) {
            std::fprintf(stderr, "scene: a restored scene could not be unloaded\n");
            return 1;
        }
        std::printf("scene flow OK: persist survives a load (and clears, and "
                    "enumerates), a static survives, additive load/unload is "
                    "exact over 33 cycles with no table growth, and a snapshot "
                    "restores the registry\n");
        smoke_scene();
        g_engine.reset_sim();
    }

    double ms = bliss_benchmark(2000);
    (void)ms;

    // ---- CAMERAS: each client looks through its own (world_camera_for_player / _follow) -------
    // Two player cameras in one world, as every peer simulates them; a client follows the one
    // its local player owns, and its view is that object's pose. Nothing about it is hashed.
    {
        world_scene_new("camera_probe");
        player_set_viewport(1280.f, 720.f, 1.f);
        i32 cams[2];
        for (int p = 0; p < 2; ++p) {
            cams[p] = bliss_object_new(-1);
            bliss_attach(T_CAMERA, cams[p]);
            g_comps.set_field(u32(T_CAMERA), cams[p], 0, 1000);           // enabled
            g_comps.set_field(u32(T_CAMERA), cams[p], 1, p * 1000);       // player p
            world_set_pos_milli(cams[p], p ? -4000 : 4000, 1600, 10000);
        }
        // player 1's camera turned 90 degrees about +Y: its front (-Z) becomes -X
        bliss_object_set_rot_milli(cams[1], 0, 707, 0, 707);
        world_scene_finish();
        g_entities.update_world();
        if (world_local_player() != 0 || world_player_count() != 1 ||
            world_camera_for_player(0) != cams[0] || world_camera_for_player(1) != cams[1] ||
            world_camera_for_player(2) != -1) { std::fprintf(stderr, "cameras: player lookup wrong\n"); return 1; }
        auto near_eq = [](float a, float b) { return std::fabs(a - b) < 0.01f; };
        // this client is player 1: it looks through player 1's camera
        world_camera_follow(world_camera_for_player(1));
        const float* eye = player_eye(); const float* fw = player_camera_basis() + 6;
        if (world_camera_followed() != cams[1] || !near_eq(eye[0], -4.f) || !near_eq(eye[1], 1.6f) || !near_eq(eye[2], 10.f) ||
            !near_eq(fw[0], -1.f) || !near_eq(fw[2], 0.f)) {
            std::fprintf(stderr, "cameras: the view is not camera 1's pose (eye %.2f %.2f %.2f fwd %.2f %.2f %.2f)\n",
                         double(eye[0]), double(eye[1]), double(eye[2]), double(fw[0]), double(fw[1]), double(fw[2]));
            return 1;
        }
        // switching is following another; a disabled camera is nobody's
        world_camera_follow(world_camera_for_player(0));
        if (!near_eq(player_eye()[0], 4.f) || !near_eq(player_camera_basis()[8], -1.f)) { std::fprintf(stderr, "cameras: switch failed\n"); return 1; }
        g_comps.set_field(u32(T_CAMERA), cams[0], 0, 0);
        if (world_camera_for_player(0) != -1) { std::fprintf(stderr, "cameras: a disabled camera was offered\n"); return 1; }
        // frames run while following (the frame-purity guard above covers the run)
        for (int i = 0; i < 3; ++i) bliss_frame(16.6667);
        // a session says who this client is
        if (bliss_net_start(2, 1, 2)) {
            const bool ok = world_local_player() == 1 && world_player_count() == 2;
            bliss_net_stop();
            if (!ok) { std::fprintf(stderr, "cameras: the session's local player is not reported\n"); return 1; }
        }
        // THE LENS: a followed camera's fov / near / far are the view's; 0 inherits; a broken
        // pair falls back to the project's; and none of it is simulation
        {
            world_camera_follow(cams[1]);
            const float fov0 = player_camera_fov_y();
            const u64 sim0 = g_comps.hash(1469598103934665603ULL);
            if (!world_camera_set_lens(cams[1], 90.f, 0.1f, 100.f)) { std::fprintf(stderr, "lens: refused\n"); return 1; }
            const float fov = player_camera_fov_y();
            float lf, ln, lfar;
            world_camera_lens(cams[1], &lf, &ln, &lfar);
            // the near/far planes in the matrix: z_ndc(d) = (f+n)/(f-n) - 2fn/((f-n) d) is -1 at n
            auto ndc = [&](float d) {
                const float* e = player_eye(); const float* f = player_camera_basis() + 6;
                const float p[3] = { e[0] + f[0] * d, e[1] + f[1] * d, e[2] + f[2] * d };
                const float* v = player_vp();
                const float z = v[2] * p[0] + v[6] * p[1] + v[10] * p[2] + v[14];
                const float w = v[3] * p[0] + v[7] * p[1] + v[11] * p[2] + v[15];
                return z / w;
            };
            if (std::fabs(fov - 3.14159265f / 2.f) > 1e-4f || lf != 90.f || std::fabs(ln - 0.1f) > 1e-4f || lfar != 100.f ||
                !(ndc(0.11f) > -1.f) || !(ndc(0.09f) < -1.f) || !(ndc(99.f) < 1.f) || !(ndc(101.f) > 1.f)) {
                std::fprintf(stderr, "lens: the followed camera's lens is not the view's (fov %.3f)\n", double(fov)); return 1;
            }
            if (g_comps.hash(1469598103934665603ULL) != sim0) { std::fprintf(stderr, "lens: the lens moved the sim hash\n"); return 1; }
            world_camera_set_lens(cams[1], 0.f, 0.f, 0.f);                   // inherit again
            if (std::fabs(player_camera_fov_y() - fov0) > 1e-6f || !(ndc(0.99f) < -1.f)) { std::fprintf(stderr, "lens: 0 did not inherit\n"); return 1; }
            world_camera_set_lens(cams[1], 0.f, 5.f, 6.f);                   // far < 2 x near: the project's planes
            if (!(ndc(1.01f) > -1.f)) { std::fprintf(stderr, "lens: a broken pair was used\n"); return 1; }
            world_camera_set_lens(cams[1], 0.f, 0.f, 0.f);
            world_camera_follow(-1);                                          // unfollowed: the player layer's 50 degrees
            if (std::fabs(player_camera_fov_y() - fov0) > 1e-6f) { std::fprintf(stderr, "lens: the default fov moved\n"); return 1; }
        }
        // authoring takes the view back; so does the object going away
        world_camera_follow(cams[1]);
        bliss_set_authoring(1);
        const bool dropped = world_camera_followed() == -1;
        bliss_set_authoring(0);
        world_camera_follow(cams[1]);
        bliss_object_destroy(cams[1]);
        if (!dropped || world_camera_followed() != -1) { std::fprintf(stderr, "cameras: follow outlived authoring / the object\n"); return 1; }
        world_camera_follow(-1);
        std::printf("cameras OK: two player cameras, each client follows its own (pose = the object's), "
                    "switching, disabled cameras skipped, the session's local player, each camera's own lens "
                    "(fov/near/far, 0 inherits, outside the sim hash), dropped on authoring and on destroy\n");
    }

    // PRESENTATION NEVER MOVED THE SIMULATION, over every frame this harness
    // just ran — the fixtures, the physics lanes and the benchmark.
    // Checked builds hash the sim either side of each display-rate pass and
    // latch a violation (engine/scene/components.h); this is where the whole
    // run's answer is read. tests/test_main.cpp proves the guard itself fires;
    // this proves the run it guards is clean.
    if (bliss_frame_hook_violation()) {
        std::fprintf(stderr, "on_frame moved the sim hash during the smoke run "
                             "— a presentation callback is writing simulation "
                             "state\n");
        return 1;
    }
    std::printf("on_frame OK: %d display frames of presentation, sim hash "
                "untouched throughout\n", int(bliss_frame_number()));

    // ---- THE CLIP PLANES (player_set_clip; project.json "camera") -------------
    // The matrix is OpenGL-convention (clip z -w..w); the WebGL2 path uses it as it is and the
    // WebGPU path remaps z to (z + w) / 2 (shell/rhi_webgpu.js). Both are checked here from the
    // matrix the renderers are handed, at the defaults and at a 5 cm near plane, with the depth
    // a 24-bit buffer would store.
    {
        player_set_viewport(1280.f, 720.f, 1.f);
        auto clipz = [](float d, float* gl, float* gpu) {
            // a point d in front of the eye, on the view axis
            const float* e = player_eye();
            const float* f = player_camera_basis() + 6;
            const float p[3] = { e[0] + f[0] * d, e[1] + f[1] * d, e[2] + f[2] * d };
            const float* m = player_vp();
            const float z = m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14];
            const float w = m[3] * p[0] + m[7] * p[1] + m[11] * p[2] + m[15];
            *gl = z / w;                          // in -1..1 = drawn (WebGL2)
            *gpu = 0.5f * (z + w) / w;            // in 0..1 = drawn (WebGPU, after the remap)
        };
        auto drawn = [&](float d) { float a, b; clipz(d, &a, &b); return a >= -1.f && a <= 1.f && b >= 0.f && b <= 1.f; };
        player_camera_look_at(0.f, 1.6f, 0.f, 0.f, 0.f, 0.5f);
        player_camera_apply();
        if (player_camera_near() != 1.f || player_camera_far() != 9000.f) { std::fprintf(stderr, "clip: defaults moved\n"); return 1; }
        // at the defaults: 1.5 in front is drawn (the WebGPU path used to cut everything under ~2),
        // 0.5 is not
        if (!drawn(1.5f) || drawn(0.5f)) { std::fprintf(stderr, "clip: default near plane wrong\n"); return 1; }
        // refusals leave the planes alone
        if (player_set_clip(0.f, 100.f) || player_set_clip(1.f, 1.5f) || player_set_clip(-1.f, 10.f) ||
            player_camera_near() != 1.f) { std::fprintf(stderr, "clip: a bad plane was accepted\n"); return 1; }
        // a first-person game in metres: 5 cm near, 500 m far
        if (!player_set_clip(0.05f, 500.f)) { std::fprintf(stderr, "clip: 0.05/500 refused\n"); return 1; }
        player_camera_look_at(0.f, 1.6f, 0.f, 0.f, 0.f, 0.05f);   // the eye may now sit 5 cm from its target
        player_camera_apply();
        if (!drawn(0.06f) || drawn(0.04f) || !drawn(499.f) || drawn(501.f)) {
            std::fprintf(stderr, "clip: 0.05 m near plane wrong\n"); return 1;
        }
        // DEPTH PRECISION at 5 cm: what a 24-bit buffer stores for two surfaces 5 mm apart at 10 m
        // and 1 cm apart at 30 m must differ
        auto q = [&](float d, int bits) { float a, b; clipz(d, &a, &b); return (long long)(double(b) * double((1ll << bits) - 1)); };
        if (q(10.f, 24) == q(10.005f, 24) || q(30.f, 24) == q(30.01f, 24)) {
            std::fprintf(stderr, "clip: 24-bit depth cannot separate near surfaces\n"); return 1;
        }
        // the smallest step each buffer resolves at 10 m (for the record: why the WebGL2 path is 24-bit)
        auto step = [&](float d, int bits) { float e = 0.0001f; while (q(d, bits) == q(d + e, bits) && e < 10.f) e *= 1.25f; return e; };
        const float s24 = step(10.f, 24), s16 = step(10.f, 16);
        player_set_clip(1.f, 9000.f);
        player_camera_apply();
        std::printf("camera clip OK: defaults 1/9000 (1.5 drawn, 0.5 cut, in both depth conventions), "
                    "0.05/500 draws 6 cm..499 m; depth step at 10 m: 24-bit %.2f mm, 16-bit %.1f mm\n",
                    double(s24) * 1000.0, double(s16) * 1000.0);
    }
    return 0;
}
#endif
