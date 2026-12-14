// ---- THE DATA PACK, PROVED (bliss_smoke --data-pack <file.bdp> name=path ...; 2026-11-28) -------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). ctest data_pack (tests/data_pack_test.cmake) writes a
// pack with tools/data_pack.py from tests/fixtures/data_pack*, then runs this with the names and
// files it must hold, in order. What it proves:
//   1. the pack tools/data_pack.py wrote loads (bliss_data_pack_load_file) BEFORE bliss_init, and
//      world_data_file_* give every file back in the order and under the name given, byte for
//      byte, each text NUL-terminated; by name too; an unknown name is nullptr;
//   2. a pack with a flipped byte, one cut short, and a save file that is not a data pack are
//      refused with a reason, and the pack already loaded stays as it was;
//   3. the engine's own writer (data_pack_payload + save_file_encode, packed) round-trips;
//   4. bliss_init after it changes nothing of the pack (it uses no engine heap).

static int data_pack_test(int argc, char** argv) {
    using namespace game;
    auto fail = [](const std::string& w) { std::fprintf(stderr, "data pack: FAILED: %s\n", w.c_str()); return 1; };
    if (argc < 3) return fail("usage: --data-pack <file.bdp> name=path ...");
    auto slurp = [](const char* p) { std::vector<u8> v; FILE* f = std::fopen(p, "rb"); if (!f) return v; u8 b[65536]; usize n;
                                     while ((n = std::fread(b, 1, sizeof(b), f)) > 0) v.insert(v.end(), b, b + n); std::fclose(f); return v; };
    // 1. before the engine boots
    const int n = bliss_data_pack_load_file(argv[2]);
    if (n != argc - 3) { char m[160]; std::snprintf(m, sizeof(m), "the pack holds %d files, want %d (%s)", n, argc - 3, bliss_data_pack_error()); return fail(m); }
    auto check_all = [&]() -> std::string {
        for (int i = 3; i < argc; ++i) {
            const char* eq = std::strchr(argv[i], '=');
            if (!eq) return std::string("bad argument ") + argv[i];
            const std::string name(argv[i], usize(eq - argv[i])), path(eq + 1);
            const std::vector<u8> want = slurp(path.c_str());
            int len = -1;
            const char* t = world_data_file_text(i - 3, &len);
            if (name != world_data_file_name(i - 3)) return "file " + std::to_string(i - 3) + " is " + world_data_file_name(i - 3) + ", want " + name;
            if (!t || len != int(want.size()) || std::memcmp(t, want.data(), want.size()) != 0 || t[len] != 0) return name + ": not byte for byte, or not NUL-terminated";
            int l2 = -1;
            if (world_data_file(name.c_str(), &l2) != t || l2 != len) return name + ": not found by name";
        }
        if (world_data_file("no/such/file.json", nullptr) != nullptr) return "an unknown name answered";
        return "";
    };
    std::string e = check_all();
    if (!e.empty()) return fail(e);
    std::printf("data pack: %d files from tools/data_pack.py, in order, byte for byte, NUL-terminated, by name\n", n);
    // 2. refusals keep the loaded pack
    const std::vector<u8> good = slurp(argv[2]);
    auto commit = [&](std::vector<u8> bytes) { u8* p = bliss_data_pack_begin(int(bytes.size())); if (!p) return -2; std::memcpy(p, bytes.data(), bytes.size()); return bliss_data_pack_commit(); };
    std::vector<u8> flip = good; flip[flip.size() / 2] ^= 0x10;
    if (commit(flip) != -1 || !std::strstr(bliss_data_pack_error(), "damaged")) return fail(std::string("a flipped byte: ") + bliss_data_pack_error());
    std::vector<u8> cut(good.begin(), good.begin() + long(good.size() - 7));
    if (commit(cut) != -1) return fail("a pack cut short was taken");
    const std::vector<u8> sav = save_file_encode(good.data(), 40, "test", "Chapter 1", 0);
    if (commit(sav) != -1 || !std::strstr(bliss_data_pack_error(), "not a data pack")) return fail(std::string("a save file: ") + bliss_data_pack_error());
    e = check_all();
    if (!e.empty()) return fail("after the refusals: " + e);
    std::printf("data pack: a flipped byte, a cut-short pack and a save file refused; the loaded pack kept\n");
    // 3. the engine's own writer, packed
    {
        std::vector<std::pair<std::string, std::vector<u8>>> files;
        for (int k = 0; k < 40; ++k) {
            std::string body = "{\"k\": " + std::to_string(k) + ", \"text\": \"" + std::string(size_t(200 + k * 13), char('a' + k % 26)) + "\"}";
            files.push_back({ "gen/" + std::to_string(k) + ".json", std::vector<u8>(body.begin(), body.end()) });
        }
        const std::vector<u8> payload = data_pack_payload(files);
        const std::vector<u8> file = save_file_encode(payload.data(), payload.size(), "test", "bliss data pack", 0);
        std::vector<u8> back; std::vector<DataPackEntry> idx; std::string err;
        if (!data_pack_open(file.data(), file.size(), back, err) || !data_pack_parse(back, idx, err) || idx.size() != files.size())
            return fail("the engine's writer: " + err);
        for (usize k = 0; k < files.size(); ++k)
            if (idx[k].name != files[k].first || idx[k].len != files[k].second.size() ||
                std::memcmp(back.data() + idx[k].offset, files[k].second.data(), idx[k].len) != 0) return fail("the engine's writer: entry " + std::to_string(k));
        std::printf("data pack: the engine's writer round-trips (40 files, %u -> %u bytes packed)\n", unsigned(payload.size()), unsigned(file.size()));
    }
    // 4. the engine boots over it
    if (!bliss_init()) return fail("init");
    e = check_all();
    if (!e.empty()) return fail("after bliss_init: " + e);
    std::printf("data pack OK\n");
    return 0;
}
