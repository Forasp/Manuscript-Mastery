// ---- A SYNTHETIC HOUSE AT 120k OBJECTS (2026-11-28; docs/scale.md ▸ 120k objects) --------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp in BOTH builds (bliss_smoke --scale natively, tests/e2e_scale.js in
// Edge through bliss_test_scale_house). Manuscript Mastery at 1,000+ volumes a room is ~35k
// volumes; slimmed to two objects and one renderer a volume (the book, and its shelf slot) the
// house is ~100k objects. This builds that shape from engine components only:
//   ROOMS rooms (a Region each, 80 m apart), a floor, a shelf (a box Collider) every PER_SHELF
//   volumes, and per volume: the BOOK (its own name, a MeshRenderer of one of four set meshes with
//   a cover variant, a box Collider, a RigidBody placed asleep) and its SLOT (its own name, under
//   the shelf). Every name is unique, as every item id is: two strings a volume.
// The keeper stands in room 0, so every other room is dormant.

static constexpr int SCALE_PER_SHELF = 50;

// objects a house of `rooms` x `books` makes (for its caps)
static int scale_house_objects(int rooms, int books) {
    const int shelves = (books + SCALE_PER_SHELF - 1) / SCALE_PER_SHELF;
    return rooms * (2 + shelves + 2 * books) + 1;
}

static int scale_house_build(int rooms, int books) {
    using namespace game;
    scene_new("Scale house");
    const i32 meshes[4] = { i32(g_table.add_str("SM_Vol_Octavo_20")), i32(g_table.add_str("SM_Vol_Octavo_28")),
                            i32(g_table.add_str("SM_Vol_Quarto")), i32(g_table.add_str("SM_Vol_Folio")) };
    char nm[64];
    for (int r = 0; r < rooms; ++r) {
        const i32 room = g_entities.create(EntityPool::ROOT);
        if (room < 0) return -1;
        std::snprintf(nm, sizeof(nm), "room-%02d", r);
        g_entities.set_name_idx(room, g_table.add_str(nm));
        g_entities.local(room).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
        g_comps.attach(u32(T_REGION), room);
        g_comps.set_field(u32(T_REGION), room, 4, 30000);
        g_comps.set_field(u32(T_REGION), room, 6, 30000);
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
        const i32 floor = box(room, 0, -50, 0, 25000, 50, 25000);
        if (floor < 0) return -1;
        std::snprintf(nm, sizeof(nm), "room-%02d.floor", r);
        g_entities.set_name_idx(floor, g_table.add_str(nm));
        for (int b = 0, s = 0; b < books; ++s) {
            const int sx = (s % 5) * 2200 - 4400, sy = 300 + (s / 5 % 4) * 400, sz = (s / 20) * 1500 - 6000;
            const i32 shelf = box(room, sx, sy, sz, 900, 10, 120);
            if (shelf < 0) return -1;
            std::snprintf(nm, sizeof(nm), "room-%02d.shelf-%03d", r, s);
            g_entities.set_name_idx(shelf, g_table.add_str(nm));
            for (int k = 0; k < SCALE_PER_SHELF && b < books; ++k, ++b) {
                const i32 bk = box(room, sx - 850 + k * 34, sy + 121, sz, 15, 110, 80);
                if (bk < 0) return -1;
                std::snprintf(nm, sizeof(nm), "room-%02d.vol-%05d", r, b);
                g_entities.set_name_idx(bk, g_table.add_str(nm));
                g_comps.attach(u32(T_RIGIDBODY), bk);
                g_comps.set_field(u32(T_RIGIDBODY), bk, 0, 450);
                g_comps.set_field(u32(T_RIGIDBODY), bk, 9, 1000);           // start_asleep
                g_comps.attach(u32(T_MESH), bk);
                g_comps.set_field(u32(T_MESH), bk, 0, meshes[b % 4]);
                g_comps.set_field(u32(T_MESH), bk, 8, ((b * 7) % 1000) * 1000);  // its cover
                const i32 slot = g_entities.create(shelf);
                if (slot < 0) return -1;
                g_entities.local(slot).pos = { fp::from_ratio(-850 + k * 34, 1000), fp::from_ratio(121, 1000), fp_zero };
                std::snprintf(nm, sizeof(nm), "room-%02d.slot-%05d", r, b);
                g_entities.set_name_idx(slot, g_table.add_str(nm));
            }
        }
    }
    const i32 keeper = g_entities.create(EntityPool::ROOT);
    if (keeper < 0) return -1;
    g_entities.set_name_idx(keeper, g_table.add_str("keeper"));
    g_entities.local(keeper).pos = { fp_zero, fp_one, fp::from_int(2) };
    world_region_set_occupant(keeper, true);
    scene_finish();
    g_engine.reset_sim();
    return int(g_entities.object_count());
}

// FOUR PLAYERS IN FOUR ROOMS (the multiplayer case): `players` keepers in all, the others in rooms
// spread through the house (room k * rooms / players), each an occupant, so that many rooms are awake.
static int scale_house_players(int rooms, int players) {
    using namespace game;
    int made = 0;
    for (int k = 1; k < players; ++k) {
        const int r = (k * rooms) / players;
        const i32 e = g_entities.create(EntityPool::ROOT);
        if (e < 0) return made;
        char nm[32];
        std::snprintf(nm, sizeof(nm), "keeper-%d", k + 1);
        g_entities.set_name_idx(e, g_table.add_str(nm));
        g_entities.local(e).pos = { fp::from_int(r * 80), fp_one, fp::from_int(2) };
        world_region_set_occupant(e, true);
        ++made;
    }
    return made;
}

// TEST ONLY (tests/e2e_scale.js): build the synthetic house in this page's engine. The caps must
// already hold it (project.json "caps"); returns the objects made, -1 when a pool ran out.
BLISS_EXPORT int bliss_test_scale_house(int rooms, int books) { return scale_house_build(rooms, books); }
BLISS_EXPORT int bliss_test_scale_house_objects(int rooms, int books) { return scale_house_objects(rooms, books); }
BLISS_EXPORT int bliss_test_scale_house_players(int rooms, int players) { return scale_house_players(rooms, players); }
