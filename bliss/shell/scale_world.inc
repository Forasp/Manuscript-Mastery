// ---- A SYNTHETIC WORLD AT 120k OBJECTS (2026-11-28; docs/scale.md ▸ 120k objects) --------------
// ---------------------------------------------------------------------------------------------
// TEST CODE. Included by shell/main.cpp in the native smoke (bliss_smoke --scale) and in a web build with
// BLISS_TEST_FIXTURES (tests/e2e_scale.js, through bliss_test_scale_world); no shipped build has it.
// A world of many regions, most of them dormant, full of small resting bodies, from engine components only:
//   `regions` Regions 80 m apart, each with a floor and a rack (a box Collider) per SCALE_PER_RACK bodies;
//   per body: the BODY (its own name, a MeshRenderer of one of four meshes with a variant, a box Collider, a
//   RigidBody placed asleep) and its ANCHOR (its own name, under the rack). Every name is unique: two strings
//   a body.
// `players` occupants, the first in region 0 and the others spread through the world: the regions with none
// in them are dormant.

static constexpr int SCALE_PER_RACK = 50;

// objects a world of `regions` x `bodies` makes with one player (for its caps)
static int scale_world_objects(int regions, int bodies) {
    const int racks = (bodies + SCALE_PER_RACK - 1) / SCALE_PER_RACK;
    return regions * (2 + racks + 2 * bodies) + 1;
}

static int scale_world_build(int regions, int bodies) {
    using namespace game;
    scene_new("Scale world");
    const i32 meshes[4] = { i32(g_table.add_str("body-mesh-a")), i32(g_table.add_str("body-mesh-b")),
                            i32(g_table.add_str("body-mesh-c")), i32(g_table.add_str("body-mesh-d")) };
    char nm[64];
    for (int r = 0; r < regions; ++r) {
        const i32 region = g_entities.create(EntityPool::ROOT);
        if (region < 0) return -1;
        std::snprintf(nm, sizeof(nm), "region-%02d", r);
        g_entities.set_name_idx(region, g_table.add_str(nm));
        g_entities.local(region).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), region);
        g_comps.set_field(u32(T_REGION), region, 4, 30000);
        g_comps.set_field(u32(T_REGION), region, 6, 30000);
        auto box = [&](i32 parent, int x, int y, int z, int hx, int hy, int hz) {
            const i32 e = g_entities.create(parent);
            if (e < 0) return e;
            g_entities.local(e).pos = { fp::from_ratio(x, 1000), fp::from_ratio(y, 1000), fp::from_ratio(z, 1000) };
            g_comps.attach(u32(T_COLLIDER), e);
            g_comps.set_field(u32(T_COLLIDER), e, 2, 1000);
            g_comps.set_field(u32(T_COLLIDER), e, 3, hx);
            g_comps.set_field(u32(T_COLLIDER), e, 4, hy);
            g_comps.set_field(u32(T_COLLIDER), e, 5, hz);
            return e;
        };
        const i32 floor = box(region, 0, -50, 0, 25000, 50, 25000);
        if (floor < 0) return -1;
        std::snprintf(nm, sizeof(nm), "region-%02d.floor", r);
        g_entities.set_name_idx(floor, g_table.add_str(nm));
        for (int b = 0, s = 0; b < bodies; ++s) {
            const int sx = (s % 5) * 2200 - 4400, sy = 300 + (s / 5 % 4) * 400, sz = (s / 20) * 1500 - 6000;
            const i32 rack = box(region, sx, sy, sz, 900, 10, 120);
            if (rack < 0) return -1;
            std::snprintf(nm, sizeof(nm), "region-%02d.rack-%03d", r, s);
            g_entities.set_name_idx(rack, g_table.add_str(nm));
            for (int k = 0; k < SCALE_PER_RACK && b < bodies; ++k, ++b) {
                const i32 bk = box(region, sx - 850 + k * 34, sy + 121, sz, 15, 110, 80);
                if (bk < 0) return -1;
                std::snprintf(nm, sizeof(nm), "region-%02d.body-%05d", r, b);
                g_entities.set_name_idx(bk, g_table.add_str(nm));
                g_comps.attach(u32(T_RIGIDBODY), bk);
                g_comps.set_field(u32(T_RIGIDBODY), bk, 0, 450);
                g_comps.set_field(u32(T_RIGIDBODY), bk, 9, 1000);           // start_asleep
                g_comps.attach(u32(T_MESH), bk);
                g_comps.set_field(u32(T_MESH), bk, 0, meshes[b % 4]);
                g_comps.set_field(u32(T_MESH), bk, 8, ((b * 7) % 1000) * 1000);  // its variant
                const i32 anchor = g_entities.create(rack);
                if (anchor < 0) return -1;
                g_entities.local(anchor).pos = { fp::from_ratio(-850 + k * 34, 1000), fp::from_ratio(121, 1000), fp_zero };
                std::snprintf(nm, sizeof(nm), "region-%02d.anchor-%05d", r, b);
                g_entities.set_name_idx(anchor, g_table.add_str(nm));
            }
        }
    }
    const i32 player = g_entities.create(EntityPool::ROOT);
    if (player < 0) return -1;
    g_entities.set_name_idx(player, g_table.add_str("player-1"));
    g_entities.local(player).pos = { fp_zero, fp_one, fp::from_int(2) };
    world_region_set_occupant(player, true);
    scene_finish();
    g_engine.reset_sim();
    return int(g_entities.object_count());
}

// MORE PLAYERS (the multiplayer case): up to `players` in all, the others in regions spread through the world
// (region k * regions / players), each an occupant, so that as many regions are awake. Returns how many it made.
static int scale_world_add_players(int regions, int players) {
    using namespace game;
    int made = 0;
    for (int k = 1; k < players; ++k) {
        const int r = (k * regions) / players;
        const i32 e = g_entities.create(EntityPool::ROOT);
        if (e < 0) return made;
        char nm[32];
        std::snprintf(nm, sizeof(nm), "player-%d", k + 1);
        g_entities.set_name_idx(e, g_table.add_str(nm));
        g_entities.local(e).pos = { fp::from_int(r * 80), fp_one, fp::from_int(2) };
        world_region_set_occupant(e, true);
        ++made;
    }
    return made;
}

// For tests/e2e_scale.js: build the world in this page's engine. The caps must already hold it (project.json
// "caps"); returns the objects made, -1 when a pool ran out.
BLISS_EXPORT int bliss_test_scale_world(int regions, int bodies, int players) {
    const int made = scale_world_build(regions, bodies);
    return made < 0 ? made : made + scale_world_add_players(regions, players);
}
BLISS_EXPORT int bliss_test_scale_world_objects(int regions, int bodies) { return scale_world_objects(regions, bodies); }
BLISS_EXPORT int bliss_test_scale_world_add_players(int regions, int players) { return scale_world_add_players(regions, players); }
