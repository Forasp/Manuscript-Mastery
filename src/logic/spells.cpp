#include "spells.h"

#include <cstring>

namespace mm {

namespace {
bool has(const int32_t* s, int cap, uint32_t h) {
    for (int i = 0; i < cap; ++i) if (uint32_t(s[i]) == h) return true;
    return false;
}
bool add(int32_t* s, int cap, uint32_t h) {
    if (!h || has(s, cap, h)) return false;
    for (int i = 0; i < cap; ++i) if (!s[i]) { s[i] = int32_t(h); return true; }
    return false;
}
} // namespace

bool spell_effect_parse(const char* s, SpellEffect* out) {
    static const struct { const char* n; SpellEffect e; } T[] = {
        { "beckon", SE_BECKON }, { "levitate", SE_LEVITATE }, { "recall", SE_RECALL }, { "kindle", SE_KINDLE },
        { "mend", SE_MEND }, { "fasten", SE_FASTEN }, { "gleam", SE_GLEAM }, { "sift", SE_SIFT },
        { "gather", SE_GATHER }, { "hoist", SE_HOIST }, { "settle", SE_SETTLE }, { "douse", SE_DOUSE },
        { "unveil", SE_UNVEIL }, { "ward", SE_WARD }, { "novel", SE_NOVEL }, { "fetch", SE_FETCH }, { "nose", SE_NOSE },
        { "mouse", SE_MOUSE }, { "change", SE_CHANGE }, { "satchel", SE_SATCHEL }, { "mark", SE_MARK } };
    for (const auto& t : T) if (s && !std::strcmp(s, t.n)) { *out = t.e; return true; }
    return false;
}

int SpellBook::find_part(const char* id) const {
    for (int i = 0; i < part_count; ++i) if (!std::strcmp(parts[i].id, id)) return i;
    return -1;
}
int SpellBook::find_part_hash(uint32_t h) const {
    for (int i = 0; i < part_count; ++i) if (parts[i].hash == h) return i;
    return -1;
}
int SpellBook::find_spell(const char* id) const {
    for (int i = 0; i < spell_count; ++i) if (!std::strcmp(spells[i].id, id)) return i;
    return -1;
}
int SpellBook::find_dud(uint32_t verb, uint32_t object) const {
    for (int i = 0; i < dud_count; ++i)
        if (duds[i].verb >= 0 && duds[i].object >= 0 && parts[duds[i].verb].hash == verb && parts[duds[i].object].hash == object) return i;
    return -1;
}
int SpellBook::find_spell_hash(uint32_t h) const {
    for (int i = 0; i < spell_count; ++i) if (spells[i].hash == h) return i;
    return -1;
}

bool spells_knows_part(const SpellView& v, uint32_t p) { return has(v.parts, v.parts_cap, p); }
bool spells_learn_part(SpellView& v, uint32_t p) { return add(v.parts, v.parts_cap, p); }
bool spells_knows(const SpellView& v, uint32_t s) { return has(v.spells, v.spells_cap, s); }

int spells_compose(const SpellBook& b, SpellView& v, uint32_t verb, uint32_t object, bool* new_out) {
    if (new_out) *new_out = false;
    if (!spells_knows_part(v, verb) || !spells_knows_part(v, object)) return -1;
    for (int i = 0; i < b.spell_count; ++i) {
        const SpellDef& s = b.spells[i];
        if (s.verb < 0 || s.object < 0) continue;
        if (b.parts[s.verb].hash != verb || b.parts[s.object].hash != object) continue;
        const bool fresh = add(v.spells, v.spells_cap, s.hash);
        if (new_out) *new_out = fresh;
        return i;
    }
    return -1;
}

SpellParams spells_params(const SpellDef& s, const SpellView& v) {
    SpellParams p = s.base;
    for (int i = 0; i < s.upgrade_count; ++i) {               // tree order: later steps win
        const SpellUpgrade& u = s.upgrades[i];
        if (!has(v.upgrades, v.upgrades_cap, u.hash)) continue;
        if (u.range >= 0) p.range = u.range;
        if (u.duration >= 0) p.duration = u.duration;
        if (u.count >= 0) p.count = u.count;
        if (u.speed >= 0) p.speed = u.speed;
        if (u.major >= 0) p.major = u.major;
        if (u.has_cast_cost) p.cost = u.cast_cost;
    }
    return p;
}

UpgradeVerdict spells_can_upgrade(const SpellDef& s, const SpellView& v, int k) {
    if (k < 0 || k >= s.upgrade_count) return UP_NO_SUCH;
    if (!spells_knows(v, s.hash)) return UP_UNKNOWN_SPELL;
    const SpellUpgrade& u = s.upgrades[k];
    if (has(v.upgrades, v.upgrades_cap, u.hash)) return UP_OWNED;
    for (int r : u.needs)
        if (r >= 0 && r < s.upgrade_count && !has(v.upgrades, v.upgrades_cap, s.upgrades[r].hash)) return UP_NEEDS;
    return UP_OK;
}

bool spells_record_upgrade(SpellView& v, const SpellUpgrade& u) { return add(v.upgrades, v.upgrades_cap, u.hash); }

void spells_collate(SpellView& into, const SpellView& from) {
    for (int i = 0; i < from.parts_cap; ++i) if (from.parts[i]) add(into.parts, into.parts_cap, uint32_t(from.parts[i]));
    for (int i = 0; i < from.spells_cap; ++i) if (from.spells[i]) add(into.spells, into.spells_cap, uint32_t(from.spells[i]));
    for (int i = 0; i < from.upgrades_cap; ++i) if (from.upgrades[i]) add(into.upgrades, into.upgrades_cap, uint32_t(from.upgrades[i]));
}

} // namespace mm
