// ---- THE DATA PACK (2026-11-28; engine/core/data_pack.h, docs/shipping.md ▸ The data pack) ------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp in both builds. A game's data files, beside the wasm instead of in it.
// The shell loads the pack BEFORE bliss_init (the game reads its catalogue while it registers its
// components, inside bliss_init), so nothing here uses the engine's heaps: plain memory, kept for
// the life of the page. A build that ships one says so (CMake BLISS_DATA_PACK: the file is copied
// beside bliss.js as game_data.bdp and bliss_data_pack_expected() is 1), so a shell fetches it only
// when there is one. A native harness loads the file from disk (bliss_data_pack_load_file).

static std::vector<u8> g_dp_file;              // the .bdp as fetched (until commit)
static std::vector<u8> g_dp_payload;           // the payload the entries point into
static std::vector<DataPackEntry> g_dp_entries;
static std::string g_dp_error = "no data pack loaded";

BLISS_EXPORT int bliss_data_pack_expected() {
#ifdef BLISS_HAS_DATA_PACK
    return 1;
#else
    return 0;
#endif
}
// the shell: room for the fetched bytes, then commit (the number of files, or -1: bliss_data_pack_error)
BLISS_EXPORT u8* bliss_data_pack_begin(int len) {
    if (len <= 0 || u32(len) > SAVE_MAX_RAW) return nullptr;
    g_dp_file.assign(usize(len), 0);
    return g_dp_file.data();
}
static int data_pack_commit_bytes(const u8* p, usize n) {
    std::vector<u8> payload;
    std::vector<DataPackEntry> entries;
    std::string err;
    if (!data_pack_open(p, n, payload, err) || !data_pack_parse(payload, entries, err)) {
        g_dp_error = err;
        std::printf("[bliss] data pack refused: %s\n", err.c_str());
        return -1;
    }
    g_dp_payload.swap(payload);
    g_dp_entries.swap(entries);
    g_dp_error.clear();
    std::printf("[bliss] data pack: %u files, %.1f MB\n", unsigned(g_dp_entries.size()), double(g_dp_payload.size()) / 1048576.0);
    return int(g_dp_entries.size());
}
BLISS_EXPORT int bliss_data_pack_commit() {
    const int r = data_pack_commit_bytes(g_dp_file.data(), g_dp_file.size());
    std::vector<u8>().swap(g_dp_file);                  // the fetched copy is not kept
    return r;
}
BLISS_EXPORT const char* bliss_data_pack_error() { return g_dp_error.c_str(); }
#ifndef __EMSCRIPTEN__
BLISS_EXPORT int bliss_data_pack_load_file(const char* path) {
    FILE* f = path ? std::fopen(path, "rb") : nullptr;
    if (!f) { g_dp_error = std::string("cannot open ") + (path ? path : "(null)"); return -1; }
    std::vector<u8> bytes;
    u8 buf[65536];
    usize got;
    while ((got = std::fread(buf, 1, sizeof(buf), f)) > 0) bytes.insert(bytes.end(), buf, buf + got);
    std::fclose(f);
    return data_pack_commit_bytes(bytes.data(), bytes.size());
}
#endif
BLISS_EXPORT int bliss_data_file_count() { return int(g_dp_entries.size()); }

namespace game {
int world_data_file_count() { return int(g_dp_entries.size()); }
const char* world_data_file_name(int i) { return (i >= 0 && i < int(g_dp_entries.size())) ? g_dp_entries[usize(i)].name.c_str() : ""; }
const char* world_data_file_text(int i, int* len) {
    if (i < 0 || i >= int(g_dp_entries.size())) { if (len) *len = 0; return nullptr; }
    const DataPackEntry& e = g_dp_entries[usize(i)];
    if (len) *len = int(e.len);
    return reinterpret_cast<const char*>(g_dp_payload.data() + e.offset);
}
const char* world_data_file(const char* name, int* len) {
    if (name) for (usize i = 0; i < g_dp_entries.size(); ++i)
        if (g_dp_entries[i].name == name) return world_data_file_text(int(i), len);
    if (len) *len = 0;
    return nullptr;
}
const char* world_data_pack_error() { return g_dp_error.c_str(); }
} // namespace game
