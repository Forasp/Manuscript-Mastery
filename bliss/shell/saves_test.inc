// ---- SAVES THAT SURVIVE, PROVED (bliss_smoke --saves; 2026-11-28) -------------------------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(), after save_slots.inc. The player shell's half (its
// IndexedDB) is played here by a FAKE STORE that behaves as IndexedDB does where it matters: a
// flush is one transaction, all of it or none of it, and it can fail (QuotaExceededError) or read
// back other bytes than were written. A RELOAD is the engine's file store emptied and loaded
// again from the fake store, as a fresh page does. What it proves:
//   1. a save lands in two flushes (the .tmp, read back; then the swap), and the previous good
//      save becomes the .bak on the next one;
//   2. A RELOAD AT EVERY POINT of a save leaves a readable save: before the first flush (the old
//      save, untouched), between the flushes (the boot finishes the swap: the NEW save), after;
//   3. a full store (QuotaExceededError): status -1 and a sentence with sizes, both old files
//      untouched, the write retried, and a later success completes it; a read-back that differs
//      is a failure too ("VerifyError");
//   4. a damaged .bsv falls back to the .bak (world_save_recovered), both damaged is -2;
//   5. export and import: the exported bytes import into another slot; not-a-save, a cut-short
//      file and another game's save are refused with a reason;
//   6. the player's UI scale grows a button's rect and its text, and changes neither the tick
//      hash nor the world's save;
//   7. THE SIZE: a large scene (BLISS_SAVES_REGIONS x BODIES, default 32 x 1250 bodies), fresh and
//      with every body moved, raw and as a save file; and, given BLISS_SAVE_SAMPLES (paths of
//      world_serialize dumps from the real game), what those pack to.

namespace {
struct FakeStore { std::map<std::string, std::vector<u8>> kv; };
// one flush, as the shell does it: begin, one transaction, read back, done
bool fake_flush(FakeStore& st, const char* fail = nullptr, bool garble_readback = false) {
    if (!bliss_files_flush_begin()) return true;
    if (fail) { bliss_files_flush_done(0, fail); return false; }      // the transaction aborted: nothing landed
    std::map<std::string, std::vector<u8>> next = st.kv;
    std::vector<std::pair<std::string, std::vector<u8>>> verify;
    for (int i = 0; i < bliss_files_total(); ++i) {
        const int k = bliss_file_inflight(i);
        if (!k) continue;
        const std::string name = bliss_file_name_at(i);
        if (k == 2) { next.erase(name); continue; }
        const u8* p = bliss_file_data_at(i);
        std::vector<u8> bytes(p, p + bliss_file_size_at(i));
        if (bliss_file_verify(i)) verify.push_back({ name, bytes });
        next[name] = std::move(bytes);
    }
    st.kv.swap(next);
    if (garble_readback && !verify.empty()) st.kv[verify[0].first][st.kv[verify[0].first].size() / 2] ^= 0x5A;
    for (auto& v : verify)
        if (st.kv[v.first] != v.second) { bliss_files_flush_done(0, "VerifyError"); return false; }
    bliss_files_flush_done(1, "");
    return true;
}
// a fresh page: the engine's store is what storage holds
void fake_reload(FakeStore& st) {
    g_files.clear();
    g_saves.clear();
    for (auto& kv : st.kv) {
        u8* p = bliss_file_load_begin(kv.first.c_str(), int(kv.second.size()));
        if (p && !kv.second.empty()) std::memcpy(p, kv.second.data(), kv.second.size());
    }
    bliss_files_loaded();
}
std::vector<u8> payload_of(const std::vector<u8>& file) { std::vector<u8> p; save_file_decode(file.data(), file.size(), nullptr, &p); return p; }
} // namespace

static int saves_test() {
    using namespace game;
    auto envi = [](const char* k, int d) { const char* v = std::getenv(k); return v ? std::atoi(v) : d; };
    const int REGIONS = envi("BLISS_SAVES_REGIONS", 32), BODIES = envi("BLISS_SAVES_BODIES", 1250);
    const int objects = REGIONS * (BODIES + 1) + 256;
    auto pow2 = [](int v) { int p = 1024; while (p < v) p <<= 1; return p; };
    bliss_set_cap("entities", pow2(objects + objects / 4));
    bliss_set_cap("renders", pow2(REGIONS * BODIES + 256));
    bliss_set_cap("component:MeshRenderer", pow2(REGIONS * BODIES + 64));
    bliss_set_cap("scene_kb", 65536);
    bliss_set_cap("save_kb", 65536);
    if (!bliss_init_config(16, 512, 16, 4, 1) || !bliss_init()) { std::fprintf(stderr, "saves: init failed\n"); return 1; }
    auto fail = [](const std::string& w) { std::fprintf(stderr, "saves: FAILED: %s\n", w.c_str()); return 1; };
    bliss_set_game_id("savetest");
    FakeStore st;
    std::vector<i32> movers;
    // a small world: a few objects with a mesh, the save is world_serialize's changes
    scene_new("Saves");
    const i32 mesh = i32(g_table.add_str("SM_Box"));
    for (int k = 0; k < 40; ++k) {
        const i32 e = g_entities.create(EntityPool::ROOT);
        g_entities.local(e).pos = { fp::from_int(k), fp_zero, fp_zero };
        g_comps.attach(u32(T_MESH), e); g_comps.set_field(u32(T_MESH), e, 0, mesh);
        movers.push_back(e);
    }
    scene_finish();
    g_engine.reset_sim();
    auto move = [&](int k, int x) { g_entities.local(movers[usize(k)]).pos.x = fp::from_int(x); g_entities.update_world(); };
    auto ser = [&]() { const int n = serialize_world(); return std::vector<u8>(g_ser.begin(), g_ser.begin() + n); };
    auto stored = [&](const char* name) { auto it = st.kv.find(name); return it == st.kv.end() ? std::vector<u8>() : it->second; };
    auto read_slot = [&](const char* slot) { std::vector<u8> b(usize(world_save_size(slot) > 0 ? world_save_size(slot) : 0));
        const int n = world_save_read(slot, b.data(), int(b.size())); if (n < 0) b.clear(); return b; };

    // ---- 1. a save, then a second: the first becomes the backup ----
    move(0, 100);
    const std::vector<u8> s1 = ser();
    if (!world_save_world("slot1", "Chapter 1")) return fail("world_save_world refused");
    if (world_save_status("slot1") != 1) return fail("a new save is not SAVING");
    fake_flush(st);
    if (world_save_status("slot1") != 1 || stored("saves/slot1.tmp").empty() || !stored("saves/slot1.bsv").empty())
        return fail("after the first flush the .tmp should be on storage and the .bsv not yet");
    fake_flush(st);
    if (world_save_status("slot1") != 2 || !stored("saves/slot1.tmp").empty() || payload_of(stored("saves/slot1.bsv")) != s1)
        return fail("after the second flush the save should be the .bsv, the .tmp gone, status SAVED");
    move(1, 200);
    const std::vector<u8> s2 = ser();
    world_save_world("slot1", "Chapter 2");
    fake_flush(st); fake_flush(st);
    if (world_save_status("slot1") != 2 || payload_of(stored("saves/slot1.bsv")) != s2 || payload_of(stored("saves/slot1.bak")) != s1)
        return fail("a second save should keep the first as the .bak");
    {
        char label[64]; double at = 0; int bytes = 0;
        if (!world_save_info("slot1", label, sizeof(label), &at, &bytes) || std::strcmp(label, "Chapter 2") || at < 1.7e12 || bytes != int(s2.size()))
            return fail("world_save_info is not the latest save's label, date and size");
        if (world_save_count() != 1 || std::strcmp(world_save_slot(0), "slot1")) return fail("the slot list");
    }
    std::printf("saves: a save lands in two flushes (the .tmp read back, then the swap); the previous becomes the .bak\n");

    // ---- 2. a reload at every point of a save ----
    move(2, 300);
    const std::vector<u8> s3 = ser();
    world_save_world("slot1", "Chapter 3");
    fake_reload(st);                                     // before anything reached storage
    if (read_slot("slot1") != s2 || world_save_recovered("slot1")) return fail("a reload before the first flush should keep the old save");
    world_save_write("slot1", s3.data(), int(s3.size()), "Chapter 3");
    fake_flush(st);                                      // the .tmp landed and was read back
    fake_reload(st);                                     // ...and the page went away before the swap
    if (read_slot("slot1") != s3 || !world_save_recovered("slot1")) return fail("a reload between the flushes should finish the swap at boot");
    fake_flush(st);
    if (payload_of(stored("saves/slot1.bsv")) != s3 || payload_of(stored("saves/slot1.bak")) != s2 || !stored("saves/slot1.tmp").empty())
        return fail("the boot's swap did not land as a normal one would");
    fake_reload(st);
    if (read_slot("slot1") != s3 || world_save_recovered("slot1")) return fail("after the recovered save a reload should read it plainly");
    std::printf("saves: a reload before, between and after the flushes always reads a whole save (between: the boot finishes it)\n");

    // ---- 3. a full store, and a read-back that differs ----
    bliss_storage_mirror(49.5 * 1048576.0, 50.0 * 1048576.0, 0);
    move(3, 400);
    const std::vector<u8> s4 = ser();
    world_save_world("slot1", "Chapter 4");
    const auto before = st.kv;
    fake_flush(st, "QuotaExceededError");
    if (world_save_status("slot1") != -1 || !std::strstr(world_save_error("slot1"), "Not enough browser storage") ||
        !std::strstr(world_save_error("slot1"), "is free"))
        return fail(std::string("a full store should fail with the storage sentence: ") + world_save_error("slot1"));
    if (st.kv != before) return fail("a failed flush changed storage");
    fake_reload(st);                                     // and a reload now still has the last good save
    if (read_slot("slot1") != s3) return fail("after a failed save the previous one should load");
    world_save_world("slot1", "Chapter 4");
    fake_flush(st, "QuotaExceededError");
    fake_flush(st); fake_flush(st);                      // space was freed: the retries go through
    if (world_save_status("slot1") != 2 || payload_of(stored("saves/slot1.bsv")) != s4) return fail("the retried save did not complete");
    world_save_world("slot1", "Chapter 4b");
    fake_flush(st, nullptr, true);                       // the store handed back other bytes
    if (world_save_status("slot1") != -1 || !std::strstr(world_save_error("slot1"), "could not be checked")) return fail("a read-back mismatch is not a failure");
    fake_flush(st); fake_flush(st);
    if (world_save_status("slot1") != 2) return fail("the save after a read-back mismatch did not complete");
    std::printf("saves: a full store fails with \"%s\"; storage untouched, retried, completed\n", "Not enough browser storage ... is free");

    // ---- 4. damage ----
    const std::vector<u8> latest = payload_of(stored("saves/slot1.bsv")), prev = payload_of(stored("saves/slot1.bak"));
    st.kv["saves/slot1.bsv"][st.kv["saves/slot1.bsv"].size() / 3] ^= 0x40;
    fake_reload(st);
    if (read_slot("slot1") != prev || !world_save_recovered("slot1")) return fail("a damaged save should fall back to the backup");
    st.kv["saves/slot1.bak"].resize(st.kv["saves/slot1.bak"].size() - 9);
    fake_reload(st);
    {
        std::vector<u8> b(64);
        if (world_save_read("slot1", b.data(), int(b.size())) != -2) return fail("both files damaged should read as -2");
        if (!std::strstr(world_save_error("slot1"), "damaged")) return fail("the damaged sentence");
    }
    (void)latest;
    std::printf("saves: a damaged save falls back to the one before (recovered); both damaged is refused\n");

    // ---- 5. export / import ----
    world_save_write("good", s2.data(), int(s2.size()), "Exported");
    fake_flush(st); fake_flush(st);
    const int en = bliss_save_export_prepare("good");
    if (en <= 0) return fail("nothing to export");
    const std::vector<u8> file(bliss_save_export_data(), bliss_save_export_data() + en);
    auto import = [&](const std::vector<u8>& bytes, const char* slot) {
        u8* p = bliss_save_import_begin(int(bytes.size()));
        if (p) std::memcpy(p, bytes.data(), bytes.size());
        return bliss_save_import_commit(slot, 0);
    };
    if (!import(file, "imported") || world_save_import_status() != 1) return fail("a good export did not import");
    fake_flush(st); fake_flush(st);
    if (read_slot("imported") != s2) return fail("the imported save does not read back as exported");
    std::vector<u8> junk(300, 7);
    if (import(junk, "x") || world_save_import_status() != -1 || !std::strstr(world_save_import_error(), "not a save")) return fail("junk imported");
    std::vector<u8> cut(file.begin(), file.begin() + long(file.size() / 2));
    if (import(cut, "x") || !std::strstr(world_save_import_error(), "damaged")) return fail("a cut-short file imported");
    const std::vector<u8> other = save_file_encode(s2.data(), s2.size(), "another_game", "", 1);
    if (import(other, "x") || !std::strstr(world_save_import_error(), "different game")) return fail("another game's save imported");
    bliss_save_import_commit("x", 1);
    if (world_save_import_status() != -2) return fail("a cancelled import");
    world_save_delete("imported");
    fake_flush(st);
    if (world_save_exists("imported") || !stored("saves/imported.bsv").empty()) return fail("a deleted slot is still there");
    std::printf("saves: export -> import into another slot reads back the same; junk, cut-short and another game's refused\n");

    // ---- 6. the player's UI scale ----
    {
        const int cv = g_uisys.add(-1, UI_CANVAS);
        g_uisys.set(cv, UIF_SCALE_MODE, 0);
        const int b = g_uisys.add(cv, UI_BUTTON);
        g_uisys.set(b, UIF_OFFSET_L, 100); g_uisys.set(b, UIF_OFFSET_T, 100); g_uisys.set(b, UIF_OFFSET_R, -200); g_uisys.set(b, UIF_OFFSET_B, -150);
        g_entities.update_world();
        bliss_frame(100.0);
        g_uisys.solve(1000, 600);
        float r0[4]; g_uisys.visible_rect(b, r0);
        const std::vector<u8> w0 = ser();
        world_ui_set_scale(1.5f);
        g_uisys.solve(1000, 600);
        float r1[4]; g_uisys.visible_rect(b, r1);
        if (std::fabs(r1[2] - r0[2] * 1.5f) > 0.01f || std::fabs(r1[0] - r0[0] * 1.5f) > 0.01f) return fail("the UI scale did not grow the button 1.5x");
        if (world_ui_scale() != 1.5f) return fail("world_ui_scale");
        world_ui_set_scale(9.f);
        if (world_ui_scale() != 3.f) return fail("the UI scale is not clamped");
        world_ui_set_scale(1.5f);
        if (ser() != w0) return fail("the UI scale changed the world's save");
        // the same tick with and without it: the hash is the sim's, the scale the player's
        const int n = bliss_snapshot_write();
        std::vector<u8> snap(g_bsav, g_bsav + n);
        bliss_frame(100.0);
        const u64 ha = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
        std::memcpy(g_bsav, snap.data(), snap.size());
        bliss_snapshot_restore(n);
        world_ui_set_scale(1.f);
        bliss_frame(100.0);
        const u64 hb = (u64(bliss_state_hash_hi()) << 32) | bliss_state_hash_lo();
        if (ha != hb) return fail("the UI scale moved the tick hash");
        bliss_shell_req_clear();
        std::printf("saves: the UI scale grows the UI 1.5x (clamped to 0.5..3); the save and the tick hash do not move\n");
    }

    // ---- 7. the size at a large scene's scale ----
    {
        scene_new("Dense scene");
        std::vector<i32> bodies;
        bodies.reserve(usize(REGIONS) * usize(BODIES));
        for (int r = 0; r < REGIONS; ++r) {
            const i32 region = g_entities.create(EntityPool::ROOT);
            g_entities.local(region).pos = { fp::from_int(r * 80), fp_zero, fp_zero };
            for (int b = 0; b < BODIES; ++b) {
                const i32 e = g_entities.create(region);
                g_entities.local(e).pos = { fp::from_ratio((b % 50) * 34, 1000), fp::from_ratio(300 + (b / 50 % 4) * 400, 1000), fp::from_ratio((b / 200) * 1500, 1000) };
                g_comps.attach(u32(T_MESH), e); g_comps.set_field(u32(T_MESH), e, 0, mesh);
                bodies.push_back(e);
            }
        }
        scene_finish();
        auto measure = [&](const char* what) {
            const std::vector<u8> raw = ser();
            const std::vector<u8> f = save_file_encode(raw.data(), raw.size(), "savetest", "", save_wall_ms());
            std::printf("  %-34s %8.1f KB raw, %8.1f KB as a save file (%.0f%%)\n", what, raw.size() / 1024.0, f.size() / 1024.0,
                        raw.empty() ? 0.0 : 100.0 * double(f.size()) / double(raw.size()));
            return f.size();
        };
        std::printf("saves: the size, %d regions x %d bodies (%u objects):\n", REGIONS, BODIES, g_entities.object_count());
        measure("fresh (nothing changed)");
        for (usize k = 0; k < bodies.size(); ++k) {
            Transform& t = g_entities.local(bodies[k]);
            t.pos.x = t.pos.x + fp::from_ratio(i32(1234 + (k % 97) * 13), 1000);
            t.pos.z = t.pos.z - fp::from_ratio(i32(911 + (k % 53) * 17), 1000);
        }
        g_entities.update_world();
        measure("every body moved");
        // the real game's saves, dumped from Edge (world_serialize at a 41k-object scene)
        if (const char* samples = std::getenv("BLISS_SAVE_SAMPLES")) {
            std::string list = samples;
            for (usize a = 0; a < list.size();) {
                usize b = list.find(';', a); if (b == std::string::npos) b = list.size();
                const std::string path = list.substr(a, b - a); a = b + 1;
                FILE* fp = std::fopen(path.c_str(), "rb");
                if (!fp) continue;
                std::vector<u8> raw; u8 buf[65536]; usize got;
                while ((got = std::fread(buf, 1, sizeof(buf), fp)) > 0) raw.insert(raw.end(), buf, buf + got);
                std::fclose(fp);
                const double t0 = bliss_now_ms();
                const std::vector<u8> f = save_file_encode(raw.data(), raw.size(), "demo", "", 0);
                const double t1 = bliss_now_ms();
                std::vector<u8> back;
                save_file_decode(f.data(), f.size(), nullptr, &back);
                const double t2 = bliss_now_ms();
                if (back != raw) return fail("a real save did not round-trip");
                std::printf("  %-34s %8.1f KB raw, %8.1f KB as a save file (%.0f%%), pack %.1f ms, unpack %.1f ms\n",
                            path.substr(path.find_last_of("/\\") + 1).c_str(), raw.size() / 1024.0, f.size() / 1024.0,
                            100.0 * double(f.size()) / double(raw.size()), t1 - t0, t2 - t1);
            }
        }
    }
    std::printf("saves OK\n");
    return 0;
}
