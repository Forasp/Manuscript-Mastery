// THE NARRATION, PLAYED (docs/narration.md; the rules and their data: logic/narration.h). Each frame: what happened in the
// house that a line may answer (a volume closed, one shelved, a place reached, an event), whether the keeper is busy, and
// the line that is sounding. Presentation: the sim is told only what has been heard (OP_HEARD, saved with the body), and
// the Turning waits for an ending's line (voice_holds_turning).
// CO-OP: FLETT SPEAKS TO THE WHOLE HOUSE (docs/multiplayer.md). Each page watches its own keeper, as alone; a line one page
// begins it tells the others (OP_HEARD + HEARD_SAY, at a tick), and each of them says it at once unless a line already
// sounds there. What the house has heard is the host's body's record: every page asks it, and the sayer marks it there.
// Alone, the host's body is the keeper's own, so nothing changes, and no save changes either.
#include "mm_world.h"
#include "mm_view.h"
#include "logic/narration.h"

#include "../bliss/engine/input/input.h"
#include "../bliss/game/game_actions.h"
#include "../bliss/game/player.h"
#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

namespace mm {

namespace {

int g_body = -1;
bool g_hearing = false;                                // saying another page's line: not told again

const PlayerState* body() { return state_of<PlayerState>(T.player, g_body); }
// the house's record of what has been heard: the host's body (alone, the keeper's own)
int house_body() { const int h = body_for_slot(0); return h >= 0 ? h : g_body; }
const PlayerState* house() { return state_of<PlayerState>(T.player, house_body()); }
bool company() { return game::world_net_active() && game::world_net_present_count() > 1; }

// lines other pages have begun, from the tick (voice_house_says): said at the next frame
struct HouseLine { int sayer; uint32_t hash; };
std::vector<HouseLine> g_house;
int cat_of(int item) { const auto* it = item >= 0 ? state_of<ItemState>(T.item, item) : nullptr; return it ? it->cat : -1; }

struct World final : NarrationWorld {
    std::unordered_map<int, int> found_at;             // the few things a gate asks after: catalogue index -> entity
    bool cond(int root) const override { return world_cond(root); }
    bool room_seen(int r) const override {
        const LibraryState* lib = library();
        return lib && r >= 0 && r < 128 && (u32(lib->rooms_seen[r >> 5]) >> (r & 31)) & 1u;
    }
    bool item_found(int cat) const override {
        const auto f = found_at.find(cat);
        const auto* it = f != found_at.end() ? state_of<ItemState>(T.item, f->second) : nullptr;
        return it && it->cat == cat && (it->flags & IF_FOUND);
    }
    bool in_hands(int cat) const override {
        const PlayerState* p = body();
        if (!p) return false;
        const auto is = [&](int e) { const auto* it = e >= 0 ? state_of<ItemState>(T.item, e) : nullptr; return it && it->cat == cat; };
        if (is(p->held)) return true;
        for (int k = 0; k < MM_STACK_CAP; ++k) if (is(p->stack_items[k])) return true;
        return false;
    }
    bool heard(uint32_t h) const override {               // by the house; or by this keeper (a copy's own, before it joined)
        if (!h) return false;
        for (const PlayerState* p : { house(), body() }) {
            if (!p) continue;
            for (i32 x : p->voice_heard) { if (u32(x) == h) return true; if (!x) break; }
        }
        return false;
    }
    int version() const override { const PlayerState* p = house(); return p ? p->voice_version : 0; }
    // WHICH VERSIONS THE NEXT RUN PLAYS: the other ones than the last run that settled on any. Not a save's to know (the
    // opening is only ever heard in a new game, and a new game has no past), so the browser keeps it, as it does the settings
    int next_version() const override {
        char b[8] = "";
        return game::world_persist_get("mm.narration.next", b, int(sizeof(b))) > 0 && b[0] == '2' ? 2 : 1;
    }
    VoiceTurn turn() const override {
        const LibraryState* lib = library();
        if (!lib || !lib->turned) return TURN_FIRST;
        return u32(lib->turned) == fact_hash("turn-together") ? TURN_TOGETHER : TURN_GREEN;
    }
};
World g_world;

static_assert(int(VS_GONE) == int(game::SHOT_DEAD) && int(VS_WAITING) == int(game::SHOT_WAITING) && int(VS_SOUNDING) == int(game::SHOT_SOUNDING) &&
              int(VS_PAUSED) == int(game::SHOT_PAUSED) && int(VS_FAILED) == int(game::SHOT_FAILED), "a line's state is the engine's shot's");
struct Out final : NarrationOut {
    int play(const VoiceLine& l) override {
        const int h = game::world_audio_shot_2d(l.id.c_str(), 3);
        if (h > 0 && !g_hearing && company()) game::world_cmd_game(OP_HEARD, g_body, i32(l.hash), HEARD_SAY, 0, 0);   // the house hears it too
        return h;
    }
    void pause(int h, bool on, int fade, int from) override { game::world_audio_shot_pause(h, on, fade, from); }
    void stop(int h, int fade) override { game::world_audio_shot_stop(h, fade); }
    int state(int h) override { return game::world_audio_shot_state(h); }
    int ms(int h) override { return game::world_audio_shot_ms(h); }
    int caption(int id, const char* t, int ms) override { return game::world_caption_next(id, t, ms); }
    void caption_end(int id) override { game::world_caption_end(id); }
    void mark_heard(uint32_t h, int version) override {   // into the house's record
        const PlayerState* p = house();
        if (version && p && !p->voice_version) game::world_persist_set("mm.narration.next", version == 1 ? "2" : "1");
        game::world_cmd_game(OP_HEARD, house_body(), i32(h), version, 0, 0);
    }
    void speaking(bool on) override { audio_mix_state("narration", on); }
};
Out g_out;

Narration& narration() { static Narration n(catalog().voice); return n; }

bool g_enabled =
#ifdef __EMSCRIPTEN__
    true;
#else
    false;                                             // (no speakers: a line would wait for ever, and the Turning with it)
#endif
int g_on = -1;
float g_turning_ms = 0.f;

// what the last frame saw, in this world
struct Seen {
    bool fresh = true;
    std::vector<std::vector<int>> near_;               // by group: the objects of its names
    std::vector<int> used;                             // by group: the object an event's use_of names
    std::vector<int> uses;                             // ...and its count
    std::vector<char> held_cond;                       // by group: an event's condition held
    int reading = -1; float read_ms = 0.f;
    int held = -1;                                     // the thing in hand
    int place_serial = 0, solved = 0;
    float since_slow = 1e9f;
    int entry_room = -1; float entry_wait = 0.f;       // the room last come into, and how long its entrance has been waiting
};
Seen g_seen;

int solved_count() {
    const LibraryState* lib = library();
    int n = 0;
    if (lib) for (i32 b : lib->solved_bits) for (u32 x = u32(b); x; x &= x - 1) ++n;
    return n;
}

void look_round(const VoiceData& d) {                  // a new world: its objects by the names the rules give
    g_seen = Seen{};
    g_seen.near_.resize(d.groups.size());
    g_seen.used.assign(d.groups.size(), -1);
    g_seen.uses.assign(d.groups.size(), 0);
    g_seen.held_cond.assign(d.groups.size(), 0);
    std::unordered_multimap<std::string, int> want;
    for (size_t g = 0; g < d.groups.size(); ++g) for (const std::string& n : d.groups[g].near_) want.emplace(n, int(g));
    auto& ents = game::W_entities();
    if (!want.empty())
        for (int e = 1, hi = int(ents.high_index()); e < hi; ++e) {
            if (!ents.is_object(e)) continue;
            const auto r = want.equal_range(object_name(e));
            for (auto i = r.first; i != r.second; ++i) g_seen.near_[size_t(i->second)].push_back(e);
        }
    for (size_t g = 0; g < d.groups.size(); ++g) {
        const VoiceGroup& G = d.groups[g];
        if (!G.use_of.empty()) {
            g_seen.used[g] = find_object(G.use_of.c_str());
            if (const UseState* u = state_of<UseState>(T.use, g_seen.used[g])) g_seen.uses[g] = u->count;
        }
        if (G.kind == VOICE_EVENT && G.when >= 0) g_seen.held_cond[g] = world_cond(G.when);
    }
    g_world.found_at.clear();
    std::vector<int> ask;
    for (const VoiceGroup& G : d.groups) for (const VoiceUse& u : G.uses) { if (u.found >= 0) ask.push_back(u.found); if (u.not_found >= 0) ask.push_back(u.not_found); }
    auto& comps = game::W_comps();
    for (u32 i = 0, n = T.item >= 0 && !ask.empty() ? comps.instance_count(u32(T.item)) : 0; i < n; ++i) {
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        for (int c : ask) if (it->cat == c) g_world.found_at.emplace(c, comps.instance_entity(u32(T.item), i));
    }
    const PlayerState* p = body();
    const LibraryState* lib = library();
    g_seen.reading = p ? p->reading : -1;
    g_seen.held = p ? p->held : -1;
    g_seen.place_serial = lib ? lib->place_serial : 0;
    g_seen.solved = solved_count();
    g_seen.fresh = false;
}

// is the body at this place: near one of its objects, level and height (above: how far over the highest-reaching one it is)
bool at_place(size_t g, const VoiceGroup& G, const Vec3fp& me, int room, i64* above) {
    bool near_now = false;
    *above = 0;
    if (G.room != room) return false;
    if (G.entrance) return true;
    for (int e : g_seen.near_[g]) {
        if (!game::W_entities().is_object(e)) continue;
        const Vec3fp at = world_pos(e);
        const i64 dx = fp_milli(me.x - at.x), dz = fp_milli(me.z - at.z), dy = fp_milli(me.y - at.y), r = UM(G.radius_mm), hgt = UM(G.height_mm);
        if (dy > *above) *above = dy;
        near_now = near_now || (dx * dx + dz * dz <= r * r && dy <= hgt && dy >= -hgt);
    }
    return near_now;
}

void watch(const VoiceData& d, const PlayerState& p, const LibraryState& lib, int room, float dt, bool arriving) {
    Narration& n = narration();
    // a book closed (the key, or walked away from it)
    if (p.reading != g_seen.reading) {
        if (g_seen.reading >= 0) n.book_closed(cat_of(g_seen.reading), int(g_seen.read_ms), g_world);
        g_seen.reading = p.reading;
        g_seen.read_ms = 0.f;
    } else if (p.reading >= 0) g_seen.read_ms += dt;
    // a thing set down: out of the hand, and not into the stack or the bag
    if (p.held != g_seen.held) {
        if (const auto* it = g_seen.held >= 0 ? state_of<ItemState>(T.item, g_seen.held) : nullptr; it && it->mode != IM_BAGGED && !g_world.in_hands(it->cat))
            for (size_t g = 0; g < d.groups.size(); ++g)
                if (d.groups[g].set_down >= 0 && d.groups[g].set_down == it->cat) n.event(int(g), g_world);
        g_seen.held = p.held;
    }
    // a volume put in its place by this body
    if (lib.place_serial != g_seen.place_serial) {
        g_seen.place_serial = lib.place_serial;
        if (lib.last_place_body == g_body && (lib.last_place_outcome == PLACE_ROW || lib.last_place_outcome == PLACE_HOME))
            if (const auto* s = state_of<SlotState>(T.slot, lib.last_place_slot); s && s->occupant >= 0) n.book_shelved(cat_of(s->occupant), g_world);
    }
    // the places of this room, and the events, four times a second
    g_seen.since_slow += dt;
    if (g_seen.since_slow < 250.f) return;
    const float step = g_seen.since_slow > 1000.f ? 1000.f : g_seen.since_slow;
    g_seen.since_slow = 0.f;
    // A ROOM'S ENTRANCE waits for the journey's fade and the message that came with the room: its clock starts after them
    // (but not for ever: messages can follow one another)
    if (room != g_seen.entry_room) { g_seen.entry_room = room; g_seen.entry_wait = 0.f; }
    const bool hold = arriving && g_seen.entry_wait < 20000.f;
    if (hold) g_seen.entry_wait += step;
    const Vec3fp me = world_pos(g_body);
    for (size_t g = 0; g < d.groups.size(); ++g) {
        const VoiceGroup& G = d.groups[g];
        if (G.kind == VOICE_PLACE) {
            i64 above = 0;
            const bool near_now = at_place(g, G, me, room, &above);
            n.place(int(g), near_now, int(above / UM(1)), G.entrance && near_now && hold ? 0.f : step, g_world);
        } else if (G.kind == VOICE_EVENT) {
            if (G.when >= 0) {
                const bool holds = world_cond(G.when);
                if (holds && !g_seen.held_cond[g]) n.event(int(g), g_world);
                g_seen.held_cond[g] = holds;
            }
            if (const UseState* u = state_of<UseState>(T.use, g_seen.used[g]); u && u->count != g_seen.uses[g]) {
                if (u->count > g_seen.uses[g]) n.event(int(g), g_world);
                g_seen.uses[g] = u->count;
            }
        }
    }
}

bool cursed(const PlayerState& p) {
    if (p.fit || p.possess_t > 0) return true;
    for (i32 s : p.curse_src) if (s >= 0) return true;
    return false;
}
bool pressed(const char* action) {
    const bliss::InputSystem* in = game::player_input();
    const unsigned short a = game::game_action_id(action);
    for (u32 i = 0; in && a != 0xFFFF && i < in->event_count(); ++i)
        if (in->events()[i].action == a && in->events()[i].type == bliss::EV_PRESSED) return true;
    return false;
}

} // namespace

void voice_set_enabled(bool on) { g_enabled = on; }
bool voice_on() {
    if (g_on < 0) {
        char b[8] = "";
        g_on = game::world_persist_get("mm.narration", b, int(sizeof(b))) > 0 ? b[0] != '0' : catalog().voice.on_by_default;
    }
    return g_on == 1;
}
void voice_set_on(bool on) {
    g_on = on ? 1 : 0;
    game::world_persist_set("mm.narration", on ? "1" : "0");
}
void voice_scene_reset() {
    g_house.clear();
    if (!catalog_ok()) return;
    narration().reset();
    audio_mix_state("narration", false);
    g_seen.fresh = true;
    g_turning_ms = 0.f;
}
bool voice_holds_turning() {
    const VoiceData& d = catalog().voice;
    return g_enabled && voice_on() && d.turning_waits && g_turning_ms < float(d.turning_waits_max_ms) && narration().ending_holds();
}

void voice_frame(float dt_ms, bool message_up) {
    const VoiceData& d = catalog().voice;
    if (!g_enabled || d.lines.empty()) return;
    const FrameView& v = frame_view();
    g_body = v.player;
    const PlayerState* p = body();
    const LibraryState* lib = library();
    if (!p || !lib || !lib->started) return;
    if (g_seen.fresh || g_seen.near_.size() != d.groups.size()) look_round(d);
    const int room = room_idx_at(world_pos(g_body));
    NarrationFrame f;
    f.dt_ms = dt_ms;
    f.on = voice_on();
    f.running = !title_open() && !lib->paused && !replay_playing();
    f.busy = p->reading >= 0 || any_menu_open() || cursed(*p);
    f.room = room;
    f.turning = lib->turning != 0;
    if (!f.turning) g_turning_ms = 0.f;
    else if (f.running && !f.busy) g_turning_ms += dt_ms;        // (what a book or a menu holds up is not counted against the line)
    // A PUZZLE BEING WORKED: the hands are on a wheel, a station or a bell, or one has just come out
    const UseState* u = v.target >= 0 && v.what == Q_USE ? state_of<UseState>(T.use, v.target) : nullptr;
    const int solved = solved_count();
    f.puzzle = solved != g_seen.solved || (u && (u->kind == UK_STATION || u->kind == UK_WHEEL || u->kind == UK_BELL));
    g_seen.solved = solved;
    if (f.running) watch(d, *p, *lib, room, dt_ms, message_up || v.fade > 0.05f);
    Narration& n = narration();
    // ANOTHER KEEPER'S LINE: said here too, unless one sounds here already (or it is this page's own, come back)
    for (const HouseLine& hl : g_house) {
        if (hl.sayer == g_body || replay_playing() || !f.on) continue;
        const int line = d.find_line_hash(hl.hash);
        if (line < 0) continue;
        g_hearing = true;
        n.hear(line, d.group_of_line(line), f.on, g_out);
        g_hearing = false;
    }
    g_house.clear();
    const bool was = n.speaking();
    // ITS KEY: Backspace, or the pad's View once no message is up for it to skip
    if (was && (pressed("StopVoice") || (!message_up && game::world_input_device() == game::INPUT_PAD && pressed("SkipText")))) n.stop(g_out);
    n.tick(f, g_world, g_out);
    if (!was && n.speaking()) {                        // the first one on this machine: how to stop it
        char b[4] = "";
        if (game::world_persist_get("mm.narration.told", b, int(sizeof(b))) <= 0) {
            game::world_persist_set("mm.narration.told", "1");
            if (game::world_input_device() == game::INPUT_PAD) say(MSG_INFO, "narration.how.pad", "A voice. [View] hushes it.\nSettings turns it off.");
            else say(MSG_INFO, "narration.how", "A voice. [Backspace] hushes it.\nSettings turns it off.");
        }
    }
}

bool voice_speaking() { return narration().speaking(); }

void voice_house_says(int sayer, uint32_t line_hash) {
    if (!game::world_net_local_present()) return;      // (a page still catching up hears the past: not said)
    if (g_house.size() < 16) g_house.push_back({ sayer, line_hash });
}
int voice_house_heard_count() {
    const PlayerState* p = house();
    int n = 0;
    if (p) for (i32 h : p->voice_heard) n += h != 0;
    return n;
}

// ---- for tests and tools ----
const char* voice_state_text() {
    static char s[768];
    const VoiceData& d = catalog().voice;
    const Narration& n = narration();
    const int l = n.line(), w = n.waiting();
    const PlayerState* p = body();
    int heard = 0;
    if (p) for (i32 h : p->voice_heard) heard += h != 0;
    std::snprintf(s, sizeof(s), "enabled %d, on %d, lines %d, saying %s, waiting %s (%d), since %.0f, quiet %.0f, heard %d, version %d", int(g_enabled),
                  int(voice_on()), int(d.lines.size()), l >= 0 ? d.lines[size_t(l)].id.c_str() : "-",
                  w >= 0 ? d.groups[size_t(w)].id.c_str() : "-", n.queued(), double(n.since_ms()), double(n.quiet_for_ms()), heard, p ? int(p->voice_version) : 0);
    // where: the keeper's room, the line's group and its room, how it stands, and whether the keeper is busy
    const int room = g_body >= 0 ? room_idx_at(world_pos(g_body)) : -1, lg = n.line_group();
    const int lroom = lg >= 0 ? d.groups[size_t(lg)].room : -1;
    const auto room_id = [](int r) { return r >= 0 && r < catalog().room_count ? catalog().rooms[r].id : "-"; };
    const size_t at = std::strlen(s);
    std::snprintf(s + at, sizeof(s) - at, ", room %s, group %s in %s, %s, busy %d", room_id(room), lg >= 0 ? d.groups[size_t(lg)].id.c_str() : "-",
                  room_id(lroom), l < 0 ? "-" : n.held() ? "held" : "playing", p ? int(p->reading >= 0 || any_menu_open() || cursed(*p)) : -1);
    return s;
}
void voice_debug_clock(float since_ms, float quiet_ms) { narration().debug_clock(since_ms, quiet_ms); }
bool voice_debug_offer(const char* group, int item) { return narration().offer(catalog().voice.find_group(group), cat_of(item), 1, g_world); }
bool voice_at_place(const char* group) {
    const VoiceData& d = catalog().voice;
    const int g = d.find_group(group);
    i64 above = 0;
    if (g < 0 || g_body < 0) return false;
    if (g_seen.near_.size() != d.groups.size()) look_round(d);
    const Vec3fp me = world_pos(g_body);
    return at_place(size_t(g), d.groups[size_t(g)], me, room_idx_at(me), &above);
}
int voice_places_found(const char** missing) {         // how many places have something to stand by in this scene
    const VoiceData& d = catalog().voice;
    look_round(d);
    int n = 0;
    for (size_t g = 0; g < d.groups.size(); ++g) {
        const VoiceGroup& G = d.groups[g];
        bool ok = G.kind == VOICE_PLACE ? G.entrance || !g_seen.near_[g].empty() : G.use_of.empty() || g_seen.used[g] >= 0;
        for (int e : g_seen.near_[g]) ok = ok && room_idx_at(world_pos(e)) == G.room;      // (each in its own room)
        if (ok && G.kind == VOICE_PLACE) ++n;
        if (!ok && missing) *missing = G.id.c_str();
    }
    return n;
}

} // namespace mm

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif
// (e2e: what the narration is doing; its clocks moved on, so a test need not wait out a pause; a line offered by its group. The test
//  build's alone: never on the public site, docs/hosting.md, tests/test_no_test_hooks.py)
#if !defined(MM_PUBLIC_BUILD)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_voice() { return mm::voice_state_text(); }
extern "C" EMSCRIPTEN_KEEPALIVE void mm_debug_voice_clock(int since_ms, int quiet_ms) { mm::voice_debug_clock(float(since_ms), float(quiet_ms)); }
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_voice_offer(const char* group, int item) { return mm::voice_debug_offer(group, item) ? 1 : 0; }
#endif
