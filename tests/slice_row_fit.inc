// EVERY ROW HOLDS ITS BOOKS (#279: on v0.1.22 a Vestibule row held eight REPAIRS volumes and A Short Key's eight, and the last
// Short Key volumes ran into each other). Every room's books shelved on their own homes (shelf_home_slot), then along every case's
// rows each pair of neighbours must stand apart by at least half of each one's thickness (book_fit_size): the places are where the
// books stand, so a row whose places are packed for other books than those that come home to them shows here.
//   MM_SLICE_ROW_FIT_ONLY=1
static int row_fit_check() {
    g_pl = E("Librarian");
    auto& comps = game::W_comps();
    int shelved = 0, unhomed = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int b = comps.instance_entity(u32(T.item), i);
        const ItemState* it = I(b);
        if (!it || it->mode == IM_SLOTTED || it->cat < 0) continue;
        i32 h = 0, d = 0, w = 0;
        if (!book_fit_size(b, &h, &d, &w)) continue;
        const int s = shelf_home_slot(b);
        if (s < 0) { ++unhomed; continue; }
        if (S(s)->occupant >= 0) continue;
        place_in_slot_now(g_pl, b, s);
        shelved += I(b)->mode == IM_SLOTTED;
    }
    ticks(2);
    struct Seat { float x, z; int w; int item; int slot; };
    std::map<std::pair<int, int>, std::vector<Seat>> rows;          // (case, row height in mm) -> its books
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int b = comps.instance_entity(u32(T.item), i);
        const ItemState* it = I(b);
        if (!it || it->mode != IM_SLOTTED || it->slot < 0) continue;
        i32 h = 0, d = 0, w = 0;
        if (!book_fit_size(b, &h, &d, &w)) continue;
        const int cs = game::W_entities().parent(it->slot);
        const auto& lp = game::W_entities().local(it->slot).pos;
        rows[{ cs, int(std::lround(lp.y.to_float_presentation_only() * 1000.f / 20.f)) }].push_back(
            { lp.x.to_float_presentation_only(), lp.z.to_float_presentation_only(), int(w), b, it->slot });
    }
    int pairs = 0, over = 0, said = 0;
    std::map<std::string, int> by_room;
    for (auto& [key, v] : rows) {
        // (along the row: its longer spread, x on a straight case, z where a round case's row runs that way; neighbours apart by
        //  their straight distance, so a row on a curve is measured as it stands)
        float x0 = 1e9f, x1 = -1e9f, z0 = 1e9f, z1 = -1e9f;
        for (const Seat& q : v) { x0 = std::min(x0, q.x); x1 = std::max(x1, q.x); z0 = std::min(z0, q.z); z1 = std::max(z1, q.z); }
        const bool along_x = x1 - x0 >= z1 - z0;
        std::sort(v.begin(), v.end(), [along_x](const Seat& a, const Seat& b) { return along_x ? a.x > b.x : a.z > b.z; });
        for (size_t k = 0; k + 1 < v.size(); ++k) {
            ++pairs;
            const float gap_mm = std::hypot(v[k].x - v[k + 1].x, v[k].z - v[k + 1].z) * 1000.f - 0.5f * float(v[k].w + v[k + 1].w);
            if (gap_mm >= -1.0f) continue;
            ++over;
            const int room = room_of(v[k].item);
            ++by_room[room >= 0 ? object_name(room) : "-"];
            if (++said <= 12)
                std::printf("  OVERLAP %.1f mm: %s (%d mm) and %s (%d mm) on %s\n", -gap_mm, catalog().items[I(v[k].item)->cat].id, v[k].w,
                            catalog().items[I(v[k + 1].item)->cat].id, v[k + 1].w, object_name(key.first));
        }
    }
    for (const auto& [r, c] : by_room) std::printf("  rows with books running into each other: %s %d\n", r.c_str(), c);
    std::printf("row fit: %d books shelved home (%d with no home), %d neighbour pairs, %d running into each other\n", shelved, unhomed, pairs, over);
    CHECK_EQ(over, 0);
    std::printf("mm_slice: %d checks, %d failed\n", g_checks, g_fail);
    return g_fail;
}
