// THE PHYSICS ADAPTER: everything the game asks of physics, behind one interface, so the
// engine's coming ADVANCED model (rigid bodies, a hold joint, raycasts — PLAN §5.1) replaces
// the SIMPLE one without game changes.
//
// Two halves, and the line between them is the engine's own (decisions.md, raycast.h):
//   * QUERIES the hands make from the frame (what is under the crosshair) are PRESENTATION:
//     floats, this peer's camera, never hashed. A pick becomes simulation only as a command.
//   * BODY verbs are SIMULATION: called from game commands and the motion hook, fixed-point,
//     deterministic, folded into the tick hash.
//
// The Simple implementation (mm_physics_simple.cpp) works on today's engine: sphere and box
// Colliders and a positional response. Loose items are trigger colliders the game moves
// itself (they fall, flee and get pushed), a carried item is driven toward the hand, and the
// character slides along walls. The Advanced one maps the same verbs onto rigid bodies:
// hold_begin/drive/end onto the hold spring, place onto a kinematic snap and sleep, impulse
// onto an impulse, step onto nothing (the engine integrates), raycast onto its raycast.
#pragma once

#include "mm_world.h"

namespace mm {

enum QueryMask : u32 { Q_ITEMS = 1, Q_SLOTS = 2, Q_LAMPS = 4, Q_STATIC = 8, Q_USE = 16, Q_ALL = 31 };

// THE SAFE SPEED (GDD, ruled 2b44e2d): throws and possession flings stay below the physics'
// documented safe speed at 30 Hz (no tunnelling). Physics publishes the number; until then this
// conservative one. milli-METRES per second (the game scales to units).
inline constexpr i32 MM_THROW_MAX_MMS = 3500;      // physics.md: 3.5 m/s at 30 Hz
// THE CURSES' PULL AND PUSH have a terminal speed (2026-11-28, the curse stress run: attracts at 3 m
// brought books in at 40-54 m/s, and some went through the floor and out of the house). Attracts
// draws a book toward its carrier no faster than this; repels tops a book's speed away up to its
// magnitude, rather than adding it again on every push.
inline constexpr i32 MM_ATTRACT_MAX_MMS = 1500;
Vec3fp throw_capped(const Vec3fp& vel);              // vel, shortened to the safe speed

struct RayHit {
    int entity = -1;
    u32 what = 0;                // which QueryMask bit it was found by
    float x = 0, y = 0, z = 0;   // world point
    float dist = 0;
};

// AN ITEM'S OWN BOX: its body's collider (every item has one, a child: author_slice.py), the size it is drawn at. An item's
// origin is its base, so for a book lying down that is one END of it: nothing may take the origin for the middle. The half
// sizes are in the body's frame: x the thickness, y half the height, z half the width. False: no such body
struct ItemBox { int body = -1; Vec3fp half{}; };
bool item_box(int item, ItemBox* out);
// the distance from a point to the item's box (0 inside it); the origin's when it has none. Deterministic (the sim's reach)
bliss::fp item_box_distance(int item, const Vec3fp& from);

struct HoldParams {
    i32 stiffness_milli = 1000;  // 1000 = follows the hand exactly; less = lags (a heavy book)
    // A GENTLE HAND (physics, 2026-12-03: at the engine's 150 N on a 250 g book the hold pulls ~600 m/s^2, and a book
    // taken off a heap shoves its neighbours at ~4 m/s): the hold's force cap and damping, 0 = the engine's defaults
    i32 max_force_milli = 0;     // N x 1000
    i32 damping_milli = 0;       // per second x 1000
};
// what an item's hold is: a heavy thing lags (stiffness by its weight), a book-weight thing is held gently
HoldParams hold_params_for_weight(i32 weight_milli);

class PhysicsAdapter {
public:
    virtual ~PhysicsAdapter() = default;
    virtual const char* name() const = 0;

    // ---- presentation queries (floats) ----
    // Nearest thing along the ray within max_dist. `ignore` is skipped (the held item).
    virtual bool raycast(const float* origin3, const float* dir3, float max_dist, u32 mask, int ignore,
                         RayHit* out) = 0;

    // ---- simulation (fixed point) ----
    // Start of a tick's motion: the adapter may cache the static world here.
    virtual void begin_tick(u64 tick) = 0;
    // Move a character by `delta` with collide-and-slide against static geometry; returns the
    // position it ended at (does not write it).
    virtual Vec3fp move_character(int e, const Vec3fp& from, const Vec3fp& delta, fp radius) = 0;
    // the same move with the fall speed (milli units/s, as PlayerState::vy) passed in and out instead of read from
    // and written to a player: what LOCAL PREDICTION runs (presentation; mm_player.cpp) without touching the sim.
    // Null vy: no gravity, as move_character for a non-player. The simple model has no fall: it ignores vy.
    virtual Vec3fp move_character_vy(const Vec3fp& from, const Vec3fp& delta, fp radius, i32* vy) { (void)vy; return move_character(-1, from, delta, radius); }
    // Does a body fit with its feet here: its capsule clear of static geometry? (the simple model: its sphere)
    virtual bool body_fits(const Vec3fp& feet, fp radius) { return !overlaps_static(feet + Vec3fp{ fp::from_int(0), radius + milli_fp(UNITS_PER_METRE * 380), fp::from_int(0) }, radius); }
    // Would a sphere here overlap static geometry? (placing things: the seeded mess)
    virtual bool overlaps_static(const Vec3fp& centre, fp radius) = 0;
    // The distance along a unit ray to static geometry, or `max` if nothing is nearer.
    virtual fp cast_static(const Vec3fp& origin, const Vec3fp& dir_unit, fp max) = 0;
    // The carried-body joint.
    virtual void hold_begin(int body, const HoldParams& p) = 0;
    // the held body put where the hand is AT ONCE, through nothing (a thing just picked up: drawn in the hands from the first
    // frame, it must not be pulled there through what lay on it); held as before
    virtual void hold_jump(int body, const Vec3fp& at, const Quatfp& rot, const HoldParams& p) { place(body, at, rot); hold_begin(body, p); }
    virtual void rouse(int body) { (void)body; }           // a thing at rest looks again at what it rests on
    virtual void hold_drive(int body, const Vec3fp& target, const Quatfp& rot) = 0;
    virtual void hold_end(int body) = 0;                  // let go: the body is loose again
    // SHELVED (GDD, ruled 2b44e2d): put a body exactly here and make it STATIC: it snaps to the
    // slot pose, others collide with it, nothing moves it (right slot or wrong, the same). It
    // stays static until unplace: picked up, or pulled down by a curse (Possession).
    virtual void place(int body, const Vec3fp& pos, const Quatfp& rot) = 0;
    // Out of a slot: a rigid body again (Simple: nothing to do; the step skips slotted items).
    virtual void unplace(int) {}
    // Move a body instantly (recursive books, scripted returns). It stays loose.
    virtual void teleport(int body, const Vec3fp& pos, const Quatfp& rot) = 0;
    // A velocity change, milli units / s (flee, repel).
    virtual void impulse(int body, const Vec3fp& dv) = 0;
    // Its velocity now, milli units / s (what impulse adds to).
    virtual Vec3fp velocity(int body) = 0;
    // A scripted throw (possession): out of the hand, if it is held, and away at this velocity.
    virtual void throw_body(int body, const Vec3fp& vel) { hold_end(body); impulse(body, throw_capped(vel)); }
    // Once per tick, after commands: integrate what is loose.
    virtual void step(u64 tick) = 0;
};

PhysicsAdapter& physics();
// Debugging: the static body a character at `feet` would overlap, or -1 (Simple model only).
int physics_debug_blocker(const Vec3fp& feet, fp radius);
// Which model is active. Today only "simple" exists; the engine's physics_model setting will
// choose when the Advanced branch lands.
void physics_select(const char* model);

} // namespace mm
