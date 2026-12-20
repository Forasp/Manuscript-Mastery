// EVERY ITEM IN THE HOUSE CAN BE GOT AT (after the Seventh's register, which lay in a shut hopper: the tests took things by
// name, so none had looked). In each room a keeper walks, by the walking rule itself, everywhere the doors let them; each item
// must then show some part of itself, within reach of the eye, from one of those places, with no static piece between. Other
// items do not count as hiding it (they can be lifted off). What opens is opened first: the Book Drop's lid. Every item that
// fails is named, with what stands before it. MM_SLICE_REACH=1; included by test_slice.cpp
// a run's seed, set on the house as it stands: each room's floor is laid out by it as the room is next awake (a run begun
// from a seed, New Game Plus)
static void shuffle_house(i32 seed) {
    auto& comps = game::W_comps();
    library()->run_seed = seed;
    library()->mess_done = 0;
    for (u32 r = 0; r < comps.instance_count(u32(T.room)); ++r) static_cast<RoomState*>(comps.instance_state(u32(T.room), r))->mess_run = 0;
}
// a book that has slipped through the floor comes back to where it last lay
static void lost_and_found() {
    const int e = item_named("shelf-list-2");
    const float x = X(e, 0), y = X(e, 1), z = X(e, 2);
    physics().teleport(e, Vec3fp{ milli_fp(mu(x)), milli_fp(mu(-12.f)), milli_fp(mu(z)) }, game::W_entities().local(e).rot);
    ticks(4);
    const float down = X(e, 1);
    ticks(60);
    std::printf("a book under the floor: at %.1f m, then at %.2f %.2f %.2f, where it lay at %.2f %.2f %.2f\n", down, X(e, 0), X(e, 1), X(e, 2), x, y, z);
    CHECK(down < -10.f);
    CHECK(std::fabs(X(e, 1) - y) < 0.3f && std::hypot(X(e, 0) - x, X(e, 2) - z) < 0.6f);
}
static int house_reach() {
    auto& comps = game::W_comps();
    auto& ents = game::W_entities();
    struct Room { int e; std::string name; std::vector<Vec3fp> in; };
    std::vector<Room> rooms;
    for (u32 i = 0, n = comps.instance_count(u32(T.door)); i < n; ++i) {
        const int de = comps.instance_entity(u32(T.door), i);
        const auto* d = static_cast<const DoorState*>(comps.instance_state(u32(T.door), i));
        const bliss::Transform& w = ents.world(de);
        Vec3fp at = w.pos + bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) }) * milli_fp(d->spawn);
        at.y = w.pos.y;
        const int re = room_at(at);
        if (re < 0) continue;
        Room* r = nullptr;
        for (Room& q : rooms) if (q.e == re) r = &q;
        if (!r) { rooms.push_back({ re, object_name(re), {} }); r = &rooms.back(); }
        r->in.push_back(at);
    }
    library()->drop_lid = 1000;
    {                                                         // and what a puzzle opens: the nailed chest, the glass case
        object_shown_set(E("Chest 117"), false);
        object_shown_set(E("Chest 117 (open)"), true);
        for (const char* nm : { "A Child\xE2\x80\x99s Notebook", "A Note in Chest 117", "The Book of the Still Hour, I" }) object_shown_set(E(nm), true);
        if (!flag("case-open")) for (int f = 0; f < MM_FLAG_CAP; ++f) if (!library()->flags[f]) { library()->flags[f] = i32(name_hash("case-open")); break; }
    }
    ticks(3);
    if (const int lid = find_object("Glass Case Lid"); lid >= 0) {   // (a lid of its own: thrown back, or the book under it is shut in)
        const bliss::Transform& w = game::W_entities().world(lid);
        const Vec3fp edge = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });   // from its hinge to its front edge
        CHECK(stuck_f(edge.y) > 0.9f);
    }
    const float reach = float(P(g_pl)->reach) / 1000.f, eye_h = float(P(g_pl)->eye_height) / 1000.f;
    std::unordered_map<int, int> seen_in;                     // (every item is looked for once; what is in no room is said)
    int bad = 0, looked = 0, waiting = 0, n_forgiven = 0, by_spell = 0;
    for (const Room& r : rooms) {
        const auto t0 = std::chrono::steady_clock::now();
        put_player3(stuck_f(r.in[0].x), stuck_f(r.in[0].y), stuck_f(r.in[0].z));
        ticks(library()->run_seed ? 40 : 6);                  // (a shuffled floor settles first)
        const auto settling = [&] {                           // (and what is still moving is the safety net's until it lies still)
            for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
                const int e = comps.instance_entity(u32(T.item), i);
                if ((static_cast<const ItemState*>(comps.instance_state(u32(T.item), i))->flags & IF_SETTLING) && in_world(e)) return true;
            }
            return false;
        };
        for (int k = 0; k < 40 && settling(); ++k) ticks(5);
        std::vector<Vec3fp> places;
        std::unordered_map<i64, int> have;
        for (const Vec3fp& in : r.in) {
            if (have.count(walked_key(in))) continue;
            const Walked w = walk_from(in);
            for (const Vec3fp& p : w.at) if (have.emplace(walked_key(p), 1).second) places.push_back(p);
        }
        int n_items = 0, n_bad = 0;
        for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
            const int e = comps.instance_entity(u32(T.item), i);
            const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
            if (it->mode == IM_HELD || it->mode == IM_BAGGED || room_at(world_pos(e)) != r.e || !seen_in.emplace(e, 1).second) continue;
            ++n_items;
            waiting += !in_world(e);
            // its box: the body's, or (not in the world yet) a book's
            const int body = ents.first_child(e);
            const bool boxed = body >= 0 && comps.has(u32(T.collider), body);
            const bliss::Transform& w = ents.world(boxed ? body : e);
            i32 half[3] = { 60, 30, 60 };
            if (boxed) for (int k = 0; k < 3; ++k) half[k] = comps.get_field(u32(T.collider), body, 3 + k);
            const i32 up = boxed ? 0 : 30;
            float pts[27][3];
            for (int k = 0; k < 27; ++k) {
                const int g[3] = { k % 3 - 1, k / 3 % 3 - 1, k / 9 - 1 };
                const Vec3fp q = w.pos + bliss::q_rotate(w.rot, Vec3fp{ milli_fp(half[0] * g[0] * 9 / 10), milli_fp(half[1] * g[1] * 9 / 10 + up), milli_fp(half[2] * g[2] * 9 / 10) });
                pts[k][0] = stuck_f(q.x); pts[k][1] = stuck_f(q.y); pts[k][2] = stuck_f(q.z);
            }
            const float cx = pts[13][0], cy = pts[13][1], cz = pts[13][2];
            std::vector<std::pair<float, int>> near_;
            float nearest = 1e9f;
            for (int k = 0; k < int(places.size()); ++k) {
                const float dx = stuck_f(places[k].x) - cx, dy = stuck_f(places[k].y) + eye_h - cy, dz = stuck_f(places[k].z) - cz;
                const float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
                nearest = std::min(nearest, dist);
                if (dist < reach + 0.3f) near_.push_back({ dist, k });
            }
            std::sort(near_.begin(), near_.end());
            bool got = false;
            std::unordered_map<int, int> in_way;
            for (const auto& [dist, k] : near_) {
                const float eye[3] = { stuck_f(places[k].x), stuck_f(places[k].y) + eye_h, stuck_f(places[k].z) };
                int shows = 0;
                for (int q = 0; q < 27 && shows < 2; ++q) {
                    float v[3] = { pts[q][0] - eye[0], pts[q][1] - eye[1], pts[q][2] - eye[2] };
                    const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
                    if (l > reach || l < 0.01f) continue;
                    for (float& c : v) c /= l;
                    RayHit hit;
                    if (!physics().raycast(eye, v, l - 0.01f, Q_STATIC, P(g_pl)->held, &hit)) ++shows;
                    else ++in_way[hit.entity];
                }
                if (shows >= 2) { got = true; break; }
            }
            if (!got && in_world(e) && it->mode == IM_LOOSE) {   // what the game itself offers there: its picks forgive more than one straight line
                const float back[3] = { X(g_pl, 0), X(g_pl, 1), X(g_pl, 2) };
                for (size_t m = 0; m < near_.size() && m < 60 && !got; ++m) {
                    const Vec3fp& at = places[near_[m].second];
                    put_player3(stuck_f(at.x), stuck_f(at.y), stuck_f(at.z));
                    ticks(1);
                    for (int up_ = 0; up_ < 3 && !got; ++up_) {
                        const float dx = cx - X(g_pl, 0), dz = cz - X(g_pl, 2), drop = X(g_pl, 1) + eye_h - cy - 0.15f * float(up_);
                        look_set(int(std::lround(std::atan2(dx, dz) * 1000.f)), int(std::lround(std::atan2(drop, std::hypot(dx, dz)) * 1000.f)));
                        ticks(1);
                        got = frame_view().target == e;
                    }
                }
                if (got) { ++n_forgiven; std::printf("  (offered all the same: %s | %s at %.2f %.2f %.2f)\n", r.name.c_str(), it->cat >= 0 ? catalog().items[it->cat].id : "-", cx, cy, cz); }
                put_player3(back[0], back[1], back[2]);
                ticks(1);
            }
            if (got) continue;
            // writing means these two for a spell: Beckon, from below the gallery's top shelf (reading-room.gallery-reach)
            const char* id = it->cat >= 0 ? catalog().items[it->cat].id : "";
            if (!std::strcmp(id, "the-night-sonnets.v1") || !std::strcmp(id, "the-lay-of-the-drowned-bell.v1")) { ++by_spell; continue; }
            ++n_bad;
            int by = -1, most = 0;
            for (const auto& [b, c] : in_way) if (c > most) { most = c; by = b; }
            std::printf("  OUT OF REACH: %s | %s | %s at %.2f %.2f %.2f, mode %d%s | nearest eye %.2f m, %d places in reach | in the way: %s%s%s\n", r.name.c_str(),
                        it->cat >= 0 ? catalog().items[it->cat].id : "-", object_name(e), cx, cy, cz, int(it->mode), in_world(e) ? "" : " (not come yet)", nearest, int(near_.size()),
                        by >= 0 ? object_name(by) : "nothing: too far", by >= 0 && ents.parent(by) >= 0 ? " of " : "", by >= 0 && ents.parent(by) >= 0 ? object_name(ents.parent(by)) : "");
        }
        looked += n_items;
        bad += n_bad;
        std::printf("reach: %s: %d doors, %d places walked, %d items, %d out of reach (%.0f s)\n", r.name.c_str(), int(r.in.size()), int(places.size()), n_items, n_bad,
                    std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
        std::fflush(stdout);
    }
    int nowhere = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->mode == IM_HELD || it->mode == IM_BAGGED || seen_in.count(e)) continue;
        if (++nowhere <= 40) std::printf("  IN NO ROOM WALKED: %s | %s at %.2f %.2f %.2f, mode %d%s\n", it->cat >= 0 ? catalog().items[it->cat].id : "-", object_name(e), X(e, 0), X(e, 1), X(e, 2), int(it->mode), in_world(e) ? "" : " (not come yet)");
    }
    std::printf("reach: %d rooms, %d items (%d of them not come yet), %d out of reach, %d in no room walked\n", int(rooms.size()), looked, waiting, bad, nowhere);
    CHECK(rooms.size() >= 30 && looked > 1000);
    CHECK_EQ(nowhere, 0);
    // (the gallery-reach puzzle's two books on the gallery's top shelf, at its west end: the old second stair cut that end off, so only
    //  Beckon from below reached them. With the stair beside the gallery the walkway is open and they are within reach on foot: the
    //  spell is no longer needed for them. 0 now; the puzzle's books are to be moved where only Beckon reaches)
    CHECK_EQ(by_spell, 0);
    return bad;
}
// A NEW GAME PLUS SAVED BY v0.1.5, whose shuffle threw hundreds of things out of its rooms (its own code made the fixture: seed 1,
// five rooms entered, one book the player had moved): loaded, everything is within reach again, the rest of the shuffled floor
// is as it was, and the player's book lies where they left it
static void thrown_check() {
    CHECK(load_scene());
    ticks(20);
    auto& comps = game::W_comps();
    std::unordered_map<int, Vec3fp> laid;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) laid[comps.instance_entity(u32(T.item), i)] = world_pos(comps.instance_entity(u32(T.item), i));
    const std::vector<unsigned char> old = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v015_ngplus_thrown.sav");
    CHECK(old.size() > 1000 && load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
    g_pl = E("Librarian");
    const int mine = item_named("letters-from-the-eastern-settlement.v19");
    save_after_load(4);
    CHECK(library()->run_seed == 1 && library()->ngplus == 1 && library()->mess_sound == 1);
    std::unordered_map<int, Vec3fp> saved;
    int marked = 0;
    for (const auto& [e, p] : laid) { saved[e] = world_pos(e); marked += (I(e)->flags & IF_THROWN) != 0; }
    game::world_cmd_game(OP_PAUSE, g_pl, 0, 0, 0, 0);
    ticks(3);
    const int bad = house_reach();
    int kept = 0, home = 0, left = 0;
    for (const auto& [e, p] : laid) {
        left += (I(e)->flags & IF_THROWN) != 0;
        const Vec3fp a = saved[e] - p, b = world_pos(e) - p;
        if (std::hypot(stuck_f(a.x), stuck_f(a.z)) < 0.5f) continue;         // (not moved by the old shuffle)
        if (std::hypot(stuck_f(b.x), stuck_f(b.z)) < 0.5f) ++home; else ++kept;
    }
    const float off = std::hypot(X(mine, 0) - stuck_f(saved[mine].x), X(mine, 2) - stuck_f(saved[mine].z));
    std::printf("a v0.1.5 New Game Plus: %d things marked, %d sent home, %d shuffled ones left where they were, %d still marked; %d out of reach; the player's book %.2f m from where it was\n", marked, home, kept, left, bad, off);
    CHECK_EQ(bad, 0);
    CHECK(home > 500 && kept > 500 && left == 0);
    CHECK(off < 0.2f);
    // saved and loaded again, nothing is looked for twice
    const int n = bliss_serialize();
    const std::vector<unsigned char> again(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
    CHECK(load_scene() && bliss_deserialize_now(again.data(), int(again.size())) != 0);
    save_after_load(4);
    int m2 = 0;
    for (u32 i = 0, k = comps.instance_count(u32(T.item)); i < k; ++i) m2 += (static_cast<const ItemState*>(comps.instance_state(u32(T.item), i))->flags & IF_THROWN) != 0;
    CHECK_EQ(m2, 0);
}
