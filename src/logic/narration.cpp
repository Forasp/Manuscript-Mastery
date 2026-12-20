#include "narration.h"
#include "catalog.h"
#include "json.h"

#include <algorithm>
#include <cstdio>
#include <cstring>

namespace mm {

// ---- the data ----------------------------------------------------------------------------------------------------
int VoiceData::find_line(const char* id) const { const auto i = line_by_id.find(id ? id : ""); return i == line_by_id.end() ? -1 : i->second; }
int VoiceData::find_line_hash(uint32_t hash) const {
    for (size_t i = 0; i < lines.size(); ++i) if (lines[i].hash == hash) return int(i);
    return -1;
}
int VoiceData::group_of_line(int line) const {
    for (size_t i = 0; i < lines.size(); ++i) if (lines[i].second == line) { line = int(i); break; }
    for (size_t g = 0; g < groups.size(); ++g) for (const VoiceUse& u : groups[g].uses) if (u.line == line) return int(g);
    return -1;
}
int VoiceData::find_group(const char* id) const {
    for (size_t i = 0; i < groups.size(); ++i) if (groups[i].id == (id ? id : "")) return int(i);
    return -1;
}

namespace {
// "<book>.v12" is a volume of <book>
std::string book_of(const char* item) {
    std::string s(item);
    const size_t p = s.rfind(".v");
    if (p != std::string::npos && p + 2 < s.size() && s.find_first_not_of("0123456789", p + 2) == std::string::npos) s.resize(p);
    return s;
}
bool volume_of(const char* item, const std::string& book) {        // the same, asked of one book (no string made: 32,000 items)
    if (std::strncmp(item, book.c_str(), book.size())) return false;
    const char* r = item + book.size();
    if (!*r) return true;
    if (r[0] != '.' || r[1] != 'v' || !r[2]) return false;
    for (r += 2; *r; ++r) if (*r < '0' || *r > '9') return false;
    return true;
}
bool strings(const JDoc& d, const JVal* arr, std::vector<std::string>& out) {
    for (const JVal* s = d.first(arr); s; s = d.next(s)) {
        if (s->type != J_STR) return false;
        out.push_back(s->s);
    }
    return true;
}
bool use_of(Catalog& cat, const JDoc& d, const JVal* u, VoiceUse& out, const char* where, char* err) {
    const char* id = u->type == J_STR ? u->s : d.str(u, "line");
    out.line = cat.voice.find_line(id);
    if (out.line < 0) { std::snprintf(err, 256, "voice: %s names no line \"%s\"", where, id); return false; }
    if (u->type == J_STR) return true;
    out.later = d.flag(u, "later", false);
    if (const JVal* w = d.get(u, "when")) {
        char cerr[128];
        out.when = cond_compile(cat.conds, cat.names, cat.ledger, d, w, cerr);
        if (out.when < 0) { std::snprintf(err, 256, "voice: %s: %s", id, cerr); return false; }
    }
    if (const char* r = d.str(u, "open"); *r) {
        out.open_room = cat.find_room(r);
        if (out.open_room < 0) { std::snprintf(err, 256, "voice: %s: no room \"%s\"", id, r); return false; }
    }
    for (int k = 0; k < 2; ++k) {
        const char* key = k ? "not_found" : "found";
        const char* it = d.str(u, key);
        if (!*it) continue;
        const int i = cat.find_item(it);
        if (i < 0) { std::snprintf(err, 256, "voice: %s: %s names no item \"%s\"", id, key, it); return false; }
        (k ? out.not_found : out.found) = i;
    }
    std::vector<std::string> books;
    if (!strings(d, d.get(u, "books"), books)) return false;
    out.of_books = !books.empty();
    for (int i = 0; out.of_books && i < cat.item_count; ++i)
        for (const std::string& b : books) if (volume_of(cat.items[i].id, b)) { out.items.push_back(i); break; }
    if (out.of_books && out.items.empty()) { std::snprintf(err, 256, "voice: %s: none of its books is there (%s)", id, books[0].c_str()); return false; }
    return true;
}
} // namespace

bool load_voice_lines(Catalog& cat, const JDoc& d, const JVal* v, char* err) {
    if (!v) return true;
    VoiceData& vd = cat.voice;
    for (const JVal* l = d.first(d.get(v, "lines")); l; l = d.next(l)) {
        VoiceLine x;
        x.id = d.str(l, "id");
        x.hash = fact_hash(x.id.c_str());
        x.ms = int32_t(d.num(l, "ms", 0));
        for (const JVal* c = d.first(d.get(l, "captions")); c; c = d.next(c)) {
            const JVal* a = d.first(c);
            const JVal* b = a ? d.next(a) : nullptr;
            if (!a || !b || a->type != J_NUM || b->type != J_STR) { std::snprintf(err, 256, "voice: %s: a caption is [ms, text]", x.id.c_str()); return false; }
            x.cues.push_back({ int32_t(a->milli / 1000), b->s });
        }
        if (x.id.empty() || x.ms <= 0 || x.cues.empty() || !vd.line_by_id.emplace(x.id, int32_t(vd.lines.size())).second) {
            std::snprintf(err, 256, "voice: line \"%s\" has no length or captions, or is there twice", x.id.c_str());
            return false;
        }
        vd.lines.push_back(std::move(x));
    }
    for (const JVal* l = d.first(d.get(v, "lines")); l; l = d.next(l))
        if (const char* s = d.str(l, "second"); *s) {
            const int a = vd.find_line(d.str(l, "id")), b = vd.find_line(s);
            if (b < 0) { std::snprintf(err, 256, "voice: %s: no second version \"%s\"", d.str(l, "id"), s); return false; }
            vd.lines[size_t(a)].second = b;
        }
    std::unordered_map<std::string, int> by_book;
    for (const JVal* w = d.first(d.get(v, "works")); w; w = d.next(w)) {
        VoiceGroup g;
        g.id = d.str(w, "id");
        g.kind = VOICE_WORK;
        for (const JVal* u = d.first(d.get(w, "lines")); u; u = d.next(u)) {
            VoiceUse x;
            if (!use_of(cat, d, u, x, g.id.c_str(), err)) return false;
            g.uses.push_back(std::move(x));
        }
        std::vector<std::string> books;
        strings(d, d.get(w, "books"), books);
        for (const std::string& b : books) by_book[b] = int(vd.groups.size());
        vd.groups.push_back(std::move(g));
    }
    vd.item_group.assign(size_t(cat.item_count), int16_t(-1));
    for (int i = 0; i < cat.item_count; ++i)
        if (const auto f = by_book.find(book_of(cat.items[i].id)); f != by_book.end()) vd.item_group[size_t(i)] = int16_t(f->second);
    return true;
}

bool load_voice_rules(Catalog& cat, const JDoc& d, const JVal* v, char* err) {
    if (!v) return true;
    VoiceData& vd = cat.voice;
    if (const JVal* t = d.get(v, "timing")) {
        struct { const char* k; int32_t* p; } T[] = { { "follow_ms", &vd.t.follow_ms }, { "quiet_ms", &vd.t.quiet_ms }, { "calm_ms", &vd.t.calm_ms },
            { "read_ms", &vd.t.read_ms }, { "away_ms", &vd.t.away_ms }, { "hush_ms", &vd.t.hush_ms }, { "puzzle_ms", &vd.t.puzzle_ms },
            { "held_max_ms", &vd.t.held_max_ms }, { "fade_ms", &vd.t.fade_ms }, { "spot_gap_ms", &vd.t.spot_gap_ms } };
        for (auto& x : T) *x.p = int32_t(d.num(t, x.k, *x.p));
    }
    vd.queue = int32_t(d.num(v, "queue", vd.queue));
    vd.shelving = d.flag(v, "shelving_after_quiet", true);
    vd.on_by_default = d.flag(v, "on_by_default", true);
    vd.turning_waits = d.flag(v, "turning_waits", true);
    vd.turning_waits_max_ms = int32_t(d.num(v, "turning_waits_max_ms", vd.turning_waits_max_ms));
    std::vector<std::string> names;
    if (!strings(d, d.get(v, "quiet_rooms"), names)) return false;
    for (const std::string& r : names) {
        const int ri = cat.find_room(r.c_str());
        if (ri < 0) { std::snprintf(err, 256, "voice: no quiet room \"%s\"", r.c_str()); return false; }
        vd.quiet_rooms.push_back(ri);
    }
    names.clear();
    strings(d, d.get(v, "quiet_books"), names);
    for (const std::string& b : names) {
        int n = 0;
        for (int i = 0; i < cat.item_count; ++i)
            if (volume_of(cat.items[i].id, b)) { vd.item_group[size_t(i)] = int16_t(-2); ++n; }
        if (!n) { std::snprintf(err, 256, "voice: no quiet book \"%s\"", b.c_str()); return false; }
    }
    for (int k = 0; k < 2; ++k)
        for (const JVal* p = d.first(d.get(v, k ? "events" : "places")); p; p = d.next(p)) {
            VoiceGroup g;
            g.id = d.str(p, "id");
            g.kind = k ? VOICE_EVENT : VOICE_PLACE;
            if (const char* r = d.str(p, "room"); *r) {
                g.room = cat.find_room(r);
                if (g.room < 0) { std::snprintf(err, 256, "voice: %s: no room \"%s\"", g.id.c_str(), r); return false; }
            }
            strings(d, d.get(p, "near"), g.near_);
            g.entrance = d.flag(p, "entrance", false);
            g.radius_mm = int32_t(d.num(p, "radius_mm", g.radius_mm));
            g.height_mm = int32_t(d.num(p, "height_mm", g.height_mm));
            g.from_above_mm = int32_t(d.num(p, "from_above_mm", 0));
            g.dwell_ms = int32_t(d.num(p, "dwell_ms", 0));
            g.settle_ms = int32_t(d.num(p, "settle_ms", 0));
            g.delay_ms = int32_t(d.num(p, "delay_ms", 0));
            g.use_of = d.str(p, "use_of");
            g.ending = d.flag(p, "ending", false);
            g.first = d.flag(p, "first", false);
            const char* tn = d.str(p, "turn");
            g.turn = !*tn ? TURN_ANY : !std::strcmp(tn, "first") ? TURN_FIRST : !std::strcmp(tn, "green") ? TURN_GREEN : TURN_TOGETHER;
            if (const JVal* w = d.get(p, k ? "becomes" : "when")) {
                char cerr[128];
                g.when = cond_compile(cat.conds, cat.names, cat.ledger, d, w, cerr);
                if (g.when < 0) { std::snprintf(err, 256, "voice: %s: %s", g.id.c_str(), cerr); return false; }
            }
            if (const char* it = d.str(p, "set_down"); *it) {
                g.set_down = cat.find_item(it);
                if (g.set_down < 0) { std::snprintf(err, 256, "voice: %s: no item \"%s\"", g.id.c_str(), it); return false; }
            }
            if (k ? (g.when < 0 && g.use_of.empty() && g.set_down < 0) : (g.room < 0 || g.near_.empty() != g.entrance)) {
                std::snprintf(err, 256, "voice: %s: %s", g.id.c_str(), k ? "an event becomes, is a use_of or a set_down" : "a place has a room, and something near or is its entrance");
                return false;
            }
            for (const JVal* u = d.first(d.get(p, "lines")); u; u = d.next(u)) {
                VoiceUse x;
                if (!use_of(cat, d, u, x, g.id.c_str(), err)) return false;
                g.uses.push_back(std::move(x));
            }
            vd.groups.push_back(std::move(g));
        }
    return true;
}

// ---- which line --------------------------------------------------------------------------------------------------
bool Narration::was_heard(const VoiceLine& l, const NarrationWorld& w) const {
    const uint32_t h2 = l.second >= 0 ? d_.lines[size_t(l.second)].hash : 0;
    if (w.heard(l.hash) || (h2 && w.heard(h2))) return true;
    for (uint32_t h : heard_) if (h == l.hash || (h2 && h == h2)) return true;
    return false;
}
bool Narration::gates(const VoiceUse& u, int visits, bool before, const NarrationWorld& w) const {
    if (u.later && visits < 2 && !before) return false;
    if (u.when >= 0 && !w.cond(u.when)) return false;
    if (u.open_room >= 0 && !w.room_seen(u.open_room)) return false;
    if (u.found >= 0 && !w.item_found(u.found)) return false;
    if (u.not_found >= 0 && w.item_found(u.not_found)) return false;
    return true;
}
int Narration::pick(int group, int item, int visits, const NarrationWorld& w) const {
    if (group < 0 || group >= int(d_.groups.size())) return -1;
    const VoiceGroup& g = d_.groups[size_t(group)];
    if (g.turn != TURN_ANY && g.turn != w.turn()) return -1;
    int plain = -1;
    bool before = begun(group, w);                     // an earlier line of it has been heard, or its room's own
    for (const VoiceUse& u : g.uses) {
        const VoiceLine& l = d_.lines[size_t(u.line)];
        if (was_heard(l, w)) { before = true; continue; }
        if (waits(u.line)) continue;
        if (std::find(failed_.begin(), failed_.end(), u.line) != failed_.end()) continue;
        if (!gates(u, visits, before, w)) continue;
        if (u.of_books) {                              // the line of this very volume goes before the work's others
            if (std::binary_search(u.items.begin(), u.items.end(), item)) return u.line;
            continue;
        }
        if (plain < 0) plain = u.line;
    }
    return plain;
}

bool Narration::any_heard(const VoiceGroup& g, const NarrationWorld& w) const {
    return std::any_of(g.uses.begin(), g.uses.end(), [&](const VoiceUse& u) { return was_heard(d_.lines[size_t(u.line)], w); });
}
int Narration::entrance_of(int group) const {
    const VoiceGroup& g = d_.groups[size_t(group)];
    if (g.kind == VOICE_PLACE && !g.entrance)
        for (size_t e = 0; e < d_.groups.size(); ++e) if (d_.groups[e].entrance && d_.groups[e].room == g.room) return int(e);
    return -1;
}
bool Narration::begun(int group, const NarrationWorld& w) const {
    const int e = entrance_of(group);
    return e >= 0 && any_heard(d_.groups[size_t(e)], w);
}
bool Narration::entrance_first(int e, const NarrationWorld& w) const {
    if (line_ >= 0 && group_ == e) return true;
    for (const Waiting& q : queue_) if (q.group == e) return true;
    if (size_t(e) >= spots_.size()) return false;
    const Spot& s = spots_[size_t(e)];
    return s.said_ms < float(d_.t.spot_gap_ms) || (s.here && !s.used && pick(e, -1, s.visits, w) >= 0);
}

bool Narration::first_to_come(int group, const NarrationWorld& w) const {
    for (size_t g = 0; g < d_.groups.size(); ++g)
        if (d_.groups[g].first && int(g) != group && d_.groups[g].set_down >= 0 && w.in_hands(d_.groups[g].set_down) && pick(int(g), -1, 0, w) >= 0) return true;
    return false;
}

bool Narration::waits(int line) const {
    if (line == base_) return true;
    for (const Waiting& q : queue_) if (q.line == line) return true;
    return false;
}
void Narration::let_go(size_t k) {
    const size_t g = size_t(queue_[k].group);
    if (g < spots_.size()) spots_[g].used = false;     // (a place: it may be offered again)
    queue_.erase(queue_.begin() + std::ptrdiff_t(k));
}

// ---- what happened -----------------------------------------------------------------------------------------------
void Narration::reset() {
    spots_.clear();
    heard_.clear();
    queue_.clear();
    calm_ = hush_ = puzzle_ = 0.f;
    if (line_ >= 0) since_ = quiet_ = 0.f;             // (cut off with its world)
    line_ = base_ = cue_ = group_ = -1;
    handle_ = caption_ = 0;
    paused_ = marked_ = ducked_ = turning_ = sounded_ = shared_ = false;
}
bool Narration::offer(int group, int item, int visits, const NarrationWorld& w) {
    if (group < 0 || group >= int(d_.groups.size())) return false;
    const VoiceGroup& g = d_.groups[size_t(group)];
    if (!g.ending && (turning_ || int(queue_.size()) >= d_.queue)) return false;
    if (g.kind == VOICE_PLACE)                         // (a place says one thing at a time: its later line is for a later visit)
        for (const Waiting& q : queue_) if (q.group == group) return false;
    const int line = pick(group, item, visits, w);
    if (line < 0 || first_to_come(group, w)) return false;
    if (queue_.empty() && line_ < 0) calm_ = 0.f;      // (a breath before it, however long it has been calm)
    queue_.push_back({ group, line, item, visits, float(g.delay_ms) });
    return true;
}
void Narration::book_closed(int item, int read_ms, const NarrationWorld& w) {
    const int g = d_.group_of_item(item);
    if (g == -2) { hush_ = float(d_.t.hush_ms); return; }       // a book to be left in quiet
    if (g >= 0 && read_ms >= d_.t.read_ms) offer(g, item, 0, w);
}
void Narration::book_shelved(int item, const NarrationWorld& w) {
    const int g = d_.group_of_item(item);
    if (g >= 0 && d_.shelving && quiet_ >= float(d_.t.quiet_ms)) offer(g, item, 0, w);
}
// a queued line, if it may still be said
int Narration::pick_again(const Waiting& q, const NarrationWorld& w) const {
    const VoiceGroup& g = d_.groups[size_t(q.group)];
    bool before = begun(q.group, w);
    for (const VoiceUse& u : g.uses) {
        if (u.line != q.line) { before = before || was_heard(d_.lines[size_t(u.line)], w); continue; }
        return !was_heard(d_.lines[size_t(u.line)], w) && (g.turn == TURN_ANY || g.turn == w.turn()) && gates(u, q.visits, before, w) ? u.line : -1;
    }
    return -1;
}
void Narration::event(int group, const NarrationWorld& w) { offer(group, -1, 0, w); }
void Narration::place(int group, bool near_now, int above_mm, float dt, const NarrationWorld& w) {
    if (group < 0 || group >= int(d_.groups.size())) return;
    if (spots_.size() < d_.groups.size()) spots_.resize(d_.groups.size());
    const VoiceGroup& g = d_.groups[size_t(group)];
    Spot& s = spots_[size_t(group)];
    const bool holds = g.when < 0 || w.cond(g.when);
    s.said_ms += dt;
    if (!s.seen) {
        s.seen = true;
        s.true_ms = holds ? 1e9f : 0.f;                // (held before we looked: settled long since)
        if (near_now) {                                // a world begun here: that is not coming to it ...
            s.here = s.used = true;
            s.visits = 1;
            if (g.entrance)                            // ... but a ROOM whose speech the keeper has not heard yet still says it
                s.used = any_heard(g, w);
        }
    }
    else s.true_ms = holds ? s.true_ms + dt : 0.f;
    s.above_ms = g.from_above_mm > 0 && above_mm >= g.from_above_mm ? 0.f : s.above_ms + dt;
    if (!near_now) {
        s.near_ms = 0.f;
        s.put_off = false;
        s.away_ms += dt;
        if (s.away_ms >= float(d_.t.away_ms)) s.here = s.used = false;   // the next time is another arrival
        return;
    }
    s.away_ms = 0.f;
    if (!s.here) { s.here = true; ++s.visits; }
    // A SPOT does not follow straight on from its room's own speech: it waits, and then for the next arrival at it
    if (const int e = g.entrance ? -1 : entrance_of(group); e >= 0 && !s.used && entrance_first(e, w)) s.put_off = true;
    if (s.put_off) return;
    s.near_ms += dt;
    if (s.used || s.near_ms < float(g.dwell_ms) || !holds || s.true_ms < float(g.settle_ms)) return;
    if (g.from_above_mm > 0 && s.above_ms > 20000.f) return;
    if (offer(group, -1, s.visits, w)) s.used = true;
}

// ---- speaking ----------------------------------------------------------------------------------------------------
bool Narration::ending_holds() const {
    return (line_ >= 0 && group_ >= 0 && d_.groups[size_t(group_)].ending) || std::any_of(queue_.begin(), queue_.end(), [&](const Waiting& q) { return d_.groups[size_t(q.group)].ending; });
}
void Narration::note_heard(NarrationOut& out) {
    if (marked_ || line_ < 0) return;
    marked_ = true;
    const uint32_t h = d_.lines[size_t(line_)].hash;
    heard_.push_back(h);
    if (shared_) return;                                          // (its sayer marks it, for the house)
    int version = 0;
    for (size_t i = 0; i < d_.lines.size(); ++i)
        if (d_.lines[i].second >= 0) {
            if (int(i) == line_) version = 1;
            else if (d_.lines[i].second == line_) version = 2;
        }
    out.mark_heard(h, version);
}
void Narration::end(NarrationOut& out, bool heard) {
    if (heard) note_heard(out);
    if (heard && group_ >= 0 && d_.groups[size_t(group_)].entrance && size_t(group_) < spots_.size()) spots_[size_t(group_)].said_ms = 0.f;
    if (caption_) out.caption_end(caption_);
    if (ducked_) out.speaking(false);
    line_ = base_ = cue_ = group_ = -1;
    handle_ = caption_ = 0;
    paused_ = marked_ = ducked_ = sounded_ = shared_ = false;
    since_ = quiet_ = 0.f;
}
bool Narration::hear(int line, int group, bool on, NarrationOut& out) {
    if (!on || line_ >= 0 || line < 0 || line >= int(d_.lines.size())) return false;
    for (size_t k = queue_.size(); k-- > 0;) {                    // the same line (either version) waiting here: it is being said
        const int q = queue_[k].line;
        if (q == line || d_.lines[size_t(q)].second == line) let_go(k);
    }
    const int h = out.play(d_.lines[size_t(line)]);
    if (h <= 0) return false;
    line_ = base_ = line; group_ = group >= 0 && group < int(d_.groups.size()) ? group : -1; handle_ = h;
    cue_ = -1; caption_ = 0; paused_ = marked_ = sounded_ = false;
    shared_ = true;
    held_ = unheard_ms_ = 0.f;
    return true;
}
bool Narration::stop(NarrationOut& out) {
    if (line_ < 0) return false;
    out.stop(handle_, d_.t.fade_ms);
    end(out, true);
    return true;
}
void Narration::tick(const NarrationFrame& f, const NarrationWorld& w, NarrationOut& out) {
    if (f.running) {
        since_ += f.dt_ms;
        quiet_ += f.dt_ms;
        hush_ = std::max(0.f, hush_ - f.dt_ms);
        for (Waiting& q : queue_) q.delay = std::max(0.f, q.delay - f.dt_ms);
        puzzle_ = f.puzzle ? float(d_.t.puzzle_ms) : std::max(0.f, puzzle_ - f.dt_ms);
    }
    const bool quiet_room = std::find(d_.quiet_rooms.begin(), d_.quiet_rooms.end(), f.room) != d_.quiet_rooms.end();
    turning_ = f.turning;
    for (size_t k = queue_.size(); k-- > 0;) {        // a place the keeper has gone from; and, the house turning, all but its ending
        const VoiceGroup& g = d_.groups[size_t(queue_[k].group)];
        if ((g.kind == VOICE_PLACE && f.room >= 0 && f.room != g.room) || (turning_ && !g.ending)) let_go(k);
    }
    // A PLACE'S LINE held over a book or a menu, or whose clip has not yet begun to sound, is the room's: the keeper gone to
    // another, it stops there (heard if most of it was), and is not taken up again in the wrong room. One that has sounded
    // aloud goes on to its end as the keeper walks on -- however its clip reports a moment (a stream running dry, its last
    // frame) -- and the next follows it by follow_ms as ever.
    if (line_ >= 0 && group_ >= 0 && f.room >= 0 && !shared_) {     // (another keeper's line is the house's, not this room's)
        const VoiceGroup& g = d_.groups[size_t(group_)];
        const int st = out.state(handle_);
        if (st == VS_SOUNDING) sounded_ = true;
        if (g.kind == VOICE_PLACE && !g.ending && f.room != g.room && (paused_ || (!sounded_ && st == VS_WAITING))) {
            const bool held = paused_;
            out.stop(handle_, d_.t.fade_ms);
            const float s = since_, q = quiet_;
            end(out, marked_);
            if (!held) { since_ = s; quiet_ = q; }                 // (never sounded: nothing to follow; one held was, and is followed as ended)
        }
    }
    const int speaks = line_ >= 0 ? group_ : waiting();
    const bool ending = speaks >= 0 && d_.groups[size_t(speaks)].ending;   // an ending is said at the puzzle that made it
    const bool busy = f.busy || !f.running || quiet_room || hush_ > 0.f || (puzzle_ > 0.f && !ending);
    calm_ = busy ? 0.f : calm_ + f.dt_ms;
    if (!f.on) {
        if (line_ >= 0) { out.stop(handle_, d_.t.fade_ms); end(out, false); }
        while (!queue_.empty()) let_go(queue_.size() - 1);
        return;
    }
    if (line_ < 0) {
        if (queue_.empty()) return;
        const Waiting q = queue_[0];
        if (q.delay > 0.f || calm_ < float(d_.t.calm_ms) || since_ < float(d_.t.follow_ms)) return;
        queue_.erase(queue_.begin());
        int l = pick_again(q, w);                                // (its gates again: it may have waited for minutes)
        if (l < 0) return;
        const int v = w.version() ? w.version() : w.next_version();
        if (v == 2 && d_.lines[size_t(l)].second >= 0) l = d_.lines[size_t(l)].second;
        const int h = out.play(d_.lines[size_t(l)]);
        if (h <= 0) return;
        line_ = l; base_ = q.line; group_ = q.group; handle_ = h;
        cue_ = -1; caption_ = 0; paused_ = marked_ = sounded_ = false;
        held_ = unheard_ms_ = 0.f;
        return;
    }
    const VoiceLine& l = d_.lines[size_t(line_)];
    const int st = out.state(handle_);
    if (st == VS_GONE) { end(out, true); return; }
    if (st == VS_FAILED) {                                        // no clip to be had: another may speak
        failed_.push_back(base_);
        out.stop(handle_, 0);
        const float s = since_, q = quiet_;
        end(out, false);
        since_ = s; quiet_ = q;
        return;
    }
    // HELD while the keeper is busy, and taken up again from the phrase it was in
    if (busy && !paused_) {
        out.pause(handle_, true, d_.t.fade_ms, -1);
        paused_ = true;
        held_ = 0.f;
        if (caption_) { out.caption_end(caption_); caption_ = 0; }
        if (ducked_) { out.speaking(false); ducked_ = false; }
        return;
    }
    if (paused_) {
        held_ += f.dt_ms;
        if (held_ > float(d_.t.held_max_ms)) {                    // too long to take up: heard if most of it was
            const bool most = marked_;
            out.stop(handle_, 0);
            end(out, most);
            return;
        }
        if (busy || calm_ < float(d_.t.calm_ms)) return;
        const int from = cue_ >= 0 ? l.cues[size_t(cue_)].ms : 0;
        cue_ = cue_ >= 0 ? cue_ - 1 : -1;
        out.pause(handle_, false, d_.t.fade_ms, from);
        paused_ = false;
        return;
    }
    if (st != VS_SOUNDING) {                                      // its clip is still coming: not for ever
        unheard_ms_ += f.dt_ms;
        if (unheard_ms_ > 30000.f) { out.stop(handle_, 0); const float s = since_, q = quiet_; end(out, false); since_ = s; quiet_ = q; }
        return;
    }
    unheard_ms_ = 0.f;
    sounded_ = true;
    const int at = out.ms(handle_);
    if (!ducked_) { out.speaking(true); ducked_ = true; }
    if (at * 2 >= l.ms) note_heard(out);
    int c = cue_;
    while (c + 1 < int(l.cues.size()) && l.cues[size_t(c + 1)].ms <= at) ++c;
    if (c != cue_ && c >= 0) {
        cue_ = c;
        const int until = c + 1 < int(l.cues.size()) ? l.cues[size_t(c + 1)].ms : l.ms + 600;
        caption_ = out.caption(caption_, l.cues[size_t(c)].text.c_str(), std::max(400, until - at + 150));
    }
}

} // namespace mm
