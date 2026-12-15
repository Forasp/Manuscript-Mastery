// EVERY CASE HAS ITS OWN LABEL (646 boxes shared one tag of placeholder words): each book drawn on a case has a row in
// case_labels.json and wears it, each row is a book on a case, and identifying a book leaves its label alone (the spines'
// bands use the same field). In a new game and in a save from before the labels. Included by test_slice.cpp
static int labels_worn(const char* when) {
    auto& comps = game::W_comps();
    int cases = 0, rowless = 0, wrong = 0, rows_off = 0;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (it->cat < 0) continue;
        const ItemDef& d = catalog().items[it->cat];
        const int me = comps.has(u32(T.mesh), e) ? e : game::W_entities().first_child(e);
        const char* m = me >= 0 && comps.has(u32(T.mesh), me) ? game::W_table().get_str(u32(comps.get_field(u32(T.mesh), me, 0))) : "";
        if (std::strncmp(m, "SM_Book_Case", 12)) { rows_off += d.label_title >= 1; continue; }
        ++cases;
        if (d.label_title < 1) { if (++rowless <= 5) std::printf("  (no label for %s)\n", d.id); continue; }
        if (comps.get_field(u32(T.mesh), me, 12) != d.label_title * 1000 || comps.get_field(u32(T.mesh), me, 13) != d.label_numeral * 1000)
            if (++wrong <= 5) std::printf("  (%s wears %d, %d)\n", d.id, comps.get_field(u32(T.mesh), me, 12), comps.get_field(u32(T.mesh), me, 13));
    }
    std::printf("the cases' labels, %s: %d cases, %d with no row, %d wearing another; %d rows on no case; %d rows\n", when, cases, rowless, wrong, rows_off, catalog().label_count);
    CHECK(cases > 600);
    CHECK_EQ(cases, catalog().label_count);
    return rowless + wrong + rows_off;
}
static void labels_check() {
    CHECK(load_scene());
    ticks(5);
    CHECK_EQ(labels_worn("a new game"), 0);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) static_cast<ItemState*>(comps.instance_state(u32(T.item), i))->flags |= IF_IDENTIFIED;
    ticks(3);
    CHECK_EQ(labels_worn("every book identified"), 0);
    const std::vector<unsigned char> old = stuck_file(MM_PROJECT_DIR "/../tests/fixtures/saves/v012_stuck_in_chair.sav");
    CHECK(!old.empty() && load_scene() && bliss_deserialize_now(old.data(), int(old.size())) != 0);
    save_after_load(0);
    ticks(3);
    CHECK_EQ(labels_worn("a v0.1.2 save"), 0);
}
