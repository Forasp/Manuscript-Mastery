// mm_tests: the sound player's rules (src/logic/audio_rules.h) and what the loader reads from the
// shipped project/data/audio_cues.json for them: loops and stops, cooldowns, the held mix states
// (reading, pause), the rooms' keys and the clips' lengths. Called from tests/test_logic.cpp's main.
#include "logic/audio_rules.h"
#include "logic/catalog.h"
#include "logic/calendar.h"
#include "logic/json.h"

#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace mm;

namespace {

int g_af = 0, *g_ac = nullptr;
#define ACHECK(c) do { ++*g_ac; if (!(c)) { ++g_af; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)
#define ACHECK_EQ(a, b) do { ++*g_ac; auto _a = (a); auto _b = (b); if (!(_a == _b)) { ++g_af; \
    std::printf("FAIL %s:%d: %s == %s (%lld vs %lld)\n", __FILE__, __LINE__, #a, #b, (long long)_a, (long long)_b); } } while (0)

Catalog g_acat;                        // the cues alone (a Catalog is large: static)

bool load_file(const char* name) {
    const std::string path = std::string(MM_DATA_DIR) + "/" + name;
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) { std::printf("  audio: no %s\n", path.c_str()); return false; }
    std::string t;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof(buf), f)) > 0) t.append(buf, n);
    std::fclose(f);
    char err[256] = {};
    const bool ok = catalog_load_json(g_acat, t.c_str(), int32_t(t.size()), err);
    if (!ok) std::printf("  %s: %s\n", name, err);
    return ok;
}

bool load_cues() {
    g_acat.clear();
    return load_file("audio_cues.json") && load_file("captions.json");
}

const AudioEventDef* ev(const char* id) { return g_acat.audio.event(fact_hash(id)); }
const AudioRoomDef* room(const char* id) { return g_acat.audio.room(fact_hash(id)); }

void test_shipped_cues() {
    const AudioCues& a = g_acat.audio;
    std::printf("  audio cues: %d events (cap %d), %d clips (cap %d), %d rooms, %d mix states, %d puzzles\n", a.event_count,
                AudioCues::EVENT_CAP, a.clip_count, AudioCues::CLIP_CAP, a.room_count, a.mix_state_count, a.puzzle_count);
    ACHECK(a.event_count >= 180);                       // the coverage audit's 184, all inside the cap
    ACHECK(a.event_count < AudioCues::EVENT_CAP);
    ACHECK(AudioCues::EVENT_CAP >= 384);
    ACHECK(a.clip_count < AudioCues::CLIP_CAP);
    // a loop and the event that stops it
    const AudioEventDef* ca = ev("curse.active");
    ACHECK(ca && ca->loop && ca->where == AW_ATTACHED);
    ACHECK_EQ(ca ? ca->fade_in_ms : -1, 1000);
    const AudioEventDef* ce = ev("curse.end");
    ACHECK(ce && !ce->loop);
    ACHECK_EQ(ce ? ce->stop : 0u, fact_hash("curse.active"));
    ACHECK_EQ(ce ? ce->fade_out_ms : -1, 1500);
    ACHECK(ev("pet.purr.stop") && ev("pet.purr.stop")->stop == fact_hash("pet.purr.loop"));
    // every stop names a loop that exists
    for (int i = 0; i < a.event_count; ++i)
        if (a.events[i].stop) { const AudioEventDef* l = a.event(a.events[i].stop); ACHECK(l && l->loop); }
    // a one-shot is neither
    ACHECK(ev("item.grab") && !ev("item.grab")->loop && !ev("item.grab")->stop);
    // cooldowns
    ACHECK_EQ(ev("pet.meow") ? ev("pet.meow")->cooldown_ms : -1, 6000);
    ACHECK_EQ(ev("door.locked") ? ev("door.locked")->cooldown_ms : -1, 1500);
    // a replayed loop needs its clip's length
    ACHECK_EQ(a.clip_duration_ms("sfx_curse_loop_01"), 7500);
    ACHECK_EQ(a.clip_duration_ms("no_such_clip_01"), 0);
    // the held mix states, per mixer bus (1 music, 2 effects, 4 interface, 5 ambience)
    const AudioMixState* rd = a.mix_state(fact_hash("reading"));
    ACHECK(rd != nullptr);
    if (rd) {
        ACHECK_EQ(rd->gain_milli[1], 550);
        ACHECK_EQ(rd->gain_milli[5], 700);
        ACHECK_EQ(rd->gain_milli[2], 1000);
        ACHECK_EQ(rd->ramp_ms, 600);
        ACHECK_EQ(rd->release_ms, 900);
        ACHECK_EQ(rd->on_event[0], fact_hash("book.open"));     // the player turns it on and off by these
        ACHECK_EQ(rd->off_event[0], fact_hash("book.close"));
        ACHECK_EQ(rd->on_event[1], fact_hash("read.scroll.open"));   // the reading view's scroll too
        ACHECK_EQ(rd->off_event[1], fact_hash("read.scroll.close"));
    }
    // the reading view's sounds (bliss/docs/docview.md): a folio's heavier leaf, a scroll's ends and its rollers
    for (const char* id : { "book.page_turn_folio", "read.scroll.open", "read.scroll.close", "read.scroll.creak" }) {
        const AudioEventDef* ev = a.event(fact_hash(id));
        ACHECK(ev != nullptr);
        if (ev) ACHECK(ev->nvar >= 2);
        ACHECK(a.caption(fact_hash(id)) != nullptr);
    }
    if (const AudioEventDef* cr = a.event(fact_hash("read.scroll.creak"))) ACHECK_EQ(cr->cooldown_ms, 450);
    // SEASON NAMES IN DATA ARE LOWER CASE (season_key): the season's sound is "season.autumn" and a room's tone
    // "Audio: <room> Tone ruined autumn". Built from season_name ("Autumn", the HUD's) neither was ever found,
    // so no room tone and no season change sounded in the game from 2026-11-25 (0b1c8329) to 2026-11-30.
    for (int k = 0; k < 4; ++k) {
        char id[32];
        std::snprintf(id, sizeof(id), "season.%s", season_key(k));
        ACHECK(a.event(fact_hash(id)) != nullptr);
        int back = -1;
        ACHECK(season_parse(season_key(k), &back) && back == k);
    }
    const AudioMixState* pa = a.mix_state(fact_hash("pause"));
    ACHECK(pa != nullptr);
    if (pa) { ACHECK_EQ(pa->gain_milli[1], 300); ACHECK_EQ(pa->gain_milli[2], 500); ACHECK_EQ(pa->gain_milli[4], 1000); }
    ACHECK(a.mix_state(fact_hash("_doc")) == nullptr);
    // the puzzles' sounds (rooms.<room>.puzzles): a stinger, then the props' events
    ACHECK_EQ(a.puzzle_count, 75);
    ACHECK(a.puzzle_count < AudioCues::PUZZLE_CAP);
    const AudioPuzzleDef* pw = a.puzzle(fact_hash("vestibule.drop-wakes"));
    ACHECK(pw != nullptr);
    if (pw) {
        ACHECK_EQ(pw->room, fact_hash("vestibule"));
        ACHECK_EQ(pw->stinger, fact_hash("puzzle.solved"));
        ACHECK_EQ(pw->nsfx, 1);
        ACHECK_EQ(pw->sfx[0], fact_hash("item.land"));
    }
    const AudioPuzzleDef* lc = a.puzzle(fact_hash("reading-room.lectern-case"));
    ACHECK(lc && lc->nsfx == 2 && lc->sfx[0] == fact_hash("dial.click") && lc->sfx[1] == fact_hash("lock.open"));
    ACHECK(a.puzzle(fact_hash("vestibule")) == nullptr);
    int beats = 0;
    for (int i = 0; i < a.puzzle_count; ++i) {             // every hash is an event audio has made
        const AudioPuzzleDef& p = a.puzzles[i];
        if (p.stinger) { ACHECK(a.event(p.stinger) != nullptr); if (p.stinger == fact_hash("mystery.beat")) ++beats; }
        for (int k = 0; k < p.nsfx; ++k) ACHECK(a.event(p.sfx[k]) != nullptr);
    }
    ACHECK(beats > 0);                                      // the mysteries take the mystery beat
    // a solo room's own stinger is an event of its own, "<puzzle id>.stinger"
    const AudioPuzzleDef* tc = a.puzzle(fact_hash("long-stair.toppled-case"));
    ACHECK(tc != nullptr);
    if (tc) {
        ACHECK_EQ(tc->stinger, fact_hash("long-stair.toppled-case.stinger"));
        ACHECK_EQ(tc->skip_ms, 3000);
        ACHECK(tc->nsfx == 1 && tc->sfx[0] == fact_hash("long-stair.case_upright"));
        const AudioEventDef* st = a.event(tc->stinger);
        ACHECK(st != nullptr);
        if (st) { ACHECK_EQ(st->nvar, 2); ACHECK_EQ(st->nduck, 1); ACHECK_EQ(st->where, AW_LISTENER);
                  ACHECK(!std::strcmp(a.str(st->var[0]), "stg_long_stair_solve_01")); }
    }
    // CAPTIONS (captions.json): every event has one (a caption, or "none"); each shown one bracketed and short;
    // no caption names who is behind the curses
    ACHECK_EQ(a.caption_count, a.event_count);
    int keys = 0, details = 0;
    for (int i = 0; i < a.event_count; ++i) {
        const AudioCaption* c = a.caption(a.events[i].hash);
        ACHECK(c != nullptr);
        if (!c || c->kind < 0) continue;
        (c->kind == 0 ? keys : details)++;
        const char* t = a.str(c->text);
        const size_t len = std::strlen(t);
        ACHECK(len >= 3 && len <= 48 && t[0] == '[' && t[len - 1] == ']');
        ACHECK(!std::strstr(t, "green") && !std::strstr(t, "hand"));
        if (a.events[i].loop) ACHECK(c->hold);              // a loop's caption stays up while it sounds
    }
    ACHECK(keys >= 90 && details >= 80);
    // THE SOUND, NOT WHAT IT MEANS (design ruling, 2026-12-20): no caption tells the player what happened, only what was
    // heard -- every caption loaded (the events', the puzzles' stingers': captions.json is the one source the game shows,
    // src/mm_audio.cpp) holds none of these words, nor their plurals: what happened, or the game's own nouns for it (a boon,
    // a curse, renown, an unlock). The same list as audio/tools/make_captions.py's MEANING; the meaning is the note's to say.
    for (int i = 0; i < a.caption_count; ++i) {
        if (a.captions[i].kind < 0 || a.captions[i].text < 0) continue;
        const char* t = a.str(a.captions[i].text);
        for (const char* w : { "you", "your", "held", "place", "right", "wrong", "home", "learned", "given", "found", "will not", "not yet", "boon", "curse", "cursed", "spell", "renown", "teja", "pamor", "unlock", "unlocked", "granted", "grant", "restored", "solved", "puzzle", "working", "reward", "gain", "gained", "clue", "hint", "keeper" }) {
            const size_t wl = std::strlen(w);
            for (const char* at = std::strstr(t, w); at; at = std::strstr(at + 1, w)) {
                const char* after = at + wl + (at[wl] == 's' ? 1 : 0);
                const bool word = !std::isalpha((unsigned char)at[-1]) && !std::isalpha((unsigned char)*after);
                if (word) std::printf("  caption says what it means (\"%s\"): %s\n", w, t);
                ACHECK(!word);
            }
        }
    }
    for (int i = 0; i < a.event_count; ++i)                 // a stop ends its loop's caption
        if (a.events[i].stop) { const AudioCaption* c = a.caption(a.events[i].hash); ACHECK(c && c->ends == a.events[i].stop); }
    const AudioCaption* wh = a.caption(fact_hash("possession.start"));
    ACHECK(wh && wh->kind == 0 && !std::strcmp(a.str(wh->text), "[a string lurches, pages riffle]"));
    const AudioCaption* tear = a.caption(fact_hash("closed.loop.tear"));   // a retired mechanic: never captioned
    ACHECK(tear && tear->kind == -1);
    const AudioCaption* lo = a.caption(fact_hash("bell.ring.0"));
    ACHECK(lo && !std::strcmp(a.str(lo->text), "[a bell, lowest]"));
    const AudioCaption* ui = a.caption(fact_hash("ui.click"));
    ACHECK(ui && ui->kind == -1 && ui->text < 0);
    const AudioCaption* ft = a.caption(fact_hash("footstep.stone"));
    ACHECK(ft && ft->kind == 1);
    ACHECK(a.caption(fact_hash("long-stair.toppled-case.stinger")) != nullptr);   // the puzzles' own stingers too
    ACHECK_EQ(a.caption_ms[0], 3500);
    // THE SCATTER (fp-audio, 2026-12-08): every room's far detail is loaded, each entry's event is a positioned far.*
    // one with takes, and the ranges are [min, max] in milli (the Long Stair: a drip every 20-45 s, only while ruined)
    {
        int rooms_with = 0;
        for (int i = 0; i < a.room_count; ++i) {
            const AudioRoomDef& r = a.rooms[i];
            rooms_with += r.nscatter > 0;
            for (int k = 0; k < r.nscatter; ++k) {
                const AudioScatter& sc = r.scatter[k];
                const AudioEventDef* se = a.event(sc.event);
                ACHECK(se && se->nvar > 0 && se->where == AW_POSITION);
                ACHECK(sc.every_ms[0] > 0 && sc.every_ms[0] <= sc.every_ms[1]);
                ACHECK(sc.dist_mm[0] <= sc.dist_mm[1] && sc.height_mm[0] <= sc.height_mm[1]);
            }
        }
        ACHECK(rooms_with >= 25);
        const AudioRoomDef* ls = room("long-stair");
        bool drip = false;
        for (int k = 0; ls && k < ls->nscatter; ++k)
            if (ls->scatter[k].event == fact_hash("far.drip"))
                drip = ls->scatter[k].every_ms[0] == 20000 && ls->scatter[k].every_ms[1] == 45000 && ls->scatter[k].state == 1;
        ACHECK(drip);
    }
    // A USE's SOUND (audio_cues.json "uses"): the bell ropes untie, a cupboard is a drawer; a use with none is silent
    ACHECK(a.use_count >= 6);
    ACHECK(!std::strcmp(a.use_event(fact_hash("music-room.ropes")), "music-room.ropes_untie"));
    ACHECK(!std::strcmp(a.use_event(fact_hash("scriptorium.ink-cupboard")), "furniture.drawer"));
    ACHECK(!*a.use_event(fact_hash("music-room.gramophone")));        // its sound is its puzzle's, at the solve
    {   // a push: the drag loop, then its stop
        const AudioCues::UseSound* op = a.use_sound(fact_hash("orrery.push"));
        ACHECK(op && op->n == 2 && !std::strcmp(a.str(op->event[0]), "furniture.drag.start") &&
               !std::strcmp(a.str(op->event[1]), "furniture.drag.stop") && op->delay_ms[1] > 0);
        const AudioEventDef* dl = a.event(fact_hash("furniture.drag.stop"));
        ACHECK(dl && dl->stop == fact_hash("furniture.drag.start"));
    }
    // FLOOR ZONES (rooms.<id>.zones, world rects baked by the builder): the Catalogue Hall's iron stair and its
    // galleries' boards; the main floor under a gallery is the room's own floor
    {
        const AudioRoomDef* ch = room("catalogue-hall");
        ACHECK(ch && ch->nzone == 2);
        if (ch && ch->nzone == 2) {
            const AudioZone& st = ch->zones[1].footstep == fact_hash("footstep.iron") ? ch->zones[1] : ch->zones[0];
            ACHECK(st.footstep == fact_hash("footstep.iron") && st.nrect == 2 && st.has_y);   // the scene's two stairs
            const int32_t cx = (st.rect_mm[0][0] + st.rect_mm[0][2]) / 2, cz = (st.rect_mm[0][1] + st.rect_mm[0][3]) / 2;
            ACHECK(ch->footstep_at(cx, 4000, cz) == fact_hash("footstep.iron"));       // on the stair, 4 m up
            ACHECK(ch->footstep_at(cx, 0, cz) == ch->footstep);                       // under it, on the floor
            ACHECK(ch->footstep_at(cx + 200000, 4000, cz) != fact_hash("footstep.iron"));
            ACHECK(cx > 4980000 && cx < 4983000 && cz > -12000 && cz < -10000);       // Stair_Spiral_Iron 1 at (4981.4, -11)
        }
        const AudioRoomDef* mr = room("music-room");
        ACHECK(mr && mr->nzone == 1);                     // the store's stone; the gramophone nook is reverb only
        const AudioRoomDef* ve = room("vestibule");
        ACHECK(ve && ve->nzone == 0 && ve->footstep_at(0, 0, 0) == ve->footstep);
    }
    // TUNED: a bell stays on its note (no pitch jitter); so does any music-bus stinger; a book thud does not
    ACHECK(ev("bell.ring.1") && ev("bell.ring.1")->tuned && ev("bell.ring.1")->pitch == 595);
    ACHECK(ev("music-room.hour_bells") && ev("music-room.hour_bells")->tuned);
    ACHECK(ev("mystery.beat") && ev("mystery.beat")->tuned);
    ACHECK(ev("item.land") && !ev("item.land")->tuned);
    // a prop underfoot and the hourly bells
    ACHECK(a.step_on_count == 1 && a.step_on[0].event == fact_hash("long-stair.step_rock") &&
           !std::strcmp(a.str(a.step_on[0].object), "The Seventh Step") && a.step_on[0].until_used && a.step_on[0].radius_mm == 600);
    ACHECK(a.hourly_count == 1 && a.hourly[0].event == fact_hash("music-room.hour_bells") &&
           a.hourly[0].room == fact_hash("music-room") && a.hourly[0].restoration == 100);
    {   // loops that end by themselves, and the event's own name for a "Loop: <id>" source queued by hash
        const AudioEventDef* sc = ev("little-theatre.stage_clock");
        ACHECK(sc && sc->loop && sc->loop_for_ms == 60000 && !std::strcmp(a.str(sc->name), "little-theatre.stage_clock"));
        const AudioEventDef* dr = ev("cellar-archive.drain");
        ACHECK(dr && dr->loop && dr->loop_for_ms == 20000);
        bool stopper = false;                               // its stop event exists for the player to queue
        for (int i = 0; i < a.event_count; ++i) stopper = stopper || a.events[i].stop == fact_hash("little-theatre.stage_clock");
        ACHECK(stopper);
        ACHECK(ev("music-room.hum") && ev("music-room.hum")->loop_for_ms == 0);
        // the Music Room's hum is held by its flag, not started by the key rack's solve
        ACHECK(a.while_flag_count == 1 && !std::strcmp(a.str(a.while_flag[0].event), "music-room.hum") &&
               a.while_flag[0].room == fact_hash("music-room") && !std::strcmp(a.str(a.while_flag[0].flag), "room-hums"));
        const AudioPuzzleDef* kr = a.puzzle(fact_hash("music-room.key-rack"));
        ACHECK(kr && kr->nsfx == 0);
    }
    {   // the globe spins and the catalogue cases seat at their puzzles' solves
        const AudioPuzzleDef* gd = a.puzzle(fact_hash("map-gallery.globe-date"));
        bool spin = false;
        for (int k = 0; gd && k < gd->nsfx; ++k) spin = spin || gd->sfx[k] == fact_hash("map-gallery.globe_spin");
        ACHECK(spin);
        const AudioPuzzleDef* ci = a.puzzle(fact_hash("catalogue-hall.circle"));
        ACHECK(ci && ci->nsfx == 1 && ci->sfx[0] == fact_hash("catalogue-hall.case_seat"));
    }
    for (int i = 0; i < a.use_count; ++i)
        for (int k = 0; k < a.uses[i].n; ++k) ACHECK(a.event(fact_hash(a.str(a.uses[i].event[k]))) != nullptr);
    // the rooms' keys: the Reading Room and the Vestibule share D minor, the Music Room is in the Stacks' C minor
    const AudioRoomDef* rr = room("reading-room");
    const AudioRoomDef* vb = room("vestibule");
    const AudioRoomDef* mr = room("music-room");
    ACHECK(rr && vb && mr && rr->key && mr->key);
    if (rr && vb && mr) { ACHECK_EQ(rr->key, vb->key); ACHECK(rr->key != mr->key); }
    ACHECK_EQ(a.restoration.wing_change_leave_fade_ms, 1200);
    ACHECK_EQ(a.restoration.leave_fade_ms, 3000);
    ACHECK_EQ(stems_leave_fade_ms(a, rr, mr), 1200);    // across a key: out fast
    ACHECK_EQ(stems_leave_fade_ms(a, vb, rr), 3000);    // within a wing
    ACHECK_EQ(stems_leave_fade_ms(a, rr, nullptr), 3000);
}

// HOW LOUD AN EFFECT MAY BE (audio/tools/levels.json): every event, follow-up clip and puzzle's stinger is in a group, and at
// the player's ears no louder than the group allows. The limits stand here too, so that raising one is meant. The clips are not
// read (this runs where they are not): the builder wrote down what it measured, and a clip changed since has another size
void test_levels() {
    struct Limit { const char* group; int db; };
    static const Limit LIMITS[] = { { "carrying", -32 }, { "book", -30 }, { "steps", -27 }, { "hands", -26 }, { "far", -26 },
                                    { "often", -22 }, { "now_and_then", -19 }, { "moment", -17 } };
    const auto limit_of = [&](const char* g) { for (const Limit& l : LIMITS) if (!std::strcmp(l.group, g)) return l.db; return 0; };
    const auto slurp = [](const std::string& path) {
        std::string t;
        if (FILE* f = std::fopen(path.c_str(), "rb")) {
            char buf[4096];
            for (size_t n; (n = std::fread(buf, 1, sizeof(buf), f)) > 0;) t.append(buf, n);
            std::fclose(f);
        }
        return t;
    };
    struct Json {
        std::vector<JVal> vals;
        std::vector<char> strs;
        JDoc d;
        bool read(const std::string& t) {
            int32_t v = 0, s = 0;
            json_measure(t.c_str(), int32_t(t.size()), &v, &s);
            vals.resize(size_t(v) + 1);
            strs.resize(size_t(s) + 1);
            d.vals = vals.data(); d.cap = int32_t(vals.size());
            d.strs = strs.data(); d.str_cap = int32_t(strs.size());
            return !t.empty() && json_parse(d, t.c_str(), int32_t(t.size()));
        }
    };
    const std::string data = MM_DATA_DIR;
    Json cues, loud;
    ACHECK(cues.read(slurp(data + "/audio_cues.json")));
    ACHECK(loud.read(slurp(data + "/../../audio/tools/loudness.json")));
    const JDoc &c = cues.d, &l = loud.d;
    const JVal *root = c.at(c.root), *measured = l.at(l.root);
    for (const Limit& x : LIMITS) ACHECK_EQ(c.num(c.get(root, "levels"), x.group, 0), x.db);
    int n = 0, at_limit = 0;
    const auto check = [&](const char* id, const JVal* e, const JVal* variants) {
        ++n;
        const char* g = c.str(e, "group");
        const int limit = limit_of(g);
        if (!limit) std::printf("  audio: %s is in no group: levels.json says how loud it may be\n", id);
        ACHECK(limit != 0);
        const double vol = double(c.num(e, "volume", 1000)), there = double(c.milli(e, "full_loud", 0)) / 1000.0 + 20.0 * std::log10(vol / 1000.0);
        if (there > limit + 0.1) std::printf("  audio: %s sounds at %.1f LUFS; \"%s\" may reach %d (audio/tools/levels.json)\n", id, there, g, limit);
        ACHECK(there <= limit + 0.1);
        at_limit += there > limit - 0.3;
        double sum = 0;
        int k = 0;
        for (const JVal* v = c.first(variants); v; v = c.next(v)) {          // what was measured is what ships
            const JVal* m = l.get(measured, v->s);
            ACHECK(m != nullptr);
            sum += double(l.milli(m, "loud", 0)) / 1000.0;
            ++k;
            const std::string clip = slurp(data + "/../assets/audio/" + v->s + ".ogg");
            const size_t at = clip.rfind("version https://git-lfs", 0) == 0 ? clip.find("\nsize ") : std::string::npos;
            const long long bytes = at == std::string::npos ? (long long)clip.size() : std::atoll(clip.c_str() + at + 6);
            if (bytes != l.num(m, "bytes", 0)) std::printf("  audio: %s has changed since it was measured (audio/tools/loudness.py, then build_audio_cues.py)\n", v->s);
            ACHECK(bytes == l.num(m, "bytes", 0));
        }
        ACHECK(k > 0 && std::fabs(sum / k - double(c.milli(e, "clip_loud", 0)) / 1000.0) < 0.11);
    };
    const JVal* clips = c.get(root, "clips");
    for (const JVal* e = c.first(c.get(root, "events")); e; e = c.next(e)) {
        if (!*c.str(e, "clip")) continue;                                    // (a stop)
        check(e->key, e, c.get(e, "variants"));
        for (const JVal* t = c.first(c.get(e, "then")); t; t = c.next(t))
            if (*c.str(t, "clip")) check(e->key, t, c.get(c.get(clips, c.str(t, "clip")), "variants"));
    }
    for (const JVal* r = c.first(c.get(root, "rooms")); r; r = c.next(r))
        for (const JVal* p = c.first(c.get(r, "puzzles")); p; p = c.next(p))
            if (*c.str(p, "stinger")) check(p->key, p, c.get(p, "variants"));
    std::printf("  audio: %d sounds held to their groups' limits, %d of them at it\n", n, at_limit);
    ACHECK(n >= 190);
    // and the game plays them so: a follow-up has its own volume
    const AudioEventDef* purr = ev("pet.purr");
    ACHECK(purr && purr->then_clip >= 0 && purr->then_volume > 0 && purr->then_volume < 1000);
    ACHECK(ev("book.open") && ev("book.open")->nvar == 4 && ev("book.close") && ev("book.close")->nvar == 4);
}

void test_cooldowns() {
    AudioCooldowns c;
    const uint32_t m = fact_hash("pet.meow"), d = fact_hash("door.locked");
    ACHECK(c.allow(m, 6000, 1000));
    ACHECK(!c.allow(m, 6000, 6999));                    // inside it
    ACHECK(c.allow(d, 1500, 7000));                     // another event is its own
    ACHECK(c.allow(m, 6000, 7000));                     // 6 s on
    ACHECK(!c.allow(m, 6000, 7001));
    ACHECK(c.allow(m, 0, 7002));                        // no cooldown: always
    for (int i = 0; i < AudioCooldowns::CAP + 8; ++i) ACHECK(c.allow(1000u + uint32_t(i), 500, 8000 + i));   // a full table keeps working
}

void test_mix() {
    const AudioCues& a = g_acat.audio;
    AudioMix x;
    AudioMixChange ch[AudioMix::BUSES];
    ACHECK_EQ(x.update(16.f, ch), 0);                   // nothing yet
    ACHECK(!x.set_state(a, fact_hash("no-such-state"), true));
    ACHECK(x.set_state(a, fact_hash("reading"), true));
    ACHECK(x.state_on(fact_hash("reading")));
    int n = x.update(16.f, ch);
    ACHECK_EQ(n, 2);                                    // music and ambience
    for (int i = 0; i < n; ++i) {
        if (ch[i].bus == 1) { ACHECK_EQ(ch[i].gain_milli, 550); ACHECK_EQ(ch[i].ramp_ms, 600); }
        if (ch[i].bus == 5) ACHECK_EQ(ch[i].gain_milli, 700);
    }
    ACHECK_EQ(x.update(16.f, ch), 0);                   // held: no change while it stays on
    // a stinger's timed duck under it: the lower gain wins, and its end returns to the state, not to 1.0
    x.duck(1, 300, 300, 1000, 1500);
    n = x.update(16.f, ch);
    ACHECK_EQ(n, 1);
    ACHECK_EQ(ch[0].gain_milli, 300);
    ACHECK_EQ(ch[0].ramp_ms, 300);
    n = x.update(1000.f, ch);
    ACHECK_EQ(n, 1);
    ACHECK_EQ(ch[0].bus, 1);
    ACHECK_EQ(ch[0].gain_milli, 550);
    ACHECK_EQ(ch[0].ramp_ms, 1500);
    // a timed duck weaker than the state changes nothing
    x.duck(1, 800, 300, 2000, 1500);
    ACHECK_EQ(x.update(16.f, ch), 0);
    // the pause on top: the lowest of each bus
    ACHECK(x.set_state(a, fact_hash("pause"), true));
    n = x.update(16.f, ch);
    ACHECK(n >= 2);
    ACHECK_EQ(x.target(1), 300);
    ACHECK_EQ(x.target(2), 500);
    ACHECK_EQ(x.target(5), 400);
    ACHECK(x.set_state(a, fact_hash("pause"), false));
    x.update(16.f, ch);
    ACHECK_EQ(x.target(1), 550);                        // the reading panel still open
    ACHECK_EQ(x.target(2), 1000);
    ACHECK_EQ(x.update(2500.f, ch), 0);                 // the weak stinger duck runs out under the state: no change
    ACHECK(x.set_state(a, fact_hash("reading"), false));
    n = x.update(16.f, ch);
    ACHECK_EQ(x.target(1), 1000);
    ACHECK_EQ(x.target(5), 1000);
    bool music_back = false;
    for (int i = 0; i < n; ++i) if (ch[i].bus == 1 && ch[i].gain_milli == 1000 && ch[i].ramp_ms == 900) music_back = true;
    ACHECK(music_back);                                 // out over the reading state's release
    ACHECK(!x.state_on(fact_hash("reading")));
}

void test_loops() {
    AudioLoops L;
    const uint32_t e = fact_hash("curse.active"), p = fact_hash("possession.loop");
    AudioLoop* a = L.start(e, 5);
    ACHECK(a != nullptr);
    ACHECK(L.start(e, 5) == nullptr);                   // already running on that book
    if (a) { a->handle = 7; }                           // a looping clip (world_audio_loop_clip)
    AudioLoop* b = L.start(e, 6);
    ACHECK(b != nullptr);
    if (b) { b->source = 42; }                          // an authored source ("Loop: <id>")
    AudioLoop* c = L.start(p, -1);
    ACHECK(c != nullptr);
    if (c) { c->handle = 8; }
    AudioLoop out[AudioLoops::CAP];
    ACHECK_EQ(L.stop(e, 6, out, AudioLoops::CAP), 1);   // that book's only
    ACHECK_EQ(out[0].source, 42);
    ACHECK_EQ(out[0].handle, 0);
    ACHECK_EQ(L.n, 2);
    ACHECK_EQ(L.stop(e, -1, out, AudioLoops::CAP), 1);  // any book
    ACHECK_EQ(out[0].handle, 7);                        // the handle comes back, for the stop
    ACHECK_EQ(L.stop(e, -1, out, AudioLoops::CAP), 0);
    ACHECK_EQ(L.n, 1);
    ACHECK(L.start(e, 5) != nullptr);                   // stopped, it can start again
    for (int i = 0; i < AudioLoops::CAP + 4; ++i) L.start(p, 100 + i);
    ACHECK_EQ(L.n, AudioLoops::CAP);                    // full: refused, never overrun
}

void test_stems() {
    static const int AT[4] = { 0, 33, 66, 100 };
    ACHECK(stem_unlocked(0, AT[0]));
    ACHECK(!stem_unlocked(32, AT[1]));
    ACHECK(stem_unlocked(33, AT[1]));
    ACHECK(!stem_unlocked(99, AT[3]));
    ACHECK(stem_unlocked(100, AT[3]));
}

// the seasons whose room tones are decoded: the clock's, and the next one's on the season's last day (7 days a season)
void test_tone_seasons() {
    ACHECK(tone_season_wanted(AUTUMN, 2, 7, AUTUMN));
    ACHECK(!tone_season_wanted(AUTUMN, 2, 7, WINTER));               // mid-season: winter's stays dormant
    ACHECK(!tone_season_wanted(AUTUMN, 2, 7, SUMMER));
    ACHECK(tone_season_wanted(AUTUMN, 6, 7, WINTER));                // the last day: winter's wakes before the change
    ACHECK(!tone_season_wanted(AUTUMN, 6, 7, SPRING));
    ACHECK(tone_season_wanted(WINTER, 6, 7, SPRING));                // winter's last day wraps to spring
    ACHECK(!tone_season_wanted(WINTER, 6, 7, AUTUMN));               // the season just gone: only while it still plays
    ACHECK(tone_season_wanted(SPRING, 0, 1, SUMMER));                // one-day seasons: always the next one too
    ACHECK(!tone_season_wanted(SPRING, 0, 0, SUMMER));               // no calendar: the clock's season only
}

} // namespace

// Returns the failures; adds its checks to *checks.
int test_audio_rules(int* checks) {
    g_ac = checks;
    g_af = 0;
    const bool ok = load_cues();
    ACHECK(ok);
    if (ok) {
        test_shipped_cues();
        test_levels();
        test_mix();
    }
    test_cooldowns();
    test_loops();
    test_stems();
    test_tone_seasons();
    return g_af;
}
