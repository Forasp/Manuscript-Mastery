// WHAT A PUZZLE'S THING SAYS WHEN IT IS EXAMINED, before it is solved and after (the Register Case, all eleven registers in it, still said
// "every one empty"). Included by test_slice.cpp; alone: MM_SLICE_LOOKS_ONLY=1
static void looks_check() {
    // (after solving these the words are true: what is quoted, or what it says is over)
    static const char* const TRUE_AFTER[] = {
        "chandlery.good-spares",          // the mould is empty once the spares are out of it
        "returns.register-lock",          // "no longer sealed"
        "long-stair.toppled-case",        // the toppled case is gone, an upright one stands there
        "cellar-archive.chest-117",       // the shut chest is gone, an open one stands there
    };
    static const char* const STALE[] = { "locked", "shut", "sealed", "empty", "missing", "cold" };
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    const Catalog& cat = catalog();
    LibraryState* lib = library();
    uint32_t* bits = reinterpret_cast<uint32_t*>(lib->solved_bits);
    const std::vector<uint32_t> was(bits, bits + Catalog::PUZZLE_CAP / 32);
    const auto word_in = [](const std::string& line, const char* w) {
        std::string low = line;
        for (char& c : low) c = char(std::tolower(static_cast<unsigned char>(c)));
        const size_t n = std::strlen(w);
        for (size_t at = low.find(w); at != std::string::npos; at = low.find(w, at + 1))
            if ((!at || !std::isalpha(static_cast<unsigned char>(low[at - 1]))) && (at + n >= low.size() || !std::isalpha(static_cast<unsigned char>(low[at + n])))) return true;
        return false;
    };
    int seen = 0, changed = 0;
    for (int i = 0; i < cat.puzzle_count; ++i) {
        const PuzzleDef& pz = cat.puzzles[i];
        const int at = pz.prompt_object >= 0 ? find_object(cat.names.at(pz.prompt_object)) : -1;
        if (at < 0 || !*examine_text(at)) continue;
        if (state_of<DoorState>(T.door, at) && door_shut(at) == DOOR_LOCKED) continue;      // (a door says why it is shut, while it is: slice_doors.inc)
        ++seen;
        std::memset(bits, 0, sizeof(lib->solved_bits));
        const std::string before = examine_text(at);
        // ---- everything solved: what this one's thing says now ----
        std::memset(bits, 0xFF, sizeof(lib->solved_bits));
        const std::string after = examine_text(at);
        CHECK(!is_prompt_object(at));                          // (its prompt, its hints and its next step are for the unsolved)
        changed += before != after;
        bool excused = false;
        for (const char* id : TRUE_AFTER) excused |= !std::strcmp(id, pz.id);
        for (const char* w : STALE) if (!excused && word_in(after, w)) { std::printf("  (%s, solved, still says \"%s\")\n", pz.id, after.c_str()); CHECK(false); }
    }
    for (int r = 0; r < cat.room_count; ++r) CHECK_EQ(hint_puzzle_in(r, g_pl), -1);
    std::copy(was.begin(), was.end(), bits);
    std::printf("looks: %d puzzles' things examined, %d of them say something else once solved\n", seen, changed);
    CHECK(seen > 50 && changed > 20);
    // ---- a save in which it was already solved ----
    const int gap = cat.find_puzzle_name(cat.names.find("vestibule.register-gap"));
    CHECK(gap >= 0);
    for (i32& s : lib->solved) if (!s) { s = i32(name_hash("vestibule.register-gap")); break; }
    const int n = bliss_serialize();
    const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
    CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
    ticks(3);
    const Catalog::Look* L = cat.look_of(0, gap);
    CHECK(L && L->done[0] && !std::strcmp(examine_text(E("Register Case")), L->done));
}
