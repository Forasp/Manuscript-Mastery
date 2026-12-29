// mm_tests: THE NARRATION (src/logic/narration.h, docs/narration.md) over the shipped rules and lines: when a line may speak, its
// gates, once a run, the second versions, the off switch, the stop key, and what is done with a line the keeper interrupts.
// Called from tests/test_logic.cpp's main, with the shipped catalogue.
#include "logic/catalog.h"
#include "logic/narration.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <random>
#include <set>
#include <string>
#include <vector>

using namespace mm;

namespace {

int g_nf = 0, *g_nc = nullptr;
#define NCHECK(c) do { ++*g_nc; if (!(c)) { ++g_nf; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

struct World final : NarrationWorld {
    std::set<int> holds, seen, found, hands;
    std::set<uint32_t> heard_;
    int version_ = 0, next_ = 1;
    VoiceTurn turn_ = TURN_FIRST;
    bool cond(int r) const override { return holds.count(r) > 0; }
    bool room_seen(int r) const override { return seen.count(r) > 0; }
    bool item_found(int i) const override { return found.count(i) > 0; }
    bool in_hands(int i) const override { return hands.count(i) > 0; }
    bool heard(uint32_t h) const override { return heard_.count(h) > 0; }
    int version() const override { return version_; }
    int next_version() const override { return next_; }
    VoiceTurn turn() const override { return turn_; }
};
struct Speakers final : NarrationOut {                  // a line sounds as long as it is, and ends
    World& w;
    explicit Speakers(World& x) : w(x) {}
    const VoiceLine* l = nullptr;
    int handle = 0, started = 0, stops = 0, pauses = 0;
    float at = 0.f;
    bool paused = false, fails = false, silent = false, under = false;
    std::string text;
    std::vector<std::string> said, captions;
    int overlaps = 0, hurried = 0, again = 0;                       // a line begun over another; or sooner after one than it should be
    float since_end = 1e9f;
    int play(const VoiceLine& x) override { overlaps += l != nullptr; hurried += since_end < 7900.f; again += w.heard(x.hash); l = &x; at = 0.f; paused = false; said.push_back(x.id); ++started; return ++handle; }
    void pause(int, bool on, int, int from) override { paused = on; pauses += on; if (!on && from >= 0) at = float(from); }
    void stop(int, int) override { l = nullptr; ++stops; since_end = fails || silent ? 1e9f : 0.f; }
    int state(int) override { return !l ? VS_GONE : fails ? VS_FAILED : silent ? VS_WAITING : paused ? VS_PAUSED : VS_SOUNDING; }
    int ms(int) override { return int(at); }
    int caption(int, const char* t, int) override { text = t; captions.push_back(t); return int(captions.size()); }
    void caption_end(int) override { text.clear(); }
    void mark_heard(uint32_t h, int v) override { w.heard_.insert(h); if (v && !w.version_) { w.version_ = v; w.next_ = 3 - v; } }
    void speaking(bool on) override { under = on; }
    void run(float dt) {
        since_end += dt;
        if (l && !paused && !fails && !silent) { at += dt; if (at >= float(l->ms)) { l = nullptr; since_end = 0.f; } }
    }
};
struct House {
    const Catalog& cat;
    World w;
    Speakers out{ w };
    Narration n;
    NarrationFrame f;
    std::set<int> known;
    explicit House(const Catalog& c) : cat(c), n(c.voice) { f.dt_ms = 100.f; }
    void run(float seconds) { for (float t = 0.f; t < seconds * 1000.f; t += f.dt_ms) { out.run(f.dt_ms); n.tick(f, w, out); } }
    void finish() { for (int i = 0; i < 3000 && n.speaking(); ++i) run(0.1f); }
    int item(const char* id) const { const int i = cat.find_item(id); if (i < 0) std::printf("  narration: no item %s\n", id); return i; }
    bool said(const char* id) const { return !out.said.empty() && out.said.back() == std::string("vo_flett_") + id; }
    const VoiceGroup& group(const char* id) const { return cat.voice.groups[size_t(cat.voice.find_group(id))]; }
    void stand(const char* id, float seconds, int above = 0) {        // come to a place, in its room
        f.room = group(id).room;
        const int g = cat.voice.find_group(id);
        if (known.insert(g).second) n.place(g, false, 0, 0.f, w);      // (the world began with the keeper elsewhere)
        for (float t = 0.f; t < seconds * 1000.f; t += f.dt_ms) { n.place(g, true, above, f.dt_ms, w); out.run(f.dt_ms); n.tick(f, w, out); }
    }
    void leave(const char* id, float seconds) {
        const int g = cat.voice.find_group(id);
        for (float t = 0.f; t < seconds * 1000.f; t += f.dt_ms) { n.place(g, false, 0, f.dt_ms, w); out.run(f.dt_ms); n.tick(f, w, out); }
    }
};

void test_data(const Catalog& cat) {
    const VoiceData& d = cat.voice;
    NCHECK(d.lines.size() == 259);                                       // (258, and Reaction Mass's since 2026-12-26)
    std::vector<int> reached(d.lines.size(), 0);
    int places = 0, works = 0, events = 0, seconds = 0, longest = 0;
    for (const VoiceGroup& g : d.groups) {
        (g.kind == VOICE_WORK ? works : g.kind == VOICE_PLACE ? places : events) += 1;
        NCHECK(!g.uses.empty());
        for (const VoiceUse& u : g.uses) ++reached[size_t(u.line)];
    }
    std::set<int> second;
    for (const VoiceLine& l : d.lines) if (l.second >= 0) { ++seconds; second.insert(l.second); }
    std::set<uint32_t> hashes;
    for (size_t i = 0; i < d.lines.size(); ++i) {
        const VoiceLine& l = d.lines[i];
        NCHECK(reached[i] == (second.count(int(i)) ? 0 : 1));           // by one rule; a second version by its first
        NCHECK(hashes.insert(l.hash).second);
        NCHECK(l.cues[0].ms == 0 && l.cues.back().ms < l.ms);
        for (const VoiceCue& c : l.cues) if (int(c.text.size()) > longest) longest = int(c.text.size());
    }
    NCHECK(longest <= 160);                                              // the engine's caption
    NCHECK(works == 87 && places == 46 && events == 7 && seconds == 11);
    std::vector<int> volumes(d.groups.size(), 0);
    for (int i = 0; i < cat.item_count; ++i) if (d.group_of_item(i) >= 0) ++volumes[size_t(d.group_of_item(i))];
    for (size_t g = 0; g < d.groups.size(); ++g)
        if (d.groups[g].kind == VOICE_WORK) {
            if (volumes[g] < int(d.groups[g].uses.size())) std::printf("  narration: %s has %d volumes for %d lines\n", d.groups[g].id.c_str(), volumes[g], int(d.groups[g].uses.size()));
            NCHECK(volumes[g] >= 1);
        }
    NCHECK(d.t.follow_ms == 8000 && d.queue == 4 && d.t.quiet_ms == 600000);
    std::printf("  narration: %d lines, %d works, %d places, %d events, %d second versions\n", int(d.lines.size()), works, places, events, seconds);
}

// EVERY OBJECT THE RULES STAND BY, OR ANSWER THE USE OF, IS IN THE SCENE: a thing renamed or taken out of the house silences its line
// (that each is in its own room, and the names themselves where the scene's text was not fetched: tests/slice_voice.inc, which
// reads the scene the game loads)
void test_scene(const Catalog& cat) {
    std::set<std::string> want;
    for (const VoiceGroup& g : cat.voice.groups) {
        want.insert(g.near_.begin(), g.near_.end());
        if (!g.use_of.empty()) want.insert(g.use_of);
    }
    NCHECK(want.size() >= 18);
    const size_t named = want.size();
    FILE* f = std::fopen((std::string(MM_DATA_DIR) + "/../scenes/slice.bscene").c_str(), "rb");
    NCHECK(f != nullptr);
    if (!f) return;
    static char line[1 << 16];
    static const char POINTER[] = "version https://git-lfs";             // (a checkout without LFS: its pointer stands in for the text)
    if (std::fgets(line, int(sizeof(line)), f) && !std::strncmp(line, POINTER, sizeof(POINTER) - 1)) {
        std::printf("  narration: the scene's text is not here (a Git LFS pointer): mm_slice checks the %d names instead\n", int(named));
        std::fclose(f);
        return;
    }
    std::rewind(f);
    while (!want.empty() && std::fgets(line, int(sizeof(line)), f)) {
        const char* a = std::strstr(line, "<o name=\"");
        if (!a) continue;
        a += 9;
        if (const char* b = std::strchr(a, '"')) want.erase(std::string(a, b));
    }
    std::fclose(f);
    for (const std::string& n : want) std::printf("  narration: the scene has no \"%s\" (project/data/voice_rules.json stands by it)\n", n.c_str());
    NCHECK(want.empty());
    std::printf("  narration: %d named objects, %d not in the scene\n", int(named), int(want.size()));
}

// how long the set with the most to say goes on, its volumes closed one after another: the lines, and a pause between each
void test_sets(const Catalog& cat) {
    int longest = 0, shortest = 1 << 30, which = 0;
    for (size_t g = 0; g < cat.voice.groups.size(); ++g) {
        const VoiceGroup& G = cat.voice.groups[g];
        if (G.kind != VOICE_WORK || G.uses.size() < 3) continue;
        int ms = cat.voice.t.follow_ms * int(G.uses.size() - 1);
        for (const VoiceUse& u : G.uses) ms += cat.voice.lines[size_t(u.line)].ms;
        if (ms > longest) { longest = ms; which = int(g); }
        if (ms < shortest) shortest = ms;
    }
    std::printf("  narration: three volumes of a set closed at once: %d to %d s of talk (%s)\n", shortest / 1000, longest / 1000, cat.voice.groups[size_t(which)].id.c_str());
    NCHECK(longest < 240000);
}

void test_timing(const Catalog& cat) {
    House h(cat);
    const int wake1 = h.item("the-widows-wake.v1"), wake2 = h.item("the-widows-wake.v2"), wake3 = h.item("the-widows-wake.v3"),
              salt = h.item("the-saltmarsh-romance.v1");
    h.n.book_closed(wake1, 1000, h.w);                                   // opened and shut: not read
    h.run(5);
    NCHECK(h.out.started == 0);
    h.n.book_closed(wake1, 8000, h.w);
    h.run(1);
    NCHECK(h.out.started == 0);                                          // a breath first
    h.run(1);
    NCHECK(h.out.started == 1 && h.out.under);                           // ...and the music under it
    // TRIGGERS WHILE IT SPEAKS: each waits its turn, in order, and none is there twice
    h.n.book_closed(salt, 8000, h.w);
    h.n.book_closed(wake2, 8000, h.w);
    h.n.book_closed(wake1, 8000, h.w);                                   // (the same volume again: its work's next line, the third)
    h.n.book_closed(wake3, 8000, h.w);                                   // (the work has no more to say: nothing)
    NCHECK(h.n.queued() == 3 && h.out.started == 1);
    std::set<int> lines{ h.n.line() };
    for (int k = 0; k < h.n.queued(); ++k) NCHECK(lines.insert(h.n.queued_line(k)).second);
    h.finish();
    NCHECK(!h.out.under && h.out.text.empty());
    h.run(7);
    NCHECK(h.out.started == 1);                                          // a short pause between two
    h.run(2);
    NCHECK(h.out.started == 2 && cat.voice.lines[size_t(h.n.line())].id == h.out.said[1]);
    for (int k = 0; k < 2; ++k) { h.finish(); h.run(9); }
    h.finish();
    NCHECK(h.out.started == 4 && h.w.heard_.size() == 4);
    const auto work = [&](int k) { for (const VoiceGroup& g : cat.voice.groups) for (const VoiceUse& u : g.uses) if (cat.voice.lines[size_t(u.line)].id == h.out.said[size_t(k)]) return g.id; return std::string(); };
    NCHECK(work(0) == "the-widows-wake" && work(1) == "the-saltmarsh-romance" && work(2) == "the-widows-wake" && work(3) == "the-widows-wake");
    h.run(60);
    NCHECK(h.out.started == 4 && h.out.overlaps == 0 && h.out.hurried == 0);
    // NO ROOM LEFT: at most four wait; one that cannot is unheard, and may come again
    House q(cat);
    q.n.book_closed(wake1, 8000, q.w);
    q.run(3);
    for (const char* b : { "the-saltmarsh-romance.v1", "the-saltmarsh-romance.v2", "the-saltmarsh-romance.v3", "the-widows-wake.v2" }) q.n.book_closed(q.item(b), 8000, q.w);
    NCHECK(q.n.queued() == 4);
    const int late = q.item("the-dipping-book.v1");
    q.n.book_closed(late, 8000, q.w);
    NCHECK(q.n.queued() == 4);
    for (int k = 0; k < 5; ++k) { q.finish(); q.run(9); }
    NCHECK(q.out.started == 5 && q.n.queued() == 0);
    q.n.book_closed(late, 8000, q.w);
    q.run(3);
    NCHECK(q.out.started == 6 && q.out.said.back().find("chandlery") != std::string::npos);
    // WHAT ONLY WAITS IS NOT HEARD: not in the body's record, and a load lets it go
    House v(cat);
    v.n.book_closed(wake1, 8000, v.w);
    v.run(3);
    v.n.book_closed(wake2, 8000, v.w);
    v.finish();
    NCHECK(v.w.heard_.size() == 1 && v.n.queued() == 1);
    v.n.reset();
    v.run(30);
    NCHECK(v.out.started == 1 && v.w.heard_.size() == 1);
}

// WHATEVER COMES, IN WHATEVER ORDER: one voice at a time, a pause between two, none said twice in a run, none waiting twice, no
// more than may wait; and an ending is said
void test_any_order(const Catalog& cat) {
    const VoiceData& d = cat.voice;
    std::vector<int> items;
    for (int i = 0; i < cat.item_count; ++i) if (d.group_of_item(i) >= 0) items.push_back(i);
    std::vector<int> places, events;
    for (size_t g = 0; g < d.groups.size(); ++g) {
        if (d.groups[g].kind == VOICE_PLACE) places.push_back(int(g));
        if (d.groups[g].kind == VOICE_EVENT) events.push_back(int(g));
    }
    int said = 0, twice = 0, doubled = 0, over = 0, overlaps = 0, hurried = 0, most = 0;
    for (unsigned seed = 1; seed <= 60; ++seed) {
        std::mt19937 rng(seed);
        const auto roll = [&](int n) { return int(rng() % unsigned(n)); };
        House h(cat);
        for (int r = 0; r < cat.room_count; ++r) h.w.seen.insert(r);
        for (const VoiceGroup& g : d.groups) { if (g.when >= 0) h.w.holds.insert(g.when); for (const VoiceUse& u : g.uses) if (u.when >= 0) h.w.holds.insert(u.when); }
        h.w.next_ = 1 + int(seed % 2);
        int busy_left = 0, at = -1;
        for (int step = 0; step < 18000; ++step) {                       // half an hour each
            switch (roll(40)) {
            case 0: h.n.book_closed(items[size_t(roll(int(items.size())))], 5000, h.w); break;
            case 1: h.n.book_shelved(items[size_t(roll(int(items.size())))], h.w); break;
            case 2: if (!roll(4)) h.n.event(events[size_t(roll(int(events.size())))], h.w); break;
            case 3: if (!roll(3)) { at = roll(3) ? places[size_t(roll(int(places.size())))] : -1; h.f.room = at >= 0 ? d.groups[size_t(at)].room : roll(cat.room_count); } break;
            case 4: if (!roll(8)) busy_left = 10 + roll(roll(12) ? 200 : 1500); break;
            case 5: if (!roll(30)) h.n.stop(h.out); break;
            case 6: if (!roll(100)) h.f.on = !h.f.on; break;
            case 7: if (!roll(6)) h.f.puzzle = !h.f.puzzle; break;
            default: break;
            }
            h.f.busy = busy_left-- > 0;
            for (int g : places) h.n.place(g, g == at, 3000, h.f.dt_ms, h.w);
            h.out.run(h.f.dt_ms);
            h.n.tick(h.f, h.w, h.out);
            std::set<int> there;
            if (h.n.line() >= 0) there.insert(h.n.line());
            for (int k = 0; k < h.n.queued(); ++k) doubled += !there.insert(h.n.queued_line(k)).second;
            if (h.n.queued() > most) most = h.n.queued();
            int endings = 0;
            for (int g : events) if (d.groups[size_t(g)].ending) ++endings;
            over += h.n.queued() > d.queue + endings;
        }
        overlaps += h.out.overlaps;
        hurried += h.out.hurried;
        said += h.out.started;
        twice += h.out.again;                                            // (begun again only if it was let go before its half)
    }
    std::printf("  narration: any order: %d lines said in 60 half hours; %d over another, %d too soon after one, at most %d waiting\n", said, overlaps, hurried, most);
    NCHECK(said > 400);
    NCHECK(overlaps == 0);
    NCHECK(hurried == 0);
    NCHECK(doubled == 0 && over == 0 && twice == 0);
}

void test_busy(const Catalog& cat) {
    House h(cat);
    const int wake = h.item("the-widows-wake.v1");
    h.n.book_closed(wake, 8000, h.w);
    h.f.busy = true;                                                     // reading the next one, a menu, a curse
    h.run(60);
    NCHECK(h.out.started == 0);
    h.f.busy = false;
    h.f.puzzle = true;                                                   // at a puzzle, and a while after
    h.run(20);
    h.f.puzzle = false;
    h.run(10);
    NCHECK(h.out.started == 0);
    h.run(6);
    NCHECK(h.out.started == 1);
    // interrupted: held, its caption gone, and taken up from the phrase it was in
    h.run(12);
    const std::string was = h.out.text;
    const int caps = int(h.out.captions.size());
    NCHECK(!was.empty());
    h.f.busy = true;
    h.run(0.2f);
    NCHECK(h.out.paused && h.out.text.empty() && !h.out.under);
    h.run(30);
    h.f.busy = false;
    h.run(2);
    NCHECK(!h.out.paused && h.out.under && int(h.out.captions.size()) == caps + 1 && h.out.captions.back() == was);
    NCHECK(h.out.started == 1);
    // a trigger while it is HELD waits for the whole of it, not only for the book to shut
    const int salt = h.item("the-saltmarsh-romance.v1");
    h.f.busy = true;
    h.run(5);
    h.n.book_closed(salt, 8000, h.w);
    h.run(5);
    h.f.busy = false;
    h.run(6);
    NCHECK(h.out.started == 1 && !h.out.paused && h.n.queued() == 1);
    h.n.reset();
    h.out.l = nullptr;
    h.w.heard_.clear();
    h.run(10);
    h.n.book_closed(wake, 8000, h.w);
    h.run(5);
    h.out.started = 1;
    // and let go if it is held for too long, early on: it is still to be heard
    h.f.busy = true;
    h.run(110);
    NCHECK(h.n.speaking());
    h.run(15);
    NCHECK(!h.n.speaking() && h.w.heard_.empty());
    h.f.busy = false;                                                    // ... and it comes again
    const std::string cut = h.out.said.back();
    h.n.book_closed(wake, 8000, h.w);
    h.run(9);
    NCHECK(h.out.started == 2 && h.out.said.back() == cut);
    h.run(float(h.out.l->ms) * 0.6f / 1000.f);                           // past its half: let go, it is heard
    h.f.busy = true;
    h.run(125);
    NCHECK(!h.n.speaking() && h.w.heard_.size() == 1);
    // an interface that holds the game (the pause card, the title): the clocks stand still
    House p(cat);
    p.n.debug_clock(0.f, 0.f);
    p.f.running = false;
    p.run(400);
    NCHECK(p.n.since_ms() == 0.f);
}

void test_quiet(const Catalog& cat) {
    const int wake = cat.find_item("the-widows-wake.v1");
    House h(cat);
    h.n.book_shelved(wake, h.w);                                         // shelved, unread: not before ten quiet minutes
    h.run(590);
    h.n.book_shelved(wake, h.w);
    h.run(5);
    NCHECK(h.out.started == 0);
    h.run(10);
    h.n.book_shelved(wake, h.w);
    h.run(3);
    NCHECK(h.out.started == 1);
    VoiceData off = cat.voice;                                           // the rule's one switch
    off.shelving = false;
    Narration n(off);
    n.debug_clock(1e9f, 1e9f);
    n.book_shelved(wake, h.w);
    NCHECK(n.waiting() < 0);
    // THE PLANNED SILENCES: the strongest evidence, read, holds its quiet; and the keeper's own wing is silent
    for (const char* id : { "the-last-leaf", "a-childs-notebook-in-green", "the-longest-note" }) {
        House q(cat);
        q.n.book_closed(wake, 8000, q.w);
        q.n.book_closed(q.item(id), 8000, q.w);
        q.run(170);
        NCHECK(q.out.started == 0);
        q.run(15);
        NCHECK(q.out.started == 1);
    }
    House own(cat);
    own.f.room = cat.find_room("own-timeline-wing");
    own.n.book_closed(wake, 8000, own.w);
    own.run(60);
    NCHECK(own.out.started == 0);
}

void test_gates(const Catalog& cat) {
    // ACT IV's books say nothing until their own Stack has been entered, wherever they turn up
    int gated = 0;
    for (const VoiceGroup& g : cat.voice.groups)
        for (const VoiceUse& u : g.uses) {
            if (u.open_room < 0) continue;
            ++gated;
            NCHECK(g.kind == VOICE_WORK);
        }
    NCHECK(gated == 33);
    House h(cat);
    const int ash = h.item("my-mothers-dishes.v1");
    h.n.book_closed(ash, 8000, h.w);
    h.run(5);
    NCHECK(h.out.started == 0 && h.n.waiting() < 0);
    h.w.seen.insert(cat.find_room("lead-stack"));                        // (another Stack is not it)
    h.n.book_closed(ash, 8000, h.w);
    h.run(5);
    NCHECK(h.out.started == 0);
    h.w.seen.insert(cat.find_room("ash-stack"));
    h.n.book_closed(ash, 8000, h.w);
    h.run(5);
    NCHECK(h.out.started == 1 && h.out.said[0].find("ash_stack") != std::string::npos);
    // one volume's own line: the fifth sheet of the coast; another sheet has none (the work's other line is the room's own now)
    House s(cat);
    const int g = cat.voice.find_group("selvar-coast");
    NCHECK(cat.voice.lines[size_t(s.n.pick(g, s.item("selvar-coast-5"), 0, s.w))].id == "vo_flett_map_gallery_9");
    NCHECK(s.n.pick(g, s.item("selvar-coast-1"), 0, s.w) < 0);
    // the spectacles: only while nobody has taken them up
    const int tull = cat.voice.find_group("tulls-stair-notes");
    const VoiceUse* spec = nullptr;
    for (const VoiceUse& u : cat.voice.groups[size_t(tull)].uses) if (u.not_found >= 0) spec = &u;
    NCHECK(spec != nullptr);
    if (spec) {
        for (const VoiceUse& u : cat.voice.groups[size_t(tull)].uses) if (&u != spec) s.w.heard_.insert(cat.voice.lines[size_t(u.line)].hash);
        NCHECK(s.n.pick(tull, s.item("tulls-stair-notes.v1"), 0, s.w) == spec->line);
        s.w.found.insert(spec->not_found);
        NCHECK(s.n.pick(tull, s.item("tulls-stair-notes.v1"), 0, s.w) < 0);
    }
    // THE OPENING: the letter only, in a run that did not begin at a Turning (the house's card replaces it there). At once
    House o(cat);
    o.n.debug_clock(0.f, 0.f);
    const int letter = cat.voice.find_group("the-letter-down");
    NCHECK(cat.voice.groups[size_t(letter)].set_down == cat.find_item("letter-of-appointment"));
    for (const VoiceTurn t : { TURN_GREEN, TURN_TOGETHER }) { o.w.turn_ = t; o.n.event(letter, o.w); o.run(5); NCHECK(o.out.started == 0); }
    o.w.turn_ = TURN_FIRST;
    o.n.event(letter, o.w);
    o.run(3);
    NCHECK(o.said("opening_1"));
    // ... and before all else: a new game begins beside the outer doors with the letter in hand, and they wait for it
    House d(cat);
    d.w.hands.insert(cat.find_item("letter-of-appointment"));
    d.stand("outer-doors", 20);
    d.n.book_closed(d.item("the-widows-wake.v1"), 8000, d.w);
    d.run(5);
    NCHECK(d.out.started == 0);
    d.w.hands.clear();
    d.n.event(letter, d.w);
    d.run(3);
    NCHECK(d.said("opening_1"));
    d.finish();
    d.leave("outer-doors", 70);
    d.stand("outer-doors", 5);
    NCHECK(d.said("vestibule_1"));
    // a game begun beside the doors has not come to them: the letter's line is not followed by theirs at once
    House e(cat);
    e.f.room = cat.find_room("vestibule");
    for (int k = 0; k < 600; ++k) { e.n.place(cat.voice.find_group("outer-doors"), true, 0, 100.f, e.w); e.run(0.1f); }
    NCHECK(e.out.started == 0);
    e.leave("outer-doors", 70);
    e.stand("outer-doors", 5);
    NCHECK(e.said("vestibule_1"));
    House t(cat);                                                        // (in a later turn it is the house's card: nothing waits for that)
    t.w.hands.insert(cat.find_item("letter-of-appointment"));
    t.w.turn_ = TURN_GREEN;
    t.stand("outer-doors", 5);
    NCHECK(t.said("vestibule_1"));
    // New Game Plus has its own, by what the last turn ended on
    House ng(cat);
    ng.w.turn_ = TURN_GREEN;
    NCHECK(ng.n.pick(cat.voice.find_group("a-new-turn"), -1, 0, ng.w) >= 0 && ng.n.pick(cat.voice.find_group("a-new-turn-together"), -1, 0, ng.w) < 0);
    ng.w.turn_ = TURN_TOGETHER;
    NCHECK(ng.n.pick(cat.voice.find_group("a-new-turn"), -1, 0, ng.w) < 0 && ng.n.pick(cat.voice.find_group("a-new-turn-together"), -1, 0, ng.w) >= 0);
}

void test_places(const Catalog& cat) {
    House h(cat);
    h.stand("great-globe", 1);                                           // walking by is not coming to it
    h.leave("great-globe", 70);
    NCHECK(h.out.started == 0);
    h.stand("great-globe", 5);
    NCHECK(h.said("map_gallery_2"));
    h.finish();
    h.stand("great-globe", 400);                                         // still there: one an arrival
    NCHECK(h.out.started == 1);
    h.leave("great-globe", 20);                                          // a few steps off and back: the same visit
    h.stand("great-globe", 20);
    NCHECK(h.out.started == 1);
    h.leave("great-globe", 70);
    h.stand("great-globe", 5);
    NCHECK(h.said("map_gallery_3"));                                     // a later visit
    h.finish();
    h.leave("great-globe", 400);
    h.stand("great-globe", 10);
    NCHECK(h.out.started == 2);                                          // and it has no more
    // it waited its turn, and the keeper has gone from the room: let go, unheard, and said the next time. A book's keeps its turn
    House g(cat);
    g.n.book_closed(g.item("the-widows-wake.v1"), 8000, g.w);
    g.run(3);
    g.stand("enter-counting-house", 4);
    g.n.book_closed(g.item("the-saltmarsh-romance.v1"), 8000, g.w);
    NCHECK(g.n.queued() == 2 && g.out.started == 1);
    g.f.room = cat.find_room("vestibule");
    g.run(1);
    NCHECK(g.n.queued() == 1);
    g.finish();
    g.run(9);
    NCHECK(g.out.started == 2 && g.out.said[1].find("reading_room") != std::string::npos);
    g.finish();
    g.run(60);
    NCHECK(g.out.started == 2);
    g.stand("enter-counting-house", 5);
    NCHECK(g.said("counting_house_1"));
    // a place whose moment is a thing done: not before, not at once, and at once again after a load
    House c(cat);
    const int when = c.group("clocks").when;
    c.stand("clocks", 10);
    NCHECK(c.out.started == 0);
    c.w.holds.insert(when);
    c.stand("clocks", 3);
    NCHECK(c.out.started == 0);
    c.stand("clocks", 5);
    NCHECK(c.said("automaton_workshop_2"));
    // coming down: only after having been up (no place of the house asks it now: the globe, asked so)
    Catalog& up = *new Catalog(cat);
    const int globe = up.voice.find_group("great-globe");
    up.voice.groups[size_t(globe)].from_above_mm = 2000;
    up.voice.groups[size_t(globe)].dwell_ms = 0;
    House r(up);
    r.stand("great-globe", 30);
    NCHECK(r.out.started == 0);
    for (int i = 0; i < 100; ++i) r.n.place(globe, false, 3000, 100.f, r.w);
    r.stand("great-globe", 3);
    NCHECK(r.said("map_gallery_2"));
    delete &up;
}

// A ROOM'S ENTRANCE: wherever the keeper walks in it; a game taken up in the room; a speech the keeper left before
void test_entrances(const Catalog& cat) {
    int entrances = 0;
    for (const VoiceGroup& G : cat.voice.groups) {
        if (!G.entrance) continue;
        ++entrances;
        NCHECK(G.kind == VOICE_PLACE && G.room >= 0 && G.near_.empty() && G.dwell_ms >= 500 && G.dwell_ms + cat.voice.t.calm_ms <= 4000);
        NCHECK(std::find(cat.voice.quiet_rooms.begin(), cat.voice.quiet_rooms.end(), G.room) == cat.voice.quiet_rooms.end());
        for (const VoiceGroup& O : cat.voice.groups) NCHECK(&O == &G || !O.entrance || O.room != G.room);      // one a room
    }
    NCHECK(entrances == 29);
    // EVERY ROOM SPEAKS AS THE KEEPER COMES IN. Not: the Vestibule, where the game begins and the letter's line is that speech;
    // the keeper's own wing, silent on purpose; and two rooms that have no line for it yet. (Reaction Mass, the author's own
    // novel, has its line since 2026-12-26: the director chose the words)
    for (int r = 0; r < cat.room_count; ++r) {
        if (cat.rooms[r].test) continue;
        const std::string id = cat.rooms[r].id;
        const bool silent = id == "vestibule" || id == "own-timeline-wing" || id == "loop-stack" || id == "returns";
        const bool speaks = std::any_of(cat.voice.groups.begin(), cat.voice.groups.end(), [&](const VoiceGroup& G) { return G.entrance && G.room == r; });
        if (speaks == silent) std::printf("  narration: %s %s\n", id.c_str(), silent ? "speaks, and is listed as silent" : "has no speech for coming in (voice_rules.json: a place with \"entrance\")");
        NCHECK(speaks != silent);
    }
    const char* id = "enter-reading-room";
    const int g = cat.voice.find_group(id);
    NCHECK(g >= 0);
    if (g < 0) return;
    House h(cat);                                                        // walked into: 2 to 4 s, then its line; once
    h.stand(id, 1.9f);
    NCHECK(h.out.started == 0);
    h.stand(id, 2.1f);
    NCHECK(h.said("reading_room_3"));
    h.finish();
    h.stand(id, 300);
    NCHECK(h.out.started == 1);
    h.leave(id, 70);
    h.stand(id, 5);
    NCHECK(h.said("reading_room_4"));                                    // a later visit's
    const auto here_from_the_start = [&](House& c, float seconds) {
        c.f.room = cat.voice.groups[size_t(g)].room;
        for (float t = 0.f; t < seconds * 1000.f; t += 100.f) { c.n.place(g, true, 0, 100.f, c.w); c.out.run(100.f); c.n.tick(c.f, c.w, c.out); }
    };
    House c(cat);                                                        // CONTINUED in the room, its line not heard: it comes
    here_from_the_start(c, 5);
    NCHECK(c.said("reading_room_3"));
    House k(cat);                                                        // ...and heard before: no second one for loading the game
    k.w.heard_.insert(cat.voice.lines[size_t(cat.voice.find_line("vo_flett_reading_room_3"))].hash);
    here_from_the_start(k, 60);
    NCHECK(k.out.started == 0);
    k.leave(id, 70);
    k.stand(id, 5);
    NCHECK(k.said("reading_room_4"));
    House b(cat);                                                        // it waits behind the one speaking; the keeper goes; back in
    b.n.book_closed(b.item("the-widows-wake.v1"), 8000, b.w);
    b.run(3);
    b.stand(id, 5);
    NCHECK(b.out.started == 1 && b.n.queued() == 1);
    b.f.room = cat.find_room("vestibule");
    b.leave(id, 5);
    NCHECK(b.n.queued() == 0);
    b.finish();
    b.run(9);
    b.stand(id, 5);
    NCHECK(b.said("reading_room_3"));
    House m(cat);                                                        // never over a book, a menu or a puzzle: after them
    m.f.busy = true;
    m.stand(id, 30);
    m.f.busy = false;
    m.f.puzzle = true;
    m.stand(id, 10);
    NCHECK(m.out.started == 0);
    m.f.puzzle = false;
    m.stand(id, 15);
    NCHECK(m.said("reading_room_3"));
    // A ROOM'S LINE STAYS IN ITS ROOM: held over a book and the keeper gone on, it stops and is not taken up in the next room,
    // whose own speech comes; so does one whose clip was still coming. One sounding aloud is heard out on the way.
    const char* bindery = "enter-bindery";
    {
        House r(cat);
        r.stand(id, 4.5f);
        NCHECK(r.said("reading_room_3") && r.n.speaking());
        r.f.busy = true;                                                 // a book opened as the line began
        r.run(5);
        NCHECK(r.out.paused);
        r.stand(bindery, 1);                                             // read, then on into the Bindery
        r.f.busy = false;
        NCHECK(!r.n.speaking() && r.out.stops == 1);
        r.stand(bindery, 12);
        NCHECK(r.said("bindery_2") && r.out.started == 2);
        r.finish();
        NCHECK(!r.w.heard(cat.voice.lines[size_t(cat.voice.find_line("vo_flett_reading_room_3"))].hash));
        r.leave(id, 70);                                                 // (gone from the Reading Room all this while)
        r.stand(id, 5);                                                  // and it is the Reading Room's again, next time in
        NCHECK(r.said("reading_room_3"));
    }
    {
        House r(cat);
        r.out.silent = true;                                             // its clip slow to come ...
        r.stand(id, 4.5f);
        NCHECK(r.out.started == 1);
        r.stand(bindery, 0.5f);                                          // ... and the keeper already elsewhere
        r.out.silent = false;
        NCHECK(!r.n.speaking() && r.out.stops == 1);
        r.stand(bindery, 12);
        NCHECK(r.said("bindery_2"));
    }
    {
        House r(cat);
        r.stand(id, 4.5f);
        r.stand(bindery, 2);                                             // walking on as it speaks: it goes on
        NCHECK(r.n.speaking() && r.said("reading_room_3") && r.out.stops == 0);
        r.out.silent = true;                                             // its stream running dry a moment, in the other room
        r.stand(bindery, 0.5f);
        r.out.silent = false;
        NCHECK(r.n.speaking() && r.out.stops == 0);                      // still the same line, not cut
        while (r.n.speaking()) r.stand(bindery, 0.1f);                   // heard out in the Bindery ...
        NCHECK(r.w.heard(cat.voice.lines[size_t(cat.voice.find_line("vo_flett_reading_room_3"))].hash));
        r.stand(bindery, 12);
        NCHECK(r.said("bindery_2") && r.out.hurried == 0);               // ... and the Bindery's follows it by 8 s, not at once
    }
    // A LINE BELONGS TO THE ROOM THE KEEPER IS IN (the door run): the Reading Room speaks, the keeper goes on through four
    // rooms quickly and stops in the last. Those he only passed through say nothing (and speak on a later visit); the one he
    // stands in speaks once the line playing has ended, and 8 s after it -- never silent for good because of earlier rooms
    {
        House r(cat);
        std::vector<int> rooms_in;                                       // every room's entrance is looked at, as the game does
        for (size_t g = 0; g < cat.voice.groups.size(); ++g) if (cat.voice.groups[g].entrance) { rooms_in.push_back(int(g)); r.n.place(int(g), false, 0, 0.f, r.w); }
        const auto in = [&](const char* id_, float seconds) {
            const int at = cat.voice.find_group(id_);
            r.f.room = cat.voice.groups[size_t(at)].room;
            for (float t = 0.f; t < seconds * 1000.f; t += r.f.dt_ms) {
                for (int g : rooms_in) r.n.place(g, g == at, 0, r.f.dt_ms, r.w);
                r.out.run(r.f.dt_ms);
                r.n.tick(r.f, r.w, r.out);
            }
        };
        in(id, 5);
        NCHECK(r.said("reading_room_3"));
        const char* through[] = { "enter-bindery", "enter-map-gallery", "enter-chandlery" };
        for (const char* g : through) in(g, 4);
        in("enter-long-stair", 120);
        bool passed = false;
        for (const std::string& s : r.out.said) passed = passed || s == "vo_flett_bindery_2" || s.rfind("vo_flett_map_gallery", 0) == 0 || s.rfind("vo_flett_chandlery", 0) == 0;
        if (!r.said("long_stair_1")) std::printf("  narration: the door run: %d said, the last %s, %s\n", r.out.started, r.out.said.back().c_str(), r.n.waiting() >= 0 ? cat.voice.groups[size_t(r.n.waiting())].id.c_str() : "none waiting");
        NCHECK(r.said("long_stair_1") && r.out.started == 2 && !passed && r.out.hurried == 0 && r.n.queued() == 0);
        in("enter-chandlery", 70);                                       // and a room passed through speaks on the next visit
        in("enter-bindery", 60);
        NCHECK(r.said("bindery_2"));
    }
    // A SPOT IN THE ROOM waits three minutes after the room's own speech, and then for the next arrival; it never queues behind it
    const int door = cat.voice.find_group("enter-map-gallery"), globe = cat.voice.find_group("great-globe");
    const auto walk = [&](House& s, float seconds, bool at_globe) {
        s.f.room = cat.voice.groups[size_t(door)].room;
        for (float u = 0.f; u < seconds * 1000.f; u += 100.f) { s.n.place(door, true, 0, 100.f, s.w); s.n.place(globe, at_globe, 0, 100.f, s.w); s.out.run(100.f); s.n.tick(s.f, s.w, s.out); }
    };
    House s(cat);
    s.n.place(door, false, 0, 0.f, s.w);
    s.n.place(globe, false, 0, 0.f, s.w);
    walk(s, 1, false);
    walk(s, 10, true);                                                   // straight to the globe
    NCHECK(s.said("map_gallery_10") && s.n.queued() == 0);
    while (s.n.speaking()) walk(s, 1, true);
    walk(s, 240, true);                                                  // still standing there: not an arrival
    NCHECK(s.out.started == 1);
    walk(s, 2, false);
    walk(s, 5, true);
    NCHECK(s.out.started == 2 && s.said("map_gallery_2"));
    House early(cat);
    early.n.place(door, false, 0, 0.f, early.w);
    early.n.place(globe, false, 0, 0.f, early.w);
    walk(early, 5, false);
    while (early.n.speaking()) walk(early, 1, false);
    walk(early, 170, false);
    walk(early, 8, true);                                                // too soon, and gone again
    walk(early, 10, false);
    NCHECK(early.out.started == 1);
    walk(early, 5, true);
    NCHECK(early.said("map_gallery_2"));
}

void test_versions(const Catalog& cat) {
    // a pair plays one version all through a run, and the other in the next: by what the browser last kept
    House a(cat);
    a.stand("great-globe", 5);
    NCHECK(a.said("map_gallery_2"));
    a.finish();
    NCHECK(a.w.version_ == 1 && a.w.next_ == 2);
    a.run(10);
    a.n.event(cat.voice.find_group("the-letter-down"), a.w);
    a.run(3);
    NCHECK(a.said("opening_1"));
    House b(cat);                                                        // the next run
    b.w.next_ = a.w.next_;
    b.n.event(cat.voice.find_group("the-letter-down"), b.w);
    b.run(3);
    NCHECK(b.said("opening_2"));
    b.finish();
    NCHECK(b.w.version_ == 2 && b.w.next_ == 1);
    b.run(10);
    b.stand("great-globe", 5);
    NCHECK(b.said("map_gallery_11"));
    b.finish();
    b.run(10);
    b.leave("great-globe", 70);
    b.stand("great-globe", 5);
    NCHECK(b.said("map_gallery_3"));                                     // (either version is the place's first line heard)
    House c(cat);                                                        // a save of the first run, loaded after the second: still its own
    c.w.version_ = 1;
    c.w.next_ = 2;
    c.n.event(cat.voice.find_group("write-back"), c.w);
    c.run(3);
    NCHECK(c.said("write_back_1"));
}

void test_player(const Catalog& cat) {
    // THE KEY: over at once, and heard
    House h(cat);
    const int wake = h.item("the-widows-wake.v1");
    h.n.book_closed(wake, 8000, h.w);
    h.run(6);
    NCHECK(h.n.speaking() && h.n.stop(h.out) && !h.n.speaking() && h.out.stops == 1 && h.w.heard_.size() == 1 && h.out.text.empty() && !h.out.under);
    NCHECK(!h.n.stop(h.out));
    // THE SWITCH: what speaks stops, nothing waits, nothing starts -- and nothing is used up: on again, it is all still to come
    House o(cat);
    o.n.book_closed(wake, 8000, o.w);
    o.run(6);
    const std::string line = o.out.said.back();
    o.f.on = false;
    o.run(1);
    NCHECK(!o.n.speaking() && o.out.stops == 1 && o.w.heard_.empty());
    o.n.book_closed(wake, 8000, o.w);
    o.n.event(cat.voice.find_group("write-back"), o.w);
    o.run(700);
    NCHECK(o.out.started == 1 && !o.n.ending_holds());
    o.f.on = true;
    o.run(5);
    NCHECK(o.out.started == 1);
    o.n.book_closed(wake, 8000, o.w);
    o.run(3);
    NCHECK(o.out.started == 2 && o.out.said.back() == line);
    // WHAT IS HEARD IS KEPT: another world (a load) with the body's record: not said again; without it: said
    o.finish();
    NCHECK(o.w.heard_.size() == 1);
    const int g = cat.voice.group_of_item(wake);
    const int next = o.n.pick(g, wake, 0, o.w);
    o.n.reset();
    NCHECK(o.n.pick(g, wake, 0, o.w) == next && cat.voice.lines[size_t(next)].id != line);
    o.w.heard_.clear();
    NCHECK(cat.voice.lines[size_t(o.n.pick(g, wake, 0, o.w))].id == line);
    // a clip that cannot be had: let go, not heard, and not tried for ever; the clocks as they were
    House f(cat);
    f.out.fails = true;
    f.n.book_closed(wake, 8000, f.w);
    f.run(5);
    NCHECK(f.out.started == 1 && !f.n.speaking() && f.w.heard_.empty() && f.n.since_ms() > 1e8f);
    f.out.fails = false;
    f.n.book_closed(wake, 8000, f.w);
    f.run(5);
    NCHECK(f.out.started == 2 && f.out.said[1] != f.out.said[0]);
    House s(cat);                                                        // one that never comes
    s.out.silent = true;
    s.n.book_closed(wake, 8000, s.w);
    s.run(40);
    NCHECK(!s.n.speaking() && s.w.heard_.empty());
}

void test_endings(const Catalog& cat) {
    for (const char* e : { "hold-the-wheel", "turn-together", "write-back" }) {
        House h(cat);
        h.f.puzzle = true;                                               // the hands at the puzzle that made it
        h.n.event(cat.voice.find_group(e), h.w);
        NCHECK(h.n.ending_holds());                                      // (the Turning waits from here ...)
        h.run(3);
        NCHECK(h.out.started == 1);
        h.run(20);
        NCHECK(h.n.ending_holds());
        h.finish();
        h.run(1);
        NCHECK(!h.n.ending_holds());                                     // (... to here)
        h.n.event(cat.voice.find_group(e), h.w);                         // tried again: once a run
        h.run(60);
        NCHECK(h.out.started == 1);
    }
    // AN ENDING WAITS ITS TURN TOO, behind what was triggered before it; and it finds room where no other would
    House w(cat);
    const int wake = w.item("the-widows-wake.v1");
    w.n.book_closed(wake, 8000, w.w);
    w.run(3);
    for (const char* b : { "the-saltmarsh-romance.v1", "the-saltmarsh-romance.v2", "the-saltmarsh-romance.v3", "the-widows-wake.v2" }) w.n.book_closed(w.item(b), 8000, w.w);
    w.n.event(cat.voice.find_group("hold-the-wheel"), w.w);
    NCHECK(w.n.queued() == 5 && w.out.started == 1);
    for (int k = 0; k < 4; ++k) { w.finish(); w.run(9); }
    NCHECK(w.out.started == 5 && !w.said("hold_the_wheel_1"));
    w.finish();
    w.run(9);
    NCHECK(w.said("hold_the_wheel_1") && w.out.overlaps == 0 && w.out.hurried == 0);
    // THE HOUSE TURNING: what speaks is finished, what only waited is let go, and the ending's line follows: the dark is for those two
    House t(cat);
    t.n.book_closed(wake, 8000, t.w);
    t.run(5);
    t.n.book_closed(t.item("the-saltmarsh-romance.v1"), 8000, t.w);
    t.n.event(cat.voice.find_group("write-back"), t.w);
    t.f.turning = true;
    t.run(1);
    NCHECK(t.n.queued() == 1 && t.n.ending_holds() && t.out.started == 1);
    t.n.book_closed(t.item("the-dipping-book.v1"), 8000, t.w);           // (and nothing new but an ending)
    NCHECK(t.n.queued() == 1);
    t.finish();
    NCHECK(t.n.ending_holds());
    t.run(9);
    NCHECK(t.said("write_back_1") && t.out.started == 2);
    t.finish();
    t.run(1);
    NCHECK(!t.n.ending_holds());
    int longest = 0, ending = 0;                                         // the most the dark has to last, against what it may
    for (const VoiceGroup& g : cat.voice.groups)
        for (const VoiceUse& u : g.uses)
            for (int l : { int(u.line), int(cat.voice.lines[size_t(u.line)].second) })
                if (l >= 0) { longest = std::max(longest, int(cat.voice.lines[size_t(l)].ms)); if (g.ending) ending = std::max(ending, int(cat.voice.lines[size_t(l)].ms)); }
    std::printf("  narration: the dark of a Turning: at most %d s for a line already begun, a pause and the ending's (it may last %d)\n",
                (longest + cat.voice.t.follow_ms + ending + 3000) / 1000, int(cat.voice.turning_waits_max_ms / 1000));
    NCHECK(longest + cat.voice.t.follow_ms + ending + 30000 < cat.voice.turning_waits_max_ms);
}

} // namespace

// CO-OP: A LINE THE HOUSE HEARS (docs/multiplayer.md). Another keeper's page began a line: this page says it at once (unless
// one sounds here, or the switch is off), never marks it heard (its sayer marks the house's record), and does not stop it
// for being in another room; the same line waiting here is let go.
void test_house(const Catalog& cat) {
    const VoiceData& d = cat.voice;
    int place = -1, other_room = -1;
    for (size_t g = 0; g < d.groups.size() && place < 0; ++g) if (d.groups[g].kind == VOICE_PLACE && !d.groups[g].ending) place = int(g);
    NCHECK(place >= 0);
    if (place < 0) return;
    const int line = d.groups[size_t(place)].uses[0].line;
    for (size_t g = 0; g < d.groups.size(); ++g) if (d.groups[g].kind == VOICE_PLACE && d.groups[g].room != d.groups[size_t(place)].room) { other_room = d.groups[g].room; break; }
    NCHECK(d.find_line_hash(d.lines[size_t(line)].hash) == line);
    NCHECK(d.group_of_line(line) == place);
    NCHECK(d.find_line_hash(0) == -1);
    for (size_t i = 0; i < d.lines.size(); ++i)                       // a second version belongs to its first's group
        if (d.lines[i].second >= 0) { NCHECK(d.group_of_line(d.lines[i].second) == d.group_of_line(int(i))); NCHECK(d.group_of_line(int(i)) >= 0); }
    {   // said at once, to its end, and not marked here
        House b(cat);
        b.f.room = other_room;
        NCHECK(b.n.hear(line, place, true, b.out));
        NCHECK(b.n.speaking() && b.out.said.size() == 1 && b.out.said.back() == d.lines[size_t(line)].id);
        b.finish();
        NCHECK(!b.n.speaking());
        NCHECK(b.w.heard_.empty());
        NCHECK(b.out.overlaps == 0);
    }
    {   // not stopped for being in another room while its clip is still coming
        House b(cat);
        b.out.silent = true;
        b.f.room = other_room;
        NCHECK(b.n.hear(line, place, true, b.out));
        b.run(2.f);
        NCHECK(b.n.speaking() && b.out.stops == 0);
    }
    {   // one sounding here already: refused; the switch off: refused; no such line: refused
        House b(cat);
        NCHECK(b.n.hear(line, place, true, b.out));
        NCHECK(!b.n.hear(d.groups[size_t(place)].uses.back().line, place, true, b.out));
        NCHECK(b.out.started == 1);
        House c(cat);
        NCHECK(!c.n.hear(line, place, false, c.out));
        NCHECK(!c.n.hear(-1, place, true, c.out) && !c.n.hear(int(d.lines.size()), place, true, c.out));
        NCHECK(c.out.started == 0);
    }
    {   // the keeper's own page, alone, says and marks as ever (the flag is the shared line's only)
        House a(cat);
        a.stand(d.groups[size_t(place)].id.c_str(), 30.f);
        a.finish();
        NCHECK(!a.w.heard_.empty());
    }
}

int test_narration(int* checks, const mm::Catalog& cat) {
    g_nc = checks;
    g_nf = 0;
    test_data(cat);
    test_scene(cat);
    test_sets(cat);
    test_timing(cat);
    test_any_order(cat);
    test_busy(cat);
    test_quiet(cat);
    test_gates(cat);
    test_places(cat);
    test_entrances(cat);
    test_versions(cat);
    test_player(cat);
    test_endings(cat);
    test_house(cat);
    return g_nf;
}
