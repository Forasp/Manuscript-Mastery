#include "catalog.h"
#include "hold.h"

#include "json.h"

#include <cstdio>
#include <chrono>
#include <cstring>
#include <vector>

namespace mm {

namespace {

// (THE PARSE ARENAS are each file's own now, held across the passes and freed after: KeptDoc, catalog_load_all. They were
//  one pair, grown to the largest file and kept for the process, and every file was parsed into them once a pass)

// THE ITEMS' STRINGS (ItemDef: id, kind, name, author, era, language, mystery, turned_title, handled_by): interned in one
// arena that never moves or frees (a pointer stays good for the process), the same text stored once (an author, an era,
// "book"); loading the same data again finds every string already there
char g_item_strs[8 * 1024 * 1024];            // (~35k volumes: ids and titles ~3 MB, the rest shared)
size_t g_item_strs_used = 1;                     // (offset 0: the empty string)
uint32_t g_item_str_slot[1 << 18];               // offset + 1 by FNV-1a, open-addressed (fewer than 128k strings)
const char* item_str(const char* s) {
    if (!s || !*s) return "";
    uint32_t h = 2166136261u;
    for (const char* c = s; *c; ++c) { h ^= uint8_t(*c); h *= 16777619u; }
    const uint32_t mask = (1u << 18) - 1;
    for (uint32_t i = h & mask;; i = (i + 1) & mask) {
        if (!g_item_str_slot[i]) {
            const size_t n = std::strlen(s) + 1;
            if (g_item_strs_used + n > sizeof(g_item_strs)) return "";   // (full: the data is far past what the house holds)
            std::memcpy(g_item_strs + g_item_strs_used, s, n);
            g_item_str_slot[i] = uint32_t(g_item_strs_used);
            g_item_strs_used += n;
            return g_item_strs + g_item_str_slot[i];
        }
        if (!std::strcmp(g_item_strs + g_item_str_slot[i], s)) return g_item_strs + g_item_str_slot[i];
    }
}

// NO SHOWN TEXT CUT SHORT (design ruling, playtest 2026-11-27d: a byline cut at a fixed width): every string the catalogue copies into
// a fixed field is counted when it does not fit, and the first few named (catalog_truncations: mm_slice checks for none)
int g_truncated = 0;
char g_truncated_what[4][96];
void note_cut(const char* s, int n, int cap) {          // a string of n bytes that had cap-1 to fit in
    if (g_truncated < 4) std::snprintf(g_truncated_what[g_truncated], sizeof(g_truncated_what[0]), "%.60s... (%d of %d)", s, n, cap - 1);
    ++g_truncated;
}
void copy(char* dst, int cap, const char* s) {
    if (!s) s = "";
    const int n = std::snprintf(dst, size_t(cap), "%s", s);
    if (n >= cap) note_cut(s, n, cap);
}

bool amounts(const Catalog& cat, const JDoc& d, const JVal* obj, Amounts* out, char* err, const char* what) {
    if (!obj) return true;
    if (obj->type != J_OBJ) { std::snprintf(err, 256, "%s: an amount list is an object {\"key\": n}", what); return false; }
    for (const JVal* c = d.first(obj); c; c = d.next(c)) {
        const int k = ledger_key(cat.ledger, c->key);
        if (k < 0) { std::snprintf(err, 256, "%s: unknown ledger key \"%s\"", what, c->key); return false; }
        if (!out->add(k, int32_t(jint(c)))) { std::snprintf(err, 256, "%s: too many amounts", what); return false; }
    }
    return true;
}

bool load_economy(Catalog& cat, const JDoc& d, const JVal* e, char* err) {
    if (!e) return true;
    const JVal* asp = d.get(e, "aspects");
    if (asp && asp->type == J_ARR) {
        int i = 0;
        for (const JVal* c = d.first(asp); c && i < LEDGER_ASPECTS; c = d.next(c), ++i) copy(cat.ledger.name[LK_ASPECT0 + i], 24, c->s);
        for (int k = i; k < LEDGER_ASPECTS; ++k) cat.ledger.name[LK_ASPECT0 + k][0] = 0;
        cat.ledger.aspects = i;
        if (i == 0) { std::snprintf(err, 256, "economy: at least one aspect"); return false; }
    }
    const JVal* con = d.get(e, "consumables");
    if (con && con->type == J_ARR) {
        int i = 0;
        for (const JVal* c = d.first(con); c && i < LEDGER_CONSUMABLES; c = d.next(c), ++i) copy(cat.ledger.name[LK_CONSUMABLE0 + i], 24, c->s);
        for (int k = i; k < LEDGER_CONSUMABLES; ++k) cat.ledger.name[LK_CONSUMABLE0 + k][0] = 0;
        cat.ledger.consumables = i;
    }
    if (const JVal* rf = d.get(e, "refine")) {
        cat.refine_from = ledger_key(cat.ledger, d.str(rf, "from"));
        cat.refine_to = ledger_key(cat.ledger, d.str(rf, "to"));
        cat.refine_rate = int32_t(d.num(rf, "rate", 0));
        if (cat.refine_from < 0 || cat.refine_to < 0 || cat.refine_rate <= 0) { std::snprintf(err, 256, "economy.refine: {from, to, rate}"); return false; }
    }
    if (d.get(e, "hand_stack")) {                  // books carried at once (design ruling, playtest 2026-11-27d #6: the director's cap)
        cat.hand_stack = int32_t(d.num(e, "hand_stack", 4));
        if (cat.hand_stack < 1 || cat.hand_stack > 9) { std::snprintf(err, 256, "economy.hand_stack: 1 to 9 books"); return false; }
    }
    if (const JVal* sc = d.get(e, "slot_colours")) {
        static const char* const DIFF[3] = { "easy", "normal", "hard" };
        for (int k = 0; k < 3; ++k) cat.slot_colours[k] = d.flag(sc, DIFF[k], cat.slot_colours[k]);
    }
    if (const JVal* st = d.get(e, "start")) {
        cat.start = Amounts{};
        if (!amounts(cat, d, st, &cat.start, err, "economy.start")) return false;
    }
    return true;
}

// A list of fact ids -> catalogue fact indices, marking each as needed (coverage applies).
bool fact_list(Catalog& cat, const JDoc& d, const JVal* arr, int32_t* out, int cap, int* n, char* err, const char* who) {
    *n = 0;
    for (const JVal* f = d.first(arr); f; f = d.next(f)) {
        if (f->type != J_STR) { std::snprintf(err, 256, "%s: fact ids are strings", who); return false; }
        const int fi = cat.find_fact(f->s);
        if (fi < 0) { std::snprintf(err, 256, "%s: unknown fact \"%s\" (facts come from the registry)", who, f->s); return false; }
        if (*n >= cap) { std::snprintf(err, 256, "%s: at most %d facts", who, cap); return false; }
        out[(*n)++] = fi;
        cat.facts[fi].needed = true;
    }
    return true;
}

int add_fact(Catalog& cat, const char* id, FactKind kind, const char* hint, int needed_in, char* err) {
    if (cat.fact_count >= Catalog::FACT_CAP) { std::snprintf(err, 256, "too many facts"); return -1; }
    FactDef& f = cat.facts[cat.fact_count];
    f = FactDef{};
    copy(f.id, sizeof(f.id), id);
    f.kind = kind;
    copy(f.hint, sizeof(f.hint), hint);
    f.needed_in = needed_in;
    f.hash = fact_hash(f.id);
    return cat.fact_count++;
}

// The fact registry. `needed_in` names a room, resolved after rooms load (pass 2).
int store_text(Catalog& cat, const char* s, int32_t* len_out);
char g_fact_room[Catalog::FACT_CAP][40];
bool load_facts(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        const char* id = d.str(c, "id");
        if (!*id || !std::strchr(id, ':')) { std::snprintf(err, 256, "a fact id is scope:slug (\"%s\")", id); return false; }
        if (cat.find_fact(id) >= 0) { std::snprintf(err, 256, "fact %s defined twice", id); return false; }
        FactKind k = FK_OTHER;
        if (d.get(c, "kind") && !fact_kind_parse(d.str(c, "kind"), &k)) { std::snprintf(err, 256, "fact %s: unknown kind", id); return false; }
        const int fi = add_fact(cat, id, k, d.str(c, "hint"), -1, err);
        if (fi < 0) return false;
        cat.facts[fi].needed = true;                  // a registered fact is there because something needs it
        copy(g_fact_room[fi], sizeof(g_fact_room[fi]), d.str(c, "needed_in", ""));     // (the nudges retired: fccbeffc)
    }
    return true;
}

bool load_calendar(Catalog& cat, const JDoc& d, const JVal* c, char* err) {
    if (!c) return true;
    cat.clock.day_ticks = int32_t(d.milli(c, "day_minutes", 20000) * 60 / 1000 * 10);   // minutes of play at 10 Hz
    cat.clock.days_per_season = int32_t(d.num(c, "days_per_season", 7));
    cat.clock.dawn_milli = int32_t(d.milli(c, "dawn", 250));
    if (const char* st = d.str(c, "start", ""); *st) {          // "start": "autumn", "start_day": 4 (1-based)
        int sn;
        if (!season_parse(st, &sn)) { std::snprintf(err, 256, "calendar: start is a season"); return false; }
        const int32_t sd = int32_t(d.num(c, "start_day", 1));
        if (sd < 1 || sd > cat.clock.days_per_season) { std::snprintf(err, 256, "calendar: start_day is 1..days_per_season"); return false; }
        cat.clock.start_day = sn * cat.clock.days_per_season + sd - 1;
    }
    const int32_t steps = int32_t(d.num(c, "steps_per_day", 0));
    if (steps > 0) cat.clock.step_ticks = cat.clock.day_ticks / steps;
    if (cat.clock.day_ticks <= 0 || cat.clock.days_per_season <= 0) { std::snprintf(err, 256, "calendar: day_minutes and days_per_season are positive"); return false; }
    return true;
}

bool load_spell_parts(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    SpellBook& b = cat.spellbook;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (b.part_count >= SpellBook::PART_CAP) { std::snprintf(err, 256, "too many spell parts"); return false; }
        SpellPart& p = b.parts[b.part_count];
        p = SpellPart{};
        copy(p.id, sizeof(p.id), d.str(c, "id"));
        copy(p.name, sizeof(p.name), d.str(c, "name", p.id));
        const char* k = d.str(c, "kind", "verb");
        if (!std::strcmp(k, "verb")) p.kind = PART_VERB;
        else if (!std::strcmp(k, "matter") || !std::strcmp(k, "object") || !std::strcmp(k, "aspect")) p.kind = PART_OBJECT;
        else { std::snprintf(err, 256, "spell part %s: kind is verb or matter", p.id); return false; }
        if (!p.id[0] || b.find_part(p.id) >= 0) { std::snprintf(err, 256, "spell part \"%s\" missing or twice", p.id); return false; }
        p.hash = fact_hash(p.id);
        ++b.part_count;
    }
    return true;
}

bool spell_numbers(const JDoc& d, const JVal* o, int32_t* range, int32_t* duration, int32_t* count, int32_t* speed) {
    if (d.get(o, "range")) *range = int32_t(d.milli(o, "range"));
    if (d.get(o, "duration_ticks")) *duration = int32_t(d.num(o, "duration_ticks"));
    if (d.get(o, "count")) *count = int32_t(d.milli(o, "count"));
    if (d.get(o, "speed")) *speed = int32_t(d.milli(o, "speed"));
    return true;
}

bool spell_pair(const SpellBook& b, const JDoc& d, const JVal* parts, int32_t* verb, int32_t* object) {
    if (!parts || parts->count != 2) return false;
    *verb = b.find_part(d.child(parts, 0)->s ? d.child(parts, 0)->s : "");
    *object = b.find_part(d.child(parts, 1)->s ? d.child(parts, 1)->s : "");
    return *verb >= 0 && *object >= 0 && b.parts[*verb].kind == PART_VERB && b.parts[*object].kind == PART_OBJECT;
}

bool load_spells(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    SpellBook& b = cat.spellbook;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (b.spell_count >= SpellBook::SPELL_CAP) { std::snprintf(err, 256, "too many spells"); return false; }
        SpellDef& s = b.spells[b.spell_count];
        s = SpellDef{};
        copy(s.id, sizeof(s.id), d.str(c, "id"));
        copy(s.name, sizeof(s.name), d.str(c, "name", s.id));
        if (!s.id[0] || b.find_spell(s.id) >= 0) { std::snprintf(err, 256, "spell \"%s\" missing or twice", s.id); return false; }
        // no "parts": an ABILITY (Novel's tricks), taught by an upgrade or an effect, never composed
        if (d.get(c, "parts") && !spell_pair(b, d, d.get(c, "parts"), &s.verb, &s.object)) {
            std::snprintf(err, 256, "spell %s: parts must name a known verb then a known matter", s.id);
            return false;
        }
        for (int k = 0; k < b.spell_count && s.verb >= 0; ++k)
            if (b.spells[k].verb == s.verb && b.spells[k].object == s.object) { std::snprintf(err, 256, "spell %s: its pair is %s's", s.id, b.spells[k].id); return false; }
        if (!spell_effect_parse(d.str(c, "effect"), &s.effect)) { std::snprintf(err, 256, "spell %s: unknown effect \"%s\"", s.id, d.str(c, "effect")); return false; }
        spell_numbers(d, c, &s.base.range, &s.base.duration, &s.base.count, &s.base.speed);
        if (!amounts(cat, d, d.get(c, "cost"), &s.base.cost, err, s.id)) return false;
        s.found = d.flag(c, "found", false);
        if (!amounts(cat, d, d.get(c, "reward"), &s.reward, err, s.id)) return false;
        char fid[48];
        std::snprintf(fid, sizeof(fid), "spell:%s", s.id);
        s.fact = fact_hash(fid);
        for (const JVal* u = d.first(d.get(c, "upgrades")); u; u = d.next(u)) {
            if (s.upgrade_count >= SpellDef::UPGRADE_CAP) { std::snprintf(err, 256, "spell %s: too many upgrades", s.id); return false; }
            SpellUpgrade& up = s.upgrades[s.upgrade_count];
            up = SpellUpgrade{};
            copy(up.id, sizeof(up.id), d.str(u, "id"));
            copy(up.name, sizeof(up.name), d.str(u, "name", up.id));
            up.hash = fact_hash(up.id);
            if (!amounts(cat, d, d.get(u, "cost"), &up.cost, err, up.id)) return false;
            if (*d.str(u, "teaches")) up.teaches = fact_hash(d.str(u, "teaches"));   // checked once every spell is in
            int r = 0;
            for (const JVal* q = d.first(d.get(u, "requires")); q && r < 3; q = d.next(q)) {
                int found = -1;
                for (int k = 0; k < s.upgrade_count; ++k) if (q->s && !std::strcmp(s.upgrades[k].id, q->s)) found = k;
                if (found < 0) { std::snprintf(err, 256, "upgrade %s: requires an earlier upgrade of the same spell", up.id); return false; }
                up.needs[r++] = found;
            }
            if (const JVal* set = d.get(u, "set")) {
                spell_numbers(d, set, &up.range, &up.duration, &up.count, &up.speed);
                if (d.get(set, "major")) up.major = d.flag(set, "major", false) ? 1 : 0;
                if (d.get(set, "cost")) {
                    up.has_cast_cost = true;
                    if (!amounts(cat, d, d.get(set, "cost"), &up.cast_cost, err, up.id)) return false;
                }
            }
            ++s.upgrade_count;
        }
        s.hash = fact_hash(s.id);
        ++b.spell_count;
    }
    return true;
}

const char* pet_line_key(int kind) {
    static const char* K[PL_COUNT] = { "stuffed", "wake", "pet", "nose", "nose_far", "fetch", "fetch_none", "refuse", "mouse",
                                       "lap", "sleep", "call", "change", "waking", "waking_novel",
                                       "wander", "follow", "follow_other", "nap", "doorway.ash-stack", "doorway.loop-stack",
                                       "doorway.lodestone-stack", "doorway.returns", "doorway.hold-the-wheel" };
    return kind >= 0 && kind < PL_COUNT ? K[kind] : "";
}

// "pet" (GDD §4.15): Novel's kinds (the late working changes it) and its lines.
bool load_pet(Catalog& cat, const JDoc& d, const JVal* pt, char* err) {
    if (!pt) return true;
    for (const JVal* s = d.first(d.get(pt, "species")); s; s = d.next(s)) {
        if (cat.pet_species_count >= Catalog::PET_SPECIES_CAP) { std::snprintf(err, 256, "pet: at most %d species", Catalog::PET_SPECIES_CAP); return false; }
        Catalog::PetSpecies& x = cat.pet_species[cat.pet_species_count++];
        copy(x.id, sizeof(x.id), d.str(s, "id"));
        copy(x.name, sizeof(x.name), d.str(s, "name", x.id));
    }
    const JVal* lines = d.get(pt, "lines");
    for (const JVal* l = d.first(lines); l; l = d.next(l)) {
        int kind = -1;
        for (int k = 0; k < PL_COUNT; ++k) if (l->key && !std::strcmp(l->key, pet_line_key(k))) kind = k;
        if (kind < 0) { std::snprintf(err, 256, "pet lines: unknown \"%s\"", l->key ? l->key : "?"); return false; }
        cat.pet_line_count[kind] = 0;
        for (const JVal* t = d.first(l); t && cat.pet_line_count[kind] < Catalog::PET_LINE_CAP; t = d.next(t))
            if (t->type == J_STR) copy(cat.pet_lines[kind][cat.pet_line_count[kind]++], sizeof(cat.pet_lines[0][0]), t->s);
    }
    // "by_species": {"<species id>": {"<kind>": [lines]}} (writing e15de30e: the Boston terrier's own)
    for (const JVal* sp = d.first(d.get(pt, "by_species")); sp; sp = d.next(sp)) {
        int si = -1;
        for (int i = 0; i < cat.pet_species_count; ++i) if (sp->key && !std::strcmp(cat.pet_species[i].id, sp->key)) si = i;
        if (si < 0) { std::snprintf(err, 256, "pet by_species: no species \"%s\"", sp->key ? sp->key : "?"); return false; }
        for (const JVal* l = d.first(sp); l; l = d.next(l)) {
            int kind = -1;
            for (int k = 0; k < PL_COUNT; ++k) if (l->key && !std::strcmp(l->key, pet_line_key(k))) kind = k;
            if (kind < 0) { std::snprintf(err, 256, "pet by_species %s: unknown \"%s\"", sp->key, l->key ? l->key : "?"); return false; }
            for (const JVal* t = d.first(l); t && cat.pet_species_line_count < Catalog::PET_SPECIES_LINE_CAP; t = d.next(t)) {
                if (t->type != J_STR) continue;
                Catalog::PetSpeciesLine& x = cat.pet_species_lines[cat.pet_species_line_count++];
                x.species = int8_t(si); x.kind = int8_t(kind);
                copy(x.text, sizeof(x.text), t->s);
            }
        }
    }
    return true;
}

// "wheel" (GDD §6.1): the musing hands, the hands' labels in the reader, and the endings.
bool load_wheel(Catalog& cat, const JDoc& d, const JVal* w, char* err) {
    if (!w) return true;
    int nh = 0;
    for (const JVal* h = d.first(d.get(w, "musing_hands")); h && nh < 4; h = d.next(h))
        if (h->type == J_STR) copy(cat.musing_hands[nh++], sizeof(cat.musing_hands[0]), h->s);
    for (const JVal* h = d.first(d.get(w, "hands")); h; h = d.next(h)) {   // "id": "label", or {label, font, color}
        if (cat.hand_count >= Catalog::HAND_CAP || !h->key) continue;
        Catalog::Hand& x = cat.hands[cat.hand_count];
        x = Catalog::Hand{};
        copy(x.id, sizeof(x.id), h->key);
        if (h->type == J_STR) copy(x.label, sizeof(x.label), h->s);
        else if (h->type == J_OBJ) {
            copy(x.label, sizeof(x.label), d.str(h, "label", "In the margin"));
            copy(x.font, sizeof(x.font), d.str(h, "font"));
            copy(x.color, sizeof(x.color), d.str(h, "color"));
        } else continue;
        ++cat.hand_count;
    }
    for (const JVal* e = d.first(d.get(w, "endings")); e; e = d.next(e)) {
        if (cat.ending_count >= Catalog::ENDING_CAP) { std::snprintf(err, 256, "too many endings"); return false; }
        EndingDef& x = cat.endings[cat.ending_count];
        x = EndingDef{};
        copy(x.id, sizeof(x.id), d.str(e, "id"));
        copy(x.name, sizeof(x.name), d.str(e, "name", x.id));
        x.hidden = d.flag(e, "hidden", false);
        x.hash = fact_hash(x.id);
        if (!x.id[0] || cat.find_ending_hash(x.hash) >= 0) { std::snprintf(err, 256, "ending \"%s\" missing or twice", x.id); return false; }
        ++cat.ending_count;
    }
    return true;
}

bool load_spell_duds(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    SpellBook& b = cat.spellbook;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (b.dud_count >= SpellBook::DUD_CAP) { std::snprintf(err, 256, "too many spell duds"); return false; }
        SpellDud& u = b.duds[b.dud_count];
        u = SpellDud{};
        if (!spell_pair(b, d, d.get(c, "parts"), &u.verb, &u.object)) { std::snprintf(err, 256, "spell_duds: parts must name a known verb then a known matter"); return false; }
        copy(u.text, sizeof(u.text), d.str(c, "text", "The house does not answer."));
        ++b.dud_count;
    }
    return true;
}

bool load_curses(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (cat.curse_count >= Catalog::CURSE_CAP) { std::snprintf(err, 256, "too many curses"); return false; }
        CurseDef& k = cat.curses[cat.curse_count];
        k = CurseDef{};
        copy(k.id, sizeof(k.id), d.str(c, "id"));
        if (!k.id[0]) { std::snprintf(err, 256, "a curse without an id"); return false; }
        if (cat.find_curse(k.id) >= 0) { std::snprintf(err, 256, "curse %s defined twice", k.id); return false; }
        if (!curse_kind_parse(d.str(c, "kind"), &k.kind)) { std::snprintf(err, 256, "curse %s: unknown kind \"%s\"", k.id, d.str(c, "kind")); return false; }
        copy(k.kind_name, sizeof(k.kind_name), d.str(c, "kind"));
        copy(k.ability, sizeof(k.ability), d.str(c, "ability"));
        int np = 0;
        for (const JVal* pv = d.first(d.get(c, "parts")); pv && np < 4; pv = d.next(pv))
            if (pv->type == J_STR) copy(k.parts[np++], sizeof(k.parts[0]), pv->s);
        if (k.kind == CK_GRANTS && !k.ability[0] && !np) { std::snprintf(err, 256, "curse %s: grants needs an ability or parts", k.id); return false; }
        if (!fact_list(cat, d, d.get(c, "hints"), k.hints, 4, &k.hint_count, err, k.id)) return false;
        if (!curse_trigger_parse(d.str(c, "trigger"), &k.trigger)) { std::snprintf(err, 256, "curse %s: unknown trigger \"%s\"", k.id, d.str(c, "trigger")); return false; }
        if (d.get(c, "remedy") && !curse_remedy_parse(d.str(c, "remedy"), &k.remedy)) { std::snprintf(err, 256, "curse %s: unknown remedy", k.id); return false; }
        k.boon = k.kind == CK_LIGHTEN || k.kind == CK_LIGHT_ROOM || k.kind == CK_GRANTS || d.flag(c, "boon", false);
        k.duration_ticks = int32_t(d.num(c, "duration_ticks", 0));
        k.magnitude = int32_t(d.milli(c, "magnitude", 1000));
        k.radius = int32_t(d.milli(c, "radius", 0));
        if (const char* rem = d.str(c, "remedy", ""); !std::strncmp(rem, "counter:", 8)) copy(k.counter, sizeof(k.counter), rem + 8);
        copy(k.target, sizeof(k.target), d.str(c, "slot"));
        if (k.target[0]) cat.names.intern(k.target);          // the object a reveals-slot boon shows
        k.count = int32_t(d.num(c, "count", 6));
        if (k.kind == CK_SCATTER && k.magnitude == 1000 && !d.get(c, "magnitude")) k.magnitude = 3000;   // m/s: further than you think
        if ((k.kind == CK_SCATTER || k.kind == CK_ATTRACT || k.kind == CK_WHISPER) && !k.radius) k.radius = 2000;
        if (k.kind == CK_ATTRACT && !d.get(c, "magnitude")) k.magnitude = 600;
        if (k.kind == CK_POSSESS) {
            k.period = int32_t(d.num(c, "period_ticks", 0));
            k.fit = int32_t(d.num(c, "fit_ticks", 0));
            k.every = int32_t(d.num(c, "every_ticks", 10));
            k.grace = int32_t(d.num(c, "grace_ticks", 0));
            copy(k.toward, sizeof(k.toward), d.str(c, "toward"));
            for (const JVal* a = d.first(d.get(c, "actions")); a; a = d.next(a)) {
                uint8_t bit = 0;
                if (a->type != J_STR || !possess_act_parse(a->s, &bit)) { std::snprintf(err, 256, "curse %s: actions are walk, grab, drop, unshelve, throw", k.id); return false; }
                k.acts |= bit;
            }
            k.phased = !k.acts;
            if (!k.acts) k.acts = POSSESS_WALK | POSSESS_GRAB | POSSESS_DROP | POSSESS_UNSHELVE | POSSESS_THROW;
            if (k.period < 0 || k.fit < 0 || (k.period && k.fit >= k.period) || k.every <= 0) { std::snprintf(err, 256, "curse %s: 0 < fit_ticks < period_ticks, every_ticks > 0", k.id); return false; }
            if (!k.radius) k.radius = 3000;
            if (k.magnitude == 1000 && !d.get(c, "magnitude")) k.magnitude = 3000;
        }
        copy(k.text, sizeof(k.text), d.str(c, "text"));
        cat.names.intern(k.id);
        ++cat.curse_count;
    }
    return true;
}

// Texts are stored as written, except the lore currency's token ({lore}, {Lore}: its name is not
// ruled, writing/books/SCHEMA.md), which becomes the economy's first aspect name.
int store_text(Catalog& cat, const char* s, int32_t* len_out) {
    const int at = cat.text_used;
    int w = at;
    auto put = [&cat](int i, char ch) {
        if (int(cat.text.size()) <= i) cat.text.resize(size_t(i) + 4096);
        cat.text[size_t(i)] = ch;
    };
    const char* lore = cat.ledger.name[LK_ASPECT0];
    const int pk = ledger_key(cat.ledger, "pamor");
    const char* pamor = cat.ledger.name[pk >= 0 ? pk : LK_ASPECT0 + 1][0] ? cat.ledger.name[pk >= 0 ? pk : LK_ASPECT0 + 1] : lore;
    for (const char* p = s; *p; ) {
        const char* word = nullptr;
        bool up = false;
        int skip = 0;
        if (!std::strncmp(p, "{lore}", 6) || !std::strncmp(p, "{Lore}", 6)) { word = lore; up = p[1] == 'L'; skip = 6; }
        else if (!std::strncmp(p, "{pamor}", 7) || !std::strncmp(p, "{Pamor}", 7)) { word = pamor; up = p[1] == 'P'; skip = 7; }
        if (word) {
            for (int k = 0; word[k]; ++k) {
                if (w + 2 > Catalog::TEXT_CAP) return -2;
                put(w++, (up && k == 0 && word[k] >= 'a' && word[k] <= 'z') ? char(word[k] - 32) : word[k]);
            }
            p += skip;
            continue;
        }
        if (w + 2 > Catalog::TEXT_CAP) return -2;
        put(w++, *p++);
    }
    put(w++, 0);
    cat.text_used = w;
    *len_out = w - at - 1;
    return at;
}

bool load_items(Catalog& cat, const JDoc& d, const JVal* arr, bool books, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (cat.item_count >= Catalog::ITEM_CAP) { std::snprintf(err, 256, "too many items"); return false; }
        ItemDef& it = cat.items[cat.item_count];
        it = ItemDef{};
        it.id = item_str(d.str(c, "id"));
        if (!it.id[0]) { std::snprintf(err, 256, "an item without an id"); return false; }
        if (cat.find_item(it.id) >= 0) { std::snprintf(err, 256, "item %s defined twice", it.id); return false; }
        it.is_book = books;
        it.kind = item_str(d.str(c, "kind", books ? "book" : "thing"));
        it.name = item_str(d.str(c, books ? "title" : "name", it.id));
        it.weight_milli = int32_t(d.milli(c, "weight", 1000));
        it.mystery = item_str(d.str(c, "mystery"));   // a book's or a document's clue (C-29: the rite card)
        if (books) {
            it.author = item_str(d.str(c, "author"));
            it.era = item_str(d.str(c, "era"));
            it.language = item_str(d.str(c, "language"));
            const char* call = d.str(c, "call", "");
            const char* why = nullptr;
            if (!call_parse(call, &it.call, &why)) {
                std::snprintf(err, 256, "book %s: call number \"%s\": %s", it.id, call, why ? why : "bad");
                return false;
            }
            it.has_call = true;
            if (const JVal* dv = d.get(c, "divergence")) {
                if (dv->type == J_NUM) { it.has_div = true; it.div_year = int32_t(jint(dv)); }
            }
            if (it.has_div && !stratum_has_divergence(it.call.stratum)) {
                std::snprintf(err, 256, "book %s: only Strata II and III carry a divergence year", it.id);
                return false;
            }
            it.needs_identify = !d.flag(c, "identified", false);
            it.handled_by = item_str(d.str(c, "handled_by"));
            const char* fb = d.str(c, "forbidden", "");
            if (*fb && !forbid_parse(fb, &it.forbidden)) { std::snprintf(err, 256, "book %s: forbidden must be hot, heavy or recursive", it.id); return false; }
            if (it.call.stratum == STRATUM_IV && it.forbidden == FB_NONE) it.forbidden = FB_RECURSIVE;   // Severed books always resist
            if (!amounts(cat, d, d.get(c, "read_yield"), &it.read_yield, err, it.id)) return false;
            if (!amounts(cat, d, d.get(c, "shelve_yield"), &it.shelve_yield, err, it.id)) return false;
            if (!d.get(c, "shelve_yield")) it.shelve_yield.add(LK_ASPECT0, 1);    // every correct shelving is worth something
        }
        const char* t = d.str(c, "text", "");      // a book's text, a note's words
        if (*t) {
            it.text = store_text(cat, t, &it.text_len);
            if (it.text == -2) { std::snprintf(err, 256, "text arena full at %s", it.id); return false; }
        }
        if (const JVal* tv = d.get(c, "turned")) {                // a turned run's version of it (NG+ after a Turning)
            it.turned_title = item_str(d.str(tv, "title", it.name));
            const char* tt = d.str(tv, "text", "");
            if (*tt) {
                it.turned_text = store_text(cat, tt, &it.turned_text_len);
                if (it.turned_text == -2) { std::snprintf(err, 256, "text arena full at %s", it.id); return false; }
            }
        }
        // the margins (writing's "marginalia"), and musings (GDD §6.1)
        it.musing = d.flag(c, "musing", false);
        if (it.musing) ++cat.musings_total;
        int k = 0;
        for (const JVal* m = d.first(d.get(c, "marginalia")); m; m = d.next(m), ++k) {
            if (cat.note_count >= Catalog::NOTE_CAP) { std::snprintf(err, 256, "too many margin notes (at %s)", it.id); return false; }
            MarginNote& nt = cat.notes[cat.note_count];
            nt = MarginNote{};
            nt.item = cat.item_count;
            copy(nt.hand, sizeof(nt.hand), d.str(m, "hand", "unknown"));
            nt.after = int32_t(d.num(m, "after_paragraph", 0));
            int32_t tl = 0;
            nt.text = store_text(cat, d.str(m, "text", ""), &tl);
            if (nt.text == -2) { std::snprintf(err, 256, "text arena full at %s", it.id); return false; }
            if (const JVal* aw = d.get(m, "appears_when")) {
                char cerr[128];
                nt.when = cond_compile(cat.conds, cat.names, cat.ledger, d, aw, cerr);
                if (nt.when < 0) { std::snprintf(err, 256, "%s marginalia %d appears_when: %s", it.id, k + 1, cerr); return false; }
            }
            nt.musing = cat.is_musing_hand(nt.hand);
            int nc = 0;
            for (const JVal* cv = d.first(d.get(m, "clues")); cv && nc < 4; cv = d.next(cv)) {
                if (cv->type != J_STR) continue;
                char cf[48];
                std::snprintf(cf, sizeof(cf), "clue:%s", cv->s);
                nt.clues[nc++] = cat.names.intern(cf);
            }
            if (nt.musing) ++cat.musings_total;
            char hid[96];
            if (const int n = std::snprintf(hid, sizeof(hid), "%s#%d", it.id, k); n >= int(sizeof(hid))) note_cut(hid, n, int(sizeof(hid)));
            nt.hash = fact_hash(hid);
            if (it.note_first < 0) it.note_first = cat.note_count;
            ++it.note_count;
            ++cat.note_count;
            if (k >= 31) { std::snprintf(err, 256, "%s: at most 32 margin notes", it.id); return false; }
        }
        for (int which = 0; which < 2; ++which) {
            const char* cid = d.str(c, which ? "boon" : "curse", "");
            if (!*cid) continue;
            const int ci = cat.find_curse(cid);
            if (ci < 0) { std::snprintf(err, 256, "item %s: unknown %s \"%s\"", it.id, which ? "boon" : "curse", cid); return false; }
            if (cat.curses[ci].boon != (which == 1)) { std::snprintf(err, 256, "item %s: \"%s\" is a %s", it.id, cid, cat.curses[ci].boon ? "boon" : "curse"); return false; }
            (which ? it.boon : it.curse) = ci;
        }
        // knowledge
        if (!fact_list(cat, d, d.get(c, "teaches"), it.teaches, ItemDef::TEACH_CAP, &it.teach_count, err, it.id)) return false;
        it.home_room = *d.str(c, "room") ? cat.find_room(d.str(c, "room")) : -1;
        if (*d.str(c, "room") && it.home_room < 0) { std::snprintf(err, 256, "%s: unknown room \"%s\"", it.id, d.str(c, "room")); return false; }
        it.found_room = *d.str(c, "found_in") ? cat.find_room(d.str(c, "found_in")) : -1;
        if (const JVal* st = d.get(c, "set")) {
            it.set_index = int32_t(d.num(st, "index", 0));
            if (*d.str(st, "id")) it.set_id = fact_hash(d.str(st, "id"));
        }
        if (*d.str(c, "book")) { it.book_hash = fact_hash(d.str(c, "book")); it.primary = d.flag(c, "primary", false); }
        it.secret = d.flag(c, "secret", false);
        it.unwritten = d.flag(c, "unwritten", false);
        it.bulky = d.flag(c, "bulky", false);
        if (!hold_parse(d.str(c, "hold"), &it.hold)) { std::snprintf(err, 256, "%s: hold is thin, small, fist, flat or wide", it.id); return false; }
        it.no_drop_cap = !d.flag(c, "drop_cap", true);
        it.no_title = !d.flag(c, "show_title", true);
        it.fixed = d.flag(c, "fixed", false);
        it.torn = d.flag(c, "torn", false) || !std::strcmp(d.str(c, "condition"), "torn");
        for (const JVal* sv = d.first(d.get(c, "seasons")); sv; sv = d.next(sv)) {
            int sn;
            if (sv->type != J_STR || !season_parse(sv->s, &sn)) { std::snprintf(err, 256, "%s: seasons are spring, summer, autumn, winter", it.id); return false; }
            it.seasons |= uint8_t(1u << sn);
        }
        if (const JVal* aw = d.get(c, "arrives_when")) {           // not in the mess: it arrives when this holds
            char cerr[128];
            it.arrive = cond_compile(cat.conds, cat.names, cat.ledger, d, aw, cerr);
            if (it.arrive < 0) { std::snprintf(err, 256, "%s arrives_when: %s", it.id, cerr); return false; }
        }
        if (books) {
            // every book implicitly teaches where it shelves (writing/books/SCHEMA.md); a
            // registry entry "place:<id>" (taught by some other book) takes precedence
            // a VOLUME teaches and asks its book's one place fact ("place_as": the book's id), not one of its own
            // (pid was 56: "place:" and a 62-letter volume id came out cut, and 15 books in 5 runs of one work -- the
            // letter-book of the clerk of works at the Piece Hall 1-3 and the like -- shared their first sibling's place
            // fact and hint; 586 place ids were cut in all. The lead, 2026-12-07)
            char pid[96];
            const char* place_as = d.str(c, "place_as", it.id);
            if (const int n = std::snprintf(pid, sizeof(pid), "place:%s", place_as); n >= int(sizeof(pid))) note_cut(pid, n, int(sizeof(pid)));
            int pf = cat.find_fact(pid);
            if (pf >= 0 && std::strcmp(place_as, it.id) && cat.facts[pf].book_made)
                it.implicit_place = pf;              // its sibling made it: it teaches it too (was a scan of every item)
            if (pf < 0) {
                char hint[200], cn[48];
                call_format(it.call, cn, sizeof(cn));
                std::snprintf(hint, sizeof(hint), "%s: %s, %s.", d.str(c, "book_title", it.name), cn, class_name(it.call.klass));
                // needed where the book is first in hand: found_in, else its home
                pf = add_fact(cat, pid, FK_PLACEMENT, hint, it.found_room >= 0 ? it.found_room : it.home_room, err);
                if (pf < 0) return false;
                cat.facts[pf].book_made = true;
                it.implicit_place = pf;              // the book itself teaches it
            } else {
                cat.facts[pf].needed = true;
            }
            // its placement asks for its place fact
            it.place_fact = pf;
            cat.facts[pf].needed = true;
            if (cat.facts[pf].needed_in < 0) cat.facts[pf].needed_in = it.found_room >= 0 ? it.found_room : it.home_room;
        }
        it.name_id = cat.names.intern(it.id);
        ++cat.item_count;
    }
    return true;
}

bool parse_effects(Catalog& cat, const JDoc& d, const JVal* arr, PuzzleDef& p, char* err) {
    if (!arr) return true;
    for (const JVal* e = d.first(arr); e; e = d.next(e)) {
        if (p.effect_count >= 8) { std::snprintf(err, 256, "puzzle %s: at most 8 effects", p.id); return false; }
        Effect& fx = p.effects[p.effect_count];
        fx = Effect{};
        if (d.get(e, "activate")) { fx.kind = FX_ACTIVATE; fx.target = cat.names.intern(d.str(e, "activate")); }
        else if (d.get(e, "deactivate")) { fx.kind = FX_DEACTIVATE; fx.target = cat.names.intern(d.str(e, "deactivate")); }
        else if (d.get(e, "flag")) { fx.kind = FX_FLAG; fx.target = cat.names.intern(d.str(e, "flag")); }
        else if (d.get(e, "unlock")) { fx.kind = FX_UNLOCK_ROOM; fx.target = cat.names.intern(d.str(e, "unlock")); }
        else if (const JVal* er = d.get(e, "end_run")) {
            fx.kind = FX_END_RUN;
            fx.target = er->type == J_STR ? int32_t(fact_hash(er->s)) : 0;     // the ending's id
            if (cat.ending_count && cat.find_ending_hash(uint32_t(fx.target)) < 0) { std::snprintf(err, 256, "puzzle %s: end_run names no ending", p.id); return false; }
            ++p.effect_count;
            continue;
        }
        else if (d.get(e, "bag_slots")) { fx.kind = FX_BAG; fx.target = 0; fx.amount = int32_t(d.num(e, "bag_slots")); ++p.effect_count; continue; }
        // writing's "bag +1": the bag grows by n (target 1: relative), a strap, a pocket, a waxed seam
        else if (d.get(e, "bag_more")) { fx.kind = FX_BAG; fx.target = 1; fx.amount = int32_t(d.num(e, "bag_more")); ++p.effect_count; continue; }
        else if (d.get(e, "learn")) { fx.kind = FX_LEARN; fx.target = int32_t(fact_hash(d.str(e, "learn"))); ++p.effect_count; continue; }
        else if (d.get(e, "turning")) { fx.kind = FX_TURNING; fx.target = 0; ++p.effect_count; continue; }
        // REFINING AT THE CIRCULATION DESK (design ruling, 2026-11-28): "refine": n folds n pamor from teja, at the house's rate
        else if (d.get(e, "tear")) { fx.kind = FX_TEAR; fx.target = cat.names.intern(d.str(e, "tear")); ++p.effect_count; continue; }
        else if (d.get(e, "refine")) { fx.kind = FX_REFINE; fx.target = 0; fx.amount = int32_t(d.num(e, "refine")); ++p.effect_count; continue; }
        else if (const JVal* sv = d.get(e, "sleep")) {       // true: to the next dawn (the cot); a number: that many hours (the bed)
            fx.kind = FX_SLEEP; fx.target = 0;
            fx.amount = sv->type == J_NUM ? int32_t(jint(sv)) : 0;
            if (fx.amount < 0 || fx.amount > 24) { std::snprintf(err, 256, "puzzle %s: sleep is true or 1-24 hours", p.id); return false; }
            ++p.effect_count; continue;
        }
        else if (d.get(e, "light")) { fx.kind = FX_LIGHT; fx.target = cat.names.intern(d.str(e, "light")); fx.amount = d.flag(e, "on", true) ? 1 : 0; }
        else if (const JVal* g = d.get(e, "grant")) {
            Amounts a;
            if (!amounts(cat, d, g, &a, err, p.id)) return false;
            // one effect per key so the effect table stays flat
            for (int i = 0; i < a.n; ++i) {
                if (p.effect_count >= 8) { std::snprintf(err, 256, "puzzle %s: at most 8 effects", p.id); return false; }
                p.effects[p.effect_count++] = Effect{ FX_GRANT, a.key[i], a.amount[i] };
            }
            continue;
        } else { std::snprintf(err, 256, "puzzle %s: unknown effect", p.id); return false; }
        if (fx.target < 0) { std::snprintf(err, 256, "puzzle %s: an effect needs a name", p.id); return false; }
        ++p.effect_count;
    }
    return true;
}

uint8_t roles_of(const JDoc& d, const JVal* arr) {
    uint8_t r = 0;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (c->type != J_STR) continue;
        if (!std::strcmp(c->s, "storage")) r |= ROLE_STORAGE;
        else if (!std::strcmp(c->s, "catalogue")) r |= ROLE_CATALOGUE;
        else if (!std::strcmp(c->s, "study")) r |= ROLE_STUDY;
        else if (!std::strcmp(c->s, "workshop")) r |= ROLE_WORKSHOP;
        else if (!std::strcmp(c->s, "story")) r |= ROLE_STORY;
        else if (!std::strcmp(c->s, "forbidden")) r |= ROLE_FORBIDDEN;
    }
    return r;
}

bool load_rooms(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (cat.room_count >= Catalog::ROOM_CAP) { std::snprintf(err, 256, "too many rooms"); return false; }
        RoomDef& r = cat.rooms[cat.room_count];
        r = RoomDef{};
        copy(r.id, sizeof(r.id), d.str(c, "id"));
        if (!r.id[0]) { std::snprintf(err, 256, "a room without an id"); return false; }
        if (cat.find_room(r.id) >= 0) { std::snprintf(err, 256, "room %s defined twice", r.id); return false; }
        copy(r.name, sizeof(r.name), d.str(c, "name", r.id));
        copy(r.unlock_text, sizeof(r.unlock_text), d.str(c, "unlock_text"));
        r.roles = roles_of(d, d.get(c, "roles"));
        for (const JVal* k = d.first(d.get(c, "classes")); k; k = d.next(k)) {
            const int64_t v = jint(k, -1);
            if (v < 0 || v > 9) { std::snprintf(err, 256, "room %s: classes are 0-9", r.id); return false; }
            if (r.nranges >= LayoutRoom::RANGE_CAP) { std::snprintf(err, 256, "room %s: too many ranges", r.id); return false; }
            r.ranges[r.nranges++] = ShelfRange{ int8_t(v), 0, 99 };
        }
        for (const JVal* k = d.first(d.get(c, "holds")); k; k = d.next(k)) {
            const int got = k->type == J_STR ? shelf_ranges_parse(k->s, r.ranges + r.nranges, LayoutRoom::RANGE_CAP - r.nranges) : 0;
            if (!got) { std::snprintf(err, 256, "room %s: holds \"%s\" is not like 6.70-6.79 (or too many ranges)", r.id, k->type == J_STR ? k->s : "?"); return false; }
            r.nranges += got;
        }
        if (const JVal* sm = d.get(c, "strata")) {
            r.strata_mask = 0;
            for (const JVal* k = d.first(sm); k; k = d.next(k)) {
                const int64_t v = jint(k, -1);
                if (v < 0 || v > 4) { std::snprintf(err, 256, "room %s: strata are 0-4", r.id); return false; }
                r.strata_mask |= uint8_t(1u << v);
            }
        }
        if (const JVal* rn = d.get(c, "renown")) {
            int i = 0;
            for (const JVal* k = d.first(rn); k && i < 4; k = d.next(k), ++i) r.renown_per_milestone[i] = int32_t(jint(k));
        }
        if (const JVal* u = d.get(c, "unlock")) {
            char cerr[128];
            r.unlock = cond_compile(cat.conds, cat.names, cat.ledger, d, u, cerr);
            if (r.unlock < 0) { std::snprintf(err, 256, "room %s unlock: %s", r.id, cerr); return false; }
        }
        if (!amounts(cat, d, d.get(c, "unlock_cost"), &r.unlock_cost, err, r.id)) return false;
        r.name_id = cat.names.intern(r.id);
        if (d.get(c, "optional")) { std::snprintf(err, 256, "room %s: no room is optional (design ruling, 2026-11-27: the Lodestone Stack is required)", r.id); return false; }
        r.test = d.flag(c, "test", false);
        r.bonus = d.flag(c, "bonus", false);
        // special storage (keepers-order rule 2): the rooms it serves send it their scrolls and tablets;
        // the index lists rooms in order, so the rooms it serves are already loaded
        for (const JVal* k = d.first(d.get(c, "special_storage_for")); k; k = d.next(k)) {
            const int served = k->type == J_STR ? cat.find_room(k->s) : -1;
            if (served < 0) { std::snprintf(err, 256, "room %s: special_storage_for names no earlier room", r.id); return false; }
            cat.rooms[served].special_store = cat.room_count;
        }
        ++cat.room_count;
    }
    return true;
}

// ROOM RULES: what the game adds to a room another file defined (writing's index carries a
// room's id, holds and strata; its roles, unlock and renown are the slice's rules, in prose
// there). Each entry names an existing room; the fields given replace the room's.
bool load_room_rules(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        const char* id = d.str(c, "id");
        const int ri = cat.find_room(id);
        if (ri < 0) { std::snprintf(err, 256, "room_rules: no room %s", id); return false; }
        RoomDef& r = cat.rooms[ri];
        if (*d.str(c, "name")) copy(r.name, sizeof(r.name), d.str(c, "name"));
        if (*d.str(c, "unlock_text")) copy(r.unlock_text, sizeof(r.unlock_text), d.str(c, "unlock_text"));
        if (d.get(c, "roles")) r.roles = roles_of(d, d.get(c, "roles"));
        if (const JVal* rn = d.get(c, "renown")) {
            int i = 0;
            for (const JVal* k = d.first(rn); k && i < 4; k = d.next(k), ++i) r.renown_per_milestone[i] = int32_t(jint(k));
        }
        if (const JVal* u = d.get(c, "unlock")) {
            char cerr[128];
            r.unlock = cond_compile(cat.conds, cat.names, cat.ledger, d, u, cerr);
            if (r.unlock < 0) { std::snprintf(err, 256, "room_rules %s unlock: %s", r.id, cerr); return false; }
        }
        if (d.get(c, "unlock_cost") && !amounts(cat, d, d.get(c, "unlock_cost"), &r.unlock_cost, err, r.id)) return false;
        if (const JVal* w = d.get(c, "ward")) {
            r.has_ward = true;
            copy(r.ward_carry, sizeof(r.ward_carry), d.str(w, "carry"));
            r.ward_levitate = d.flag(w, "levitating", false);
            copy(r.ward_refuse, sizeof(r.ward_refuse), d.str(w, "refuse"));
            if (const JVal* u = d.get(w, "when")) {
                char cerr[128];
                r.ward_when = cond_compile(cat.conds, cat.names, cat.ledger, d, u, cerr);
                if (r.ward_when < 0) { std::snprintf(err, 256, "room_rules %s ward: %s", r.id, cerr); return false; }
            }
        }
    }
    return true;
}

bool load_puzzles(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (cat.puzzle_count >= Catalog::PUZZLE_CAP) { std::snprintf(err, 256, "too many puzzles"); return false; }
        PuzzleDef& p = cat.puzzles[cat.puzzle_count];
        p = PuzzleDef{};
        copy(p.id, sizeof(p.id), d.str(c, "id"));
        if (!p.id[0]) { std::snprintf(err, 256, "a puzzle without an id"); return false; }
        const char* tier = d.str(c, "tier", "explicit");
        if (!std::strcmp(tier, "explicit")) p.tier = TIER_EXPLICIT;
        else if (!std::strcmp(tier, "hinted")) p.tier = TIER_HINTED;
        else if (!std::strcmp(tier, "silent")) p.tier = TIER_SILENT;
        else { std::snprintf(err, 256, "puzzle %s: tier must be explicit, hinted or silent", p.id); return false; }
        char cerr[128];
        p.when = cond_compile(cat.conds, cat.names, cat.ledger, d, d.get(c, "when"), cerr);
        if (p.when < 0) { std::snprintf(err, 256, "puzzle %s: %s", p.id, cerr); return false; }
        if (!d.get(c, "when")) { std::snprintf(err, 256, "puzzle %s: needs a \"when\" condition", p.id); return false; }
        const char* po = d.str(c, "prompt_object", "");
        p.prompt_object = *po ? cat.names.intern(po) : -1;
        p.prompt_within = int32_t(d.milli(c, "prompt_within", 0));
        copy(p.prompt, sizeof(p.prompt), d.str(c, "prompt"));
        copy(p.solved_text, sizeof(p.solved_text), d.str(c, "solved_text"));
        if (p.tier == TIER_SILENT && (p.prompt[0] || p.solved_text[0])) {
            std::snprintf(err, 256, "puzzle %s: a silent puzzle has no prompt and no solved_text", p.id);
            return false;
        }
        if (p.tier == TIER_HINTED && p.prompt_object < 0) {
            std::snprintf(err, 256, "puzzle %s: a hinted puzzle names the object that carries its hint (prompt_object)", p.id);
            return false;
        }
        const char* room = d.str(c, "room", "");
        p.room = *room ? cat.names.intern(room) : -1;
        if (!parse_effects(cat, d, d.get(c, "effects"), p, err)) return false;
        if (const JVal* ag = d.get(c, "again")) {      // the effects of a later time (parsed as a puzzle's)
            PuzzleDef tmp{};
            copy(tmp.id, sizeof(tmp.id), p.id);
            if (!parse_effects(cat, d, ag, tmp, err)) return false;
            if (tmp.effect_count > 4) { std::snprintf(err, 256, "puzzle %s: at most 4 again effects", p.id); return false; }
            for (int i = 0; i < tmp.effect_count; ++i) p.again[i] = tmp.effects[i];
            p.again_count = tmp.effect_count;
        }
        if (!fact_list(cat, d, d.get(c, "hints"), p.hints, 4, &p.hint_count, err, p.id)) return false;
        p.name_id = cat.names.intern(p.id);
        if (cat.find_puzzle_name(p.name_id) >= 0) { std::snprintf(err, 256, "puzzle %s defined twice", p.id); return false; }
        ++cat.puzzle_count;
    }
    return true;
}

// "objectives": [{id, text, done_text?, when, tutorial?, progress?: "books_found" | "books_shelved", goal?, effects?}]
bool load_objectives(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (cat.objective_count >= Catalog::OBJECTIVE_CAP) { std::snprintf(err, 256, "too many objectives"); return false; }
        ObjectiveDef& o = cat.objectives[cat.objective_count];
        o = ObjectiveDef{};
        copy(o.id, sizeof(o.id), d.str(c, "id"));
        if (!o.id[0]) { std::snprintf(err, 256, "an objective without an id"); return false; }
        o.hash = fact_hash(o.id);
        if (cat.find_objective_hash(o.hash) >= 0) { std::snprintf(err, 256, "objective %s defined twice", o.id); return false; }
        copy(o.text, sizeof(o.text), d.str(c, "text"));
        if (!o.text[0]) { std::snprintf(err, 256, "objective %s: needs a \"text\"", o.id); return false; }
        copy(o.done_text, sizeof(o.done_text), d.str(c, "done_text"));
        if (!d.get(c, "when")) { std::snprintf(err, 256, "objective %s: needs a \"when\" condition", o.id); return false; }
        char cerr[128];
        o.when = cond_compile(cat.conds, cat.names, cat.ledger, d, d.get(c, "when"), cerr);
        if (o.when < 0) { std::snprintf(err, 256, "objective %s: %s", o.id, cerr); return false; }
        o.tutorial = d.flag(c, "tutorial", false);
        const char* pg = d.str(c, "progress", "");
        if (!*pg) o.progress = OP_NONE;
        else if (!std::strcmp(pg, "books_found")) o.progress = OP_BOOKS_FOUND;
        else if (!std::strcmp(pg, "books_shelved")) o.progress = OP_BOOKS_SHELVED;
        else { std::snprintf(err, 256, "objective %s: progress is books_found or books_shelved", o.id); return false; }
        o.goal = int32_t(d.num(c, "goal", 0));
        if (o.progress != OP_NONE && o.goal <= 0) { std::snprintf(err, 256, "objective %s: a progress needs a goal", o.id); return false; }
        PuzzleDef tmp{};                                   // (its effects parsed as a puzzle's)
        copy(tmp.id, sizeof(tmp.id), o.id);
        if (!parse_effects(cat, d, d.get(c, "effects"), tmp, err)) return false;
        if (tmp.effect_count > 4) { std::snprintf(err, 256, "objective %s: at most 4 effects", o.id); return false; }
        for (int i = 0; i < tmp.effect_count; ++i) o.effects[i] = tmp.effects[i];
        o.effect_count = tmp.effect_count;
        ++cat.objective_count;
    }
    return true;
}

// "uses": [{id, text?, refuse?, needs?, limit?, cost?, effects}]
// "recipes": [{id, name, station, inputs: [{item}|{kind}|{torn: true}], text?, refuse?, needs?, cost?,
//              mend?, consume?, effects}]
bool load_actions(Catalog& cat, const JDoc& d, const JVal* arr, ActionKind kind, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (cat.action_count >= Catalog::ACTION_CAP) { std::snprintf(err, 256, "too many uses and recipes"); return false; }
        ActionDef& a = cat.actions[cat.action_count];
        a = ActionDef{};
        a.kind = kind;
        copy(a.id, sizeof(a.id), d.str(c, "id"));
        if (!a.id[0]) { std::snprintf(err, 256, "a use or recipe without an id"); return false; }
        a.hash = fact_hash(a.id);
        if (cat.find_action_hash(a.hash) >= 0) { std::snprintf(err, 256, "%s defined twice", a.id); return false; }
        if (kind == ACT_RECIPE) {
            if (!*d.str(c, "station")) { std::snprintf(err, 256, "recipe %s: names its station", a.id); return false; }
            a.station = fact_hash(d.str(c, "station"));
            copy(a.name, sizeof(a.name), d.str(c, "name"));
            if (!a.name[0]) { std::snprintf(err, 256, "recipe %s: has a name for the crafting menu", a.id); return false; }
        }
        copy(a.text, sizeof(a.text), d.str(c, "text"));
        copy(a.refuse, sizeof(a.refuse), d.str(c, "refuse"));
        a.limit = int32_t(d.num(c, "limit", 0));
        a.mend = d.flag(c, "mend", false);
        a.consume = d.flag(c, "consume", false);
        if (const JVal* n = d.get(c, "needs")) {
            char cerr[128];
            a.needs = cond_compile(cat.conds, cat.names, cat.ledger, d, n, cerr);
            if (a.needs < 0) { std::snprintf(err, 256, "%s needs: %s", a.id, cerr); return false; }
        }
        if (!amounts(cat, d, d.get(c, "cost"), &a.cost, err, a.id)) return false;
        for (const JVal* in = d.first(d.get(c, "inputs")); in; in = d.next(in)) {
            if (a.input_count >= 4) { std::snprintf(err, 256, "recipe %s: at most 4 inputs", a.id); return false; }
            ActionInput& x = a.inputs[a.input_count++];
            if (*d.str(in, "item")) {
                x.what = IN_ITEM;
                x.item = cat.find_item(d.str(in, "item"));
                if (x.item < 0) { std::snprintf(err, 256, "recipe %s: no item %s", a.id, d.str(in, "item")); return false; }
            } else if (*d.str(in, "kind")) { x.what = IN_KIND; copy(x.kind, sizeof(x.kind), d.str(in, "kind")); }
            else if (d.flag(in, "torn", false)) x.what = IN_TORN;
            else { std::snprintf(err, 256, "recipe %s: an input is {item}, {kind} or {torn: true}", a.id); return false; }
        }
        PuzzleDef fx{};                                 // the effects parse as a puzzle's do
        copy(fx.id, sizeof(fx.id), a.id);
        if (!parse_effects(cat, d, d.get(c, "effects"), fx, err)) return false;
        for (int i = 0; i < fx.effect_count; ++i) a.effects[i] = fx.effects[i];
        a.effect_count = fx.effect_count;
        ++cat.action_count;
    }
    return true;
}

// "doors": [{id, kind: portal|one-way|sealed, a: {room, at}, b: {room, at}, lock?}]
bool load_doors(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    if (!arr) return true;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        if (cat.door_count >= Catalog::DOOR_CAP) { std::snprintf(err, 256, "too many doors"); return false; }
        DoorDef& dd = cat.doors[cat.door_count];
        dd = DoorDef{};
        copy(dd.id, sizeof(dd.id), d.str(c, "id"));
        if (!dd.id[0]) { std::snprintf(err, 256, "a door without an id"); return false; }
        dd.hash = fact_hash(dd.id);
        const char* k = d.str(c, "kind", "portal");
        dd.kind = !std::strcmp(k, "one-way") ? DK_ONE_WAY : !std::strcmp(k, "sealed") ? DK_SEALED : DK_PORTAL;
        const char* ends[2] = { "a", "b" };
        for (int e = 0; e < 2; ++e) {
            const JVal* end = d.get(c, ends[e]);
            dd.room[e] = cat.find_room(d.str(end, "room"));          // a room not in the index: -1 (it goes nowhere yet)
            copy(dd.at[e], sizeof(dd.at[e]), d.str(end, "at"));
        }
        if (const JVal* l = d.get(c, "lock")) {
            char cerr[128];
            dd.lock = cond_compile(cat.conds, cat.names, cat.ledger, d, l, cerr);
            if (dd.lock < 0) { std::snprintf(err, 256, "door %s lock: %s", dd.id, cerr); return false; }
        }
        ++cat.door_count;
    }
    return true;
}

// ---- THE CASES' LABELS (case_labels.json) ------------------------------------------------------
// {"blank": [title, numeral], "labels": {"<item id>": [title, numeral]}}: the file's own root
static bool load_case_labels(Catalog& cat, const JDoc& d, const JVal* o, char* err) {
    if (!d.get(o, "labels")) return true;
    auto two = [&](const JVal* a, int32_t* t, int32_t* n) {
        const JVal* x = a && a->type == J_ARR ? d.first(a) : nullptr;
        const JVal* y = x ? d.next(x) : nullptr;
        if (!x || !y || x->type != J_NUM || y->type != J_NUM) return false;
        *t = int32_t(jint(x)); *n = int32_t(jint(y));
        return *t >= 1 && *t < 4095 && *n >= 0 && *n < 4095;      // (title 0 is a spine's rubbed band: mm_library.cpp)
    };
    if (!two(d.get(o, "blank"), &cat.label_blank[0], &cat.label_blank[1])) { std::snprintf(err, 256, "case_labels: blank is [title, numeral], the title from 1"); return false; }
    for (const JVal* v = d.first(d.get(o, "labels")); v; v = d.next(v)) {
        const int i = cat.find_item(v->key);
        if (i < 0 || !cat.items[i].is_book) { std::snprintf(err, 256, "case_labels: no book \"%s\"", v->key); return false; }
        if (!two(v, &cat.items[i].label_title, &cat.items[i].label_numeral)) { std::snprintf(err, 256, "case_labels: %s is [title, numeral], the title from 1", v->key); return false; }
        ++cat.label_count;
    }
    return true;
}

// ---- AUDIO CUES (audio_cues.json) -------------------------------------------------------------
// Its schema, not its name, says it is the audio's: "events" and "clips" are objects keyed by id,
// and it has "buses". The catalogue reads it into a cue table and none of its other passes
// (its "rooms" is a map of room id to music and beds, not the catalogue's room list).
bool is_audio_cues(const JDoc& d, const JVal* root) {
    const JVal* e = d.get(root, "events");
    const JVal* c = d.get(root, "clips");
    return e && e->type == J_OBJ && c && c->type == J_OBJ && d.get(root, "buses");
}

int32_t audio_put(AudioCues& a, const char* s) {
    if (!s || !*s) return -1;
    const int32_t off = int32_t(a.text.size());
    a.text.insert(a.text.end(), s, s + std::strlen(s) + 1);
    return off;
}

bool load_audio_cues(Catalog& cat, const JDoc& d, const JVal* root, char* err) {
    AudioCues& a = cat.audio;
    // buses: name -> play_clip bus and mixer index; presets: name -> ref, max, rolloff
    auto bus_of = [&](const char* name, bool mixer) -> int {
        const JVal* b = d.get(d.get(root, "buses"), name);
        return b ? int(d.num(b, mixer ? "mixer_index" : "play_clip_bus", mixer ? 2 : 0)) : (mixer ? 2 : 0);
    };
    auto milli_of = [&](const JVal* obj, const char* key, int32_t fallback) -> int32_t {
        const JVal* v = d.get(obj, key);
        return v ? int32_t(v->milli) : fallback;
    };
    for (const JVal* c = d.first(d.get(root, "clips")); c; c = d.next(c)) {
        if (a.clip_count >= AudioCues::CLIP_CAP) break;
        AudioCues::Clip& cl = a.clips[a.clip_count++];
        cl = AudioCues::Clip{};
        cl.name = audio_put(a, c->key);
        for (const JVal* v = d.first(d.get(c, "variants")); v && cl.nvar < 16; v = d.next(v))
            if (v->type == J_STR) cl.var[cl.nvar++] = audio_put(a, v->s);
        int k = 0;                                   // each variant's length (a loop that is replayed needs it)
        for (const JVal* v = d.first(d.get(c, "duration_ms")); v && k < cl.nvar; v = d.next(v)) cl.dur_ms[k++] = int32_t(jint(v));
    }
    // one event's fields (an "events" entry, or a puzzle's own stinger: the same shape)
    auto read_event = [&](AudioEventDef& ev, const JVal* e, uint32_t hash) {
        ev = AudioEventDef{};
        ev.hash = hash;
        ev.bus = uint8_t(bus_of(d.str(e, "bus", "sfx"), false));
        const char* where = d.str(e, "where", "listener");
        ev.where = !std::strcmp(where, "position") ? AW_POSITION : !std::strcmp(where, "attached") ? AW_ATTACHED : AW_LISTENER;
        ev.volume = int16_t(d.num(e, "volume", 1000));
        ev.pitch = int16_t(d.num(e, "pitch", 1000));
        ev.tuned = d.flag(e, "tuned", false) || ev.bus == uint8_t(bus_of("music", false));
        if (const JVal* pr = d.get(d.get(root, "presets"), d.str(e, "preset", ""))) {
            ev.ref_mm = milli_of(pr, "ref_m", 1000);
            ev.max_mm = milli_of(pr, "max_m", 50000);
            ev.rolloff = int32_t(d.num(pr, "rolloff", 1000));
        }
        for (const JVal* v = d.first(d.get(e, "variants")); v && ev.nvar < 16; v = d.next(v))
            if (v->type == J_STR) ev.var[ev.nvar++] = audio_put(a, v->s);
        if (const JVal* th = d.first(d.get(e, "then"))) {
            ev.then_clip = audio_put(a, d.str(th, "clip"));
            ev.then_delay_ms = int32_t(d.num(th, "delay_ms", 0));
            ev.then_volume = int32_t(d.num(th, "volume", 1000));
        }
        for (const JVal* du = d.first(d.get(e, "duck")); du && ev.nduck < 2; du = d.next(du)) {
            AudioDuck& k = ev.duck[ev.nduck++];
            k.mixer = int8_t(bus_of(d.str(du, "bus", "music"), true));
            k.gain_milli = int16_t(milli_of(du, "gain", 1000));
            k.ramp_ms = int32_t(d.num(du, "ramp_ms", 300));
            k.hold_ms = int32_t(d.num(du, "hold_ms", 2000));
            k.release_ms = int32_t(d.num(du, "release_ms", 1500));
        }
        ev.cooldown_ms = int32_t(d.num(e, "cooldown_ms", 0));
        const JVal* lp = d.get(e, "loop");
        if (*d.str(e, "stop")) {                     // a stop event ends the loop it names
            ev.stop = fact_hash(d.str(e, "stop"));
            ev.fade_out_ms = int32_t(d.num(lp, "fade_out_ms", 300));
        } else if (lp) {
            ev.loop = true;
            ev.fade_in_ms = int32_t(d.num(lp, "fade_in_ms", 0));
            ev.loop_for_ms = int32_t(d.num(lp, "for_ms", 0));
        }
        ev.name = audio_put(a, e->key);
    };
    for (const JVal* e = d.first(d.get(root, "events")); e; e = d.next(e)) {
        if (a.event_count >= AudioCues::EVENT_CAP) { std::snprintf(err, 256, "audio cues: too many events"); return false; }
        read_event(a.events[a.event_count++], e, fact_hash(e->key));
    }
    // HELD MIX STATES: a bus name -> its gain while the state is on ("_doc" and anything not an object are skipped)
    for (const JVal* s = d.first(d.get(root, "mix_states")); s; s = d.next(s)) {
        if (s->type != J_OBJ || a.mix_state_count >= AudioCues::MIX_STATE_CAP) continue;
        AudioMixState& ms = a.mix_states[a.mix_state_count++];
        ms = AudioMixState{};
        ms.hash = fact_hash(s->key);
        for (const JVal* b = d.first(d.get(s, "buses")); b; b = d.next(b)) {
            const int m = bus_of(b->key, true);
            if (m >= 0 && m < 6) ms.gain_milli[m] = int16_t(b->milli);
        }
        ms.ramp_ms = int32_t(d.num(s, "ramp_ms", 400));
        ms.release_ms = int32_t(d.num(s, "release_ms", 600));
        int k = 0;
        for (const JVal* v = d.first(d.get(s, "on")); v && k < 2; v = d.next(v)) if (v->type == J_STR) ms.on_event[k++] = fact_hash(v->s);
        k = 0;
        for (const JVal* v = d.first(d.get(s, "off")); v && k < 2; v = d.next(v)) if (v->type == J_STR) ms.off_event[k++] = fact_hash(v->s);
    }
    if (const JVal* rs = d.get(root, "restoration")) {
        AudioRestoration& r = a.restoration;
        r.enter_fade_ms = int32_t(d.num(rs, "enter_fade_ms", r.enter_fade_ms));
        r.layer_fade_in_ms = int32_t(d.num(rs, "layer_fade_in_ms", r.layer_fade_in_ms));
        r.leave_fade_ms = int32_t(d.num(rs, "leave_fade_ms", r.leave_fade_ms));
        r.wing_change_leave_fade_ms = int32_t(d.num(rs, "wing_change_leave_fade_ms", r.wing_change_leave_fade_ms));
    }
    for (const JVal* u = d.first(d.get(root, "uses")); u && a.use_count < AudioCues::USE_CAP; u = d.next(u)) {
        if (!u->key || u->key[0] == '_') continue;
        AudioCues::UseSound& us = a.uses[a.use_count];
        us = AudioCues::UseSound{};
        us.use = fact_hash(u->key);
        auto add = [&](const JVal* e) {             // "event" or ["event", delay_ms]
            if (us.n >= 3) return;
            if (e->type == J_STR && e->s[0]) { us.event[us.n++] = audio_put(a, e->s); return; }
            const JVal* id = d.first(e);
            if (e->type != J_ARR || !id || id->type != J_STR) return;
            const JVal* dl = d.next(id);
            us.delay_ms[us.n] = dl && dl->type == J_NUM ? int32_t(dl->milli / 1000) : 0;
            us.event[us.n++] = audio_put(a, id->s);
        };
        if (u->type == J_ARR) for (const JVal* e = d.first(u); e; e = d.next(e)) add(e);
        else add(u);
        if (us.n) ++a.use_count;
    }
    for (const JVal* s = d.first(d.get(root, "step_on")); s && a.step_on_count < AudioCues::STEP_ON_CAP; s = d.next(s)) {
        if (!s->key || s->key[0] == '_' || s->type != J_OBJ || !*d.str(s, "object")) continue;
        AudioCues::StepOn& so = a.step_on[a.step_on_count++];
        so.event = fact_hash(s->key);
        so.object = audio_put(a, d.str(s, "object"));
        so.radius_mm = milli_of(s, "radius_m", 600);
        so.until_used = d.flag(s, "until_used", false);
    }
    for (const JVal* w = d.first(d.get(root, "while_flag")); w && a.while_flag_count < AudioCues::WHILE_FLAG_CAP; w = d.next(w)) {
        if (!w->key || w->key[0] == '_' || w->type != J_OBJ || !*d.str(w, "room") || !*d.str(w, "flag")) continue;
        AudioCues::WhileFlag& wf = a.while_flag[a.while_flag_count++];
        wf.event = audio_put(a, w->key);
        wf.room = fact_hash(d.str(w, "room"));
        wf.flag = audio_put(a, d.str(w, "flag"));
    }
    for (const JVal* h = d.first(d.get(root, "on_the_hour")); h && a.hourly_count < AudioCues::HOURLY_CAP; h = d.next(h)) {
        if (!h->key || h->key[0] == '_' || h->type != J_OBJ || !*d.str(h, "room")) continue;
        AudioCues::Hourly& ho = a.hourly[a.hourly_count++];
        ho.event = fact_hash(h->key);
        ho.room = fact_hash(d.str(h, "room"));
        ho.restoration = int32_t(d.num(h, "restoration", 0));
    }
    static const char* const SEASON_KEY[4] = { "spring", "summer", "autumn", "winter" };   // Season order
    for (const JVal* r = d.first(d.get(root, "rooms")); r; r = d.next(r)) {
        if (a.room_count >= AudioCues::ROOM_CAP) break;
        AudioRoomDef& rd = a.rooms[a.room_count++];
        rd = AudioRoomDef{};
        rd.room = fact_hash(r->key);
        rd.footstep = *d.str(r, "footstep_event") ? fact_hash(d.str(r, "footstep_event")) : 0;
        rd.key = *d.str(r, "key") ? fact_hash(d.str(r, "key")) : 0;
        // its floor zones (the zones with a footstep_event; a reverb-only zone is the engine's region's business)
        for (const JVal* z = d.first(d.get(r, "zones")); z && rd.nzone < AudioRoomDef::ZONE_CAP; z = d.next(z)) {
            if (z->type != J_OBJ || !*d.str(z, "footstep_event")) continue;
            AudioZone& zn = rd.zones[rd.nzone];
            zn = AudioZone{};
            zn.footstep = fact_hash(d.str(z, "footstep_event"));
            for (const JVal* rc = d.first(d.get(z, "world_rects_m")); rc && zn.nrect < AudioZone::RECT_CAP; rc = d.next(rc)) {
                int k = 0;
                for (const JVal* v = d.first(rc); v && k < 4; v = d.next(v)) if (v->type == J_NUM) zn.rect_mm[zn.nrect][k++] = int32_t(v->milli);
                if (k == 4) ++zn.nrect;
            }
            // floor heights: a body from a little under the lowest to a storey over the highest (its origin
            // may be its feet or its middle)
            int k = 0;
            int32_t zy[2] = {};
            for (const JVal* v = d.first(d.get(z, "z_m")); v && k < 2; v = d.next(v)) if (v->type == J_NUM) zy[k++] = int32_t(v->milli);
            if (k == 2) { zn.has_y = true; zn.y_mm[0] = zy[0] - 300; zn.y_mm[1] = zy[1] + 2500; }
            if (zn.nrect) ++rd.nzone;
        }
        for (const JVal* s = d.first(d.get(r, "scatter")); s && rd.nscatter < AudioRoomDef::SCATTER_CAP; s = d.next(s)) {
            if (s->type != J_OBJ || !*d.str(s, "event")) continue;
            AudioScatter& sc = rd.scatter[rd.nscatter++];
            sc.event = fact_hash(d.str(s, "event"));
            auto pair = [&](const char* key, int32_t out[2]) {   // [min, max] in units, read as milli
                int k = 0;
                for (const JVal* v = d.first(d.get(s, key)); v && k < 2; v = d.next(v)) if (v->type == J_NUM) out[k++] = int32_t(v->milli);
                if (k == 1) out[1] = out[0];
                if (out[1] < out[0]) out[1] = out[0];
            };
            pair("interval_s", sc.every_ms);
            pair("distance_m", sc.dist_mm);
            pair("height_m", sc.height_mm);
            const char* st = d.str(s, "state");
            sc.state = int8_t(!std::strcmp(st, "ruined") ? 1 : !std::strcmp(st, "restored") ? 2 : 0);
        }
        for (const JVal* l = d.first(d.get(r, "layers")); l; l = d.next(l)) {
            const int k = int(d.num(l, "layer", -1));
            if (k < 0 || k > 3) continue;
            rd.layer_clip[k] = audio_put(a, d.str(l, "clip"));
            rd.layer_at[k] = int32_t(d.num(l, "enter_at_restoration", 0));
            rd.layer_loop_ms[k] = int32_t(d.num(l, "loop_start_ms", 0));
        }
        const JVal* beds = d.get(r, "beds");
        for (int s = 0; s < 4; ++s)
            if (const JVal* b = d.get(beds, SEASON_KEY[s])) {
                rd.bed[s][0] = audio_put(a, d.str(b, "ruined"));
                rd.bed[s][1] = audio_put(a, d.str(b, "restored"));
            }
        // its puzzles' sounds: the stinger at the solve, then the props' events
        for (const JVal* p = d.first(d.get(r, "puzzles")); p; p = d.next(p)) {
            if (p->type != J_OBJ) continue;
            if (a.puzzle_count >= AudioCues::PUZZLE_CAP) break;   // mm_tests counts them against the data
            AudioPuzzleDef& pd = a.puzzles[a.puzzle_count++];
            pd = AudioPuzzleDef{};
            pd.puzzle = fact_hash(p->key);
            pd.room = rd.room;
            pd.skip_ms = int32_t(d.num(p, "skip_if_stinger_within_ms", 0));
            if (*d.str(p, "stinger_event")) pd.stinger = fact_hash(d.str(p, "stinger_event"));
            else if (*d.str(p, "stinger") && d.get(p, "variants")) {
                // its OWN stinger (a bus, variants, a duck): read as the event "<puzzle id>.stinger"
                if (a.event_count >= AudioCues::EVENT_CAP) { std::snprintf(err, 256, "audio cues: too many events"); return false; }
                char id[96];
                std::snprintf(id, sizeof(id), "%s.stinger", p->key);
                pd.stinger = fact_hash(id);
                read_event(a.events[a.event_count++], p, pd.stinger);
            }
            for (const JVal* v = d.first(d.get(p, "sfx_events")); v && pd.nsfx < 4; v = d.next(v))
                if (v->type == J_STR && v->s[0]) pd.sfx[pd.nsfx++] = fact_hash(v->s);
        }
    }
    (void)err;
    return true;
}

// ---- CAPTIONS (captions.json, audio's): a caption per sound event --------------------------------
bool is_captions(const JDoc& d, const JVal* root) {
    const JVal* c = d.get(root, "captions");
    return c && c->type == J_OBJ && d.get(c, "events");
}

bool load_captions(Catalog& cat, const JDoc& d, const JVal* root, char* err) {
    AudioCues& a = cat.audio;
    const JVal* c = d.get(root, "captions");
    if (const JVal* ms = d.get(c, "default_ms")) {
        a.caption_ms[0] = int32_t(d.num(ms, "key", a.caption_ms[0]));
        a.caption_ms[1] = int32_t(d.num(ms, "detail", a.caption_ms[1]));
        a.caption_ms[2] = int32_t(d.num(ms, "hold", a.caption_ms[2]));
    }
    for (const JVal* e = d.first(d.get(c, "events")); e; e = d.next(e)) {
        if (e->type != J_OBJ) continue;
        if (a.caption_count >= AudioCues::CAPTION_CAP) { std::snprintf(err, 256, "captions: more than %d", AudioCues::CAPTION_CAP); return false; }
        AudioCaption& k = a.captions[a.caption_count++];
        k = AudioCaption{};
        k.event = fact_hash(e->key);
        const char* kind = d.str(e, "kind", "none");
        k.kind = int8_t(!std::strcmp(kind, "key") ? 0 : !std::strcmp(kind, "detail") ? 1 : -1);
        if (k.kind >= 0) k.text = audio_put(a, d.str(e, "text"));
        const JVal* h = d.get(e, "hold");
        k.hold = h && h->type == J_BOOL && h->b;
        k.ends = *d.str(e, "ends") ? fact_hash(d.str(e, "ends")) : 0;
    }
    return true;
}


} // namespace

int catalog_truncations(const char** first) {
    if (first) *first = g_truncated ? g_truncated_what[0] : "";
    return g_truncated;
}

void Catalog::clear() {
    item_count = curse_count = room_count = puzzle_count = fact_count = action_count = objective_count = 0;
    std::memset(fact_by_hash, 0, sizeof(fact_by_hash));
    facts_indexed = 0;
    audio.event_count = audio.room_count = audio.clip_count = audio.mix_state_count = audio.puzzle_count = audio.caption_count = 0;
    audio.restoration = AudioRestoration{};
    door_count = 0;
    voice.clear();
    audio.text.clear();
    text_used = 0;
    text.clear();
    names.clear();                                     // (its hash index too)
    conds.node_count = conds.kid_count = 0;
    ledger_default_names(ledger);
    start = Amounts{};
    refine_from = refine_to = -1;
    refine_rate = 0;
    hand_stack = 4;
    slot_colours[0] = slot_colours[1] = true;
    slot_colours[2] = false;
    clock = ClockRules{};
    spellbook.part_count = spellbook.spell_count = spellbook.dud_count = 0;
    note_count = ending_count = hand_count = musings_total = 0;
    look_count = looks_skipped = message_count = 0;
    pet_species_count = 0;
    for (int& n : pet_line_count) n = 0;
    for (auto& h : musing_hands) h[0] = 0;
    spell_start_count = 0;
    files_loaded = 0;
}

const AudioCues::Clip* AudioCues::clip(const char* name) const {
    for (int i = 0; i < clip_count; ++i) if (!std::strcmp(str(clips[i].name), name)) return &clips[i];
    return nullptr;
}

int32_t AudioCues::clip_duration_ms(const char* variant) const {
    for (int i = 0; i < clip_count; ++i)
        for (int k = 0; k < clips[i].nvar; ++k)
            if (!std::strcmp(str(clips[i].var[k]), variant)) return clips[i].dur_ms[k];
    return 0;
}

int Catalog::find_action_hash(uint32_t h) const {
    for (int i = 0; i < action_count; ++i) if (actions[i].hash == h) return i;
    return -1;
}

void Catalog::index_items() const {
    if (items_indexed > item_count) {                          // (the catalogue started again)
        std::memset(item_by_id, 0, sizeof(item_by_id));
        std::memset(item_by_book, 0, sizeof(item_by_book));
        items_indexed = 0;
    }
    for (; items_indexed < item_count; ++items_indexed) {
        const ItemDef& it = items[items_indexed];
        for (uint32_t s = fact_hash(it.id) & (ITEM_SLOTS - 1);; s = (s + 1) & (ITEM_SLOTS - 1))
            if (!item_by_id[s]) { item_by_id[s] = items_indexed + 1; break; }
        if (it.book_hash && it.primary)
            for (uint32_t s = it.book_hash & (ITEM_SLOTS - 1);; s = (s + 1) & (ITEM_SLOTS - 1))
                if (!item_by_book[s]) { item_by_book[s] = items_indexed + 1; break; }
    }
}
int Catalog::find_item(const char* id) const {
    if (!id) return -1;
    index_items();
    const uint32_t h = fact_hash(id);
    for (uint32_t s = h & (ITEM_SLOTS - 1); item_by_id[s]; s = (s + 1) & (ITEM_SLOTS - 1))
        if (!std::strcmp(items[item_by_id[s] - 1].id, id)) return item_by_id[s] - 1;
    // a book cut into volumes: its name means its primary volume (the one with its puzzles, else the first)
    for (uint32_t s = h & (ITEM_SLOTS - 1); item_by_book[s]; s = (s + 1) & (ITEM_SLOTS - 1))
        if (items[item_by_book[s] - 1].book_hash == h) return item_by_book[s] - 1;
    return -1;
}
int Catalog::find_item_name(int name_id) const {
    if (name_id < 0) return -1;
    for (int i = 0; i < item_count; ++i) if (items[i].name_id == name_id) return i;
    const uint32_t h = fact_hash(names.at(name_id));              // a book cut into volumes: its primary volume
    for (int i = 0; i < item_count; ++i) if (items[i].book_hash == h && items[i].primary) return i;
    return -1;
}
int Catalog::find_curse(const char* id) const {
    for (int i = 0; i < curse_count; ++i) if (!std::strcmp(curses[i].id, id)) return i;
    return -1;
}
int Catalog::find_room(const char* id) const {
    for (int i = 0; i < room_count; ++i) if (!std::strcmp(rooms[i].id, id)) return i;
    return -1;
}
int Catalog::find_room_name(int name_id) const {
    if (name_id < 0) return -1;
    for (int i = 0; i < room_count; ++i) if (rooms[i].name_id == name_id) return i;
    return -1;
}
int Catalog::find_puzzle_name(int name_id) const {
    if (name_id < 0) return -1;
    for (int i = 0; i < puzzle_count; ++i) if (puzzles[i].name_id == name_id) return i;
    return -1;
}
int Catalog::layout(LayoutRoom* out, int cap) const {
    int n = 0;
    for (int i = 0; i < room_count && n < cap; ++i) {
        LayoutRoom& l = out[n++];
        l = LayoutRoom{};
        l.room = i;
        l.nranges = rooms[i].nranges;
        for (int k = 0; k < l.nranges; ++k) l.ranges[k] = rooms[i].ranges[k];
        l.strata_mask = rooms[i].strata_mask;
        l.forbidden = (rooms[i].roles & ROLE_FORBIDDEN) != 0;
        l.special_store = rooms[i].special_store;
    }
    return n;
}
Destination item_destination(const Catalog& cat, const ItemDef& it) {
    LayoutRoom rooms[Catalog::ROOM_CAP];
    const int n = cat.layout(rooms, Catalog::ROOM_CAP);
    return item_destination(cat, it, rooms, n);
}
Destination item_destination(const Catalog& cat, const ItemDef& it, const LayoutRoom* rooms, int n) {
    Destination d = call_destination(it.call, rooms, n);
    if (it.home_room >= 0 && d.kind != DEST_FORBIDDEN && it.call.stratum != STRATUM_IV) {
        d.room = it.home_room;
        if (d.kind == DEST_UNKNOWN) { d.kind = call_is_oversize(it.call) ? DEST_OVERSIZE : DEST_SHELF; d.bay = call_is_oversize(it.call) ? BAY_OVERSIZE : it.call.stratum; }
    }
    // a Severed book's own Closed Stack when the data names it (rule 1's "first Forbidden room" is whichever loaded
    // first: the graybox's test vault, in the live catalogue)
    if (it.home_room >= 0 && (d.kind == DEST_FORBIDDEN || it.call.stratum == STRATUM_IV) && (cat.rooms[it.home_room].roles & ROLE_FORBIDDEN)) {
        d.kind = DEST_FORBIDDEN;
        d.room = it.home_room;
        d.bay = BAY_FORBIDDEN;
    }
    return d;
}

const Catalog::Hand* Catalog::hand_of(const char* hand) const {
    for (int i = 0; i < hand_count; ++i) if (!std::strcmp(hands[i].id, hand)) return &hands[i];
    return nullptr;
}
const char* Catalog::hand_label(const char* hand) const {
    const Hand* h = hand_of(hand);
    return h && h->label[0] ? h->label : "In the margin";
}
bool Catalog::is_musing_hand(const char* hand) const {
    for (const auto& h : musing_hands) if (h[0] && !std::strcmp(h, hand)) return true;
    return false;
}
int Catalog::find_ending_hash(uint32_t h) const {
    for (int i = 0; i < ending_count; ++i) if (endings[i].hash == h) return i;
    return -1;
}

void Catalog::index_facts() const {
    if (facts_indexed > fact_count) { std::memset(fact_by_hash, 0, sizeof(fact_by_hash)); facts_indexed = 0; }
    for (; facts_indexed < fact_count; ++facts_indexed)            // (in order: a hash's lowest index first, as the scan found it)
        for (uint32_t s = facts[facts_indexed].hash & (FACT_SLOTS - 1);; s = (s + 1) & (FACT_SLOTS - 1))
            if (!fact_by_hash[s]) { fact_by_hash[s] = facts_indexed + 1; break; }
}
int Catalog::find_fact(const char* id) const {
    if (!id) return -1;
    index_facts();
    // (a fact's hash is of its id as stored; an id longer than FactDef::id never matched the strcmp, nor this)
    const uint32_t h = fact_hash(id);
    for (uint32_t s = h & (FACT_SLOTS - 1); fact_by_hash[s]; s = (s + 1) & (FACT_SLOTS - 1)) {
        const int i = fact_by_hash[s] - 1;
        if (facts[i].hash == h && !std::strcmp(facts[i].id, id)) return i;
    }
    return -1;
}
int Catalog::find_fact_hash(uint32_t h) const {
    index_facts();
    for (uint32_t s = h & (FACT_SLOTS - 1); fact_by_hash[s]; s = (s + 1) & (FACT_SLOTS - 1))
        if (facts[fact_by_hash[s] - 1].hash == h) return fact_by_hash[s] - 1;
    return -1;
}

// "looks" (writing/look-texts.yaml via tools/import_writing.py): after puzzles and items, which they name
static bool load_looks(Catalog& cat, const JDoc& d, const JVal* v, char* err) {
    if (!v) return true;
    for (int kind = 0; kind < 2; ++kind) {
        for (const JVal* e = d.first(d.get(v, kind == 0 ? "puzzles" : "items")); e; e = d.next(e)) {
            const char* id = e->key ? e->key : "";
            int idx = -1;
            if (kind == 0) { const int nid = cat.names.find(id); idx = nid >= 0 ? cat.find_puzzle_name(nid) : -1; }
            else idx = cat.find_item(id);
            if (idx < 0) { ++cat.looks_skipped; continue; }
            if (cat.look_count >= Catalog::LOOK_CAP) { std::snprintf(err, 256, "looks: more than %d", Catalog::LOOK_CAP); return false; }
            Catalog::Look& L = cat.looks[cat.look_count++];
            L = Catalog::Look{};
            L.kind = uint8_t(kind);
            L.index = idx;
            copy(L.name, sizeof(L.name), d.str(e, "name"));
            copy(L.examine, sizeof(L.examine), d.str(e, "examine"));
            copy(L.done, sizeof(L.done), d.str(e, "examine_done"));
        }
    }
    auto prop = [&](const JVal* e, int kind, const char* key) {      // writing's dressing looks (props, props_by_room)
        if (cat.look_count >= Catalog::LOOK_CAP) return;
        Catalog::Look& L = cat.looks[cat.look_count++];
        L = Catalog::Look{};
        L.kind = uint8_t(kind);
        L.index = int32_t(fact_hash(key));
        copy(L.name, sizeof(L.name), d.str(e, "name"));
        copy(L.examine, sizeof(L.examine), d.str(e, "examine"));
    };
    for (const JVal* e = d.first(d.get(v, "props")); e; e = d.next(e)) if (e->key) prop(e, 2, e->key);
    for (const JVal* e = d.first(d.get(v, "cards")); e; e = d.next(e)) if (e->key) prop(e, 4, e->key);   // by object name
    for (const JVal* r = d.first(d.get(v, "props_by_room")); r; r = d.next(r))
        for (const JVal* e = d.first(r); e; e = d.next(e)) {
            if (!r->key || !e->key) continue;
            char k[96];
            std::snprintf(k, sizeof(k), "%s/%s", r->key, e->key);
            prop(e, 3, k);
        }
    for (const JVal* e = d.first(d.get(v, "messages")); e; e = d.next(e)) {
        if (!e->key || e->type != J_STR || cat.message_count >= Catalog::MESSAGE_CAP) continue;
        Catalog::Message& m = cat.messages[cat.message_count++];
        copy(m.key, sizeof(m.key), e->key);
        copy(m.text, sizeof(m.text), e->s);
    }
    return true;
}

// The load runs in PASSES over every file, each kind after what it refers to: economy and the
// fact registry; curses (their remedy hints are facts); rooms (facts' needed_in, books' rooms);
// items and books; puzzles.
static bool load_steps(Catalog& cat, const JDoc& d, const JVal* arr, char* err);
// (THE LOAD, TIMED: the lead's bliss_init profile, 2026-12-10: catalog_boot was nearly all of the boot's init. The JSON
//  parse's share, every pass's; catalog_load_all prints it with the passes' and the costliest files')
static double g_parse_ms = 0;
static double prof_ms(std::chrono::steady_clock::time_point a) {
    return double(std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - a).count()) / 1000.0;
}
// A DATA FILE, PARSED ONCE AND KEPT ACROSS THE PASSES (the lead, 2026-12-10: the 58 files, 34.9 MB of JSON, were parsed
// once a pass, seven times, ~1.0 s of the boot's 1.9 s catalogue in a Debug build). Its own arenas, sized by
// json_measure; freed after the last pass that reads it. Which passes read it is known from its root's keys once parsed:
// a pass whose keys the file does not have would read nothing from it (every loader below is a loop over its key's
// members), so the file is not visited then
// HOW MUCH PARSED DATA MAY BE HELD BETWEEN PASSES (a doc over it is freed and parsed again at its next pass). Measured on
// the house (native Debug, 2026-12-10; the catalogue's fingerprint the same in each): the old load parsed 406 times,
// 1895 ms. Holding every doc: 58 parses, 939 ms, but 58.5 MB held at the peak (in a browser the wasm heap never gives that
// back). Holding none (0): 122 parses -- the room books twice, at pass 0 and at pass 3 -- 1071 ms, and no more than one
// file's arenas (~2 MB) at a time, as before. 0 it is: 87 % of the saving for none of the memory
static constexpr size_t CATALOG_DOC_BUDGET = 0;
struct KeptDoc {
    std::vector<JVal> vals;
    std::vector<char> strs;
    JDoc d;
    bool live = false, counted = false;     // parsed now; its bytes counted against the budget (kept for a later pass)
    size_t bytes = 0;
    void free_() { std::vector<JVal>().swap(vals); std::vector<char>().swap(strs); d = JDoc{}; live = counted = false; bytes = 0; }
};
static bool parse_kept(KeptDoc& k, const DataFile& f, char* err) {
    const auto tp = std::chrono::steady_clock::now();
    int32_t nv = 0, ns = 0;
    json_measure(f.text, f.len, &nv, &ns);
    k.vals.resize(size_t(nv > 0 ? nv : 1));
    k.strs.resize(size_t(ns > 0 ? ns : 1));
    k.d = JDoc{};
    k.d.vals = k.vals.data(); k.d.cap = int32_t(k.vals.size());
    k.d.strs = k.strs.data(); k.d.str_cap = int32_t(k.strs.size());
    k.bytes = k.vals.size() * sizeof(JVal) + k.strs.size();
    const bool ok = json_parse(k.d, f.text, f.len);
    g_parse_ms += prof_ms(tp);
    if (!ok) { std::snprintf(err, 256, "json: %s", k.d.error); k.free_(); return false; }
    if (!k.d.at(k.d.root) || k.d.at(k.d.root)->type != J_OBJ) { std::snprintf(err, 256, "a data file is a JSON object"); k.free_(); return false; }
    k.live = true;
    return true;
}
// the passes a file's root keys are read in (bit p: pass p); pass 0 reads every file
static uint8_t passes_wanted(const JDoc& d) {
    const JVal* root = d.at(d.root);
    if (is_audio_cues(d, root) || is_captions(d, root)) return 1;
    static const char* const KEYS[7][7] = {
        { "economy", "facts", "calendar", "spell_parts", "wheel", "pet" },
        { "curses", "spells", "spell_duds", "runs", "spell_start", nullptr },
        { "rooms", nullptr }, { "room_rules", "items", "books", nullptr },
        { "puzzles", "doors", "uses", "recipes", "objectives", "labels", "voice_lines" },
        { "looks", "voice_rules", nullptr }, { "steps", nullptr } };
    uint8_t m = 1;
    for (int p = 1; p < 7; ++p)
        for (int k = 0; k < 7 && KEYS[p][k]; ++k) if (d.get(root, KEYS[p][k])) { m |= uint8_t(1u << p); break; }
    return m;
}
static bool load_pass_doc(Catalog& cat, const JDoc& d, int pass, char* err) {
    const JVal* root = d.at(d.root);
    // a file the catalogue does not own is recognised by its schema and read by its own reader
    if (is_audio_cues(d, root)) return pass == 0 ? load_audio_cues(cat, d, root, err) : true;
    if (is_captions(d, root)) return pass == 0 ? load_captions(cat, d, root, err) : true;
    switch (pass) {
    case 0: return load_economy(cat, d, d.get(root, "economy"), err) && load_facts(cat, d, d.get(root, "facts"), err) &&
                   load_calendar(cat, d, d.get(root, "calendar"), err) && load_spell_parts(cat, d, d.get(root, "spell_parts"), err) &&
                   load_wheel(cat, d, d.get(root, "wheel"), err) && load_pet(cat, d, d.get(root, "pet"), err);
    case 1: {
        if (!load_curses(cat, d, d.get(root, "curses"), err) || !load_spells(cat, d, d.get(root, "spells"), err) ||
            !load_spell_duds(cat, d, d.get(root, "spell_duds"), err)) return false;
        if (const JVal* rs = d.get(root, "runs")) cat.run_set_seed = uint32_t(d.num(rs, "set_seed", 1925));
        for (const JVal* v = d.first(d.get(root, "spell_start")); v; v = d.next(v)) {
            if (v->type != J_STR || cat.spell_start_count >= 16) { std::snprintf(err, 256, "spell_start: at most 16 ids"); return false; }
            cat.spell_start[cat.spell_start_count++] = fact_hash(v->s);
        }
        return true;
    }
    case 2: return load_rooms(cat, d, d.get(root, "rooms"), err);
    case 3: return load_room_rules(cat, d, d.get(root, "room_rules"), err) &&
                   load_items(cat, d, d.get(root, "items"), false, err) && load_items(cat, d, d.get(root, "books"), true, err);
    case 4: return load_puzzles(cat, d, d.get(root, "puzzles"), err) && load_doors(cat, d, d.get(root, "doors"), err) &&
                   load_actions(cat, d, d.get(root, "uses"), ACT_USE, err) &&
                   load_actions(cat, d, d.get(root, "recipes"), ACT_RECIPE, err) &&
                   load_objectives(cat, d, d.get(root, "objectives"), err) &&
                   load_case_labels(cat, d, root, err) && load_voice_lines(cat, d, d.get(root, "voice_lines"), err);
    case 5: return load_looks(cat, d, d.get(root, "looks"), err) && load_voice_rules(cat, d, d.get(root, "voice_rules"), err);
    case 6: return load_steps(cat, d, d.get(root, "steps"), err);
    }
    return true;
}

// THE NEXT STEPS (facts.json "steps", from writing/facts.yaml `puzzles:`): after the puzzles. A puzzle the data does not
// have, or a fact it does not, is passed over (the importer notes it): writing may run ahead of the rooms
static bool load_steps(Catalog& cat, const JDoc& d, const JVal* arr, char* err) {
    (void)err;
    for (const JVal* c = d.first(arr); c; c = d.next(c)) {
        const int nid = cat.names.find(d.str(c, "puzzle"));
        const int pi = nid >= 0 ? cat.find_puzzle_name(nid) : -1;
        if (pi < 0) continue;
        PuzzleDef& pz = cat.puzzles[pi];
        pz.step_count = 0;
        for (const JVal* s = d.first(d.get(c, "steps")); s && pz.step_count < PuzzleDef::STEP_CAP; s = d.next(s)) {
            const int k = pz.step_count++;
            int32_t nl = 0;
            pz.step_line[k] = store_text(cat, d.str(s, "line", ""), &nl);
            pz.step_done[k] = *d.str(s, "done", "") ? store_text(cat, d.str(s, "done", ""), &nl) : -1;
            int nn = 0;
            for (int q = 0; q < 3; ++q) pz.step_needs[k][q] = -1;
            for (const JVal* f = d.first(d.get(s, "needs")); f && nn < 3; f = d.next(f))
                if (f->type == J_STR) {
                    const int fi = cat.find_fact(f->s);
                    if (fi >= 0) pz.step_needs[k][nn++] = fi;
                    else if (cat.unresolved_count < Catalog::UNRESOLVED_CAP)
                        std::snprintf(cat.unresolved[cat.unresolved_count++], 120, "%s step %d needs fact %s", pz.id, k + 1, f->s);
                }
            int nb = 0;
            for (int q = 0; q < 6; ++q) pz.step_books[k][q] = -1;
            for (const JVal* f = d.first(d.get(s, "books")); f && nb < 6; f = d.next(f))
                if (f->type == J_STR) {
                    const int ii = cat.find_item(f->s);
                    if (ii >= 0) pz.step_books[k][nb++] = ii;
                    else if (cat.unresolved_count < Catalog::UNRESOLVED_CAP)
                        std::snprintf(cat.unresolved[cat.unresolved_count++], 120, "%s step %d books item %s", pz.id, k + 1, f->s);
                }
        }
    }
    return true;
}

static bool resolve_fact_rooms(Catalog& cat, int from, char* err) {
    for (int i = from; i < cat.fact_count; ++i) {
        const char* r = g_fact_room[i];
        if (!*r) continue;
        cat.facts[i].needed_in = cat.find_room(r);
        if (cat.facts[i].needed_in < 0) { std::snprintf(err, 256, "fact %s: needed_in names no room (\"%s\")", cat.facts[i].id, r); return false; }
    }
    return true;
}

bool catalog_load_json(Catalog& cat, const char* text, int32_t len, char* err) {
    DataFile f{ "data", text, len };
    return catalog_load_all(cat, &f, 1, err);
}

bool catalog_load_all(Catalog& cat, const DataFile* files, int n, char* err) {
    err[0] = 0;
    const int facts_before = cat.fact_count;
    for (int i = facts_before; i < Catalog::FACT_CAP; ++i) g_fact_room[i][0] = 0;
    g_parse_ms = 0;
    double pass_ms[7] = {};
    std::vector<double> file_ms(size_t(n > 0 ? n : 0), 0.0);
    const auto t_all = std::chrono::steady_clock::now();
    std::vector<KeptDoc> docs(size_t(n > 0 ? n : 0));
    std::vector<uint8_t> wanted(size_t(n > 0 ? n : 0), 0x7F);
    size_t kept = 0, kept_peak = 0;
    int parses = 0;
    for (int pass = 0; pass < 7; ++pass) {
        const auto t_pass = std::chrono::steady_clock::now();
        for (int i = 0; i < n; ++i) {
            if (!(wanted[size_t(i)] >> pass & 1u)) continue;              // nothing of this pass in it
            const auto t_file = std::chrono::steady_clock::now();
            KeptDoc& k = docs[size_t(i)];
            bool ok = k.live;
            if (!ok) { ok = parse_kept(k, files[i], err); ++parses; }
            if (ok) {
                if (pass == 0) wanted[size_t(i)] = passes_wanted(k.d);
                ok = load_pass_doc(cat, k.d, pass, err);
            }
            file_ms[size_t(i)] += prof_ms(t_file);
            if (k.live) {
                // kept for its next pass while the budget holds (else freed, and parsed again then); freed after its last
                const bool later = (wanted[size_t(i)] >> (pass + 1)) != 0;
                if (!later || (!k.counted && kept + k.bytes > CATALOG_DOC_BUDGET)) { if (k.counted) kept -= k.bytes; k.free_(); }
                else if (!k.counted) { kept += k.bytes; k.counted = true; if (kept > kept_peak) kept_peak = kept; }
            }
            if (!ok) {
                char tmp[256];
                std::snprintf(tmp, sizeof(tmp), "%s: %s", files[i].name, err);
                std::snprintf(err, 256, "%s", tmp);
                return false;
            }
        }
        if (pass == 2 && !resolve_fact_rooms(cat, facts_before, err)) return false;
        pass_ms[pass] = prof_ms(t_pass);
    }
    if (const double total = prof_ms(t_all); total > 200.0) {     // (the house's load; a test's small data says nothing)
        size_t bytes = 0;
        for (int i = 0; i < n; ++i) bytes += size_t(files[i].len);
        std::printf("[mm] init: catalog_load_all %.0f ms over %d files (%zu KB), %d parses: parse %.0f ms, reading %.0f ms;"
                    " passes %.0f %.0f %.0f %.0f %.0f %.0f %.0f; parsed docs held between passes, peak %.1f MB\n", total, n,
                    bytes / 1024, parses, g_parse_ms, total - g_parse_ms,
                    pass_ms[0], pass_ms[1], pass_ms[2], pass_ms[3], pass_ms[4], pass_ms[5], pass_ms[6], double(kept_peak) / 1048576.0);
        std::vector<int> order;
        for (int i = 0; i < n; ++i) order.push_back(i);
        for (size_t a = 0; a < order.size(); ++a)
            for (size_t b = a + 1; b < order.size(); ++b)
                if (file_ms[size_t(order[b])] > file_ms[size_t(order[a])]) std::swap(order[a], order[b]);
        char line[512]; int m = std::snprintf(line, sizeof(line), "[mm] init: costliest files --");
        for (size_t k = 0; k < order.size() && k < 6 && m < int(sizeof(line)); ++k)
            m += std::snprintf(line + m, sizeof(line) - size_t(m), "%s %s %.0f ms (%u KB)", k ? "," : "", files[order[k]].name,
                               file_ms[size_t(order[k])], unsigned(files[order[k]].len / 1024));
        std::printf("%s\n", line);
    }
    // an upgrade that teaches names a spell (an ability) the data has, by now
    const SpellBook& sb = cat.spellbook;
    for (int i = 0; i < sb.spell_count; ++i)
        for (int k = 0; k < sb.spells[i].upgrade_count; ++k)
            if (sb.spells[i].upgrades[k].teaches && sb.find_spell_hash(sb.spells[i].upgrades[k].teaches) < 0) {
                std::snprintf(err, 256, "upgrade %s: teaches no spell the data has", sb.spells[i].upgrades[k].id);
                return false;
            }
    cat.files_loaded += n;
    return true;
}

// ---- puzzles ----------------------------------------------------------------------------
int puzzles_step(const Catalog& cat, const Facts& f, uint32_t* solved, int words, int* out, int cap) {
    int total = 0;
    for (int pass = 0; pass < 8; ++pass) {
        int this_pass = 0;
        for (int i = 0; i < cat.puzzle_count && (i >> 5) < words; ++i) {
            if (bit_get(solved, i)) continue;
            if (!cond_eval(cat.conds, cat.puzzles[i].when, f)) continue;
            bit_set(solved, i);
            if (total < cap && out) out[total] = i;
            ++total;
            ++this_pass;
        }
        if (!this_pass) break;
    }
    return total;
}

// ---- objectives -------------------------------------------------------------------------
int objective_first_open(const Catalog& cat, const int32_t* done, int cap) {
    for (int i = 0; i < cat.objective_count; ++i) {
        bool d = false;
        for (int k = 0; k < cap && !d; ++k) d = uint32_t(done[k]) == cat.objectives[i].hash;
        if (!d) return i;
    }
    return -1;
}
int objectives_advance(const Catalog& cat, const Facts& f, int32_t* done, int cap, int* out, int max) {
    int n = 0;
    while (n < max) {
        const int i = objective_first_open(cat, done, cap);
        if (i < 0 || !cond_eval(cat.conds, cat.objectives[i].when, f)) break;
        int k = 0;
        while (k < cap && done[k]) ++k;
        if (k >= cap) break;                                // (full: nothing more is recorded)
        done[k] = int32_t(cat.objectives[i].hash);
        if (out) out[n] = i;
        ++n;
    }
    return n;
}

// ---- rooms ------------------------------------------------------------------------------
int32_t room_restoration_pct(int correct, int total) {
    if (total <= 0) return 100;
    if (correct < 0) correct = 0;
    if (correct > total) correct = total;
    return int32_t(int64_t(correct) * 100 / total);
}

uint32_t room_milestones_reached(uint32_t had, int32_t pct) {
    uint32_t now = 0;
    if (pct >= 25) now |= 1;
    if (pct >= 50) now |= 2;
    if (pct >= 75) now |= 4;
    if (pct >= 100) now |= 8;
    return now & ~had;
}

int32_t room_milestone_renown(const RoomDef& r, uint32_t bits) {
    int32_t s = 0;
    for (int i = 0; i < 4; ++i) if (bits >> i & 1u) s += r.renown_per_milestone[i];
    return s;
}

// ---- Forbidden ----------------------------------------------------------------------------
GrabVerdict forbidden_grab(ForbidKind k, bool unlocked) {
    return (k == FB_HEAVY && !unlocked) ? GRAB_REFUSED_HEAVY : GRAB_OK;
}
bool forbidden_hot_drops(ForbidKind k, bool unlocked, int32_t held_ticks, int32_t hz) {
    if (k != FB_HOT || unlocked) return false;
    const int32_t limit = (FORBIDDEN_HOT_MS * (hz > 0 ? hz : 10) + 999) / 1000;
    return held_ticks >= limit;
}
bool forbidden_returns(ForbidKind k, bool unlocked, bool placed_in_its_room) {
    return k == FB_RECURSIVE && !unlocked && !placed_in_its_room;
}
bool forbid_parse(const char* s, ForbidKind* out) {
    if (!std::strcmp(s, "hot")) { *out = FB_HOT; return true; }
    if (!std::strcmp(s, "heavy")) { *out = FB_HEAVY; return true; }
    if (!std::strcmp(s, "recursive")) { *out = FB_RECURSIVE; return true; }
    return false;
}

} // namespace mm
