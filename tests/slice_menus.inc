// THE MENUS AFTER A LOAD ARE THE MENUS BEFORE IT. A load builds the HUD again as it was authored, and whatever the game had
// set on it as it ran is to be done again: v0.1.1's menus took no click after Continue, Settings lost its last rows and its
// Back button, and nothing had noticed -- the new nodes have the old ones' numbers. So every node on the screen is listed,
// by its PATH (never its number), page by page, before a save is loaded and after it, and after a new scene with no save
// (a new run): what is there, whether it takes the pointer, its place and size. Included by test_slice.cpp
#include "../src/mm_menu_frame.h"
extern "C" {
int bliss_ui_at(int i);
float bliss_ui_get(int e, int f);
float bliss_ui_rect(int e, int k);
void bliss_pointer_lock_feed(int locked);
void bliss_set_viewport(float w, float h, float dpr);
void bliss_ui_set_player_scale(float s);
void bliss_input_key(unsigned code_hash, int down);
int bliss_ui_pointer_move(float x, float y);
int bliss_ui_pointer_button(int down, float x, float y);
}
namespace mm { void sound_panel_set_open(bool on); bool learned_popup_open(); }
struct MenuNode { bool hit; int rect[4]; };
typedef std::map<std::string, MenuNode> MenuPage;
static std::string menu_path(int e) {
    auto& ents = game::W_entities();
    std::string p;
    for (int k = e; k > 0 && ents.is_object(k); k = ents.parent(k)) {
        const char* n = object_name(k);
        if (!std::strcmp(n, "Canvas")) break;
        int nth = 0;                                          // among its same-named siblings, in order
        const int up = ents.parent(k);
        for (int s = up > 0 ? ents.first_child(up) : -1; s >= 0 && s != k; s = ents.next_sibling(s)) nth += !std::strcmp(object_name(s), n);
        char b[96];
        std::snprintf(b, sizeof(b), "/%s[%d]", n, nth);
        p = b + p;
    }
    return p;
}
static MenuPage menu_page() {
    MenuPage m;
    for (int i = 0, e; (e = bliss_ui_at(i)) >= 0 && i < 100000; ++i) {
        MenuNode n;
        n.hit = bliss_ui_get(e, 1) > 0.5f;
        bool up = true;                                       // shown, and every parent
        for (int k = e; k > 0 && up; k = game::W_entities().parent(k)) up = bliss_ui_get(k, 0) > 0.5f || !std::strcmp(object_name(k), "Canvas");
        if (!up) continue;
        const std::string path = menu_path(e);
        // (a room's name for its moment, mm_play_moments.cpp, is no menu: it comes and goes with where the keeper walks, and
        //  a save loaded rightly shows none for a room already seen)
        if (!path.rfind("/Room Moment", 0)) continue;
        for (int k = 0; k < 4; ++k) n.rect[k] = int(std::lround(bliss_ui_rect(e, k)));
        m[path] = n;
    }
    return m;
}
static const char* const MENU_PAGES[] = { "in play", "the pause card", "Settings", "the learned card" };
// each page opened and listed; the game left in play
// (the learned card only when asked: it comes up once in a world, so the round that warms the others leaves it)
static std::vector<MenuPage> menu_pages(bool with_card) {
    std::vector<MenuPage> all;
    auto esc = [] {                                           // the pause card, as the pointer let go under the lock opens it
        game::world_pointer_lock(true); bliss_pointer_lock_feed(1); ticks(1);
        bliss_pointer_lock_feed(0); ticks(3);
    };
    auto resume = [] {
        const int b = E("HUD Pause Button 0");
        const auto t0 = std::chrono::steady_clock::now();     // (two clicks within 150 ms are one)
        while (std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(200)) {}
        bliss_ui_pointer_button(1, bliss_ui_rect(b, 0) + 5.f, bliss_ui_rect(b, 1) + 5.f); bliss_frame(16.0);
        bliss_ui_pointer_button(0, bliss_ui_rect(b, 0) + 5.f, bliss_ui_rect(b, 1) + 5.f); bliss_frame(16.0);
        bliss_ui_pointer_move(2.f, 400.f); ticks(2);
    };
    const i32 taught = P(g_pl)->taught[int(TEACH_learned_mark) >> 4];
    const i32 seen = i32(3u << ((int(TEACH_learned_mark) & 15) * 2));
    P(g_pl)->taught[int(TEACH_learned_mark) >> 4] = taught | seen;   // (the card kept down till its turn)
    ticks(4);
    all.push_back(menu_page());
    esc();
    CHECK(pause_card_open());
    all.push_back(menu_page());
    sound_panel_set_open(true); ticks(3);
    all.push_back(menu_page());
    sound_panel_set_open(false); ticks(2);
    resume();
    CHECK(!pause_card_open());
    if (!with_card) { game::world_pointer_lock(false); ticks(2); return all; }
    body_learn(P(g_pl), fact_hash("mark"), "");
    P(g_pl)->taught[int(TEACH_learned_mark) >> 4] = taught & ~seen;
    ticks(4);
    if (!learned_popup_open()) std::printf("  (the learned card is not up: knows mark %d, taught %d, pause %d, controls %d, reading %d, turning %d)\n", spells_knows(spell_view(P(g_pl)), fact_hash("mark")),
                                           teach_count(TEACH_learned_mark), pause_card_open(), controls_open(), P(g_pl)->reading, library()->turning);
    CHECK(learned_popup_open());
    all.push_back(menu_page());
    for (int k = 0; k < 40; ++k) bliss_frame(16.0);           // (a click closes it, after its first half second)
    bliss_ui_pointer_button(1, 640.f, 300.f); bliss_frame(16.0);
    bliss_ui_pointer_button(0, 640.f, 300.f); bliss_frame(16.0);
    bliss_ui_pointer_move(2.f, 400.f);
    ticks(2);
    CHECK(!learned_popup_open());
    P(g_pl)->taught[int(TEACH_learned_mark) >> 4] = taught | seen;
    game::world_pointer_lock(false);
    ticks(2);
    return all;
}
static int menus_differ(const char* when, const std::vector<MenuPage>& a, const std::vector<MenuPage>& b) {
    int bad = 0;
    for (size_t p = 0; p < a.size() && p < b.size(); ++p) {
        int gone = 0, extra = 0, dead = 0, moved = 0;
        auto say = [&](const char* what, const std::string& path, const MenuNode* x, const MenuNode* y) {
            if (++bad > 12) return;
            std::printf("  (%s, %s: %s %s", when, MENU_PAGES[p], path.c_str(), what);
            if (x && y) std::printf(": %d %d %d %d -> %d %d %d %d", x->rect[0], x->rect[1], x->rect[2], x->rect[3], y->rect[0], y->rect[1], y->rect[2], y->rect[3]);
            std::printf(")\n");
        };
        for (const auto& n : a[p]) {
            const auto it = b[p].find(n.first);
            if (it == b[p].end()) { ++gone; say("is gone", n.first, nullptr, nullptr); continue; }
            if (it->second.hit != n.second.hit) { ++dead; say(n.second.hit ? "no longer takes the pointer" : "now takes the pointer", n.first, nullptr, nullptr); }
            for (int k = 0; k < 4; ++k) if (std::abs(it->second.rect[k] - n.second.rect[k]) > 1) { ++moved; say("has moved or changed size", n.first, &n.second, &it->second); break; }
        }
        for (const auto& n : b[p]) if (!a[p].count(n.first)) { ++extra; say("is new", n.first, nullptr, nullptr); }
        std::printf("the menus, %s, %s: %d nodes; %d gone, %d new, %d that take the pointer otherwise, %d moved\n", when, MENU_PAGES[p], int(a[p].size()), gone, extra, dead, moved);
    }
    return bad;
}
static void menus_after_load_check() {
    bliss_set_viewport(1280.f, 720.f, 1.f);
    CHECK(load_scene());                                      // (a house of its own: what came before has used the card up)
    g_pl = E("Librarian");
    ticks(20);
    const int vest = E("Room: Vestibule");
    put_player(X(vest, 0), X(vest, 2));
    ticks(20);
    menu_pages(false);                                        // (once round first: what is made the first time it is wanted)
    const int n = bliss_serialize();
    CHECK(n > 0);
    const std::vector<unsigned char> save(bliss_serialized(), bliss_serialized() + (n > 0 ? n : 0));
    const std::vector<MenuPage> before = menu_pages(true);
    CHECK(before.size() == 4 && before[0].size() > 20 && before[1].size() > before[0].size() && before[2].size() > 30);
    // ---- a save loaded ----
    CHECK(load_scene() && bliss_deserialize_now(save.data(), int(save.size())) != 0);
    g_pl = E("Librarian");
    ticks(20);
    menu_pages(false);
    CHECK_EQ(menus_differ("a save loaded", before, menu_pages(true)), 0);
    // ---- the house built again with no save over it, as a new run has it ----
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(8);
    put_player(X(E("Room: Vestibule"), 0), X(E("Room: Vestibule"), 2));
    ticks(20);
    menu_pages(false);
    CHECK_EQ(menus_differ("the house built again", before, menu_pages(true)), 0);
}

// NO SPELL NOT YET FOUND IS NAMED IN THE UPGRADES MENU: every node of every branch clicked, and every word then on the screen read. A keeper
// who has just come has found none; with one learned, that one is named and the rest still are not
static bool ui_shown(int e) {                                 // it, and every parent
    for (int k = e; k > 0; k = game::W_entities().parent(k)) if (bliss_ui_get(k, 0) < 0.5f && std::strcmp(object_name(k), "Canvas")) return false;
    return true;
}
static bool menu_says(const std::string& word) {              // as a word of its own, on any node shown
    for (int i = 0, e; (e = bliss_ui_at(i)) >= 0 && i < 100000; ++i) {
        const char* t = game::world_ui_text(e);
        if (!t || !*t) continue;
        if (!ui_shown(e)) continue;
        for (const char* p = t; (p = std::strstr(p, word.c_str())) != nullptr; ++p)
            if ((p == t || !std::isalpha(static_cast<unsigned char>(p[-1]))) && !std::isalpha(static_cast<unsigned char>(p[word.size()]))) return true;
    }
    return false;
}
static void unfound_names_check() {
    bliss_set_viewport(1920.f, 1080.f, 1.f);
    CHECK(load_scene());
    g_pl = E("Librarian");
    ticks(10);
    const SpellBook& b = catalog().spellbook;
    for (const char* learned : { "", "mend" }) {
        if (*learned) learn(learned, 3);
        upgrade_panel_set_open(true);
        game::world_pointer_lock(false);
        ticks(4);
        CHECK(menu::open());
        int clicks = 0, found_named = 0;
        std::set<std::string> told;
        const auto read_all = [&]() {
            const SpellView v = spell_view(P(g_pl));
            for (int i = 0; i < b.spell_count; ++i) {
                if (!menu_says(b.spells[i].name)) continue;
                if (spells_knows(v, b.spells[i].hash)) { ++found_named; continue; }
                if (told.insert(b.spells[i].name).second) std::printf("  (the Upgrades menu names \"%s\", not yet found)\n", b.spells[i].name);
            }
        };
        // what takes the pointer, by place: the tabs first (the row under the title), then each branch's nodes
        const auto hits = [&](float top, float bottom) {
            std::vector<std::pair<float, float>> at;
            for (int i = 0, e; (e = bliss_ui_at(i)) >= 0 && i < 100000; ++i) {
                if (bliss_ui_get(e, 1) < 0.5f || !ui_shown(e)) continue;
                const float x = bliss_ui_rect(e, 0), y = bliss_ui_rect(e, 1), w = bliss_ui_rect(e, 2), h = bliss_ui_rect(e, 3);
                if (w > 600.f || w < 8.f || y + h / 2.f < top || y + h / 2.f > bottom) continue;
                at.emplace_back(x + w / 2.f, y + h / 2.f);
            }
            return at;
        };
        const auto click = [&](const std::pair<float, float>& at) {
            bliss_ui_pointer_move(at.first, at.second); bliss_frame(16.0);
            bliss_ui_pointer_button(1, at.first, at.second); bliss_frame(16.0);
            bliss_ui_pointer_button(0, at.first, at.second); bliss_frame(16.0); bliss_frame(16.0);
            ++clicks;
        };
        read_all();
        const auto tabs = hits(110.f, 190.f);
        CHECK_EQ(int(tabs.size()), 5);
        for (const auto& t : tabs) {
            click(t);
            read_all();
            for (const auto& n : hits(204.f, 1060.f)) {
                if (n.first > 1390.f) continue;                // (the side panel's own button: it would buy)
                click(n);
                read_all();
            }
        }
        std::printf("upgrades: %d nodes clicked, %d names not yet found told, a found one named %d times\n", clicks, int(told.size()), found_named);
        CHECK(told.empty());
        CHECK(clicks > 60);
        if (*learned) CHECK(found_named > 0);                  // (the reading does see names)
        upgrade_panel_set_open(false);
        ticks(3);
        CHECK(!menu::open());
    }
}
