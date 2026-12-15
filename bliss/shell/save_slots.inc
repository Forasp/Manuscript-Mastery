// ---- SAVES THAT SURVIVE (2026-11-28; game/world_api.h ▸ SAVES, docs/saves.md) -----------------
// ---------------------------------------------------------------------------------------------
// Included by shell/main.cpp before main(). Save SLOTS over the file store (world_file_*, which the
// player shell keeps in IndexedDB). A slot is three files:
//     saves/<slot>.bsv   the save (engine/core/save_file.h: packed, checksummed, labelled)
//     saves/<slot>.bak   the PREVIOUS good save, kept for recovery
//     saves/<slot>.tmp   a save on its way in
// WRITE, VERIFY, THEN SWAP:
//   1. world_save_write packs the game's bytes, unpacks them again and compares (a save that
//      would not come back is never written), and writes <slot>.tmp;
//   2. the shell commits it to storage and READS IT BACK, byte for byte (bliss_files_flush_done
//      says whether it did and whether the bytes came back);
//   3. only then the swap: <slot>.bak := the current <slot>.bsv (if that one is good), <slot>.bsv
//      := the new save, <slot>.tmp deleted — ONE flush, which the shell writes as one IndexedDB
//      transaction: all of it lands or none of it does.
// A reload, a crash or a closed tab anywhere in that leaves a readable save: before step 2 the
// old .bsv and .bak are untouched (a .tmp that did not land is not there); between 2 and 3 the
// new save is a complete, checked .tmp, and the next boot finishes the swap (save_recover). A
// .bsv found damaged at load falls back to the .bak (world_save_recovered says it did).
// A write that fails (QuotaExceededError, a broken disk) keeps both good files, is retried by the
// shell with a back-off, and is reported: world_save_status -1 and world_save_error's sentence.
// Nothing here is sim state or hashed: saving never changes the world.

static std::string g_game_id;                 // the project's name (bliss_set_game_id): imports from another game are refused
// THE FILE STORE'S FLUSH, as the shell reports it
static int g_store_status = 0;                // 0 fine, -1 the last flush failed
static char g_store_error_name[48] = "";      // the browser's error name ("QuotaExceededError")
static double g_storage_used = -1, g_storage_quota = -1;   // navigator.storage.estimate() (bytes; -1 unknown)
static bool g_storage_persisted = false;
static bool g_storage_persist_asked = false;

static u64 save_wall_ms() {
#ifdef __EMSCRIPTEN__
    return u64(EM_ASM_DOUBLE({ return Date.now(); }));
#else
    return u64(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count());
#endif
}

struct SaveSlotState {
    std::string slot;
    int status = 0;            // world_save_status: 0 none this session, 1 saving, 2 saved, -1 failed
    int phase = 0;             // 0 idle, 1 .tmp written (waiting for it to land and read back), 2 swap written
    u32 tmp_gen = 0, main_gen = 0;
    bool recovered = false;    // the last read fell back to .bak, or the boot finished an interrupted save
    std::string error;
};
static std::vector<SaveSlotState> g_saves;
static SaveSlotState* save_state(const std::string& slot, bool make) {
    for (auto& s : g_saves) if (s.slot == slot) return &s;
    if (!make) return nullptr;
    g_saves.push_back(SaveSlotState{}); g_saves.back().slot = slot;
    return &g_saves.back();
}
static bool save_slot_ok(const char* slot) {
    if (!slot || !*slot) return false;
    usize n = 0;
    for (const char* p = slot; *p; ++p, ++n) {
        const char c = *p;
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
    }
    return n <= 32;
}
static std::string save_path(const std::string& slot, const char* ext) { return "saves/" + slot + ext; }
// the file store, raw (these bypass world_file_write's refusal: a save checks that itself)
static FileRec* save_put(const std::string& name, const u8* data, usize n, bool verify) {
    FileRec* f = file_find(name.c_str());
    if (!f) { g_files.push_back(FileRec{}); f = &g_files.back(); f->name = name; }
    f->data.assign(data, data + n);
    f->dirty = true; f->deleted = false; f->verify = verify; ++f->gen;
    return f;
}
static void save_del(const std::string& name) {
    if (FileRec* f = file_find(name.c_str())) { f->deleted = true; f->dirty = true; f->data.clear(); f->verify = false; ++f->gen; }
}
static int save_decode_file(const std::string& name, SaveFileInfo* info, std::vector<u8>* payload) {
    const FileRec* f = file_find(name.c_str());
    if (!f) return -1;
    return save_file_decode(f->data.data(), f->data.size(), info, payload);
}
// a size for a sentence: "640 KB", "1.4 MB"
static std::string save_size_text(double bytes) {
    char t[32];
    if (bytes < 0) bytes = 0;
    if (bytes < 1048576.0) std::snprintf(t, sizeof(t), "%.0f KB", bytes / 1024.0 < 1 ? 1.0 : bytes / 1024.0);
    else std::snprintf(t, sizeof(t), "%.1f MB", bytes / 1048576.0);
    return t;
}
// the sentence a game shows when a write failed
static void save_fail_text(std::string& out, usize need) {
    char m[320];
    if (!std::strcmp(g_store_error_name, "QuotaExceededError")) {
        if (g_storage_quota > 0 && g_storage_used >= 0)
            std::snprintf(m, sizeof(m), "Not enough browser storage to save: this save needs about %s and %s is free. "
                          "Delete an old save, or allow this site more storage in the browser's settings.",
                          save_size_text(double(need)).c_str(), save_size_text(g_storage_quota - g_storage_used).c_str());
        else
            std::snprintf(m, sizeof(m), "Not enough browser storage to save (about %s is needed). "
                          "Delete an old save, or allow this site more storage in the browser's settings.", save_size_text(double(need)).c_str());
    } else if (!std::strcmp(g_store_error_name, "VerifyError")) {
        std::snprintf(m, sizeof(m), "The save could not be checked after writing it (the browser's storage returned different bytes). "
                      "Your previous save is safe; try again.");
    } else {
        std::snprintf(m, sizeof(m), "The browser could not store the save (%s). Your previous save is safe; it will try again.",
                      g_store_error_name[0] ? g_store_error_name : "storage error");
    }
    out = m;
}
// step 3 for one slot: .bak := the good .bsv, .bsv := .tmp, .tmp gone
static void save_swap(SaveSlotState& s) {
    const std::string tmp = save_path(s.slot, ".tmp"), main = save_path(s.slot, ".bsv"), bak = save_path(s.slot, ".bak");
    FileRec* t = file_find(tmp.c_str());
    if (!t) { s.phase = 0; s.status = -1; s.error = "the save on its way in was lost"; return; }
    std::vector<u8> bytes = t->data;
    if (FileRec* m = file_find(main.c_str())) {
        SaveFileInfo info;
        if (save_file_decode(m->data.data(), m->data.size(), &info, nullptr) == SAVEF_OK) {
            const std::vector<u8> old = m->data;
            save_put(bak, old.data(), old.size(), false);
        }   // a damaged .bsv is not worth keeping: the .bak stays the good one
    }
    s.main_gen = save_put(main, bytes.data(), bytes.size(), true)->gen;
    save_del(tmp);
    s.phase = 2;
}
// THE FLUSH'S OUTCOME (from bliss_files_flush_done): move each save on
static void saves_after_flush(bool ok) {
    for (auto& s : g_saves) {
        if (s.phase == 0) continue;
        const std::string name = save_path(s.slot, s.phase == 1 ? ".tmp" : ".bsv");
        const FileRec* f = file_find(name.c_str());
        const u32 want = s.phase == 1 ? s.tmp_gen : s.main_gen;
        const bool landed = ok && f && !f->dirty && !f->inflight && f->gen == want;
        if (!ok) {
            s.status = -1;
            save_fail_text(s.error, f ? f->data.size() * (s.phase == 1 ? 1 : 2) : 0);
            continue;                                  // the shell retries; a later success moves it on
        }
        if (!landed) continue;                         // not in this flush (or rewritten since)
        if (s.phase == 1) save_swap(s);                // checked on storage: now the swap
        else { s.phase = 0; s.status = 2; s.error.clear(); }
    }
}
// BOOT: a .tmp left by an interrupted save (the page went away between steps 2 and 3) is a
// complete, checked save: if it is good and newer than the .bsv (or the .bsv is missing or
// damaged), the swap is finished now; otherwise it is dropped.
static void saves_recover() {
    std::vector<std::string> tmps;
    for (auto& f : g_files)
        if (!f.deleted && f.name.size() > 10 && !f.name.compare(0, 6, "saves/") && !f.name.compare(f.name.size() - 4, 4, ".tmp"))
            tmps.push_back(f.name.substr(6, f.name.size() - 10));
    for (const std::string& slot : tmps) {
        SaveFileInfo ti, mi;
        const int tr = save_decode_file(save_path(slot, ".tmp"), &ti, nullptr);
        const int mr = save_decode_file(save_path(slot, ".bsv"), &mi, nullptr);
        SaveSlotState& s = *save_state(slot, true);
        if (tr == SAVEF_OK && (mr != SAVEF_OK || ti.saved_at_ms >= mi.saved_at_ms)) {
            save_swap(s);
            s.status = 1; s.recovered = true;
        } else {
            save_del(save_path(slot, ".tmp"));
        }
    }
}

// ---- the shell's side ----
// the flush handshake: begin marks what is dirty as IN FLIGHT (the shell then reads it with
// bliss_file_inflight / _verify and the data calls), done says whether the transaction committed
// and the read-back matched. A failure puts what was in flight back to dirty, to be retried.
BLISS_EXPORT int bliss_files_flush_begin() {
    int n = 0;
    for (auto& f : g_files) if (f.dirty) { f.dirty = false; f.inflight = true; f.inflight_gen = f.gen; ++n; }
    return n;
}
BLISS_EXPORT int bliss_file_inflight(int i) { return (i >= 0 && i < int(g_files.size()) && g_files[i].inflight) ? (g_files[i].deleted ? 2 : 1) : 0; }
BLISS_EXPORT int bliss_file_verify(int i) { return (i >= 0 && i < int(g_files.size()) && g_files[i].inflight && g_files[i].verify) ? 1 : 0; }
BLISS_EXPORT void bliss_files_flush_done(int ok, const char* error_name) {
    for (auto& f : g_files) {
        if (!f.inflight) continue;
        f.inflight = false;
        if (!ok && f.gen == f.inflight_gen) f.dirty = true;      // not rewritten since: retry these bytes
    }
    if (ok) {
        std::vector<FileRec> keep;                               // tombstones that landed are gone
        for (auto& f : g_files) if (!(f.deleted && !f.dirty)) keep.push_back(std::move(f));
        g_files.swap(keep);
        g_store_status = 0; g_store_error_name[0] = 0;
    } else {
        g_store_status = -1; g_page_write_failed = true;
        std::snprintf(g_store_error_name, sizeof(g_store_error_name), "%s", error_name && *error_name ? error_name : "UnknownError");
    }
    saves_after_flush(ok != 0);
}
// boot: every stored file is in (bliss_file_load_begin): finish what a reload interrupted
BLISS_EXPORT void bliss_files_loaded() { saves_recover(); }
BLISS_EXPORT void bliss_set_game_id(const char* id) { g_game_id = id ? id : ""; }
BLISS_EXPORT void bliss_storage_mirror(double used, double quota, int persisted) {
    g_storage_used = used; g_storage_quota = quota; g_storage_persisted = persisted != 0;
}
BLISS_EXPORT int bliss_store_status() { return g_store_status; }
// EXPORT: the bytes the shell hands the player as a file (the good .bsv, else the .bak)
static std::vector<u8> g_export;
BLISS_EXPORT int bliss_save_export_prepare(const char* slot) {
    g_export.clear();
    if (!save_slot_ok(slot)) return 0;
    for (const char* ext : { ".bsv", ".bak" }) {
        const FileRec* f = file_find(save_path(slot, ext).c_str());
        if (f && save_file_decode(f->data.data(), f->data.size(), nullptr, nullptr) == SAVEF_OK) { g_export = f->data; break; }
    }
    return int(g_export.size());
}
BLISS_EXPORT const u8* bliss_save_export_data() { return g_export.empty() ? nullptr : g_export.data(); }
// IMPORT: the shell copies the chosen file in, then commits it to a slot (or reports a cancel)
static std::vector<u8> g_import;
static int g_import_status = 0;              // world_save_import_status: 0 none / waiting, 1 imported, -1 refused, -2 cancelled
static std::string g_import_error;
BLISS_EXPORT u8* bliss_save_import_begin(int len) {
    if (len <= 0 || len > int(SAVE_MAX_RAW)) return nullptr;
    g_import.assign(usize(len), 0);
    return g_import.data();
}
static bool save_write_file(const std::string& slot, const std::vector<u8>& file);
BLISS_EXPORT int bliss_save_import_commit(const char* slot, int cancelled) {
    if (cancelled) { g_import_status = -2; g_import_error = "no file was chosen"; g_import.clear(); return 0; }
    SaveFileInfo info;
    int e = save_file_decode(g_import.data(), g_import.size(), &info, nullptr);
    if (e == SAVEF_OK) e = save_check_game(info, g_game_id.c_str());
    if (e != SAVEF_OK || !save_slot_ok(slot)) {
        g_import_status = -1; g_import_error = e != SAVEF_OK ? save_file_error_text(e) : "no such save slot";
        g_import.clear(); return 0;
    }
    if (!save_write_file(slot, g_import)) { g_import_status = -1; g_import_error = "saves cannot be written now"; g_import.clear(); return 0; }
    g_import_status = 1; g_import_error.clear(); g_import.clear();
    return 1;
}

// the .tmp of a slot: step 1 (its bytes already checked)
static bool save_write_file(const std::string& slot, const std::vector<u8>& file) {
    using game::file_writes_refused;
    if (file_writes_refused()) return false;
    SaveSlotState& s = *save_state(slot, true);
    s.tmp_gen = save_put(save_path(slot, ".tmp"), file.data(), file.size(), true)->gen;
    s.phase = 1; s.status = 1; s.error.clear(); s.recovered = false;
    // the first save asks the browser to keep this site's storage (not evicted under pressure)
    if (!g_storage_persist_asked) { g_storage_persist_asked = true; shell_req(REQ_STORAGE_PERSIST, 0, nullptr); }
    return true;
}

namespace game {
bool world_save_write(const char* slot, const unsigned char* data, int len, const char* label);
bool world_save_world(const char* slot, const char* label);
int  world_save_status(const char* slot);
const char* world_save_error(const char* slot);
bool world_save_recovered(const char* slot);
int  world_save_count();
int  world_deserialize_status();
}
// for tools and tests (a game calls world_save_*)
BLISS_EXPORT int bliss_save_status(const char* slot) { return game::world_save_status(slot); }
BLISS_EXPORT const char* bliss_save_error(const char* slot) { return game::world_save_error(slot); }
BLISS_EXPORT int bliss_save_recovered(const char* slot) { return game::world_save_recovered(slot) ? 1 : 0; }
BLISS_EXPORT int bliss_save_count() { return game::world_save_count(); }
BLISS_EXPORT int bliss_save_import_status() { return g_import_status; }
BLISS_EXPORT const char* bliss_save_import_error() { return g_import_error.c_str(); }
BLISS_EXPORT int bliss_deserialize_status() { return game::world_deserialize_status(); }
// any bytes into a slot, and a slot's bytes back (tools, tests: a save of the full house's size)
static std::vector<u8> g_save_io;
BLISS_EXPORT u8* bliss_save_io_buffer(int len) { if (len < 0 || len > int(SAVE_MAX_RAW)) return nullptr; g_save_io.assign(usize(len), 0); return g_save_io.data(); }
BLISS_EXPORT int bliss_save_write_buffer(const char* slot, const char* label) {
    return game::world_save_write(slot, g_save_io.data(), int(g_save_io.size()), label) ? 1 : 0;
}
int game_save_read_vec(const char* slot, std::vector<u8>& out);
BLISS_EXPORT int bliss_save_read_buffer(const char* slot) { return game_save_read_vec(slot, g_save_io); }
BLISS_EXPORT const u8* bliss_save_io_data() { return g_save_io.empty() ? nullptr : g_save_io.data(); }
// a slot's stored size (the packed .bsv), for a load screen's "1.2 MB" and for tests
BLISS_EXPORT int bliss_save_file_size(const char* slot) {
    if (!save_slot_ok(slot)) return -1;
    const FileRec* f = file_find(save_path(slot, ".bsv").c_str());
    return f ? int(f->data.size()) : -1;
}

static bool save_write_any(const char* slot, const unsigned char* data, int len, const char* label);
// WHAT CAME OF THE LAST PAGE_SAVE_ASKED, for the shell's message: 1 the game saved and everything is on storage, 2 it
// said there was nothing to save, 0 still on its way, -1 not saved (the game says so, or a write was refused or
// failed), -2 no answer (no hook, or one that says nothing)
BLISS_EXPORT int bliss_page_save_result() {
    if (g_page_save_answer == 0) return -2;
    if (g_page_save_answer == 2) return 2;
    if (g_page_save_answer < 0 || g_page_write_refused) return -1;
    bool busy = false;
    for (auto& f : g_files) busy |= f.dirty || f.inflight;
    for (auto& s : g_saves) busy |= s.phase != 0;
    return !busy ? 1 : g_page_write_failed ? -1 : 0;     // (failed since this event: an older failure is being retried)
}

namespace game {
bool world_save_write(const char* slot, const unsigned char* data, int len, const char* label) {
    const bool ok = save_write_any(slot, data, len, label);
    if (!ok) g_page_write_refused = true;
    return ok;
}
} // namespace game
static bool save_write_any(const char* slot, const unsigned char* data, int len, const char* label) {
    using game::file_writes_refused;
    if (!save_slot_ok(slot) || len < 0 || (len > 0 && !data) || u32(len) > SAVE_MAX_RAW || file_writes_refused()) return false;
    std::vector<u8> file = save_file_encode(data, usize(len), g_game_id.c_str(), label ? label : "", save_wall_ms());
    // a save that would not come back is never written: unpack it and compare
    std::vector<u8> back;
    if (save_file_decode(file.data(), file.size(), nullptr, &back) != SAVEF_OK || back.size() != usize(len) ||
        (len > 0 && std::memcmp(back.data(), data, usize(len)) != 0)) {
        SaveSlotState& s = *save_state(slot, true);
        s.status = -1; s.error = "the save did not survive being packed (nothing was written)";
        return false;
    }
    return save_write_file(slot, file);
}
namespace game {
bool world_save_world(const char* slot, const char* label) {
    const int n = serialize_world();
    if (n <= 0) {
        if (save_slot_ok(slot)) { SaveSlotState& s = *save_state(slot, true); s.status = -1; s.error = g_ser_error; }
        g_page_write_refused = true;
        return false;
    }
    return world_save_write(slot, g_ser.data(), n, label);
}
int world_save_status(const char* slot) {
    const SaveSlotState* s = slot ? save_state(slot, false) : nullptr;
    return s ? s->status : 0;
}
const char* world_save_error(const char* slot) {
    const SaveSlotState* s = slot ? save_state(slot, false) : nullptr;
    return s ? s->error.c_str() : "";
}
bool world_save_exists(const char* slot) {
    if (!save_slot_ok(slot)) return false;
    return file_find(save_path(slot, ".bsv").c_str()) || file_find(save_path(slot, ".bak").c_str()) ||
           file_find(save_path(slot, ".tmp").c_str());
}
// the readable file of a slot: the .bsv, else the .bak (recovered), else a pending .tmp
static int save_best(const char* slot, SaveFileInfo* info, std::vector<u8>* payload, bool* from_bak) {
    if (!save_slot_ok(slot)) return -1;
    int first = -1;
    for (const char* ext : { ".bsv", ".bak", ".tmp" }) {
        const int r = save_decode_file(save_path(slot, ext), info, payload);
        if (r == SAVEF_OK) { if (from_bak) *from_bak = !std::strcmp(ext, ".bak"); return SAVEF_OK; }
        if (first < 0 && r >= 0) first = r;
    }
    return first;     // -1: nothing there; else why the first file there is unreadable
}
int world_save_size(const char* slot);
} // namespace game
int game_save_read_vec(const char* slot, std::vector<u8>& out) {
    const int n = game::world_save_size(slot);
    if (n < 0) { out.clear(); return -1; }
    out.assign(usize(n), 0);
    const int r = game::world_save_read(slot, out.data(), n);
    if (r < 0) out.clear();
    return r;
}
namespace game {
int world_save_size(const char* slot) {
    SaveFileInfo info;
    return save_best(slot, &info, nullptr, nullptr) == SAVEF_OK ? int(info.raw_len) : -1;
}
int world_save_read(const char* slot, unsigned char* out, int cap) {
    std::vector<u8> payload;
    bool bak = false;
    SaveFileInfo info;
    const int r = save_best(slot, &info, &payload, &bak);
    SaveSlotState* s = save_slot_ok(slot) ? save_state(slot, true) : nullptr;
    if (r != SAVEF_OK) {
        if (s) s->error = r < 0 ? "there is no save in this slot" : save_file_error_text(r);
        return r < 0 ? -1 : -2;
    }
    if (s && bak) { s->recovered = true; s->error = "the latest save was damaged; the one before it was loaded"; }
    if (!out || cap < int(payload.size())) return int(payload.size()) > 0 ? -3 : 0;
    std::memcpy(out, payload.data(), payload.size());
    return int(payload.size());
}
bool world_save_recovered(const char* slot) {
    const SaveSlotState* s = slot ? save_state(slot, false) : nullptr;
    return s && s->recovered;
}
bool world_save_load_world(const char* slot) {
    std::vector<u8> payload;
    bool bak = false;
    SaveFileInfo info;
    SaveSlotState* s = save_slot_ok(slot) ? save_state(slot, true) : nullptr;
    const int r = save_best(slot, &info, &payload, &bak);
    if (r != SAVEF_OK) { if (s) s->error = r < 0 ? "there is no save in this slot" : save_file_error_text(r); return false; }
    if (!world_deserialize_check(payload.data(), int(payload.size()))) { if (s) s->error = g_ser_error; return false; }
    if (s && bak) { s->recovered = true; s->error = "the latest save was damaged; the one before it was loaded"; }
    const char* scene = world_serial_scene(payload.data(), int(payload.size()), 0);
    if (scene && *scene) world_scene_go(scene);
    world_deserialize(payload.data(), int(payload.size()));
    return true;
}
int world_save_count() {
    int n = 0;
    for (auto& f : g_files)
        if (!f.deleted && f.name.size() > 10 && !f.name.compare(0, 6, "saves/") && !f.name.compare(f.name.size() - 4, 4, ".bsv")) ++n;
    return n;
}
const char* world_save_slot(int i) {
    static std::string out;
    for (auto& f : g_files)
        if (!f.deleted && f.name.size() > 10 && !f.name.compare(0, 6, "saves/") && !f.name.compare(f.name.size() - 4, 4, ".bsv") && i-- == 0) {
            out = f.name.substr(6, f.name.size() - 10);
            return out.c_str();
        }
    return "";
}
bool world_save_info(const char* slot, char* label, int label_cap, double* saved_at_ms, int* bytes) {
    SaveFileInfo info;
    if (save_best(slot, &info, nullptr, nullptr) != SAVEF_OK) return false;
    if (label && label_cap > 0) { std::snprintf(label, usize(label_cap), "%s", info.label.c_str()); }
    if (saved_at_ms) *saved_at_ms = double(info.saved_at_ms);
    if (bytes) *bytes = int(info.raw_len);
    return true;
}
void world_save_delete(const char* slot) {
    if (!save_slot_ok(slot) || file_writes_refused()) return;
    for (const char* ext : { ".bsv", ".bak", ".tmp" }) save_del(save_path(slot, ext));
    if (SaveSlotState* s = save_state(slot, false)) { s->phase = 0; s->status = 0; s->error.clear(); s->recovered = false; }
}
bool world_save_export(const char* slot, const char* file_name) {
    if (bliss_save_export_prepare(slot) <= 0) return false;
    char t[160];
    std::snprintf(t, sizeof(t), "%s\t%s", slot, file_name && *file_name ? file_name : slot);
    shell_req(REQ_SAVE_EXPORT, 0, t);
    return true;
}
void world_save_import(const char* slot) {
    if (!save_slot_ok(slot)) { g_import_status = -1; g_import_error = "no such save slot"; return; }
    g_import_status = 0; g_import_error.clear();
    shell_req(REQ_SAVE_IMPORT, 0, slot);
}
int world_save_import_status() { return g_import_status; }
// THE IMPORT OFFERED (world_api.h): the slot and the action the game offers this frame, read by the shell's own keydown
static std::string g_import_offer_slot, g_import_offer_action;
static bool g_import_taken = false;
// (AN OFFER LASTS THE FRAME THAT MADE IT, and the key presses until the next: a game that stops offering -- its frame hook
//  not run, a scene changed -- leaves none standing; fp-engine, folding this into round 21)
static u64 g_import_offer_frame = ~u64(0);
void world_save_import_offer(const char* slot, const char* action) {
    g_import_offer_slot = slot && save_slot_ok(slot) ? slot : "";
    g_import_offer_action = g_import_offer_slot.empty() || !action ? "" : action;
    g_import_offer_frame = g_frames_run;
}
static bool import_offer_live() { return g_import_offer_frame == g_frames_run && !g_import_offer_slot.empty(); }
bool world_save_import_taken() { const bool t = g_import_taken; g_import_taken = false; return t; }
BLISS_EXPORT const char* bliss_save_import_offer_slot() { return import_offer_live() ? g_import_offer_slot.c_str() : ""; }
BLISS_EXPORT const char* bliss_save_import_offer_action() { return import_offer_live() ? g_import_offer_action.c_str() : ""; }
// the shell opened the picker for the offered slot (in the press): the import is under way, as world_save_import starts it
BLISS_EXPORT int bliss_save_import_take(const char* slot) {
    if (!slot || !import_offer_live() || g_import_offer_slot != slot) return 0;
    g_import_status = 0; g_import_error.clear(); g_import_taken = true;
    return 1;
}
const char* world_save_import_error() { return g_import_error.c_str(); }
bool world_storage_estimate(double* used, double* quota) {
    if (used) *used = g_storage_used;
    if (quota) *quota = g_storage_quota;
    return g_storage_quota > 0;
}
bool world_storage_persisted() { return g_storage_persisted; }
} // namespace game
