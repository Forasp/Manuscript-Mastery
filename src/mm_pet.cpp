// NOVEL (docs/GDD.md §4.15): the stuffed calico cat on the keeper's bed, the enchanted collar that
// wakes it, and the cat that then follows the keeper about — its walk, its tricks, their cooldowns.
//
// SIMULATION, ALL OF IT. Where the cat is, what it is doing and every cooldown live in MMPet state in
// fixed point, stepped in the sim tick after the bodies have walked: every peer runs the same cat, a
// fair copy joining mid-game gets it in the host's snapshot, and a seeded run replays it. There is no
// randomness (a line it answers with is taken in turn) and nothing reads the frame.
//
//   ITS OWN MIND (design ruling, 2026-11-28) it follows, wanders, sits, grooms and sleeps as it pleases, by a roll the sim seeds
//                (every peer rolls the same); in co-op it follows the host or any simulacrum, for a while each. No Call:
//                a cat comes when it pleases. Fetch happens by itself once taught (its cooldowns are the upgrades').
//   THE WALK     it follows its LEADER (a body, the host's at first) along that body's own TRAIL: the keeper's
//                feet, sampled every 0.2 s while they move. The keeper walked it, so the cat never cuts
//                through a bookcase; a gap of more than 6 m in it is a portal journey (or a debug
//                goto), and the cat jumps the gap: it comes through the door after you. It keeps
//                `keep` behind, trots faster when it falls back, sits when you have stood still a while.
//   ITS TRICKS   the keeper's: abilities in the spell tree (project/data/spells.json "novel"): Call
//                (it comes to whoever casts it), and what the tree's upgrades teach it — Fetch (the
//                next volume of the set in your hands), a Nose for secrets (passive: an unfound
//                musing page or a hidden thing near it, then a rest), Mouser (a finder: it goes and sits by the
//                nearest cursed stray in the room; nothing is pinned, and nothing acts at rest anyway).
//                The cooldowns are the cat's (one cat); the parameters are the caster's upgrades.
//   PETTING      anyone may (a fair copy too). (Lap cat and the Mouser: cut, design ruling 2026-11-28.)
#include "mm_world.h"
#include "mm_physics.h"

#include "../bliss/game/world_api.h"

#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace mm {

namespace {

constexpr int NEAR_MILLI = UM(200);          // a trail point is reached this close
constexpr int GAP_MILLI = UM(6000);          // a gap in the trail this long is a door (it jumps it)
constexpr int LOST_MILLI = UM(30000);        // further than this from the keeper: it comes straight to you
constexpr int MOUTH_MILLI = UM(450);         // close enough to take a book, or to sit by a secret
constexpr int DROP_MILLI = UM(1000);         // close enough to the keeper to set the book down
constexpr int SAMPLE_MILLI = UM(250);        // the trail takes a point once the keeper has moved this far
// the "nap" lines (bedroom.json pet.lines.nap, writing's order): 0 and 1 are falling or being asleep, 2 is waking
constexpr int NAP_ASLEEP_LINES = 2;
constexpr int NAP_WAKE_LINE = 2;

// NO LINE TWICE AT ONCE (the lead, bot fast chunk 049: "curls up ... and goes to sleep" three times over, Novel
// standing): the same line again within this long is not said. Presentation only (the message log is not hashed).
u64 g_say_tick = 0;
u64 g_said_tick = 0;
char g_said[512] = {};

PetState* pet_of(int e) { return state_of<PetState>(T.pet, e); }
ItemState* item_of(int e) { return state_of<ItemState>(T.item, e); }
const ItemDef* def_of(const ItemState* it) { return it && it->cat >= 0 ? &catalog().items[it->cat] : nullptr; }

Vec3fp at_of(const PetState* s) { return Vec3fp{ milli_fp(s->x), milli_fp(s->y), milli_fp(s->z) }; }
void set_at(PetState* s, const Vec3fp& v) { s->x = fp_milli(v.x); s->y = fp_milli(v.y); s->z = fp_milli(v.z); }
fp dist(const Vec3fp& a, const Vec3fp& b) { return bliss::fp_length(a - b); }
bool awake(const PetState* s) { return s && s->mode != PM_STUFFED; }

// THE FETCH TRACE (game core, 2026-12-08; e2e_novel's split since 12-03: a fetch line, the second thread never moved, the
// cat back at 0.96 m). Every candidate in one run: what the cat chose and why (the set's next volume, or the loose-book
// fallback after next_volume's -2 "nothing of a set in hand" / -1 "none in the world"), each way PM_FETCH gives up, the
// take, the through-a-door take, the set-down (what it held, where it was put, where the item is after the teleport) and a
// set-down carrying nothing. A text log only -- written by the sim, read by tests (mm_debug_pet_fetch_log); never read
// back by the sim, never saved or hashed
char g_fetch_log[2048] = "";
u64 g_fetch_tick = 0;
void fetch_log(const char* fmt, ...) {
    char line[256];
    int n = std::snprintf(line, sizeof(line), "t%llu ", static_cast<unsigned long long>(g_fetch_tick));
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line + n, sizeof(line) - size_t(n), fmt, ap);
    va_end(ap);
    size_t have = std::strlen(g_fetch_log), add = std::strlen(line) + 2;
    if (have + add >= sizeof(g_fetch_log)) {                  // keep the newest: drop whole lines from the front
        const char* cut = g_fetch_log + (have + add - sizeof(g_fetch_log)) + 1;
        while (*cut && *cut != '\n') ++cut;
        if (*cut) ++cut;
        std::memmove(g_fetch_log, cut, std::strlen(cut) + 1);
    }
    std::strcat(g_fetch_log, line);
    std::strcat(g_fetch_log, "\n");
}
const char* item_id_of(int e) {
    const ItemState* it = e >= 0 ? state_of<ItemState>(T.item, e) : nullptr;
    return it && it->cat >= 0 ? catalog().items[it->cat].id : (e >= 0 ? "(not an item)" : "(none)");
}

// ---- THE POSE: what the cat looks like it is doing. The sim picks it (so every peer shows the same cat);
// HOW it is shown is the look's: today art's static poses (SM_Novel_*, "<name> Pose: <pose>" children of
// "<name> Form 0", one shown, the walk's four frames flipped at 8 a second); when the engine plays skinned
// clips (engine mm/skinning), pose_show plays the clip of the same name on SK_Novel instead. ----
enum PetPose : i32 { POSE_STAND = 0, POSE_SIT, POSE_PETTED, POSE_FETCH, POSE_LOAF, POSE_WALK0, POSE_WALK1, POSE_WALK2,
                     POSE_WALK3, POSE_FETCH1, POSE_FETCH2, POSE_FETCH3, POSE_COUNT };   // art 397e091: the carry walk's frames
const char* const POSE_NAME[POSE_COUNT] = { "Stand", "Sit", "Petted", "Fetch", "Loaf", "Walk 0", "Walk 1", "Walk 2", "Walk 3",
                                            "Fetch 1", "Fetch 2", "Fetch 3" };

// "<pet's name><suffix>": its parts (the stuffed toy, each kind's form, the collar, the book in its mouth)
int part(int e, const char* suffix) {
    char want[96];
    std::snprintf(want, sizeof(want), "%s%s", object_name(e), suffix);
    auto& ents = game::W_entities();
    for (int c = ents.first_child(e); c > 0; c = ents.next_sibling(c))
        if (!std::strcmp(object_name(c), want)) return c;
    return -1;
}
void show(int e, bool on) { if (e > 0 && game::W_entities().active_self(e) != on) game::W_entities().set_active(e, on); }

// THE LOOK: which of its parts show (sim state: the same on every peer, and again after a load)
void apply_look(int e, PetState* s, bool force) {
    const i32 sig = !awake(s) ? 0 : 1 + s->species + (s->carrying >= 0 ? 100 : 0);
    if (!force && s->shown == sig) return;
    s->shown = sig;
    show(part(e, " (stuffed)"), !awake(s));
    show(part(e, " Collar Slot"), !awake(s));
    show(part(e, " Collar"), awake(s));
    const int mouthful = part(e, " Mouthful");
    show(mouthful, awake(s) && s->carrying >= 0);
    int form = -1;
    for (int k = 0; k < Catalog::PET_SPECIES_CAP; ++k) {
        char nm[24];
        std::snprintf(nm, sizeof(nm), " Form %d", k);
        const int f = part(e, nm);
        show(f, awake(s) && k == s->species);
        if (k == s->species) form = f;
    }
    // THE BOOK IN ITS MOUTH (engine Attach, docs/animation.md): drawn at the shown form's SOCKET_Mouth, following the
    // posed jaw; the carried item itself stays out of the world (sim). From the tick: the socket name is interned in
    // the same order on every peer
    if (mouthful > 0) {
        if (awake(s) && s->carrying >= 0 && form > 0) {
            // THE FETCHED VOLUME ITSELF (art's r34 shot: a plain brown block held square across the face): the Mouthful
            // wears the carried item's own mesh, binding and variant at true size, gripped by its spine at the jaw and
            // hanging down and to one side, so the face shows (MeshRenderer: mesh 0, tint 1-3, vis_scale 4, material 6,
            // variant 8, its regions' 12 and 13 (a case's label, a spine's band); the item's own fields are string-table indices already in the sim's table)
            auto& comps = game::W_comps();
            if (T.mesh >= 0 && comps.has(u32(T.mesh), s->carrying) && comps.has(u32(T.mesh), mouthful))
                for (int f : { 0, 1, 2, 3, 6, 8, 12, 13 }) {
                    const i32 v = comps.get_field(u32(T.mesh), s->carrying, f);
                    if (comps.get_field(u32(T.mesh), mouthful, f) != v) comps.set_field(u32(T.mesh), mouthful, f, v);
                }
            if (T.mesh >= 0 && comps.has(u32(T.mesh), mouthful) && comps.get_field(u32(T.mesh), mouthful, 4) != 1000)
                comps.set_field(u32(T.mesh), mouthful, 4, 1000);
            game::world_attach(mouthful, form, "SOCKET_Mouth");
            // the spine (the volume's local -Z) in the jaw, the book forward of it, tipped 40 degrees down, 25 to the side
            game::world_attach_offset(mouthful, 0.0f, -0.02f, 0.07f, -40.0f, 25.0f, 0.0f);
        } else if (game::world_attached_to(mouthful) >= 0) game::world_detach(mouthful);
    }
}

i32 pose_of(const PetState* s) {
    const i32 hz = game::world_sim_hz() > 0 ? game::world_sim_hz() : 10;
    const i32 step = i32((s->mode_t * 8 / hz) % 4);                          // eight frames a second
    const i32 frame = POSE_WALK0 + step;
    const i32 carry = step == 0 ? POSE_FETCH : POSE_FETCH1 + step - 1;       // the walk with a book in its mouth
    switch (s->mode) {
    case PM_PETTED: return POSE_PETTED;
    case PM_SIT: return s->mode_t > T10(200) ? POSE_LOAF : POSE_SIT;          // a long wait: it settles down
    case PM_SLEEP: return POSE_LOAF;                                           // asleep, a loaf
    case PM_GROOM: return POSE_SIT;                                            // (a groom: sat, until art has the pose)
    case PM_NOSE: return s->moved ? frame : POSE_SIT;                          // it sits and stares
    case PM_COME: return s->moved ? frame : POSE_SIT;
    case PM_RETURN: return s->moved ? carry : POSE_FETCH;                     // the book in its mouth
    default: return s->moved ? frame : POSE_STAND;
    }
}

// THE CLIP (engine mm/skinning, docs/animation.md): art's SK_Novel plays the clip of its pose. PRESENTATION (the
// Animator is never hashed); the choice is from the cat's hashed state, so every peer plays the same clip.
const char* clip_of(const PetState* s, i32 pose) {
    switch (pose) {
    case POSE_SIT: return "sit";
    case POSE_PETTED: return "petted";
    case POSE_LOAF: return "loaf";
    case POSE_FETCH: case POSE_FETCH1: case POSE_FETCH2: case POSE_FETCH3: return "fetch";
    case POSE_WALK0: case POSE_WALK1: case POSE_WALK2: case POSE_WALK3:
        return (s->mode == PM_FETCH || s->mode == PM_POUNCE || s->mode == PM_COME) ? "trot" : "walk";
    default: return "idle";
    }
}

// THE LOOK: the skinned calico plays the pose's clip; a scene with art's static poses instead ("<name> Pose: <pose>"
// children of "<name> Form 0") shows that pose's mesh
void pose_show(int e, const PetState* s, i32 pose) {
    char nm[48];
    std::snprintf(nm, sizeof(nm), " Form %d", int(s->species));        // the kind it is now (art's skinned hare, Boston terrier, fox)
    int form = part(e, nm);
    if (form <= 0) { std::snprintf(nm, sizeof(nm), " Form 0"); form = part(e, nm); }
    if (form <= 0) return;
    auto& ents = game::W_entities();
    if (ents.first_child(form) <= 0) {                              // the skinned cat: its clips
        game::world_anim_play(form, clip_of(s, pose), pose != POSE_SIT && pose != POSE_LOAF);
        return;
    }
    char want[96];
    for (int c = ents.first_child(form); c > 0; c = ents.next_sibling(c)) {
        const char* on = object_name(c);
        bool match = false;
        for (int k = 0; k < POSE_COUNT; ++k) {
            std::snprintf(want, sizeof(want), "%s Pose: %s", object_name(e), POSE_NAME[k]);
            if (!std::strcmp(on, want)) { match = k == pose; show(c, match); break; }
        }
    }
}

void apply_pose(int e, PetState* s, bool force) {
    if (!awake(s)) return;
    const i32 p = pose_of(s);
    if (!force && p == s->pose) return;
    s->pose = p;
    pose_show(e, s, p);
}

// where the entity is, from the sim (a top-level object: its local transform is its world one)
void place(int e, const PetState* s) {
    bliss::Transform& t = game::W_entities().local(e);
    t.pos = at_of(s);
    const Vec3fp f = bliss::fp_normalize(Vec3fp{ milli_fp(s->face_x), fp::from_int(0), milli_fp(s->face_z) });
    // art's cat faces Blender -Y, which the import (turned 180 degrees about Y to match the layouts) lands on local -Z:
    // q_from_forward's own forward (SK_Novel's bind pose: the head at glTF +Z, the tail at -Z)
    t.rot = bliss::q_from_forward(f);
}

void face_toward(PetState* s, const Vec3fp& to) {
    Vec3fp d = to - at_of(s);
    d.y = fp::from_int(0);
    if (bliss::fp_length(d) < milli_fp(UM(50))) return;
    d = bliss::fp_normalize(d);
    s->face_x = fp_milli(d.x);
    s->face_z = fp_milli(d.z);
}

// a step toward `goal` at `speed` (milli units / s); true when it is there
bool step_to(PetState* s, const Vec3fp& goal, i32 speed) {
    const Vec3fp cur = at_of(s);
    const Vec3fp d = goal - cur;
    const fp len = bliss::fp_length(d);
    const fp step = milli_fp(speed) / fp::from_int(game::world_sim_hz() > 0 ? game::world_sim_hz() : 10);
    face_toward(s, goal);
    if (len > milli_fp(UM(20))) s->moved = 1;
    if (len <= step) { set_at(s, goal); return true; }
    set_at(s, cur + d * (step / len));
    return false;
}

// a jump: a drop of more than 40 cm lands with a soft thump (audio pet.land: down from a shelf, a table, a gallery)
void jump_to(PetState* s, const Vec3fp& to) {
    const bool down = fp_milli(at_of(s).y - to.y) > 400;
    set_at(s, to);
    s->moved = 1;
    if (down) sfx_event("pet.land", pet_entity(), 120);
}

void set_mode(PetState* s, i32 mode) { s->mode = mode; s->mode_t = 0; }

// ITS ROLL: xorshift32 in its own state (seeded; saved, hashed: every peer rolls the same), 0..n-1
int roll(PetState* s, int n) {
    u32 x = u32(s->rng) ? u32(s->rng) : 0x2545F491u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    s->rng = i32(x);
    return n > 0 ? int(x % u32(n)) : 0;
}

// THE MOUSER'S STRAY: the nearest loose book with a curse (no boon) in the room of `from`, not one already sat by
bool cursed_stray(int ie, const ItemState* it) {
    if (!in_world(ie) || it->cat < 0 || !(it->mode == IM_LOOSE || it->mode == IM_FALLING)) return false;
    const ItemDef& d = catalog().items[it->cat];
    return d.curse >= 0 && !catalog().curses[d.curse].boon && !(it->flags & IF_DISPELLED);
}
int mouse_pick(const PetState* s, const Vec3fp& from, int near_item) {
    const int room = room_idx_at(from);
    const Vec3fp at = near_item >= 0 ? world_pos(near_item) : from;
    int pick = -1;
    fp best = fp::from_int(1000000);
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int ie = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (!cursed_stray(ie, it) || room_idx_at(world_pos(ie)) != room) continue;
        bool seen = false;
        for (i32 v : s->mouse_seen) seen = seen || v == ie;
        if (seen) continue;
        const fp dd = dist(world_pos(ie), at);
        if (dd < best) { best = dd; pick = ie; }
    }
    return pick;
}

int exemplar() { return body_for_slot(0); }

// behind a body, `back` metres, on its floor
Vec3fp behind(int body, i32 back_milli) {
    const PlayerState* p = state_of<PlayerState>(T.player, body);
    const u32 yaw = p ? u32(p->yaw) : 0;
    const Vec3fp f = forward_of(yaw, 0);
    return world_pos(body) - Vec3fp{ f.x, fp::from_int(0), f.z } * milli_fp(back_milli);
}

// ---- the trail: the exemplar's feet, as they walked ----
void trail_push(PetState* s, const Vec3fp& v) {
    if (s->trail_n > 0) {
        const int last = (s->trail_head + s->trail_n - 1) % MM_TRAIL;
        const Vec3fp lv{ milli_fp(s->trail_x[last]), milli_fp(s->trail_y[last]), milli_fp(s->trail_z[last]) };
        if (dist(lv, v) < milli_fp(SAMPLE_MILLI)) return;
    }
    if (s->trail_n == MM_TRAIL) { s->trail_head = (s->trail_head + 1) % MM_TRAIL; --s->trail_n; }   // the oldest goes
    const int at = (s->trail_head + s->trail_n) % MM_TRAIL;
    s->trail_x[at] = fp_milli(v.x); s->trail_y[at] = fp_milli(v.y); s->trail_z[at] = fp_milli(v.z);
    ++s->trail_n;
}
Vec3fp trail_front(const PetState* s) {
    const int h = s->trail_head;
    return Vec3fp{ milli_fp(s->trail_x[h]), milli_fp(s->trail_y[h]), milli_fp(s->trail_z[h]) };
}
void trail_pop(PetState* s) { if (s->trail_n > 0) { s->trail_head = (s->trail_head + 1) % MM_TRAIL; --s->trail_n; } }

// ---- abilities: the spell entries by what they do (the data names them) ----
const SpellDef* ability(SpellEffect fx) {
    const SpellBook& b = catalog().spellbook;
    for (int i = 0; i < b.spell_count; ++i) if (b.spells[i].effect == fx) return &b.spells[i];
    return nullptr;
}
bool knows(int body, SpellEffect fx, SpellParams* pr) {
    PlayerState* p = state_of<PlayerState>(T.player, body);
    const SpellDef* s = ability(fx);
    if (!p || !s) return false;
    SpellView sv = spell_view(p);
    if (!spells_knows(sv, s->hash)) return false;
    if (pr) *pr = spells_params(*s, sv);
    return true;
}

// a line of Novel's (data "pet" "lines"), taken in turn; "{}" in it is the thing it is about. The text is
// writing's, so it is never a format string.
void say(int kind, int k, int msg, const char* arg = "") {
    const PetState* ps = state_of<PetState>(T.pet, pet_entity());   // (its kind's own lines first: the terrier snorts)
    const char* l = catalog().pet_line_for(ps ? int(ps->species) : 0, kind, k);
    if (!*l) return;
    char out[512];
    int n = 0;
    for (const char* c = l; *c && n < int(sizeof(out)) - 1; ++c) {
        if (c[0] == '{' && c[1] == '}') { for (const char* a = arg; *a && n < int(sizeof(out)) - 1; ++a) out[n++] = *a; ++c; continue; }
        out[n++] = *c;
    }
    out[n] = 0;
    if (g_said[0] && g_say_tick - g_said_tick < u64(T10(150)) && !std::strcmp(out, g_said)) return;   // (15 s)
    std::memcpy(g_said, out, size_t(n) + 1);
    g_said_tick = g_say_tick;
    message(msg, "%s", out);
}

// ---- secrets (the nose): an unfound musing page, or a thing the data calls secret, not yet in a hand ----
bool musing_found(const ItemDef& d) {
    const LibraryState* lib = library();
    if (!lib) return true;
    const i32 h = i32(fact_hash(d.id));
    for (int i = 0; i < MM_MUSING_CAP; ++i) if (lib->musings[i] == h) return true;
    return false;
}
bool is_secret(const ItemState* it) {
    const ItemDef* d = def_of(it);
    if (!d || it->mode == IM_HELD || it->mode == IM_BAGGED || (it->flags & IF_SPENT)) return false;
    if (d->musing) return !musing_found(*d);
    return d->secret && !(it->flags & IF_FOUND);
}
// the nearest secret within `range` of a point (in the world, awake), -1
int nearest_secret(const Vec3fp& from, fp range, bool anywhere) {
    auto& comps = game::W_comps();
    int best = -1;
    fp bd = range;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        if (!is_secret(it) || (!anywhere && !in_world(e))) continue;
        const fp d = dist(world_pos(e), from);
        if (d < bd || (anywhere && best < 0)) { bd = d; best = e; }
    }
    return best;
}

// ---- fetch: the next volume of the set the body holds or reads ----
int next_volume(const PlayerState* p, bool anywhere) {
    const ItemState* h = item_of(p->held >= 0 ? p->held : p->reading);
    const ItemDef* hd = def_of(h);
    if (!hd || !hd->set_id) return -2;                        // nothing of a set in hand
    auto& comps = game::W_comps();
    int best = -1, best_index = 1 << 30;
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.item), i);
        const auto* it = static_cast<const ItemState*>(comps.instance_state(u32(T.item), i));
        const ItemDef* d = def_of(it);
        if (!d || d->set_id != hd->set_id || d->set_index <= hd->set_index || d->set_index >= best_index) continue;
        if (it->mode == IM_HELD || it->mode == IM_BAGGED || (it->flags & (IF_SPENT))) continue;
        if (it->mode == IM_SLOTTED) {
            const SlotState* ss = state_of<SlotState>(T.slot, it->slot);
            if (ss && ss->status == SLOT_CORRECT) continue;       // already home: leave it be
        }
        if (!anywhere && !in_world(e)) continue;
        best = e; best_index = d->set_index;
    }
    return best;
}

void take_in_mouth(int pe_pet, PetState* s, int item) {
    ItemState* it = item_of(item);
    {
        const Vec3fp w = item >= 0 ? world_pos(item) : Vec3fp{};
        fetch_log("take %d %s mode %d in_world %d at %.2f %.2f %.2f", item, item_id_of(item), it ? int(it->mode) : -1,
                  item >= 0 ? int(in_world(item)) : 0, fp_milli(w.x) / 1000.0, fp_milli(w.y) / 1000.0, fp_milli(w.z) / 1000.0);
    }
    if (!it) return;
    if (it->mode == IM_SLOTTED && it->slot >= 0) {
        if (SlotState* ss = state_of<SlotState>(T.slot, it->slot)) ss->occupant = -1;
        it->slot = -1;
    }
    it->mode = IM_BAGGED;                                   // out of the world, in its mouth
    it->holder = pe_pet;
    it->vel_x = it->vel_y = it->vel_z = 0;
    game::W_entities().set_active(item, false);
    s->carrying = item;
    s->target = -1;
}

void set_down(PetState* s, int body) {
    ItemState* it = item_of(s->carrying);
    const int item = s->carrying;
    s->carrying = -1;
    if (!it) { fetch_log("down: carrying %d %s -- nothing to set down", item, item_id_of(item)); return; }
    game::W_entities().set_active(item, true);
    it->mode = IM_FALLING;
    it->holder = -1;
    const Vec3fp at = at_of(s) + Vec3fp{ milli_fp(s->face_x) * milli_fp(UM(300)), milli_fp(UM(250)), milli_fp(s->face_z) * milli_fp(UM(300)) };
#if MM_HAVE_REGIONS
    // A BOOK FETCHED FROM A DORMANT ROOM LANDS (fix B, game core 2026-12-08; e2e_novel's fetch trace on 012f75ef: the
    // almanac Novel brought through a door was still at its pickup point after the set-down, in_world 0 -- a reparent and
    // a physics teleport do not move a body out of a dormant room's stored record): the engine's own portal, as the
    // hands carry a hold across (mm_hands.cpp), into the keeper's room in one step, stilled
    {
        const RoomState* rs = state_of<RoomState>(T.room, room_at(world_pos(body)));
        game::world_teleport(item, rs && rs->root >= 0 ? rs->root : game::W_entities().parent(item), at,
                             game::W_entities().world(item).rot, false);
        it->mode = IM_FALLING;
        it->holder = -1;
    }
#else
    item_to_room_of(item, body);                          // (into the keeper's room before it is shown)
    physics().teleport(item, at, game::W_entities().world(item).rot);
#endif
    const Vec3fp w = world_pos(item), b = world_pos(body);
    fetch_log("down %d %s to %.2f %.2f %.2f; after the teleport at %.2f %.2f %.2f, in_world %d; the keeper %.2f %.2f %.2f",
              item, item_id_of(item), fp_milli(at.x) / 1000.0, fp_milli(at.y) / 1000.0, fp_milli(at.z) / 1000.0,
              fp_milli(w.x) / 1000.0, fp_milli(w.y) / 1000.0, fp_milli(w.z) / 1000.0, int(in_world(item)),
              fp_milli(b.x) / 1000.0, fp_milli(b.y) / 1000.0, fp_milli(b.z) / 1000.0);
}

bool body_ok(int e) { return e >= 0 && state_of<PlayerState>(T.player, e) && in_world(e); }

void back_to_following(PetState* s) { set_mode(s, PM_FOLLOW); s->serving = -1; s->target = -1; s->trail_n = 0; }

// A PLACE OF ITS OWN (writing/novel.md, Following): a room may keep a "Novel's Place" (the Ash Stack, by its door: there
// are no anterooms (design ruling, 2026-11-27); the Returns' chair) or a "Novel's Place (lie)" (the Loop Stack's threshold); while the keeper is in that room the cat goes
// there and stays, facing the way the place faces (its -Z), lying down at a "(lie)" place. -1 when the room has none.
int place_in_room(int room_idx, bool* lie) {
    static int stamp = -1, n = 0;
    static int ents[16];
    static bool lies[16];
    auto& comps = game::W_comps();
    const int st = int(comps.instance_count(u32(T.room))) * 7919 + int(comps.instance_count(u32(T.pet)));
    if (st != stamp) {                                           // a scene (re)loaded: find the places again
        stamp = st;
        n = 0;
        auto& ents_ = game::W_entities();
        for (int e = 1, m = int(ents_.high_index()); e < m && n < 16; ++e) {
            if (!ents_.is_object(e)) continue;
            const char* nm = object_name(e);
            if (std::strncmp(nm, "Novel's Place", 13)) continue;
            ents[n] = e;
            lies[n] = std::strstr(nm, "(lie)") != nullptr;
            ++n;
        }
    }
    for (int i = 0; i < n; ++i)
        if (room_idx_at(world_pos(ents[i])) == room_idx) { *lie = lies[i]; return ents[i]; }
    return -1;
}

// ---- one tick of one cat ----
void pet_step(int e, PetState* s, u64 tick) {
    g_fetch_tick = tick;
    if (s->cool_fetch > 0) --s->cool_fetch;
    if (s->cool_nose > 0) --s->cool_nose;
    if (s->cool_mouse > 0) --s->cool_mouse;
    if (s->cool_lap > 0) --s->cool_lap;
    ++s->mode_t;
    if (!awake(s)) {
        // the collar, put on: it wakes
        const SlotState* cs = state_of<SlotState>(T.slot, part(e, " Collar Slot"));
        if (cs && cs->occupant >= 0 && cs->status == SLOT_CORRECT) {
            const int collar = cs->occupant;
            if (SlotState* w = state_of<SlotState>(T.slot, part(e, " Collar Slot"))) w->occupant = -1;
            if (ItemState* it = item_of(collar)) { it->slot = -1; it->mode = IM_BAGGED; it->holder = e; it->flags |= IF_SPENT; }
            game::W_entities().set_active(collar, false);
            set_mode(s, PM_PETTED);
            s->trail_n = 0;
            s->decide_t = T10(200);                               // (a while with you before it strays)
            auto& comps = game::W_comps();                        // every body knows it now: there is a cat
            const SpellDef* call = ability(SE_NOVEL);
            for (u32 i = 0, n = comps.instance_count(u32(T.player)); i < n && call; ++i)
                body_learn(static_cast<PlayerState*>(comps.instance_state(u32(T.player), i)), call->hash, "");
            say(PL_WAKE, 0, MSG_BOON);
            library_set_flag("novel-awake");                   // (keepers-bedroom.wake-novel, writing's puzzle: solved by it)
            sfx(SFX_PET_WAKE, e);
            fx_burst(e, 24);
            apply_look(e, s, true);
        }
        return;
    }
    // THE BED MADE, THE CAT ON THE PILLOW (writing 1cf7e036, aired-on-the-second: "both pillows back on it, and the cat back
    // on the pillow"): awake, once both pillows are home and it is in the bedroom, it hops up and settles on the pillow
    if (!library_flag("cat-on-pillow") && (tick % u64(T10(10) > 0 ? T10(10) : 1)) == 0) {
        const int p1 = find_object("Bed: Pillow 1"), p2 = find_object("Bed: Pillow 2");
        const SlotState* a1 = p1 >= 0 ? state_of<SlotState>(T.slot, p1) : nullptr;
        const SlotState* a2 = p2 >= 0 ? state_of<SlotState>(T.slot, p2) : nullptr;
        if (a1 && a2 && a1->status == SLOT_CORRECT && a2->status == SLOT_CORRECT && room_idx_at(at_of(s)) == room_idx_at(world_pos(p1))) {
            set_at(s, world_pos(p1) + Vec3fp{ fp::from_int(0), milli_fp(UM(120)), fp::from_int(0) });
            set_mode(s, PM_SLEEP);
            s->decide_t = T10(300);
            library_set_flag("cat-on-pillow");
            say(PL_NAP, 0, MSG_INFO);                     // (an asleep line: by s->pets it could be the waking one)
        }
    }
    // ITS LEADER (design ruling, 2026-11-28: in co-op "novel will randomly follow the host or any of the simulacra"): a body, kept a
    // while (30 to 90 s), then rolled again among every body in the world; alone, the keeper
    if (!body_ok(s->leader) || --s->lead_t <= 0) {
        int bodies[8], nb = 0;
        auto& pcomps = game::W_comps();
        for (u32 i = 0, n = pcomps.instance_count(u32(T.player)); i < n && nb < 8; ++i) {
            const int be = pcomps.instance_entity(u32(T.player), i);
            if (body_ok(be)) bodies[nb++] = be;
        }
        const int was = s->leader;
        s->leader = nb ? bodies[roll(s, nb)] : exemplar();
        s->lead_t = T10(300) + roll(s, T10(600));
        if (s->leader != was) {
            s->trail_n = 0;                                // a new body's trail
            if (nb > 1 && was >= 0) {                      // (in company: who it goes after now)
                if (s->leader == exemplar()) say(PL_FOLLOW, s->pets, MSG_INFO);
                else say(PL_FOLLOW_OTHER, s->pets, MSG_INFO, object_name(s->leader));
            }
        }
    }
    const int owner = body_ok(s->leader) ? s->leader : exemplar();
    if (!body_ok(owner)) return;
    // THE FOLLOWER (engine mm/follower): its leader (hashed, saved, in a join package); the doors bring it
    if (game::world_follower_leader(e) != owner) game::world_set_follower(e, owner);
    const Vec3fp o = world_pos(owner);
    if ((tick % u64(T10(2) > 0 ? T10(2) : 1)) == 0) trail_push(s, o);
    const Vec3fp cur = at_of(s);

    switch (s->mode) {
    case PM_PETTED: case PM_COME:
        if (body_ok(s->serving)) face_toward(s, world_pos(s->serving));
        if (s->mode == PM_COME && body_ok(s->serving) && dist(cur, world_pos(s->serving)) > milli_fp(s->keep)) {
            const Vec3fp to = behind(s->serving, -UM(700));        // in front of them, at their feet
            if (dist(cur, to) > milli_fp(GAP_MILLI)) jump_to(s, to);
            else step_to(s, to, s->speed * 3 / 2);
            s->mode_t = 0;
        }
        if (s->mode_t > T10(s->mode == PM_COME ? 50 : 30)) back_to_following(s);
        break;
    case PM_FETCH: {
        ItemState* it = item_of(s->target);
        if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || !body_ok(s->serving)) {
            fetch_log("gives up on %d %s: %s", s->target, item_id_of(s->target), !it ? "no item" : it->mode == IM_HELD ? "held"
                      : it->mode == IM_BAGGED ? "bagged" : "the keeper not in the world");
            back_to_following(s);
            break;
        }
        const Vec3fp to = world_pos(s->target);
        if (!in_world(s->target) || !same_room(s->target, s->serving)) {   // in another room: away through a door
            if (s->mode_t > T10(100)) {
                fetch_log("away through a door for %d %s (in_world %d)", s->target, item_id_of(s->target), int(in_world(s->target)));
                take_in_mouth(e, s, s->target); jump_to(s, behind(s->serving, UM(900))); set_mode(s, PM_RETURN);
            }
            break;
        }
        if (dist(cur, to) > milli_fp(GAP_MILLI) && s->mode_t > T10(20)) jump_to(s, to + Vec3fp{ milli_fp(UM(300)), fp::from_int(0), fp::from_int(0) });
        if (step_to(s, Vec3fp{ to.x, to.y - milli_fp(it->half_h), to.z }, s->speed * 3 / 2) || dist(at_of(s), to) < milli_fp(MOUTH_MILLI) ||
            s->mode_t > T10(150)) {
            if (s->mode_t > T10(150)) fetch_log("took %d by its time (15 s), %.2f m from it", s->target, fp_milli(dist(at_of(s), to)) / 1000.0);
            take_in_mouth(e, s, s->target);
            set_mode(s, PM_RETURN);
            sfx(SFX_PET_CHIRP, e);
        }
        break;
    }
    case PM_RETURN: {
        int to_body = body_ok(s->serving) ? s->serving : owner;
        const Vec3fp to = world_pos(to_body);
        if (dist(cur, to) > milli_fp(GAP_MILLI)) jump_to(s, behind(to_body, UM(1200)));
        if (step_to(s, to, s->speed * 3 / 2) || dist(at_of(s), to) < milli_fp(DROP_MILLI)) {
            face_toward(s, to);
            const ItemDef* d = def_of(item_of(s->carrying));
            fetch_log("back at the keeper %d, %.2f m off, carrying %d %s; the line names %s", to_body,
                      fp_milli(dist(at_of(s), to)) / 1000.0, s->carrying, item_id_of(s->carrying), d ? d->id : "\"it\"");
            set_down(s, to_body);
            say(PL_FETCH, s->pets, MSG_INFO, d ? d->name : "it");
            SpellParams pr;
            s->cool_fetch = knows(to_body, SE_FETCH, &pr) ? T10(pr.duration > 0 ? pr.duration : 900) : T10(900);
            back_to_following(s);
        }
        break;
    }
    case PM_NOSE: {
        const ItemState* it = item_of(s->target);
        if (!it || !is_secret(it) || s->mode_t > T10(120)) {      // found (or it has looked long enough)
            SpellParams pr;
            s->cool_nose = knows(owner, SE_NOSE, &pr) ? T10(pr.duration > 0 ? pr.duration : 1200) : T10(1200);
            back_to_following(s);
            break;
        }
        const Vec3fp to = world_pos(s->target);
        if (dist(cur, to) > milli_fp(MOUTH_MILLI)) {
            if (s->mode_t > T10(100)) jump_to(s, to);             // it slips round the shelves to it
            else step_to(s, Vec3fp{ to.x, to.y - milli_fp(it->half_h), to.z }, s->speed);
        } else face_toward(s, to);
        break;
    }
    case PM_POUNCE: {                                             // THE MOUSER, A FINDER: to the stray, and sit by it
        ItemState* it = item_of(s->target);
        if (!it || it->mode == IM_HELD || it->mode == IM_BAGGED || it->mode == IM_SLOTTED || !in_world(s->target)) {
            back_to_following(s);                                  // taken up or put away: the find is done
            break;
        }
        const Vec3fp to = world_pos(s->target);
        SpellParams pr;
        const bool k = knows(body_ok(s->serving) ? s->serving : owner, SE_MOUSE, &pr);
        if (!s->found_at) {
            if (step_to(s, Vec3fp{ to.x, to.y - milli_fp(it->half_h), to.z }, s->speed * 2) || dist(at_of(s), to) < milli_fp(MOUTH_MILLI) ||
                s->mode_t > T10(60)) {
                if (s->mode_t > T10(60) && dist(at_of(s), to) >= milli_fp(MOUTH_MILLI)) jump_to(s, to);   // round the shelves
                const ItemDef* d = def_of(it);
                say(PL_MOUSE, s->pets, MSG_BOON, d ? d->name : "it");
                sfx_event("pet.pounce", e);                        // the spring onto the stray, then the chirp
                sfx(SFX_PET_CHIRP, e, 250);
                fx_burst(s->target, 12);
                s->cool_mouse = T10(k && pr.duration > 0 ? pr.duration : 400);   // its cooldown (Sharp eyes: shorter)
                s->found_at = s->mode_t > 0 ? s->mode_t : 1;
                for (i32& v : s->mouse_seen) if (v < 0) { v = s->target; break; }
            }
        } else {
            face_toward(s, to);
            // Terror of the stacks: after a few seconds by this one, on to the next stray in the room
            if (k && pr.major && s->mode_t - s->found_at > T10(40)) {
                const int next = mouse_pick(s, to, s->target);
                bool room_left = false;
                for (i32 v : s->mouse_seen) room_left = room_left || v < 0;
                if (next >= 0 && room_left) { s->target = next; s->found_at = 0; s->mode_t = 0; break; }
            }
            if (s->mode_t - s->found_at > T10(200)) back_to_following(s);   // it has sat by it long enough
        }
        break;
    }
    case PM_WANDER: {                                             // to a point the leader walked (walkable), then sit
        const Vec3fp to{ milli_fp(s->goal_x), milli_fp(s->goal_y), milli_fp(s->goal_z) };
        if (dist(cur, o) > milli_fp(UM(4000))) { back_to_following(s); break; }   // the leader is going: after them
        if (step_to(s, to, s->speed * 2 / 3) || s->mode_t > T10(80)) { set_mode(s, PM_SIT); s->decide_t = T10(40) + roll(s, T10(80)); }
        break;
    }
    case PM_SLEEP: case PM_GROOM:                                 // until it has slept or groomed enough, or the leader goes
        if (s->mode_t > s->decide_t || dist(cur, o) > milli_fp(UM(4000))) {
            if (s->mode == PM_SLEEP) say(PL_NAP, NAP_WAKE_LINE, MSG_INFO);   // it was asleep: it wakes
            back_to_following(s); s->decide_t = T10(60) + roll(s, T10(120));
        }
        break;
    case PM_AWAY: back_to_following(s); break;
    default: {                                                    // FOLLOW / SIT: after the keeper
        {                                                         // ...or to its own place in this room
            bool lie = false;
            const int ri = room_idx_at(o);
            const int place = ri >= 0 && room_idx_at(cur) == ri ? place_in_room(ri, &lie) : -1;
            if (place >= 0) {
                const Vec3fp at = world_pos(place);
                if (dist(cur, at) > milli_fp(UM(250))) {
                    if (s->mode != PM_FOLLOW) set_mode(s, PM_FOLLOW);
                    step_to(s, at, s->speed);
                } else if (s->mode != PM_SIT) {
                    const Vec3fp f = bliss::q_rotate(game::W_entities().world(place).rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });
                    s->face_x = fp_milli(f.x); s->face_z = fp_milli(f.z);
                    set_mode(s, PM_SIT);
                    {                                     // ITS DOORWAY LINE (writing 7cf9d16f): the Stack it sits at
                        const char* rid = catalog().rooms[ri].id;
                        const int line = !std::strcmp(rid, "ash-stack") ? PL_DOOR_ASH : !std::strcmp(rid, "loop-stack") ? PL_DOOR_LOOP
                                       : !std::strcmp(rid, "lodestone-stack") ? PL_DOOR_LODESTONE
                                       : !std::strcmp(rid, "returns") ? (library_flag("wheel-held") ? PL_DOOR_HOLD : PL_DOOR_RETURNS) : -1;
                        // ONCE A RUN (writing: "the first time Novel comes through each door"; bot chunk 3: the Ash Stack's line
                        // twice, Novel settling at its place again after each drift): each line said once, a library flag
                        char said[40];
                        std::snprintf(said, sizeof(said), "novel-doorway-said:%d", line);
                        if (line >= 0 && !library_flag(said)) { library_set_flag(said); say(line, s->pets, MSG_INFO); }
                    }
                    if (lie) s->mode_t = T10(200) + 1;           // it lies down at once (the loaf)
                }
                break;
            }
        }
        const fp d_owner = dist(cur, o);
        if (d_owner > milli_fp(LOST_MILLI) && (s->trail_n == 0 || dist(cur, trail_front(s)) > milli_fp(GAP_MILLI))) {
            jump_to(s, behind(owner, s->keep)); s->trail_n = 0;
        } else if (d_owner <= milli_fp(s->keep)) {
            s->trail_n = 0;                                       // close: the old trail is behind it
            face_toward(s, o);
            if (++s->idle_t > T10(30) && s->mode != PM_SIT) set_mode(s, PM_SIT);
        } else {
            s->idle_t = 0;
            if (s->mode != PM_FOLLOW) set_mode(s, PM_FOLLOW);
            while (s->trail_n > 0 && dist(cur, trail_front(s)) < milli_fp(NEAR_MILLI)) trail_pop(s);
            if (s->trail_n > 0 && dist(cur, trail_front(s)) > milli_fp(GAP_MILLI)) {     // the keeper went through a door
                sfx_event("pet.ask", pet_entity());                // the rising 'may I follow' (its cooldown spaces it)
                jump_to(s, trail_front(s));
                trail_pop(s);
            } else {
                const Vec3fp goal = s->trail_n > 0 ? trail_front(s) : o;
                const i32 sp = d_owner > milli_fp(UM(4000)) ? s->speed * 3 / 2 : s->speed;
                if (step_to(s, goal, sp) && s->trail_n > 0) trail_pop(s);
            }
        }
        // ITS OWN MIND (design ruling, 2026-11-28): now and then it does something else of its own accord: wanders off a little
        // along where the leader walked, grooms, or curls up and sleeps; or it simply carries on following
        // (only while the leader has stood a while: a cat strays when you linger, and follows when you go)
        if (s->idle_t > T10(30) && --s->decide_t <= 0) {
            s->decide_t = T10(80) + roll(s, T10(120));           // the next time it makes up its mind: 8 to 20 s
            const int r = roll(s, 100);
            if (r < 20 && s->trail_n > 1) {                       // wander: a point of the trail (walked: no shelf in the way)
                const int k = (s->trail_head + roll(s, s->trail_n)) % MM_TRAIL;
                s->goal_x = s->trail_x[k]; s->goal_y = s->trail_y[k]; s->goal_z = s->trail_z[k];
                set_mode(s, PM_WANDER);
                if (roll(s, 3) == 0) say(PL_WANDER, s->pets, MSG_INFO);   // (now and then a word of it, not every time)
                break;
            } else if (r < 35) {
                set_mode(s, PM_GROOM); s->decide_t = T10(60) + roll(s, T10(80));
                (void)roll(s, 3);                         // (it grooms standing: no nap line; the roll kept, so the stream is as it was)
                break;
            } else if (r < 50) {
                set_mode(s, PM_SLEEP); s->decide_t = T10(250) + roll(s, T10(350));
                if (roll(s, 2) == 0) say(PL_NAP, int(s->decide_t % NAP_ASLEEP_LINES), MSG_INFO);   // only as it lies down
                break;
            }
        }
        // FETCH, OF ITS OWN ACCORD (design ruling, 2026-11-28: "it will randomly happen once unlocked, with an upgradable cooldown"):
        // a body holding or reading a volume of a set, its next volume here (or anywhere, with Long errands), now and then
        if (s->cool_fetch == 0 && (tick % u64(T10(20) > 0 ? T10(20) : 1)) == 0 && roll(s, 3) == 0) {
            auto& pcomps = game::W_comps();
            for (u32 i = 0, n = pcomps.instance_count(u32(T.player)); i < n; ++i) {
                const int be = pcomps.instance_entity(u32(T.player), i);
                const PlayerState* bp = static_cast<const PlayerState*>(pcomps.instance_state(u32(T.player), i));
                SpellParams fr;
                if (!body_ok(be) || !knows(be, SE_FETCH, &fr)) continue;
                int item = next_volume(bp, fr.major != 0);
                const int nv = item;
                // NO VOLUME OF A SET IN HAND (-2): any loose book near (writing 7cf9d16f). A set in hand whose next volume is not
                // free here (-1) fetches nothing (game core, 2026-12-08, e2e_novel's split since 12-03: the -1 fell through to
                // the loose-book pick too, so Novel brought a random book within 8 m while the keeper held Wen's first thread)
                if (item == -2) {
                    int found[8], nf = 0;
                    for (u32 j = 0, m = pcomps.instance_count(u32(T.item)); j < m && nf < 8; ++j) {
                        const int ie = pcomps.instance_entity(u32(T.item), j);
                        const auto* it = static_cast<const ItemState*>(pcomps.instance_state(u32(T.item), j));
                        const ItemDef* dd = def_of(it);
                        if (!dd || !dd->is_book || it->mode != IM_LOOSE || !in_world(ie) || dd->forbidden != FB_NONE) continue;
                        if (dist(world_pos(ie), world_pos(be)) > milli_fp(UM(8000))) continue;
                        found[nf++] = ie;
                    }
                    item = nf ? found[roll(s, nf)] : -1;
                }
                const ItemDef* d = item >= 0 ? def_of(item_of(item)) : nullptr;
                static u64 quiet_until = 0;                   // (a -1 recurs every few seconds: logged once in 30 s, the ring kept)
                if (item >= 0 || tick >= quiet_until) {
                    if (item < 0) quiet_until = tick + u64(T10(300));
                    const int h = bp->held >= 0 ? bp->held : bp->reading;
                    const ItemDef* hd = def_of(item_of(h));
                    const Vec3fp w = item >= 0 ? world_pos(item) : Vec3fp{};
                    fetch_log("decides for body %d holding %d %s (set %u, #%d): next_volume %d (%s); picks %d %s mode %d in_world %d at %.2f %.2f %.2f",
                              be, h, item_id_of(h), hd ? hd->set_id : 0u, hd ? int(hd->set_index) : -1, nv,
                              nv >= 0 ? "the set's next" : nv == -2 ? "nothing of a set in hand: a loose book" : "none of the set free here: no fetch",
                              item, item_id_of(item), item >= 0 && item_of(item) ? int(item_of(item)->mode) : -1, item >= 0 ? int(in_world(item)) : 0,
                              fp_milli(w.x) / 1000.0, fp_milli(w.y) / 1000.0, fp_milli(w.z) / 1000.0);
                    if (hd) {                             // each volume after the one in hand, as it stands (why this one, or none)
                        auto& ic = game::W_comps();
                        for (u32 j = 0, m = ic.instance_count(u32(T.item)); j < m; ++j) {
                            const auto* vt = static_cast<const ItemState*>(ic.instance_state(u32(T.item), j));
                            const ItemDef* vd = def_of(vt);
                            if (!vd || vd->set_id != hd->set_id || vd->set_index <= hd->set_index) continue;
                            const int ve = ic.instance_entity(u32(T.item), j);
                            fetch_log("  the set's %d %s: mode %d flags %d in_world %d active %d", ve, vd->id, int(vt->mode), int(vt->flags),
                                      int(in_world(ve)), int(game::W_entities().active_world(ve)));
                        }
                    }
                }
                if (!d || d->forbidden != FB_NONE) continue;
                if (!fr.major && in_world(item) && dist(world_pos(item), world_pos(be)) > milli_fp(UM(fr.range > 0 ? fr.range : 30000))) {
                    fetch_log("  out of reach (%d m)", int(fr.range > 0 ? fr.range / 1000 : 30));
                    continue;
                }
                s->serving = be;
                s->target = item;
                set_mode(s, PM_FETCH);
                sfx(SFX_PET_CHIRP, e);
                break;
            }
            if (s->mode == PM_FETCH) break;
        }
        // the nose (passive): something hidden near it
        SpellParams pr;
        if (s->cool_nose == 0 && (tick % u64(T10(10) > 0 ? T10(10) : 1)) == 0 && knows(owner, SE_NOSE, &pr)) {
            const int sec = nearest_secret(at_of(s), milli_fp(UM(pr.range > 0 ? pr.range : 8000)), false);
            if (sec >= 0) {
                s->target = sec;
                set_mode(s, PM_NOSE);
                say(PL_NOSE, s->pets, MSG_INFO);
                sfx(SFX_PET_MEOW, e);
            } else if (pr.major) {                                 // the major: it knows which room
                const int far = nearest_secret(at_of(s), milli_fp(UM(1000000)), true);
                const int ri = far >= 0 ? room_idx_at(world_pos(far)) : -1;
                if (ri >= 0 && ri != room_idx_at(o)) {
                    say(PL_NOSE_FAR, s->pets, MSG_INFO, catalog().rooms[ri].name);
                    s->cool_nose = T10(pr.duration > 0 ? pr.duration : 1200);
                }
            }
        }
        break;
    }
    }
    (void)tick;
}

} // namespace

// ---- the hooks (mm_components.cpp, mm_hands.cpp, mm_bodies.cpp, mm_library.cpp) ----
void pet_on_start(int e, PetState* s) {
    if (!s->inited) {
        const bliss::Transform& w = game::W_entities().world(e);
        set_at(s, w.pos);
        const Vec3fp f = bliss::q_rotate(w.rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });
        s->face_x = fp_milli(f.x); s->face_z = fp_milli(f.z);
        if (!s->face_x && !s->face_z) s->face_z = -1000;
        s->inited = 1;
    }
    apply_look(e, s, true);
    apply_pose(e, s, true);
}

void pet_sim_tick(u64 tick) {
    if (T.pet < 0) return;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.pet)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.pet), i);
        auto* s = static_cast<PetState*>(comps.instance_state(u32(T.pet), i));
        if (!s->inited) pet_on_start(e, s);
        s->moved = 0;
        g_say_tick = tick;
        pet_step(e, s, tick);
        apply_look(e, s, false);
        apply_pose(e, s, false);
        if (awake(s)) place(e, s);
    }
}

const char* pet_clip(int e) {
    const PetState* s = pet_of(e);
    if (!awake(s)) return "";
    return clip_of(s, pose_of(s));
}

// NOVEL'S PAWS (audio f97e3522: pet.step.<floor>, pet.fetch; presentation, from the HUD's frame): a step every 0.45 m the
// cat moves, on its room's floor (the room's "Audio: <room>" group names it with a "Steps: <surface>" child, as the
// keeper's footsteps read it); with a book in its mouth the book bumps the floor as it goes (the cue's cooldown spaces it)
void pet_audio_frame() {
    static float cx = 0, cz = 0, trod = 0;
    static int cat_was = -1, room_was = -2;
    static char surf[12] = "stone";
    const int cat = pet_entity();
    const PetState* ps = cat >= 0 ? state_of<PetState>(T.pet, cat) : nullptr;
    if (!ps || ps->mode == PM_STUFFED || !in_world(cat)) { cat_was = -1; return; }
    // the sim's place, not the drawn one (the director's FP playtest, bug 10: the drawn place swings frame to frame and every swing
    // was summed as walking: dozens of paws a second)
    const Vec3fp sp = world_pos(cat);
    const float c[3] = { float(fp_milli(sp.x)) / 1000.f, 0.f, float(fp_milli(sp.z)) / 1000.f };
    if (cat_was == cat) {
        const float dx = c[0] - cx, dz = c[2] - cz;
        const float moved = std::sqrt(dx * dx + dz * dz) / float(UNITS_PER_METRE);
        if (moved > 1.5f) trod = 0.f;                    // a jump through a door, not a walk
        else trod += moved;
        if (trod >= 0.45f) {                             // (was 0.3 m: a cat keeping up with a sprint pattered 15 a second)
            trod = 0;
            const int room = room_at(world_pos(cat));
            if (room != room_was) {                      // the floor of the room it is in
                room_was = room;
                std::snprintf(surf, sizeof(surf), "stone");
                if (const RoomState* rs = state_of<RoomState>(T.room, room)) {
                    char nm[96];
                    std::snprintf(nm, sizeof(nm), "Audio: %s", game::W_table().get_str(u32(rs->room_id)));
                    const int ge = find_object(nm);
                    auto& ents = game::W_entities();
                    for (int ch = ge >= 0 ? ents.first_child(ge) : -1; ch >= 0; ch = ents.next_sibling(ch))
                        if (!std::strncmp(object_name(ch), "Steps: ", 7)) std::snprintf(surf, sizeof(surf), "%s", object_name(ch) + 7);
                }
            }
            char eid[40];
            std::snprintf(eid, sizeof(eid), "pet.step.%s", surf);
            sfx_event(catalog().audio.event(fact_hash(eid)) ? eid : "pet.step.stone", cat);
            if (ps->carrying >= 0) sfx_event("pet.fetch", cat);
        }
    }
    cx = c[0]; cz = c[2]; cat_was = cat;
}

int pet_entity() {
    if (T.pet < 0) return -1;
    auto& comps = game::W_comps();
    return comps.instance_count(u32(T.pet)) ? comps.instance_entity(u32(T.pet), 0) : -1;
}

bool pet_touch(PlayerState* p, int pe, int target) {
    PetState* s = pet_of(target);
    if (!s) return false;
    if (dist(world_pos(target), player_eye(p, pe)) > milli_fp(p->reach + s->radius)) return true;
    if (!awake(s)) {
        // THE CAT BACK ON THE PILLOW (writing 1cf7e036): the stuffed calico, taken from where it fell behind the bed and set
        // on the pillow at the bed's head
        const int p1 = find_object("Bed: Pillow 1");
        if (!library_flag("cat-on-pillow") && p1 >= 0 && in_world(p1)) {
            set_at(s, world_pos(p1) + Vec3fp{ fp::from_int(0), milli_fp(UM(120)), fp::from_int(0) });
            library_set_flag("cat-on-pillow");
            place(target, s);                                     // (stuffed, nothing else moves it: the entity too)
            say_kv(MSG_INFO, "pet_panel.on_pillow", "You set the calico back on the pillow.", {});
            apply_look(target, s, true);
            return true;
        }
        say(PL_STUFFED, s->pets++, MSG_INFO);
        return true;
    }
    if (s->mode == PM_FETCH || s->mode == PM_RETURN || s->mode == PM_POUNCE) return true;   // busy: it twists away
    ++s->pets;
    s->serving = pe;
    set_mode(s, PM_PETTED);
    face_toward(s, world_pos(pe));
    sfx(SFX_PET_PURR, target);
    say(PL_PET, s->pets - 1, MSG_INFO);
    (void)p;                                                  // (no Lap cat: cut, design ruling 2026-11-28)
    return true;
}

// a trick, cast by a body: false (and a message) when it cannot happen now; it pays when it can
bool pet_cast(PlayerState* p, int pe, const SpellDef& spell, const SpellParams& pr, int target) {
    const int e = pet_entity();
    PetState* s = pet_of(e);
    if (!awake(s)) { message(MSG_WARN, "There is no cat to answer you."); return false; }
    const Vec3fp eye = player_eye(p, pe);
    const fp range = milli_fp(UM(pr.range > 0 ? pr.range : 30000));
    auto pay = [&]() {
        if (ledger_try_spend(pr.cost)) return true;
        message(MSG_WARN, "%s needs more%s%s.", spell.name, pr.cost.n ? " " : "", pr.cost.n ? catalog().ledger.name[pr.cost.key[0]] : "");
        return false;
    };
    const bool busy = s->mode == PM_FETCH || s->mode == PM_RETURN || s->mode == PM_POUNCE;
    switch (spell.effect) {
    case SE_NOVEL: case SE_FETCH: case SE_NOSE: case SE_MOUSE:
        // (no Call, and its tricks are its own: the director, 2026-11-28; "novel" is only the tree its upgrades hang on)
        return false;
    case SE_CHANGE: {                                         // the late working: another kind
        if (target != e && dist(world_pos(e), eye) > range) { message(MSG_INFO, "The working wants the cat near you."); return false; }
        const int n = catalog().pet_species_count > 0 ? catalog().pet_species_count : 1;
        if (n < 2) { message(MSG_INFO, "Novel is Novel, and stays so."); return false; }
        if (!pay()) return false;
        s->species = (s->species + 1) % n;
        say(PL_CHANGE, s->pets, MSG_BOON, catalog().pet_species[s->species].name);
        fx_burst(e, 32);
        sfx(SFX_PET_WAKE, e);
        apply_look(e, s, true);
        apply_pose(e, s, true);                                 // its new kind plays the clip of what it is doing
        return true;
    }
    default: return false;
    }
}

// THROUGH A DOOR (the game's MMDoor, mm_hands.cpp use_door): a body's followers come through beside where it arrived,
// the Follower's offsets (to its right, behind), facing the way it faces. The engine does this for its own Portal; the
// game's doors are commands of their own, so they ask here.
void pet_follow_through(int body) {
    if (T.pet < 0) return;
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.pet)); i < n; ++i) {
        const int e = comps.instance_entity(u32(T.pet), i);
        auto* s = static_cast<PetState*>(comps.instance_state(u32(T.pet), i));
        if (!awake(s) || game::world_follower_leader(e) != body) continue;
        if (s->mode == PM_FETCH || s->mode == PM_RETURN || s->mode == PM_POUNCE || s->mode == PM_NOSE) continue;   // busy: it catches up
        const PlayerState* p = state_of<PlayerState>(T.player, body);
        const u32 yaw = p ? u32(p->yaw) : 0;
        const Vec3fp f = forward_of(yaw, 0), r = right_of(yaw);
        const Vec3fp at = world_pos(body) + Vec3fp{ r.x, fp::from_int(0), r.z } * milli_fp(UM(600)) -
                          Vec3fp{ f.x, fp::from_int(0), f.z } * milli_fp(UM(800));
        set_at(s, at);
        s->face_x = fp_milli(f.x); s->face_z = fp_milli(f.z);
        s->trail_n = 0;
        s->moved = 1;
        place(e, s);
    }
}

// NOVEL INTO NG+ (design ruling, 2026-11-28: "Novel carries with you into NG+"): awake from the start, its kind kept, the collar
// on it (the toy and the collar's slot hidden), following
void pet_wake_carried(int species) {
    const int e = pet_entity();
    PetState* s = pet_of(e);
    if (!s || awake(s)) return;
    s->species = species >= 0 && species < (catalog().pet_species_count > 0 ? catalog().pet_species_count : 1) ? species : 0;
    const SlotState* cs = state_of<SlotState>(T.slot, part(e, " Collar Slot"));
    auto& comps = game::W_comps();
    for (u32 i = 0, n = comps.instance_count(u32(T.item)); i < n; ++i) {   // the collar: on the cat, out of the world
        auto* it = static_cast<ItemState*>(comps.instance_state(u32(T.item), i));
        const ItemDef* d = def_of(it);
        if (!d || std::strcmp(d->id, "novel-collar")) continue;
        if (it->mode == IM_SLOTTED && cs && it->slot >= 0) if (SlotState* w = state_of<SlotState>(T.slot, it->slot)) w->occupant = -1;
        it->slot = -1; it->mode = IM_BAGGED; it->holder = e; it->flags |= IF_SPENT;
        game::W_entities().set_active(comps.instance_entity(u32(T.item), i), false);
    }
    set_mode(s, PM_FOLLOW);
    s->trail_n = 0;
    apply_look(e, s, true);
    apply_pose(e, s, true);
}

void pet_on_sleep() {
    PetState* s = pet_of(pet_entity());
    if (awake(s)) say(PL_SLEEP, s->pets, MSG_INFO);
    // A WOKEN ONE SLEEPS AT THE FOOT OF THE BED (writing: of-the-wakeful-collar, "a woken one eats nothing, sleeps at the
    // foot of the bed, and follows"; art's four-poster SOCKET_CatFoot, use novel_sleeps; the lead, 2026-12-07): the keeper
    // sleeps, and Novel, awake in the bed's room, curls up there (the scene's "Novel Sleeps: Foot of the Bed", at the socket)
    if (awake(s)) {
        const int foot = find_object("Novel Sleeps: Foot of the Bed");
        if (foot >= 0 && in_world(foot) && room_idx_at(at_of(s)) == room_idx_at(world_pos(foot))) {
            set_at(s, world_pos(foot));
            const Vec3fp f = bliss::q_rotate(game::W_entities().world(foot).rot, Vec3fp{ fp::from_int(0), fp::from_int(0), fp::from_int(-1) });
            s->face_x = fp_milli(f.x); s->face_z = fp_milli(f.z);
            set_mode(s, PM_SLEEP);
            s->decide_t = T10(300);
        }
    }
}

// WAKING (writing/novel.md, Waking from sleep): a line by the hour and the season, or Novel's when it is awake
void pet_on_waking() {
    const PetState* s = pet_of(pet_entity());
    const ClockNow now = clock_now_world();
    if (awake(s) && catalog().pet_line_count[PL_WAKING_NOVEL]) { say(PL_WAKING_NOVEL, int(now.day), MSG_INFO); return; }
    const int k = now.season == WINTER ? 1 : now.hour < 6 ? 2 : now.hour >= 17 ? 3 : now.season == AUTUMN ? 0 : 4;
    say(PL_WAKING, k, MSG_INFO);
}

const char* pet_fetch_log() { return g_fetch_log; }    // (the fetch trace: e2e_novel, mm_slice)

} // namespace mm

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#if !defined(MM_PUBLIC_BUILD)   // (the test hooks: never on the public site, docs/hosting.md)
extern "C" EMSCRIPTEN_KEEPALIVE const char* mm_debug_pet_fetch_log() { return mm::pet_fetch_log(); }   // (e2e_novel's fetch trace)
// THE FETCH UNDER TEST, DECIDED NOW (e2e_novel, the post-merge gate on 5b376b71: the test cleared cool_fetch through COMPID,
// which lists only editor fields -- cool_fetch is runtime -- so the clear never happened; Novel's one fetch was decided before
// the thread was in hand and its cooldown outlasted the wait). Test-only, solo: while a pet is fetching or bringing a book
// back, 0 and nothing changed (that errand ends first, and sets its own cooldown); else every pet's fetch cooldown to 0, 1
extern "C" EMSCRIPTEN_KEEPALIVE int mm_debug_pet_fetch_ready() {
    auto& comps = game::W_comps();
    if (mm::T.pet < 0) return -1;
    for (bliss::u32 i = 0, n = comps.instance_count(bliss::u32(mm::T.pet)); i < n; ++i) {
        const auto* s = static_cast<const mm::PetState*>(comps.instance_state(bliss::u32(mm::T.pet), i));
        if (s->mode == mm::PM_FETCH || s->mode == mm::PM_RETURN) return 0;
    }
    for (bliss::u32 i = 0, n = comps.instance_count(bliss::u32(mm::T.pet)); i < n; ++i)
        static_cast<mm::PetState*>(comps.instance_state(bliss::u32(mm::T.pet), i))->cool_fetch = 0;
    return 1;
}
#endif  // !MM_PUBLIC_BUILD
#endif
