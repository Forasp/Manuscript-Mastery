// ANONYMOUS PLAY COUNTS: mm_metrics.h, docs/metrics.md. What a batch holds (deploy/web/api.js checks every field):
//   v      the release version, "0.1.17" (a dev or test build has none, and sends nothing)
//   visit  how a world began this visit: "new", "continue" or "ngplus" ("" none since the last batch)
//   s, r   books shelved, books opened to read, by this screen's keeper
//   h      hints bought (the house's: host or solo only)
//   f      1: an ending was reached (host or solo only)
//   ng     1: New Game Plus was begun
//   u      the catalogue ids of the rooms unlocked (host or solo only)
//   t      only when the page closes: the time played this visit, in a bucket of minutes ("0-5" ... "120+")
// Shared-world things (rooms, hints, endings) are counted by the host alone, so a co-op house counts them once.
#include "mm_metrics.h"

#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "mm_types.h"
#include "mm_world.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace mm {
extern const char* const BUILD_VERSION;   // generated (tools/version.cmake): "v0.1.1", or "dev · <commit>"

namespace metrics {

namespace {

constexpr float SEND_MS = 5.f * 60.f * 1000.f;   // a batch about every five minutes of play
constexpr float MIRROR_MS = 10.f * 1000.f;       // the page's copy of the batch, for when it closes, kept this fresh
constexpr int ROOMS = 128;

struct Pending {
    std::string visit;
    int shelved = 0, read = 0, hints = 0, finished = 0, ngplus = 0;
    std::vector<std::string> rooms;
    bool empty() const { return visit.empty() && !shelved && !read && !hints && !finished && !ngplus && rooms.empty(); }
};

Pending g_p;
std::string g_version;           // "0.1.17", or "" (not a release: nothing is sent)
bool g_version_read = false;
float g_play_ms = 0.f;           // played this visit (in a world)
float g_since_send = 0.f, g_since_mirror = 0.f;
bool g_dirty = false;
std::string g_batch;             // (debug_batch)

// what was so on the last frame
int g_gen = -1;
bool g_based = false;
int g_place_serial = 0, g_reading = -1, g_hint_book = -1, g_hints = 0;
bool g_finished = false;
bool g_unlocked[ROOMS] = {};

const std::string& version() {
    if (!g_version_read) {
        g_version_read = true;
        const char* v = BUILD_VERSION;
        if (v && v[0] == 'v') ++v;
        int dots = 0;
        bool ok = v && *v;
        for (const char* c = v; ok && *c; ++c) {
            if (*c == '.') ++dots;
            else if (*c < '0' || *c > '9') ok = false;
        }
        if (ok && dots == 2) g_version = v;
    }
    return g_version;
}

// a room's catalogue id as the endpoint takes it: lower case letters, digits, '-' and '_', at most 40
std::string room_word(const char* id) {
    std::string w;
    for (const char* c = id; *c && w.size() < 40; ++c) {
        const char ch = (*c >= 'A' && *c <= 'Z') ? char(*c - 'A' + 'a') : *c;
        w += ((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') || ch == '-' || ch == '_') ? ch : '_';
    }
    return w;
}

int hints_now(const LibraryState& lib) {
    int n = 0;
    for (i32 w : lib.hints_bought)
        for (int k = 0; k < 8; ++k) n += (u32(w) >> (4 * k)) & 15u;
    return n;
}

const char* bucket(float ms) {
    const float m = ms / 60000.f;
    return m < 5.f ? "0-5" : m < 15.f ? "5-15" : m < 30.f ? "15-30" : m < 60.f ? "30-60" : m < 120.f ? "60-120" : "120+";
}

// the batch as JSON ("" nothing to send); `closing`: with the visit's time
std::string json(bool closing) {
    if (version().empty() || (g_p.empty() && !closing)) return "";
    char b[160];
    std::snprintf(b, sizeof(b), "{\"v\":\"%s\",\"visit\":\"%s\",\"s\":%d,\"r\":%d,\"h\":%d,\"f\":%d,\"ng\":%d,\"t\":\"%s\",\"u\":[",
                  version().c_str(), g_p.visit.c_str(), g_p.shelved > 1000 ? 1000 : g_p.shelved, g_p.read > 1000 ? 1000 : g_p.read,
                  g_p.hints > 1000 ? 1000 : g_p.hints, g_p.finished ? 1 : 0, g_p.ngplus ? 1 : 0, closing ? bucket(g_play_ms) : "");
    std::string s = b;
    for (size_t i = 0; i < g_p.rooms.size() && i < 40; ++i) s += (i ? ",\"" : "\"") + g_p.rooms[i] + "\"";
    return s + "]}";
}

#ifdef __EMSCRIPTEN__
// the page's side: a batch sent now (fetch, keepalive), and the copy that goes when the page closes (sendBeacon). Relative
// address: only the live site has /api/m; a local server answers 404 and nothing is kept.
void js_install() {
    EM_ASM({
        if (Module.__mmPlayOn) return;
        Module.__mmPlayOn = 1;
        Module.__mmPlay = "";
        Module.__mmPlayGone = 0;
        addEventListener("pagehide", function() {
            try { if (Module.__mmPlay) navigator.sendBeacon("/api/m", Module.__mmPlay); } catch (e) {}
            Module.__mmPlay = "";
            Module.__mmPlayGone = 1;
        });
    });
}
void js_send(const std::string& s) {
    EM_ASM({ try { fetch("/api/m", { method: "POST", body: UTF8ToString($0), keepalive: true, credentials: "omit" }).catch(function() {}); } catch (e) {} },
           s.c_str());
}
void js_mirror(const std::string& s) { EM_ASM({ Module.__mmPlay = UTF8ToString($0); }, s.c_str()); }
bool js_gone() { return EM_ASM_INT({ var g = Module.__mmPlayGone | 0; Module.__mmPlayGone = 0; return g; }) != 0; }
#else
void js_install() {}
void js_send(const std::string&) {}
void js_mirror(const std::string&) {}
bool js_gone() { return false; }
#endif

void reset_after_send() {
    g_p = Pending{};
    g_dirty = true;
}

// what the simulation says now, against last frame
void look(int body) {
    LibraryState* lib = library();
    if (g_gen != g_hands_scene_gen) { g_gen = g_hands_scene_gen; g_based = false; }
    if (!lib || !lib->started) return;
    const PlayerState* p = body >= 0 ? state_of<PlayerState>(T.player, body) : nullptr;
    const bool host = net_is_host();
    const Catalog& cat = catalog();
    const int rooms = cat.room_count < ROOMS ? cat.room_count : ROOMS;
    const bool finished = lib->ending != 0 || lib->turning != 0;
    if (!g_based) {                              // a world just loaded, or a new game: what is so already counts nothing
        g_place_serial = lib->place_serial;
        g_reading = p ? p->reading : -1;
        g_hint_book = p ? p->hint_book : -1;
        g_hints = hints_now(*lib);
        g_finished = finished;
        for (int i = 0; i < ROOMS; ++i) g_unlocked[i] = i < rooms && room_unlocked_idx(i);
        g_based = true;
        return;
    }
    if (lib->place_serial != g_place_serial) {   // a volume put in its place by this screen's keeper
        g_place_serial = lib->place_serial;
        if (lib->last_place_body == body && (lib->last_place_outcome == PLACE_ROW || lib->last_place_outcome == PLACE_HOME)) {
            ++g_p.shelved; g_dirty = true;
        }
    }
    if (p && p->reading != g_reading) {          // a book opened to read
        if (p->reading >= 0) { ++g_p.read; g_dirty = true; }
        g_reading = p->reading;
    }
    if (p && p->hint_book != g_hint_book) {      // a book marked as the hint (this keeper's own)
        if (p->hint_book >= 0) { ++g_p.hints; g_dirty = true; }
        g_hint_book = p->hint_book;
    }
    const int h = hints_now(*lib);
    if (h != g_hints) {                          // a hint's step bought (the house's)
        if (host && h > g_hints) { g_p.hints += h - g_hints; g_dirty = true; }
        g_hints = h;
    }
    if (finished != g_finished) {
        if (host && finished) { g_p.finished = 1; g_dirty = true; }
        g_finished = finished;
    }
    for (int i = 0; i < rooms; ++i) {
        const bool u = room_unlocked_idx(i);
        if (u && !g_unlocked[i] && host) { g_p.rooms.push_back(room_word(cat.rooms[i].id)); g_dirty = true; }
        g_unlocked[i] = u;
    }
}

} // namespace

void visit(const char* how) {
    g_p.visit = how ? how : "";
    if (how && !std::strcmp(how, "ngplus")) g_p.ngplus = 1;
    g_dirty = true;
}

void frame(float dt_ms, int body) {
    if (!catalog_ok()) return;
    if (version().empty()) return;               // not a release build: nothing is counted or sent
    js_install();
    if (js_gone()) { reset_after_send(); g_play_ms = 0.f; }   // the page was closed (and has come back): that batch went
    look(body);
    const LibraryState* lib = library();
    const bool playing = lib && lib->started;
    if (playing) { g_play_ms += dt_ms; g_since_send += dt_ms; }
    g_since_mirror += dt_ms;
    if (g_since_send >= SEND_MS) {
        g_since_send = 0.f;
        const std::string s = json(false);
        if (!s.empty()) { js_send(s); reset_after_send(); }
    }
    if (g_dirty || g_since_mirror >= MIRROR_MS) {
        g_dirty = false;
        g_since_mirror = 0.f;
        js_mirror(g_play_ms > 0.f || !g_p.empty() ? json(true) : "");
    }
}

const char* debug_batch() {
    g_batch = json(false);
    return g_batch.c_str();
}

} // namespace metrics
} // namespace mm
