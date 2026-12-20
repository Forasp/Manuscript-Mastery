// AUDIO (docs/audio-events.md): presentation only. The simulation names what happened with
// sfx(); the frame drains those cues and plays them, and mixes each room's ambience and music by
// where the local keeper stands and how restored that room is. Nothing here is read back by the
// sim, and every choice of variant comes from a presentation RNG.
//
//   * one-shots: sfx(SFX_PLACE_OK, slot) -> "sfx_place_correct_0N" at the slot, near preset
//   * the room's AUDIO GROUP (authored: "Audio: <room id>" with AudioSource children named
//     "Stem 0".."Stem 3" and "Tone <ruined|restored> <season>"): music stems come in at 0 / 33 /
//     66 / 100 % restoration, the room tone crossfades ruined -> restored (cos / sin), the season
//     picks the tone pair; leaving the room fades it all out.
//   * footsteps: a step every stride walked (1.1 m walking, 1.7 sprinting, 0.6 crouched), on the room's floor ("Audio: <room id>" carries the
//     surface in an AudioSource-less child "Steps: stone|wood|carpet").
//   * LOOPS (an event with "loop"): run until the event whose "stop" names them (or audio_stop).
//     An authored AudioSource named "Loop: <event id>" (a child of the thing, of the room's audio
//     group, or anywhere) loops sample-exact and fades; without one, the clip is replayed at its
//     length on the thing (a stop then lets the last pass ring out).
//   * THE MIX: timed ducks (a stinger's) and held states (audio_mix_state: "reading", "pause")
//     on the mixer buses, the lower gain winning (logic/audio_rules.h).
//   * cooldown_ms: an event does not replay inside it.
#include "mm_world.h"
#include "mm_view.h"
#include "mm_menu_frame.h"
#include "logic/audio_rules.h"
#include "logic/calendar.h"
#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstdlib>
#include <cstdio>
#include <cstring>

namespace mm {

namespace {

// The game's cues are AUDIO'S EVENTS (project/data/audio_cues.json, read into catalog().audio):
// the event says the variants, the bus, where it plays, the preset, a follow-up and the ducks.
// The table below is only the fallback when a build carries no cue file.
const char* const EVENT_ID[SFX_COUNT] = {
    "item.grab", "item.place_correct", "item.place_wrong", "book.open", "book.close", "book.page_turn",
    "lamp.kindle", "lamp.snuff", "spell.kindle", "spell.beckon", "spell.mend", "spell.levitate.cast",
    "curse.trigger", "boon.grant", "lock.open", "door.open", "teja.gain", "musing.found", "puzzle.solved",
    "working.discover", "cot.sleep", "possession.start", "possession.end", "furniture.drawer", "",
    "cot.wake", "season.", "mystery.beat",
    "portal.oak.open", "portal.through", "portal.oak.close",
    "pet.purr", "pet.meow", "pet.wake", "pet.chirp",
};

struct Pending { int id; int entity; float delay_ms; const char* clip; uint32_t event = 0; char name[48] = {}; int vol = 1000, pitch = 1000; };   // (thousandths of the event's own; a follow-up clip's volume itself)
Pending g_q[64];
int g_qn = 0;
unsigned g_rng = 0x9e3779b9u;
double g_now_ms = 0;            // the frame's own clock (presentation)
AudioMix g_mix;                 // timed ducks and held states on the mixer buses
AudioCooldowns g_cool;
AudioLoops g_loops;
int g_scene_gen = 0;            // bumped by audio_scene_reset: the per-body memories below start over
unsigned rnd() { g_rng ^= g_rng << 13; g_rng ^= g_rng >> 17; g_rng ^= g_rng << 5; return g_rng; }

void duck(const AudioDuck& d) { g_mix.duck(d.mixer, d.gain_milli, d.ramp_ms, d.hold_ms, d.release_ms); }

int find_loop_source(const char* event_name, int entity);   // below, with the room groups

// CAPTIONS (engine mm/accessibility; audio's project/data/captions.json, read into catalog().audio.captions):
// an event that sounds is captioned by its kind -- KEY shown by default, DETAIL only with "every sound", the
// player's mode deciding (world_captions_mode, the shell's, kept in the browser). A HELD caption is a loop's:
// it stays up while the loop sounds and is ended with it (its stop event, an event whose `ends` names it, or
// audio_stop). The source marks left / right / behind. Presentation only, like everything in this file.
struct HeldCaption { uint32_t event; int entity; int id; };
HeldCaption g_held[16];
int g_nheld = 0;

void caption_end_loop(uint32_t event, int entity) {
    int keep = 0;
    for (int i = 0; i < g_nheld; ++i) {
        const HeldCaption& h = g_held[i];
        if (h.event == event && (entity < 0 || h.entity < 0 || h.entity == entity)) game::world_caption_end(h.id);
        else g_held[keep++] = h;
    }
    g_nheld = keep;
}

void caption_event(uint32_t event, int entity) {
    static const uint32_t SHOWN[3] = { fact_hash("spell.upgrade"), fact_hash("teja.refine"), fact_hash("bag.put") };
    if ((event == SHOWN[0] || event == SHOWN[1] || event == SHOWN[2]) && menu::open()) return;      // (the menu it was done in shows it)
    const AudioCues& cues = catalog().audio;
    const AudioCaption* c = cues.caption(event);
    if (!c) return;
    if (c->ends) caption_end_loop(c->ends, entity);
    if (c->kind < 0 || c->text < 0) return;
    // A BOOK PUT ON A SHELF is captioned only with "every sound" (its slot's colour said it), and once for a run of them. On a
    // puzzle's own places, which take no colour, and for a thing that is no book, the caption is a key one as it was
    int kind = c->kind;
    static const uint32_t SHELVED[3] = { fact_hash("shelve.right_slot"), fact_hash("shelve.right_row"), fact_hash("item.place_wrong") };
    static double shelved_ms[3] = { -1e18, -1e18, -1e18 };
    static int shelved_gen = -1;
    if (shelved_gen != g_scene_gen) { shelved_gen = g_scene_gen; for (double& t : shelved_ms) t = -1e18; }
    for (int k = 0; k < 3; ++k) {
        if (event != SHELVED[k]) continue;
        const SlotState* s = entity >= 0 ? state_of<SlotState>(T.slot, entity) : nullptr;
        const ItemState* it = s && s->occupant >= 0 ? state_of<ItemState>(T.item, s->occupant) : nullptr;
        if (!it || it->cat < 0 || !catalog().items[it->cat].is_book || s->room_idx < 0) break;
        kind = 1;
        const bool run = g_now_ms - shelved_ms[k] < 10000.0;
        shelved_ms[k] = g_now_ms;
        if (run) return;
    }
    const int ms = c->hold ? cues.caption_ms[2] : cues.caption_ms[kind == 0 ? 0 : 1];
    const int id = game::world_caption(cues.str(c->text), kind == 0 ? game::CAPTION_KEY : game::CAPTION_DETAIL, ms, entity);
    if (c->hold && id > 0) {
        caption_end_loop(event, entity);                   // one caption per loop and thing
        if (g_nheld < int(sizeof(g_held) / sizeof(g_held[0]))) g_held[g_nheld++] = { event, entity, id };
    }
}

void stop_loops(uint32_t event, int entity, int fade_ms) {
    caption_end_loop(event, entity);
    AudioLoop out[AudioLoops::CAP];
    const int n = g_loops.stop(event, entity, out, AudioLoops::CAP);
    for (int i = 0; i < n; ++i) {
        if (out[i].source >= 0) game::world_audio_stop_fade(out[i].source, fade_ms);
        else if (out[i].handle > 0) game::world_audio_stop_clip(out[i].handle, fade_ms);
    }
}

void play_clip_at(const char* clip, int bus, int where, int entity, int vol, int pitch, int ref_mm, int max_mm, int rolloff) {
    if (!clip || !*clip) return;
    if (where == AW_LISTENER || entity < 0) { game::world_audio_play_clip_2d(clip, bus, vol, pitch); return; }
    const float* p = game::world_render_pos(entity);
    const int m = UNITS_PER_METRE;          // the milli arguments are milli units
    game::world_audio_play_clip(clip, bus, int(p[0] * 1000.f), int(p[1] * 1000.f), int(p[2] * 1000.f), vol, pitch,
                                ref_mm * m, max_mm * m, rolloff);
}

// The same as a LOOP with a handle (world_audio_loop_clip): the engine loops it seamlessly and
// carry_loops moves it with its thing. 0 when refused.
int loop_clip_at(const char* clip, const AudioEventDef& ev, int entity) {
    if (!clip || !*clip) return 0;
    if (ev.where == AW_LISTENER || entity < 0)
        return game::world_audio_loop_clip_2d(clip, ev.bus, ev.volume, ev.pitch, ev.fade_in_ms);
    const float* p = game::world_render_pos(entity);
    const int m = UNITS_PER_METRE;
    return game::world_audio_loop_clip(clip, ev.bus, int(p[0] * 1000.f), int(p[1] * 1000.f), int(p[2] * 1000.f), ev.volume,
                                       ev.pitch, ev.ref_mm * m, ev.max_mm * m, ev.rolloff, ev.fade_in_ms);
}

// a clip base ("sfx_teja_gain") to one of its variants
const char* variant_of(const char* base) {
    const AudioCues::Clip* c = catalog().audio.clip(base);
    if (!c || !c->nvar) return base;
    return catalog().audio.str(c->var[rnd() % unsigned(c->nvar)]);
}

void play(const Pending& q) {
    if (q.clip) { game::world_audio_play_clip_2d(variant_of(q.clip), 0, q.vol, 1000); return; }   // a follow-up
    const int id = q.id;
    uint32_t eh = q.event;
    if (!eh) {
        if (id < 0 || id >= SFX_COUNT || !EVENT_ID[id][0]) return;
        char eid[48];
        if (id == SFX_SEASON) std::snprintf(eid, sizeof(eid), "season.%s", season_key(clock_now_world().season));
        else std::snprintf(eid, sizeof(eid), "%s", EVENT_ID[id]);
        eh = fact_hash(eid);
    }
    const AudioCues& cues = catalog().audio;
    for (int i = 0; i < cues.mix_state_count; ++i) {   // an event that opens or closes a held state (book.open: reading)
        const AudioMixState& ms = cues.mix_states[i];
        for (int k = 0; k < 2; ++k) {
            if (ms.on_event[k] && ms.on_event[k] == eh) g_mix.set_state(cues, ms.hash, true);
            if (ms.off_event[k] && ms.off_event[k] == eh) g_mix.set_state(cues, ms.hash, false);
        }
    }
    const AudioEventDef* ev = cues.event(eh);
    if (!ev) return;                             // no cue file in this build, or an event audio has not made
    if (ev->stop) { caption_event(eh, q.entity); stop_loops(ev->stop, q.entity, ev->fade_out_ms); return; }
    if (!ev->nvar) return;
    if (!g_cool.allow(eh, ev->cooldown_ms, int64_t(g_now_ms))) return;
    if (!ev->loop) caption_event(eh, q.entity);        // (a loop's once it has started, below)
    const int32_t var = ev->var[rnd() % unsigned(ev->nvar)];
    const char* clip = cues.str(var);
    if (ev->loop) {
        AudioLoop* l = g_loops.start(eh, q.entity);
        if (!l) return;                          // already running on this thing
        // its "Loop: <id>" source by name: the queued id, else the event's own (a puzzle's props queue by hash)
        const char* name = q.name[0] ? q.name : (q.id >= 0 && q.id < SFX_COUNT && EVENT_ID[q.id][0] ? EVENT_ID[q.id] : cues.str(ev->name));
        l->source = find_loop_source(name, q.entity);
        const bool sourced = l->source >= 0;
        if (sourced) {
            game::world_audio_play_fade(l->source, ev->fade_in_ms);
        } else {                                 // a looping clip on the thing, carried with it
            l->handle = loop_clip_at(clip, *ev, q.entity);
            if (l->handle <= 0) g_loops.stop(eh, q.entity, nullptr, 0);   // refused: nothing is sounding
            else caption_event(eh, q.entity);
        }
        if (sourced) caption_event(eh, q.entity);
        for (int k = 0; k < ev->nduck; ++k) duck(ev->duck[k]);
        // A LOOP THAT ENDS BY ITSELF ("loop": {"for_ms"}: the stage clock's minute, the aisle's drain): its own stop
        // event, that long on, on the same thing
        if (ev->loop_for_ms > 0)
            for (int i = 0; i < cues.event_count && g_qn < 64; ++i)
                if (cues.events[i].stop == eh) {
                    Pending& s = g_q[g_qn++];
                    s = { -1, q.entity, float(ev->loop_for_ms), nullptr, cues.events[i].hash };
                    s.name[0] = 0;
                    break;
                }
        return;
    }
    const int pitch = ev->tuned ? ev->pitch : ev->pitch + int(rnd() % 60) - 30;   // a bell stays on its note
    play_clip_at(clip, ev->bus, ev->where, q.entity, ev->volume * q.vol / 1000, pitch * q.pitch / 1000, ev->ref_mm, ev->max_mm, ev->rolloff);
    for (int k = 0; k < ev->nduck; ++k) duck(ev->duck[k]);
    if (ev->then_clip >= 0 && g_qn < 64) {
        Pending& t = g_q[g_qn++];
        t = { -1, -1, float(ev->then_delay_ms), cues.str(ev->then_clip) };
        t.vol = ev->then_volume;
    }
}

// the looping clips on a thing follow it (the engine queues nothing for one that has not moved)
void carry_loops() {
    for (int i = 0; i < g_loops.n; ++i) {
        const AudioLoop& l = g_loops.loop[i];
        if (l.handle <= 0 || l.entity < 0) continue;
        const float* p = game::world_render_pos(l.entity);
        game::world_audio_move_clip(l.handle, int(p[0] * 1000.f), int(p[1] * 1000.f), int(p[2] * 1000.f));
    }
}

// ---- the room groups ----
struct Group {
    int room_entity = -1;      // the MMRoom it belongs to
    int group = -1;            // its "Audio: <room id>" object
    uint32_t room_hash = 0;    // fact_hash of the room id (its AudioRoomDef: the key)
    int stems[4] = { -1, -1, -1, -1 };
    int tones[2][4] = { { -1, -1, -1, -1 }, { -1, -1, -1, -1 } };   // [ruined, restored][season]
    char surface[12] = "stone";
    bool stem_on[4] = {};
    int tone_vol[2][4] = {};
    bool active = false;
};
constexpr int GROUP_CAP = 64;   // a room each (31 in writing's index, the bedroom, and room to spare)
Group g_groups[GROUP_CAP];
int g_ngroups = -1;            // -1: not looked up in this scene yet
int g_scene_stamp = -1;

int child_named(int parent, const char* name) {
    char full[96];
    std::snprintf(full, sizeof(full), "%s %s", object_name(parent), name);
    return find_object(full);
}

void find_groups() {
    g_ngroups = 0;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.room)); i < n && g_ngroups < GROUP_CAP; ++i) {
        const int re = comps.instance_entity(u32(T.room), i);
        const auto* rs = static_cast<const RoomState*>(comps.instance_state(u32(T.room), i));
        char nm[96];
        std::snprintf(nm, sizeof(nm), "Audio: %s", game::W_table().get_str(u32(rs->room_id)));
        const int ge = find_object(nm);
        if (ge < 0) continue;
        Group& g = g_groups[g_ngroups++];
        g = Group{};
        g.room_entity = re;
        g.group = ge;
        g.room_hash = fact_hash(game::W_table().get_str(u32(rs->room_id)));
        for (int k = 0; k < 4; ++k) {
            char s[24];
            std::snprintf(s, sizeof(s), "Stem %d", k);
            g.stems[k] = child_named(ge, s);
            for (int r = 0; r < 2; ++r) {
                std::snprintf(s, sizeof(s), "Tone %s %s", r ? "restored" : "ruined", season_key(k));   // lower case, as authored (not the HUD's "Spring")
                g.tones[r][k] = child_named(ge, s);
            }
        }
        for (const char* surf : { "stone", "wood", "carpet" }) {
            char s[24];
            std::snprintf(s, sizeof(s), "Steps: %s", surf);
            if (child_named(ge, s) >= 0) std::snprintf(g.surface, sizeof(g.surface), "%s", surf);
        }
    }
}

// A loop event's authored AudioSource, "Loop: <event id>": on the thing, in a room's audio group, or anywhere.
int find_loop_source(const char* event_name, int entity) {
    if (!event_name || !*event_name) return -1;
    char nm[72];
    std::snprintf(nm, sizeof(nm), "Loop: %s", event_name);
    if (entity >= 0) { const int c = child_named(entity, nm); if (c >= 0) return c; }
    for (int gi = 0; gi < g_ngroups; ++gi) { const int c = child_named(g_groups[gi].group, nm); if (c >= 0) return c; }
    return find_object(nm);
}

void mix(int listener_room, float dt_ms) {
    static float since = 1e9f;
    since += dt_ms;
    if (since < 250.f) return;                  // four times a second is plenty
    since = 0;
    const ClockNow now = clock_now_world();     // read once: the season, and the day in it (for the dormant tones)
    const int season = now.season;
    const int days_per_season = clock_rules().days_per_season;
    const AudioCues& cues = catalog().audio;
    const AudioRoomDef* here_def = nullptr;     // the room the keeper is in (its key, for a wing change)
    for (int gi = 0; gi < g_ngroups; ++gi)
        if (g_groups[gi].room_entity == listener_room) here_def = cues.room(g_groups[gi].room_hash);
    for (int gi = 0; gi < g_ngroups; ++gi) {
        Group& g = g_groups[gi];
        const bool here = g.room_entity == listener_room;
        const RoomState* rs = state_of<RoomState>(T.room, g.room_entity);
        const int r = rs ? rs->restoration : 0;
        const bool entering = here && !g.active, leaving = !here && g.active;
        g.active = here;
        // MUSIC STEMS, in at 0 / 33 / 66 / 100 %. All four start together on entering (one start group,
        // the locked ones at volume 0) and unlock by volume, so a later layer is in time with the rest.
        static const int AT[4] = { 0, 33, 66, 100 };
        if (entering) {
            int ids[4], n = 0;
            for (int k = 0; k < 4; ++k) {
                if (g.stems[k] < 0) continue;
                g.stem_on[k] = stem_unlocked(r, AT[k]);
                game::world_audio_set_volume(g.stems[k], g.stem_on[k] ? 1000 : 0, 0);
                ids[n++] = g.stems[k];
            }
            if (n) game::world_audio_play_group(ids, n, 1500);
        } else if (here) {
            for (int k = 0; k < 4; ++k) {
                if (g.stems[k] < 0) continue;
                const bool want = stem_unlocked(r, AT[k]);
                if (want == g.stem_on[k]) continue;
                g.stem_on[k] = want;
                game::world_audio_set_volume(g.stems[k], want ? 1000 : 0, want ? cues.restoration.layer_fade_in_ms : 3000);
            }
        } else if (leaving) {                   // out faster when the next room is in another key
            const int fade = stems_leave_fade_ms(cues, cues.room(g.room_hash), here_def);
            for (int k = 0; k < 4; ++k) {
                if (g.stems[k] >= 0) game::world_audio_stop_fade(g.stems[k], fade);
                g.stem_on[k] = false;
            }
        }
        // room tone: ruined cos, restored sin, the season's pair only
        const float a = float(r) * 3.14159265f / 200.f;
        for (int kind = 0; kind < 2; ++kind)
            for (int s = 0; s < 4; ++s) {
                const int e = g.tones[kind][s];
                if (e < 0) continue;
                // DORMANT: another season's tone (not tomorrow's, on a season's last day) is left out of what the
                // drawn rooms want, so the web shell neither fetches nor keeps its clip. Asked every pass, not only on
                // a change: a scene load clears it. One still fading out plays on (the engine keeps a playing one).
                const bool sleep = !tone_season_wanted(season, now.day_of_season, days_per_season, s);
                if (game::world_audio_dormant(e) != sleep) game::world_audio_set_dormant(e, sleep);
                const int want = (here && s == season) ? int(1000.f * (kind ? std::sin(a) : std::cos(a)) + 0.5f) : 0;
                if (want == g.tone_vol[kind][s]) continue;
                const int ramp = (here && g.tone_vol[kind][s] > 0 && want > 0) ? 2000 : (s == season ? 3000 : 20000);
                // A tone not yet sounding starts AT its level, faded in by the play itself: a room's beds load
                // with the room, and a play the shell holds for its clip starts at the volume it was asked at, while a
                // later ramp to a voice not there yet is lost. (Started at 0 and ramped, a ruined tone stayed silent
                // in every room but the boot set's: the 2026-11-30 loudness walk.)
                if (want > 0 && !game::world_audio_playing(e)) { game::world_audio_set_volume(e, want, 0); game::world_audio_play_fade(e, ramp); }
                else game::world_audio_set_volume(e, want, ramp);
                // out of the room, or ANOTHER SEASON'S tone faded out here: stopped at the end of its ramp, so it no
                // longer plays and its clip is free to go (a tone left at volume 0 kept playing, and decoded, until
                // the keeper left the room)
                if (want == 0 && (!here || s != season)) game::world_audio_stop_fade(e, ramp);
                g.tone_vol[kind][s] = want;
            }
    }
}

// THE ROOM'S SCATTER (audio_cues.json rooms.<id>.scatter[]; docs/audio-events.md): far detail -- a creak in the
// gallery, a drip, a gust at a high window -- every interval at a random point that far from the listener and that
// high above its feet, while the room's restoration matches the entry's state (< 50 % ruined, >= 50 % restored).
// It starts 4 s after entering. Presentation only.
void scatter(int listener, int room, float dt_ms) {
    static int last_room = -2;
    static float left_ms[AudioRoomDef::SCATTER_CAP];
    const RoomState* rs = state_of<RoomState>(T.room, room);
    const AudioRoomDef* ar = rs ? catalog().audio.room(fact_hash(game::W_table().get_str(u32(rs->room_id)))) : nullptr;
    auto between = [](int32_t lo, int32_t hi) { return float(lo) + (hi > lo ? float(rnd() % unsigned(hi - lo + 1)) : 0.f); };
    if (room != last_room) {
        last_room = room;
        if (ar) for (int k = 0; k < ar->nscatter; ++k) left_ms[k] = 4000.f + between(ar->scatter[k].every_ms[0], ar->scatter[k].every_ms[1]);
    }
    if (!ar) return;
    const bool restored = rs->restoration >= 50;
    const AudioCues& cues = catalog().audio;
    for (int k = 0; k < ar->nscatter; ++k) {
        const AudioScatter& sc = ar->scatter[k];
        left_ms[k] -= dt_ms;
        if (left_ms[k] > 0.f) continue;
        left_ms[k] = between(sc.every_ms[0] > 1000 ? sc.every_ms[0] : 1000, sc.every_ms[1]);
        if ((sc.state == 1 && restored) || (sc.state == 2 && !restored)) continue;
        const AudioEventDef* ev = cues.event(sc.event);
        if (!ev || !ev->nvar) continue;
        const float* p = game::world_render_pos(listener);
        const float ang = float(rnd() % 6283u) / 1000.f;
        const float u = float(UNITS_PER_METRE) / 1000.f;          // milli-metres to units
        const float dist = between(sc.dist_mm[0], sc.dist_mm[1]) * u, up = between(sc.height_mm[0], sc.height_mm[1]) * u;
        const float x = p[0] + std::cos(ang) * dist, y = p[1] + up, z = p[2] + std::sin(ang) * dist;
        const int m = UNITS_PER_METRE;
        game::world_audio_play_clip(cues.str(ev->var[rnd() % unsigned(ev->nvar)]), ev->bus, int(x * 1000.f), int(y * 1000.f), int(z * 1000.f),
                                    ev->volume, ev->pitch + int(rnd() % 80) - 40, ev->ref_mm * m, ev->max_mm * m, ev->rolloff);
        caption_event(sc.event, -1);                    // no thing to point at: somewhere off in the room
    }
}

// an event by its hash (audio's own tables carry hashes: step_on, on_the_hour)
void queue_hash(uint32_t event, int entity, int delay_ms = 0) {
    if (!event || g_qn >= 64) return;
    Pending& q = g_q[g_qn++];
    q = { -1, entity, float(delay_ms), nullptr, event };
    q.name[0] = 0;
}

// A PROP UNDERFOOT (audio_cues.json "step_on": the loose seventh step rocks, until it is lifted): a stride within its
// radius of the named object plays its event there
void step_on(int body) {
    const AudioCues& cues = catalog().audio;
    for (int i = 0; i < cues.step_on_count; ++i) {
        const AudioCues::StepOn& so = cues.step_on[i];
        const int obj = find_object(cues.str(so.object));
        if (obj < 0 || !in_world(obj)) continue;
        if (so.until_used) if (const UseState* u = state_of<UseState>(T.use, obj)) if (u->count > 0) continue;
        const float* a = game::world_render_pos(body);
        const float* b = game::world_render_pos(obj);
        const float dx = a[0] - b[0], dz = a[2] - b[2];
        const float r = float(so.radius_mm) / 1000.f * float(UNITS_PER_METRE);
        if (dx * dx + dz * dz <= r * r) queue_hash(so.event, obj);
    }
}

// A STRIDE'S EVENT for a body: the floor zone it stands in (rooms.<id>.zones: the iron spiral stairs, a gallery's
// boards), else the room's floor (rooms.<id>.footstep_event), else the authored surface ("Steps: <surface>").
uint32_t stride_event(int body, int room) {
    const char* surf = "stone";
    for (int gi = 0; gi < g_ngroups; ++gi) if (g_groups[gi].room_entity == room) surf = g_groups[gi].surface;
    char eid[40];
    std::snprintf(eid, sizeof(eid), "footstep.%s", surf);
    uint32_t h = fact_hash(eid);
    if (const RoomState* rs = state_of<RoomState>(T.room, room))
        if (const AudioRoomDef* ar = catalog().audio.room(fact_hash(game::W_table().get_str(u32(rs->room_id))))) {
            const float* p = game::world_render_pos(body);
            const float mm = 1000.f / float(UNITS_PER_METRE);
            if (const uint32_t z = ar->footstep_at(int32_t(p[0] * mm), int32_t(p[1] * mm), int32_t(p[2] * mm))) h = z;
        }
    return h;
}

// FOOTSTEPS (audio_cues.json footstep.*): a step every stride walked (by the gait, below). The keeper's own at the listener (its level the
// footsteps slider); another body's -- a co-op keeper, a fair copy -- at that body with the "body" preset (1.5 m, out
// to 25 m: footstep.* "others"), heard only in the listener's room. Presentation only.
void steps(int listener, int room) {
    struct Walker { int e = -1; float x = 0, z = 0, walked = 0; bool seen = false; };
    static Walker w[16];
    static int gen = -1;
    if (gen != g_scene_gen) { gen = g_scene_gen; for (Walker& k : w) k = Walker{}; }
    for (Walker& k : w) k.seen = false;
    auto& comps = game::W_comps();
    const AudioCues& cues = catalog().audio;
    for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.player), i);
        if (!in_world(e)) continue;
        const bool me = e == listener;
        if (!me && room_at(world_pos(e)) != room) continue;
        Walker* k = nullptr;
        for (Walker& c : w) if (c.e == e) { k = &c; break; }
        const float* p = game::world_render_pos(e);
        // THE DISTANCE FROM THE SIM'S OWN PLACE (the director's FP playtest, bug 10: steps 2-3x too fast walking, 5x sprinting).
        // The drawn place (world_render_pos) can swing between the blended pose and the raw one from frame to frame, and
        // every swing was summed as walking; the sim's place moves once a tick, only forward
        const Vec3fp sp = world_pos(e);
        const float sx = float(fp_milli(sp.x)) / 1000.f, sz = float(fp_milli(sp.z)) / 1000.f;
        if (!k) {                                       // new to us: start counting from here
            for (Walker& c : w) if (c.e < 0) { k = &c; break; }
            if (!k) continue;
            *k = Walker{ e, sx, sz, 0.f, true };
            continue;
        }
        k->seen = true;
        const float dx = sx - k->x, dz = sz - k->z;
        k->x = sx; k->z = sz;
        const float moved = std::sqrt(dx * dx + dz * dz) / float(UNITS_PER_METRE);
        if (moved > 1.5f) { k->walked = 0.f; continue; } // a teleport, a portal, a load: not a walk
        k->walked += moved;
        // A STRIDE BY THE GAIT: a walk (2.5 m/s) ~1.1 m a step, about 2.2 a second; a sprint (4.5 m/s) ~1.7 m, about
        // 2.6 a second; a crouch 0.6 m. (Was 0.6 m for all: 4 steps a second walking, 7.5 sprinting.)
        const PlayerState* bs = state_of<PlayerState>(T.player, e);
        const float stride = bs && bs->crouched ? 0.6f : bs && bs->sprinting ? 1.7f : 1.1f;
        if (k->walked < stride) continue;
        k->walked = 0;
        step_on(e);
        const uint32_t sh = stride_event(e, me ? room : room_at(world_pos(e)));
        const AudioEventDef* ev = cues.event(sh);
        if (!ev || !ev->nvar) continue;
        const char* clip = cues.str(ev->var[rnd() % unsigned(ev->nvar)]);
        const int vol = int(float(ev->volume) * footstep_level());
        const int pitch = ev->pitch + int(rnd() % 60) - 30;
        if (me) { game::world_audio_play_clip_2d(clip, ev->bus, vol, pitch); continue; }
        const int m = UNITS_PER_METRE;
        game::world_audio_play_clip(clip, ev->bus, int(p[0] * 1000.f), int(p[1] * 1000.f), int(p[2] * 1000.f), vol, pitch,
                                    1500 * m, 25000 * m, 1000);
        caption_event(sh, e);                           // another's steps only: the keeper's own go uncaptioned
    }
    for (Walker& k : w) if (!k.seen) k.e = -1;          // gone (left the room, the world): forget it
}

// ON THE HOUR (audio_cues.json "on_the_hour": the Music Room's bells, faint, once it is whole): at each hour of the
// game's clock, while the listener is in that room and it is restored enough
void on_the_hour(int room) {
    static int last_hour = -1;
    const int hour = clock_now_world().hour;
    if (hour == last_hour) return;
    const bool struck = last_hour >= 0;
    last_hour = hour;
    const RoomState* rs = state_of<RoomState>(T.room, room);
    if (!struck || !rs) return;
    const uint32_t rh = fact_hash(game::W_table().get_str(u32(rs->room_id)));
    const AudioCues& cues = catalog().audio;
    for (int i = 0; i < cues.hourly_count; ++i)
        if (cues.hourly[i].room == rh && rs->restoration >= cues.hourly[i].restoration) queue_hash(cues.hourly[i].event, -1);
}

// A LOOP HELD BY A FLAG (audio_cues.json "while_flag": the Music Room's hum, once the key rack is done): on while the
// listener is in its room and the flag holds, off on leaving; state, not an event, so it is back after a load
void while_flag(int room) {
    static bool on[AudioCues::WHILE_FLAG_CAP];
    static int gen = -1;
    if (gen != g_scene_gen) { gen = g_scene_gen; for (bool& b : on) b = false; }   // its loop went with the scene
    const AudioCues& cues = catalog().audio;
    const RoomState* rs = state_of<RoomState>(T.room, room);
    const uint32_t rh = rs ? fact_hash(game::W_table().get_str(u32(rs->room_id))) : 0;
    for (int i = 0; i < cues.while_flag_count; ++i) {
        const AudioCues::WhileFlag& w = cues.while_flag[i];
        const bool want = rh == w.room && library_flag(cues.str(w.flag));
        if (want == on[i]) continue;
        on[i] = want;
        if (want) sfx_event(cues.str(w.event));
        else audio_stop(cues.str(w.event));
    }
}

// THE LODESTONE'S HUM (closed.lodestone.hum / .hum_end): a loop on a Lodestone book (a phased possessing curse) for as
// long as the local keeper holds it and it is not quelled or dispelled
void lodestone_hum(int listener) {
    static int humming = -1, gen = -1;
    if (gen != g_scene_gen) { gen = g_scene_gen; humming = -1; }   // its loop went with the scene
    const PlayerState* b = state_of<PlayerState>(T.player, listener);
    int want = -1;
    if (b && b->held >= 0)
        if (const ItemState* it = state_of<ItemState>(T.item, b->held))
            if (it->cat >= 0 && it->still <= 0 && !(it->flags & IF_DISPELLED)) {
                const ItemDef& d = catalog().items[it->cat];
                if (d.curse >= 0 && catalog().curses[d.curse].kind == CK_POSSESS && catalog().curses[d.curse].phased) want = b->held;
            }
    if (want == humming) return;
    if (humming >= 0) sfx_event("closed.lodestone.hum_end", humming);
    if (want >= 0) sfx_event("closed.lodestone.hum", want);
    humming = want;
}

// ITEM.CARRY: a rustle when the hand swings what it holds (the held thing moving against the body faster than
// 1.2 m/s; the event's cooldown keeps it to one a second or so). Presentation only.
void carry_rustle(int listener, float dt_ms) {
    static int last_item = -1;
    static float rx = 0, ry = 0, rz = 0;
    const PlayerState* b = state_of<PlayerState>(T.player, listener);
    const int item = b ? b->held : -1;
    if (item < 0 || dt_ms <= 0.f) { last_item = -1; return; }
    const float* hp = game::world_render_pos(item);
    const float* lp = game::world_render_pos(listener);
    const float x = hp[0] - lp[0], y = hp[1] - lp[1], z = hp[2] - lp[2];
    if (item == last_item) {
        const float dx = x - rx, dy = y - ry, dz = z - rz;
        const float mps = std::sqrt(dx * dx + dy * dy + dz * dz) / float(UNITS_PER_METRE) / (dt_ms / 1000.f);
        if (mps > 1.2f && mps < 20.f) sfx_event("item.carry", item);
    }
    last_item = item; rx = x; ry = y; rz = z;
}

} // namespace

void sfx(int id, int entity, int delay_ms) {
    if (g_qn >= 64) return;
    g_q[g_qn++] = { id, entity, float(delay_ms), nullptr };
}

void sfx_book(bool open, char form) {
    if (g_qn >= 64) return;
    Pending& q = g_q[g_qn++];
    q = { open ? SFX_OPEN : SFX_CLOSE, -1, 0.f, nullptr };
    if (form == FORM_FOLIO) q.pitch = 860;             // big boards: lower, and slower
}

void sfx_event(const char* event_id, int entity, int delay_ms) {
    if (g_qn >= 64 || !event_id || !*event_id) return;
    Pending& q = g_q[g_qn++];
    q = { -1, entity, float(delay_ms), nullptr, fact_hash(event_id) };
    std::snprintf(q.name, sizeof(q.name), "%s", event_id);       // a loop looks for its "Loop: <id>" source by name
}

void audio_stop(const char* event_id, int entity) {
    if (!event_id || !*event_id) return;
    const AudioEventDef* ev = catalog().audio.event(fact_hash(event_id));
    stop_loops(fact_hash(event_id), entity, ev && ev->fade_in_ms > 0 ? ev->fade_in_ms : 300);
}

// A PUZZLE SOLVED (audio_cues.json rooms.<room>.puzzles.<puzzle id>): its props' events, the first at
// once and the rest 220 ms apart, and its stinger 120 ms in, answering the first; the stinger is left
// out when another puzzle's sounded within this one's skip window. false when audio has nothing for
// the puzzle (the caller plays its own fallback).
bool audio_puzzle_solved(const char* puzzle_id, int entity) {
    if (!puzzle_id || !*puzzle_id) return false;
    const AudioPuzzleDef* p = catalog().audio.puzzle(fact_hash(puzzle_id));
    if (!p) return false;
    static double last_stinger_ms = -1e9;
    auto queue = [&](uint32_t event, int delay_ms) {
        if (!event || g_qn >= 64) return;
        Pending& q = g_q[g_qn++];
        q = { -1, entity, float(delay_ms), nullptr, event };
        q.name[0] = 0;
    };
    for (int k = 0; k < p->nsfx; ++k) queue(p->sfx[k], 220 * k);
    if (p->stinger && !(p->skip_ms > 0 && g_now_ms - last_stinger_ms < p->skip_ms)) {
        queue(p->stinger, p->nsfx ? 120 : 0);
        last_stinger_ms = g_now_ms;
    }
    return true;
}

bool audio_mix_state(const char* name, bool on) {
    return name && g_mix.set_state(catalog().audio, fact_hash(name), on);
}

void audio_frame(int listener, float dt_ms) {
    // the scene changed (a load): look the groups up again
    const int stamp = int(game::W_comps().instance_count(u32(T.room)));
    if (g_ngroups < 0 || stamp != g_scene_stamp) { find_groups(); g_scene_stamp = stamp; }
    // one-shots
    int keep = 0;
    for (int i = 0; i < g_qn; ++i) {
        Pending q = g_q[i];
        q.delay_ms -= dt_ms;
        if (q.delay_ms > 0) { g_q[keep++] = q; continue; }
        play(q);
    }
    g_qn = keep;
    g_now_ms += dt_ms;
    carry_loops();
    AudioMixChange ch[AudioMix::BUSES];
    for (int i = 0, n = g_mix.update(dt_ms, ch); i < n; ++i) game::world_audio_duck_bus(ch[i].bus, ch[i].gain_milli / 1000.f, ch[i].ramp_ms);
    if (listener < 0) return;
    const int room = room_at(world_pos(listener));
    mix(room, dt_ms);
    scatter(listener, room, dt_ms);
    carry_rustle(listener, dt_ms);
    on_the_hour(room);
    while_flag(room);
    lodestone_hum(listener);
    // footsteps: the keeper's own at the listener, every other body's where it walks (in this room)
    steps(listener, room);
}

void audio_scene_reset() {
    ++g_scene_gen;
    voice_scene_reset();
    g_ngroups = -1;
    g_qn = 0;
    for (int i = 0; i < g_loops.n; ++i)   // a looping clip outlives a reset the world did not see
        if (g_loops.loop[i].handle > 0) game::world_audio_stop_clip(g_loops.loop[i].handle, 0);
    g_loops.n = 0;           // their sources and things went with the scene
    g_nheld = 0;             // and their captions
    game::world_captions_clear();
}

// THE FOOTSTEPS' OWN LEVEL: a multiplier on every step, 0..150 %, 100 % to start. The playtest (far
// too loud) is answered in the data: the step files are -38 LUFS and the events play them at 1000
// (docs/audio-bible.md section 3), so a default under 100 % would take them down twice. The player's
// preference, kept in the browser (world_persist: "mm.footsteps"); presentation only.
namespace { float g_foot = -1.f; }
float footstep_level() {
    if (g_foot < 0.f) {
        char b[16] = {};
        g_foot = game::world_persist_get("mm.footsteps", b, int(sizeof(b))) > 0 ? float(std::atof(b)) : 1.0f;
        if (!(g_foot >= 0.f && g_foot <= 1.5f)) g_foot = 1.0f;
    }
    return g_foot;
}
void footstep_set_level(float v) {
    g_foot = v < 0.f ? 0.f : v > 1.5f ? 1.5f : v;
    char b[16];
    std::snprintf(b, sizeof(b), "%.2f", double(g_foot));
    game::world_persist_set("mm.footsteps", b);
}

} // namespace mm
