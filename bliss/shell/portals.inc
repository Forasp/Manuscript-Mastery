// Bliss Engine — PORTALS, FOLLOWERS AND ACOUSTICS, on the regions model (rooms that sleep).
// Included once by shell/main.cpp, just before the deterministic tick. docs/portals.md is the
// reference; docs/decisions.md ▸ Regions is the ruling (2026-11-26): rooms are big, separate,
// distant places in ONE scene, joined by portal doors, and only occupied rooms simulate and render.
//
// Three parts, one per concern:
//
//   1. REGIONS — the regions model (rooms that sleep); here only which room a thing is IN.
//
//   2. PORTALS (simulation) — a Portal component pairs a door with its destination, and
//      world_portal_traverse moves a body (and whatever it carries) to the destination's
//      spawn pose, deterministically, from inside a tick or a game command.
//
//   3. ROOM ACOUSTICS (presentation) — an AudioReverb component is a room's reverb (an
//      authored impulse response or a parametric one); the engine picks the listener's zone
//      each frame, the shell crossfades. Never hashed, never on the wire.

// =============================================================================================
// 1. REGIONS — the model is engine/scene/region.h (docs/regions.md, main.cpp):
//    Region / RegionOccupant, the boundary, region_of / region_frozen / region_gate. Here: which
//    room a thing or a point is IN, for portals and for the audio shell.
// =============================================================================================
static const RegionState* room_region_state(i32 r) {
    if (T_REGION < 0 || r < 0 || !g_entities.is_object(r)) return nullptr;
    return static_cast<const RegionState*>(g_comps.state(u32(T_REGION), r));
}
static bool region_awake(i32 r) {
    const RegionState* s = room_region_state(r);
    return !s || s->awake != 0;
}

// The region whose box holds a WORLD point — the smallest, when boxes nest (a vault in a hall) —
// or -1. Exact (fp): also used by the sim. Regions are few; a linear pass.
static i32 region_at_point(const Vec3fp& p) {
    if (T_REGION < 0) return -1;
    const u32 T = u32(T_REGION), n = g_comps.instance_count(T);
    i32 best = -1;
    i64 best_vol = 0;
    for (u32 i = 0; i < n; ++i) {
        const i32 re = g_comps.instance_entity(T, i);
        if (!g_entities.is_object(re)) continue;
        const auto* R = static_cast<const RegionState*>(g_comps.instance_state(T, i));
        const Vec3fp c = { fp::from_ratio(R->cx, 1000), fp::from_ratio(R->cy, 1000), fp::from_ratio(R->cz, 1000) };
        const Vec3fp h = { fp::from_ratio(R->hx, 1000), fp::from_ratio(R->hy, 1000), fp::from_ratio(R->hz, 1000) };
        if (!region_box_contains(g_entities.world(re), c, h, p)) continue;
        // milli^3 overflows i64 for a 10 km box; compare in metres x 1000 (cm-ish) instead
        const i64 vol = i64(R->hx / 10 + 1) * i64(R->hy / 10 + 1) * i64(R->hz / 10 + 1);
        if (best < 0 || vol < best_vol) { best = re; best_vol = vol; }
    }
    return best;
}
// The room an object is IN: the Region it belongs to in the tree, or else the one whose box
// holds it (an avatar at the scene root standing in a room).
static i32 region_containing(i32 e) {
    if (!g_entities.is_object(e)) return -1;
    const i32 r = region_of(e);
    return r >= 0 ? r : region_at_point(g_entities.world(e).pos);
}

// =============================================================================================
// 2. PORTALS (simulation)
// =============================================================================================
// A PORTAL is a door that goes somewhere else. `target` is the door you arrive at (it usually
// carries a Portal back); an arriving body is placed `spawn` milli in front of it — along the
// target's local -Z, which faces INTO its room (the art kit's SOCKET_Portal convention) — at the
// height it had above the door it left, facing into the room. Hashed only once a scene has one.
struct PortalState {
    i32 target = -1;               // FIELD_ENTITY: the door you come out of
    i32 spawn = 1600;              // milli: how far in front of the target door you arrive
    SERIALIZED i32 enabled = 1000; // 0/1000: a locked portal (world_portal_set_enabled: saved)
};
static const FieldDef PORTAL_FIELDS[] = {
    { "target", -1, 0, 0, 0, FIELD_ENTITY },
    { "spawn", 1600, 0, 100000, 100 },
    { "enabled", 1000, 0, 1000, 1000 },
};

// Move one object by the rigid map (from `a` to `b`) with world_teleport (regions): a teleport,
// never a sweep (no trajectory charged, velocities turned, a held body's hand target carried,
// the drawn pose snapped). AN OBJECT THAT BELONGS TO A ROOM moves to the room it arrives in: a
// carried object stops being part of the room it left, and sleeps with its new room. An object at
// the scene root (an avatar) stays at the root; its room is wherever it stands.
static void portal_carry(i32 e, const Transform& a, const Transform& b, i32 dest_region) {
    if (!g_entities.is_object(e)) return;
    const Quatfp turn = q_normalize(q_mul(b.rot, q_conjugate(a.rot)));
    const Transform w = g_entities.world(e);
    const Vec3fp pos = b.pos + q_rotate(turn, w.pos - a.pos);
    const Quatfp rot = q_normalize(q_mul(turn, w.rot));
    i32 parent = g_entities.parent(e);
    const i32 from = region_of(e);
    if (from >= 0 && from != e && dest_region >= 0 && dest_region != from) parent = dest_region;
    game::world_teleport(e, parent == EntityPool::ROOT ? -1 : parent, pos, rot, true);
}

// A FOLLOWER goes through a door with its leader: a companion, a pet, an escort, a party
// member. What it does between doors is the game's (its own on_tick: how it
// follows, sits, wanders); the engine's part is that a door never leaves it behind in a room that
// is about to sleep. It arrives at an offset from where its leader arrives — `offset_x` to the
// leader's right, `offset_z` behind (+Z: the leader faces -Z) — at its own height relative to the
// leader's, facing the way the leader faces. Followers of the same leader are placed in Follower
// attach order. Hashed only once a scene has one.
struct FollowerState {
    SERIALIZED i32 leader = -1;    // FIELD_ENTITY: who it follows (-1: nobody; world_set_follower)
    SERIALIZED i32 through_portals = 1000;   // 0/1000: comes through doors with its leader
    i32 offset_x = 600;            // milli: where it arrives, to the leader's right...
    i32 offset_z = 800;            // milli: ...and behind
};
static const FieldDef FOLLOWER_FIELDS[] = {
    { "leader", -1, 0, 0, 0, FIELD_ENTITY },
    { "through_portals", 1000, 0, 1000, 1000 },
    { "offset_x", 600, -10000, 10000, 100 },
    { "offset_z", 800, -10000, 10000, 100 },
};

// THE TRAVERSAL. Deterministic (fp only, the tree in attach order), so call it from a tick or a
// game command and every peer moves the same body to the same place at the same tick. The
// destination room wakes at this tick's region boundary, which runs after commands and motion.
static bool portal_traverse(i32 body, i32 portal, const i32* carried, int n) {
    if (T_PORTAL < 0 || !g_entities.is_object(body) || !g_entities.is_object(portal)) return false;
    const auto* P = static_cast<const PortalState*>(g_comps.state(u32(T_PORTAL), portal));
    if (!P || P->enabled <= 500 || !g_entities.is_object(P->target) || P->target == portal) return false;
    if (body == portal || entity_under(P->target, body)) return false;
    g_entities.update_world();
    const Transform S = g_entities.world(portal), D = g_entities.world(P->target);
    const auto* TP = static_cast<const PortalState*>(g_comps.state(u32(T_PORTAL), P->target));
    const fp spawn = fp::from_ratio(TP ? TP->spawn : P->spawn, 1000);
    // the height above the door it left, in the door's own up
    const Transform B = g_entities.world(body);
    const Vec3fp rel = q_rotate(q_conjugate(S.rot), B.pos - S.pos);
    Transform arrive = B;
    arrive.pos = D.pos + q_rotate(D.rot, Vec3fp{ fp{}, rel.y, -spawn });
    arrive.rot = D.rot;                               // facing into the room (its -Z)
    const i32 dest = region_containing(P->target);
    for (int k = 0; k < n && carried; ++k)
        if (carried[k] != body && g_entities.is_object(carried[k]) && !entity_under(carried[k], body))
            portal_carry(carried[k], B, arrive, dest);
    // the leader's FOLLOWERS, placed beside where it arrives (not where they stood: a pet ten
    // metres down the hall would come out of a wall), in attach order
    if (T_FOLLOWER >= 0) {
        const u32 T = u32(T_FOLLOWER), nf = g_comps.instance_count(T);
        for (u32 i = 0; i < nf; ++i) {
            const i32 f = g_comps.instance_entity(T, i);
            const auto* F = static_cast<const FollowerState*>(g_comps.instance_state(T, i));
            if (F->leader != body || F->through_portals <= 500 || f == body || !g_entities.is_object(f) ||
                entity_under(f, body)) continue;
            bool already = false;
            for (int k = 0; k < n && carried; ++k) if (carried[k] == f) already = true;
            if (already) continue;
            const Transform fw = g_entities.world(f);
            const Vec3fp off = { fp::from_ratio(F->offset_x, 1000), fw.pos.y - B.pos.y, fp::from_ratio(F->offset_z, 1000) };
            Transform at = fw;
            at.pos = arrive.pos + q_rotate(arrive.rot, off);
            at.rot = arrive.rot;
            portal_carry(f, fw, at, dest);
        }
    }
    portal_carry(body, B, arrive, dest);
    g_entities.update_world();
    return true;
}

// =============================================================================================
// 3. ROOM ACOUSTICS (presentation: never hashed, never on the wire)
// =============================================================================================
// An AUDIO REVERB ZONE. Put one on a room's Region object and it is that room's reverb; give it
// a box (half extents, its own frame) and it is a smaller space inside the room — a vault in a
// hall, a carrel — and wins wherever it holds the listener (the smallest zone wins). With no
// Region above it and no box it is the scene's default. `impulse` names an audio clip used as
// the impulse response (a recorded space); empty = a parametric reverb from `decay`/`damping`.
struct AudioReverbState {
    i32 impulse_idx = 0;           // FIELD_STRING: a clip used as the impulse response ("" = parametric)
    i32 wet = 350;                 // milli: the reverb's level
    i32 decay = 1800;              // ms: parametric RT60
    i32 pre_delay = 20;            // ms
    i32 damping = 6000;            // Hz: the tail's lowpass (soft furnishings and air eat the highs)
    i32 hx = 0, hy = 0, hz = 0;    // milli: a zone box in this object's frame; 0 = the whole room
    i32 fade = 600;                // ms: the crossfade INTO this zone (a portal, a doorway)
    i32 ambience_send = 0;         // milli: how much of the ambience bus reaches it (beds carry their own room)
    i32 enabled = 1000;            // 0/1000
};
static const FieldDef AUDIO_REVERB_FIELDS[] = {
    { "impulse", 0, 0, 0, 0, FIELD_STRING },
    { "wet", 350, 0, 1000, 10 },
    { "decay", 1800, 50, 20000, 50 },
    { "pre_delay", 20, 0, 500, 5 },
    { "damping", 6000, 200, 20000, 100 },
    { "half_x", 0, 0, 10000000, 100 },
    { "half_y", 0, 0, 10000000, 100 },
    { "half_z", 0, 0, 10000000, 100 },
    { "fade", 600, 0, 10000, 50 },
    { "ambience_send", 0, 0, 1000, 10 },
    { "enabled", 1000, 0, 1000, 1000 },
};

static void portals_register() {
    ComponentTypeDef po{};
    po.name = "Portal";
    po.fields = PORTAL_FIELDS; po.field_count = sizeof(PORTAL_FIELDS) / sizeof(PORTAL_FIELDS[0]);
    po.state_size = sizeof(PortalState);
    po.capacity = 256;
    po.sim_hashed = true;
    po.hash_only_if_present = true;
    T_PORTAL = g_comps.register_type(po);

    ComponentTypeDef rv{};
    rv.name = "AudioReverb";
    rv.fields = AUDIO_REVERB_FIELDS; rv.field_count = sizeof(AUDIO_REVERB_FIELDS) / sizeof(AUDIO_REVERB_FIELDS[0]);
    rv.state_size = sizeof(AudioReverbState);
    rv.capacity = 128;
    T_REVERB = g_comps.register_type(rv);

    ComponentTypeDef fo{};
    fo.name = "Follower";
    fo.fields = FOLLOWER_FIELDS; fo.field_count = sizeof(FOLLOWER_FIELDS) / sizeof(FOLLOWER_FIELDS[0]);
    fo.state_size = sizeof(FollowerState);
    fo.capacity = 64;
    fo.sim_hashed = true;
    fo.hash_only_if_present = true;
    T_FOLLOWER = g_comps.register_type(fo);
}

// The listener's room: the AudioListener's (or the origin's, with none).
static i32 audio_listener_entity();
static i32 audio_listener_region() {
    const i32 L = audio_listener_entity();
    if (L >= 0) return region_containing(L);
    return region_at_point(Vec3fp{});
}
// THE LISTENER'S REVERB ZONE, or -1: of the enabled AudioReverb zones in awake rooms, those
// that hold the listener — its box holds the ears, or (no box) it is the listener's room's,
// or (no box, no room) the scene default — the smallest wins.
static i32 audio_reverb_zone() {
    if (T_REVERB < 0) return -1;
    const u32 T = u32(T_REVERB), n = g_comps.instance_count(T);
    if (!n) return -1;
    const i32 L = audio_listener_entity();
    const Vec3fp ears = L >= 0 ? g_entities.world(L).pos : Vec3fp{};
    const i32 lr = audio_listener_region();
    i32 best = -1;
    i64 best_vol = 0;
    for (u32 i = 0; i < n; ++i) {
        const i32 e = g_comps.instance_entity(T, i);
        const auto* z = static_cast<const AudioReverbState*>(g_comps.instance_state(T, i));
        if (z->enabled <= 500 || !g_entities.is_object(e) || !g_entities.active_world(e)) continue;
        const i32 r = region_of(e);
        if (!region_awake(r)) continue;
        i64 vol;
        if (z->hx > 0 && z->hy > 0 && z->hz > 0) {
            const Vec3fp h = { fp::from_ratio(z->hx, 1000), fp::from_ratio(z->hy, 1000), fp::from_ratio(z->hz, 1000) };
            if (!region_box_contains(g_entities.world(e), Vec3fp{}, h, ears)) continue;
            vol = i64(z->hx / 10 + 1) * i64(z->hy / 10 + 1) * i64(z->hz / 10 + 1);
        } else if (r >= 0) {
            if (r != lr) continue;
            const RegionState* R = room_region_state(r);
            vol = R ? i64(R->hx / 10 + 1) * i64(R->hy / 10 + 1) * i64(R->hz / 10 + 1) : (i64(1) << 60);
        } else {
            vol = i64(1) << 61;                        // the scene default: anything else wins
        }
        if (best < 0 || vol < best_vol) { best = e; best_vol = vol; }
    }
    return best;
}
