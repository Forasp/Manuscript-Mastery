// Bliss Engine — REGIONS: rooms that sleep (2026-11-26, the design ruling; docs/regions.md).
//
// A game's world can be many large rooms — separate, distant places in ONE scene, joined by
// portal doors — and only the rooms someone is in should cost anything. A Region component
// marks a scene subtree as one such room. Each Region is AWAKE or DORMANT:
//
//   * DORMANT is "time has stopped in there". The engine skips everything under it: physics
//     (no integration, no broad phase, no contacts — every body keeps its exact pose, velocity,
//     sleep counter, hold and contact memory), component lifecycle and on_tick, on_frame, and
//     every presentation list (meshes, sprites, lights and their shadow budget, particles,
//     decals, audio). When it wakes, it carries on from the bit it stopped at.
//   * Which regions are awake is SIMULATION STATE: decided once a tick at a fixed point (the
//     REGION BOUNDARY, after game motion and before physics), from each Region's `control` —
//     held awake, held dormant, or auto: awake while any RegionOccupant is inside — and kept in
//     the Region component, hashed and saved. Every peer decides the same thing at the same tick;
//     a snapshot, a save and a late joiner carry dormant rooms exactly.
//
// This header is the scene-free half: the event and the occupancy test. The components and the
// passes that honour them live with the rest of the engine's components in shell/main.cpp.
#pragma once

#include "entity.h"

namespace bliss {

// A region woke or went dormant, at this tick's region boundary (published on the SIM bus,
// CH_REGION, drained with the tick's other events, in Region attach order).
struct RegionEvent {
    i32 region;             // the entity carrying the Region
    i32 awake;              // 1 woke, 0 went dormant
    i32 occupants;          // occupants inside at this boundary
    i32 pad_ = 0;
    u64 tick;
};
// Channel 4 (1 CH_COLLISION, 2 CH_NET_PEER, 3 CH_PHYSICS_CONTACT). Listeners use the constant.
inline constexpr u16 CH_REGION = 4;

// Region.control
inline constexpr i32 REGION_AUTO = 0;          // awake while an occupant is inside
inline constexpr i32 REGION_AWAKE = 1000;      // held awake
inline constexpr i32 REGION_DORMANT = 2000;    // held dormant

// Is the world point `p` inside a region's occupancy box — centre `c`, half extents `h`, both in
// the region object's own frame (so the box turns, moves and scales with the room)? Faces count
// as inside. fp throughout: this decides sim state.
inline bool region_box_contains(const Transform& region_world, const Vec3fp& c, const Vec3fp& h,
                                const Vec3fp& p) {
    Vec3fp l = q_rotate(q_conjugate(region_world.rot), p - region_world.pos);
    if (!(region_world.scale == fp_one) && region_world.scale.raw > 0)
        l = { l.x / region_world.scale, l.y / region_world.scale, l.z / region_world.scale };
    const Vec3fp d = l - c;
    auto in = [](fp v, fp half) { return v.raw >= -half.raw && v.raw <= half.raw; };
    return in(d.x, h.x) && in(d.y, h.y) && in(d.z, h.z);
}

} // namespace bliss
