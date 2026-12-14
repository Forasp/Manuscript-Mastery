// Input action tables: a project's own (project.json "actions").
//
// The engine has no actions of its own and no default table. A project declares the actions
// its game has — name, description, default keys, optionally a handler a game registered — and
// the shell hands that table to the engine (bliss_actions_begin / _add / _commit). With none
// declared there are no actions; a tool or viewer reads the raw devices (InputSystem).
#include "game_actions.h"

#include <cstdio>
#include <cstring>

namespace game {


static bliss::InputSystem* g_in = nullptr;

// ---- registered handlers (by name) ------------------------------------------
static constexpr int HANDLER_CAP = 64;
struct NamedHandler { char name[bliss::InputSystem::NAME_LEN]; GameActionFn fn; };
static NamedHandler g_handlers[HANDLER_CAP];
static int g_handler_count = 0;

void game_register_action_handler(const char* name, GameActionFn fn) {
    if (!name || !*name || !fn) return;
    for (int i = 0; i < g_handler_count; ++i)
        if (std::strncmp(g_handlers[i].name, name, sizeof(g_handlers[i].name)) == 0) {
            g_handlers[i].fn = fn;
            return;
        }
    if (g_handler_count >= HANDLER_CAP) return;
    std::strncpy(g_handlers[g_handler_count].name, name, sizeof(g_handlers[0].name) - 1);
    g_handlers[g_handler_count].fn = fn;
    ++g_handler_count;
}
static GameActionFn handler_named(const char* name) {
    if (!name || !*name) return nullptr;
    for (int i = 0; i < g_handler_count; ++i)
        if (std::strncmp(g_handlers[i].name, name, sizeof(g_handlers[i].name)) == 0)
            return g_handlers[i].fn;
    return nullptr;
}

// ---- the active table ---------------------------------------------------------
// A project's rows; their strings live in g_proj_text.
static constexpr int ROW_CAP = 96;
static constexpr int KEYS_PER_ROW = 4;
struct Row {
    const char* name;
    const char* desc;
    GameActionFn fn;
    const char* keys[KEYS_PER_ROW + 1];
    unsigned short id;
    bool axis;                         // given an axis scale (project.json "axis")
    float per_count, per_second;
};
static Row g_proj[ROW_CAP];
static int g_proj_count = 0;           // committed rows
static Row g_pend[ROW_CAP];
static int g_pend_count = 0;           // rows since begin()
static char g_proj_text[2][16384];     // [0] committed, [1] pending (strings of the rows)
static unsigned g_text_used = 0;       // in [1]
static char g_proj_name[2][64];
static bool g_proj_active = false;

static const Row* active_rows(unsigned* n) {
    *n = g_proj_active ? unsigned(g_proj_count) : 0u;
    return g_proj;
}

static unsigned short register_name(const char* name) {
    if (!g_in || !name || !*name) return 0xFFFF;
    return g_in->register_action(name);
}

void game_actions_register(bliss::InputSystem& in) { g_in = &in; }

void game_actions_bind_defaults(bliss::InputSystem& in) {
    in.clear_bindings();
    unsigned n;
    const Row* rows = active_rows(&n);
    for (unsigned i = 0; i < n; ++i) {
        if (rows[i].id == 0xFFFF) continue;
        for (const char* const* c = rows[i].keys; *c; ++c)
            in.bind(bliss::input_hash(*c), rows[i].id);
        // the project's axis scale; the player's sensitivity is laid over it by the shell
        in.axis_reset(rows[i].id);
        if (rows[i].axis) in.axis_set_scale(rows[i].id, rows[i].per_count, rows[i].per_second);
    }
}

void game_actions_dispatch(const bliss::InputEvent& e) {
    unsigned n;
    const Row* rows = active_rows(&n);
    for (unsigned i = 0; i < n; ++i)
        if (rows[i].id == e.action) {
            if (rows[i].fn) rows[i].fn(e);
            return;
        }
}

unsigned short game_action_id(const char* name) {
    return register_name(name);       // idempotent: a known name returns its id
}

// ---- a project's table ----------------------------------------------------------
static const char* pend_str(const char* s, unsigned max_len) {
    if (!s) s = "";
    unsigned len = unsigned(std::strlen(s));
    if (len > max_len) len = max_len;
    if (g_text_used + len + 1 > sizeof(g_proj_text[1])) return nullptr;
    char* out = g_proj_text[1] + g_text_used;
    std::memcpy(out, s, len);
    out[len] = 0;
    g_text_used += len + 1;
    return out;
}

void game_actions_project_begin(const char* project) {
    g_pend_count = 0;
    g_text_used = 0;
    std::snprintf(g_proj_name[1], sizeof(g_proj_name[1]), "%s", project ? project : "");
}

bool game_actions_project_add(const char* name, const char* desc,
                              const char* keys_csv, const char* handler) {
    if (!name || !*name || std::strlen(name) >= bliss::InputSystem::NAME_LEN) return false;
    if (g_pend_count >= ROW_CAP) return false;
    for (int i = 0; i < g_pend_count; ++i)           // one row per name
        if (std::strcmp(g_pend[i].name, name) == 0) return false;
    Row r{};
    r.name = pend_str(name, bliss::InputSystem::NAME_LEN - 1);
    r.desc = pend_str(desc, 200);
    if (!r.name || !r.desc) return false;
    r.fn = handler_named(handler);
    int k = 0;
    const char* p = keys_csv ? keys_csv : "";
    while (*p && k < KEYS_PER_ROW) {
        while (*p == ',' || *p == ' ') ++p;
        const char* s = p;
        while (*p && *p != ',') ++p;
        unsigned len = unsigned(p - s);
        while (len && s[len - 1] == ' ') --len;
        if (!len || len > 31) continue;
        char tmp[32];
        std::memcpy(tmp, s, len);
        tmp[len] = 0;
        const char* key = pend_str(tmp, 31);
        if (!key) return false;
        r.keys[k++] = key;
    }
    r.keys[k] = nullptr;
    r.id = register_name(r.name);
    if (r.id == 0xFFFF) return false;               // the InputSystem's name table is full
    g_pend[g_pend_count++] = r;
    return true;
}

bool game_actions_project_axis(const char* name, float per_count, float per_second) {
    if (!name) return false;
    for (int i = 0; i < g_pend_count; ++i)
        if (std::strcmp(g_pend[i].name, name) == 0) {
            g_pend[i].axis = true;
            g_pend[i].per_count = per_count;
            g_pend[i].per_second = per_second;
            return true;
        }
    return false;
}

void game_actions_project_commit() {
    // the pending strings become the committed ones; rows are re-pointed
    std::memcpy(g_proj_text[0], g_proj_text[1], g_text_used);
    const std::ptrdiff_t shift = g_proj_text[0] - g_proj_text[1];
    auto moved = [shift](const char* s) -> const char* { return s ? s + shift : nullptr; };
    for (int i = 0; i < g_pend_count; ++i) {
        Row r = g_pend[i];
        r.name = moved(r.name);
        r.desc = moved(r.desc);
        for (int k = 0; k < KEYS_PER_ROW && r.keys[k]; ++k) r.keys[k] = moved(r.keys[k]);
        g_proj[i] = r;
    }
    g_proj_count = g_pend_count;
    std::memcpy(g_proj_name[0], g_proj_name[1], sizeof(g_proj_name[0]));
    g_proj_active = true;
    if (g_in) {
        g_in->release_all();
        game_actions_bind_defaults(*g_in);
    }
}

void game_actions_project_reset() {
    g_proj_active = false;
    g_proj_count = 0;
    if (g_in) {
        g_in->release_all();
        game_actions_bind_defaults(*g_in);
    }
}

int game_actions_project_active() { return g_proj_active ? 1 : 0; }

// ---- enumeration ------------------------------------------------------------------
static int put_escaped(char* buf, int n, int cap, const char* s) {
    for (; s && *s && n < cap - 8; ++s) {
        const unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { buf[n++] = '\\'; buf[n++] = char(c); }
        else if (c < 0x20) n += std::snprintf(buf + n, cap - n, "\\u%04x", c);
        else buf[n++] = char(c);
    }
    return n;
}

const char* game_actions_json() {
    static char buf[24576];
    const int cap = int(sizeof(buf));
    unsigned count;
    const Row* rows = active_rows(&count);
    int n = std::snprintf(buf, cap, "{\"game\":\"");
    n = put_escaped(buf, n, cap, g_proj_active ? g_proj_name[0] : "");
    n += std::snprintf(buf + n, cap - n, "\",\"project_table\":%d,\"actions\":[", g_proj_active ? 1 : 0);
    for (unsigned i = 0; i < count && n < cap - 256; ++i) {
        const Row& a = rows[i];
        n += std::snprintf(buf + n, cap - n, "%s{\"id\":%u,\"name\":\"", i ? "," : "", a.id);
        n = put_escaped(buf, n, cap, a.name);
        n += std::snprintf(buf + n, cap - n, "\",\"desc\":\"");
        n = put_escaped(buf, n, cap, a.desc);
        n += std::snprintf(buf + n, cap - n, "\",\"defaults\":[");
        for (const char* const* c = a.keys; *c; ++c) {
            n += std::snprintf(buf + n, cap - n, "%s\"", c == a.keys ? "" : ",");
            n = put_escaped(buf, n, cap, *c);
            n += std::snprintf(buf + n, cap - n, "\"");
        }
        n += std::snprintf(buf + n, cap - n, "]");
        // an AXIS (input.h): the shell's settings path offers sensitivity and invert for it
        if (g_in && g_in->is_axis(a.id)) {
            const bliss::InputSystem::AxisTuning t = g_in->axis_tuning(a.id);
            n += std::snprintf(buf + n, cap - n, ",\"axis\":true,\"per_count\":%g,\"per_second\":%g",
                               double(t.per_count), double(t.per_second));
        }
        n += std::snprintf(buf + n, cap - n, "}");
    }
    std::snprintf(buf + n, cap - n, "]}");
    return buf;
}

} // namespace game
