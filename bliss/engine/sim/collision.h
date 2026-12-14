// Bliss Engine — collision detection and POSITIONAL response.
//
// This is the whole physics model, and it is deliberately small. It is NOT an
// impulse solver: there is no mass, no restitution, no friction, no velocity
// state of its own. Everything it needs it reads back out of the two positions
// the sim already has — where each object is now, and where it was at the end
// of the previous tick. That difference is the object's TRAJECTORY, and the
// trajectory is the only authority on who gives way.
//
// The rule (docs/decisions.md ▸ "Physics & collision"):
//   * A collider carries an ALLOW-OVERLAP flag.
//   * If EITHER side of a pair allows overlap, the engine reports the contact
//     (enter / stay / exit) and moves nothing. That is a trigger volume.
//   * If NEITHER does, the engine reports the contact AND separates the pair,
//     moving each object back along its OWN trajectory in proportion to how far
//     it actually moved. An object that did not move does not move now: the
//     one that drove into it backs out the whole distance. Two movers each give
//     way in proportion to their speed.
//
// Why positional and not impulse: the sim already steps positions at 10 Hz in
// fixed point. Undoing part of a step that just happened is exact, cheap, needs
// no extra state on the wire, and cannot inject energy. An impulse solver would
// need mass, a velocity field, and a tolerance for iteration counts — three new
// places for two peers to disagree. Do not add one without the design ruling.
//
// Determinism: fp32.32 throughout, integer sqrt, no floats, no libm. The caller
// supplies bodies in a fixed order and gets pairs back in that order; nothing
// here iterates a hash map or depends on address values.
#pragma once

#include "../fpmath/fp.h"
#include "../fpmath/quat.h"

namespace bliss {

// TWO SHAPES (2026-09-05, a top-down game's ask): the sphere the model was proved
// on, and an oriented BOX, because spheres cannot make a doorway. A wall is a
// box; a character, a crate and a vehicle are spheres. Sphere-sphere and
// sphere-box are exact; box-box is resolved as two bounding spheres (radius =
// |half|), which is deliberately crude: two walls never move, and a crate
// against a wall is a game that wanted a sphere crate.
enum ColliderShape : u8 { SHAPE_SPHERE = 0, SHAPE_BOX = 1 };

// A collider reduced to exactly what detection and response need.
// `pos` is the world position AFTER this tick's motion; `prev` is where the
// object WOULD be now had it not moved relative to its parent since the end of
// the previous tick, i.e. its previous LOCAL position composed with the
// parent's CURRENT transform. The difference is the object's own motion in its
// parent's frame, which is the only motion it is charged with: a character
// standing still in a moving vehicle has a zero trajectory, and the vehicle's walls,
// which moved with it, have one too. (For a root object prev is simply the
// world position at the end of the previous tick.)
struct ColliderBody {
    Vec3fp pos;
    Vec3fp prev;
    fp radius;                       // sphere radius (world-scaled)
    bool allow_overlap = false;
    i32 group = 0;                   // same nonzero group: reported, never pushed apart
    u8 shape = SHAPE_SPHERE;
    Vec3fp half = {};                // box half extents (world-scaled)
    Quatfp rot = Quatfp::identity(); // box orientation (world)
};

// The trajectory an object is charged with: zero if it has no previous
// position yet (its first tick), which is what makes a freshly spawned or
// freshly enabled collider count as stationary rather than as having flown in
// from the origin at enormous speed.
inline Vec3fp collide_trajectory(const ColliderBody& b) { return b.pos - b.prev; }

// A pair of body INDICES, a < b. Index, not entity id: this header knows
// nothing about the scene.
struct ContactPair { u32 a, b; };

// The radius a body presents to a shape that cannot see its box: the sphere
// that encloses it.
inline fp collide_bound_radius(const ColliderBody& b) {
    return b.shape == SHAPE_BOX ? fp_length(b.half) : b.radius;
}

// Closest point of box `bx` to the world point `p`, and the point expressed in
// the box's local frame. Writes both; returns true when `p` is INSIDE the box.
bool collide_box_closest(const ColliderBody& bx, const Vec3fp& p,
                         Vec3fp* local_out, Vec3fp* closest_local_out);

// Signed separation of a pair: negative when overlapping (a penetration depth),
// zero when exactly touching. This is what detection tests and what the rewind
// bisects, so the two cannot disagree.
fp collide_gap(const ColliderBody& a, const ColliderBody& b);

inline bool collide_overlapping(const ColliderBody& a, const ColliderBody& b) {
    return collide_gap(a, b).raw < 0;
}

// A pair is DEPENETRATED only when neither side allows overlap and they are
// not in the same collision group. Either makes the pair a reporting-only
// contact — a trigger, or two people squeezing past each other in a corridor.
inline bool collide_resolves(const ColliderBody& a, const ColliderBody& b) {
    return !a.allow_overlap && !b.allow_overlap && !(a.group != 0 && a.group == b.group);
}

// Naive O(n²) broad phase. Deliberately naive: a missed pair is a correctness
// bug and a slow pass is a number, and at the scales this engine runs (a few
// hundred colliders) the number is small. Pairs come back in (i, j) index
// order with i < j, which is a total order the caller can rely on.
// Returns the number written; stops at `cap`.
u32 collide_detect(const ColliderBody* bodies, u32 n, ContactPair* out, u32 cap);

// Separate one overlapping pair by moving each body along its own trajectory.
// Mutates `pos` on both. Safe (and free) to call on a pair that is not
// overlapping. Callers must have checked collide_resolves() first.
//
// Two stages, in this order:
//   1. REWIND. Solve for the smallest fraction u ∈ [0,1] of this tick's motion
//      that, undone on both bodies at once, puts them exactly in contact.
//      Undoing u of each body's own trajectory is precisely "back along its own
//      vector in proportion to how far it moved" — a stationary body's u·t is
//      the zero vector however large u gets.
//   2. RESIDUAL PUSH. A rewind cannot always separate: two bodies travelling on
//      identical trajectories never change their separation, and a pair that
//      was ALREADY overlapping at the start of the tick cannot be un-overlapped
//      by undoing that tick. Whatever penetration survives u = 1 is pushed out
//      along the contact normal, split between the two bodies in proportion to
//      their trajectory magnitudes — the same proportionality rule, applied to
//      a direction the rewind could not reach. If NEITHER body moved, nothing
//      moves: no trajectory means nothing here caused the overlap, and shoving
//      two authored-overlapping objects apart would be the engine rewriting
//      level data.
void collide_resolve(ColliderBody& a, ColliderBody& b);

// The contact lifecycle a listener sees.
enum ContactPhase : u8 {
    CONTACT_ENTER = 0,   // not touching last tick, touching now
    CONTACT_STAY  = 1,   // touching in both
    CONTACT_EXIT  = 2,   // touching last tick, not now
};

// Published on the SIM bus (deterministic, drained once per tick) on
// CH_COLLISION. Entity ids, ordered a < b so a pair has one identity whichever
// side you look from. `resolved` is 1 when the engine depenetrated this pair —
// the "collided" event of the spec — and 0 when it only reported it.
//
// The engine does not care whether anyone is subscribed. Nothing in the pass
// asks; publishing to a channel with no subscribers costs a queue append.
struct CollisionEvent {
    i32 a, b;
    u8 phase;
    u8 resolved;
    u8 pad_[2];
};

inline constexpr u16 CH_COLLISION = 1;

} // namespace bliss
