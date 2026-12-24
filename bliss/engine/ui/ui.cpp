// BlissUI implementation. See ui.h for the model and the rules.
#include "ui.h"
#include "../core/datatable.h"
#include "../scene/components.h"
#include "../scene/entity.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

namespace bliss {

// ---- component declarations -------------------------------------------------
static const FieldDef CANVAS_FIELDS[] = {
    { "ref_w", 1600000, 100000, 8000000, 10000 },
    { "ref_h", 900000, 100000, 8000000, 10000 },
    { "scale_mode", 1000, 0, 2000, 1000 },   // 0 constant, 1000 height, 2000 fit
};
static const FieldDef RECT_FIELDS[] = {
    { "visible", 1000, 0, 1000, 1000 },
    { "interactive", 0, 0, 1000, 1000 },
    { "anchor_min_x", 0, 0, 1000, 50 }, { "anchor_min_y", 0, 0, 1000, 50 },
    { "anchor_max_x", 0, 0, 1000, 50 }, { "anchor_max_y", 0, 0, 1000, 50 },
    { "offset_l", 0, -4000000, 4000000, 1000 },
    { "offset_t", 0, -4000000, 4000000, 1000 },
    { "offset_r", -160000, -4000000, 4000000, 1000 },
    { "offset_b", -40000, -4000000, 4000000, 1000 },
    { "pivot_x", 500, 0, 1000, 50 }, { "pivot_y", 500, 0, 1000, 50 },
    // APPENDED — clip my children to my rect. Off, so nothing that exists moves.
    { "clip", 0, 0, 1000, 1000 },
    // APPENDED — turn me and my subtree about my pivot (milli-degrees, clockwise).
    { "rotation", 0, -360000, 360000, 1000 },
};
static const FieldDef IMAGE_FIELDS[] = {
    { "bg_r", 50, 0, 1000, 10 }, { "bg_g", 90, 0, 1000, 10 },
    { "bg_b", 160, 0, 1000, 10 }, { "bg_a", 850, 0, 1000, 10 },
    { "border_r", 230, 0, 1000, 10 }, { "border_g", 360, 0, 1000, 10 },
    { "border_b", 580, 0, 1000, 10 }, { "border_a", 1000, 0, 1000, 10 },
    { "border_w", 1000, 0, 20000, 500 }, { "radius", 3000, 0, 4000000, 1000 },   // 60 -> 4000 px: a ring is a rect whose radius is half its side
    // APPENDED — the texture. See UiImageState for why the default index is
    // -1 and not 0, and why the tint is its own four fields.
    { "sprite", -1, 0, 0, 0, FIELD_STRING },
    { "img_fit", 0, 0, 2000, 1000 },
    { "img_r", 1000, 0, 1000, 10 }, { "img_g", 1000, 0, 1000, 10 },
    { "img_b", 1000, 0, 1000, 10 }, { "img_a", 1000, 0, 1000, 10 },
    // APPENDED 2026-12-16: the border's dash length (0 solid)
    { "border_dash", 0, 0, 200000, 500 },
};
static const FieldDef TEXT_FIELDS[] = {
    { "text", 0, 0, 0, 0, FIELD_STRING },
    { "fg_r", 810, 0, 1000, 10 }, { "fg_g", 890, 0, 1000, 10 },
    { "fg_b", 1000, 0, 1000, 10 }, { "fg_a", 1000, 0, 1000, 10 },
    { "text_size", 14000, 4000, 200000, 1000 },
    { "align", 0, 0, 2000, 1000 },
    // APPENDED — field order inside a component is serialized (.bsb writes a
    // count then the values in order), so a new one goes last and an older
    // scene simply carries fewer values and gets this default.
    { "text_weight", 400000, 100000, 900000, 100000 },
    // APPENDED 2026-11-27: the font family ("" = the UI font), project fonts
    { "font", 0, 0, 0, 0, FIELD_STRING },
    // APPENDED 2026-12-16: milli-em after every character
    { "letter_spacing", 0, -500, 2000, 10 },
};
static const FieldDef BUTTON_FIELDS[] = {
    { "event", 0, 0, 0, 0, FIELD_STRING },
    // APPENDED 2026-12-16: no built-in hover and press look
    { "plain", 0, 0, 1000, 1000 },
};
// A NEW COMPONENT, REGISTERED LAST among the UI types (see register_types).
// Order is a serialized contract, so it goes on the end; the engine's own
// built-ins are registered before the UI block and are untouched, and the
// game's types come after mark_engine_types() and are addressed by NAME in
// every format that persists (.bsb and .bscene both write the component name).
static const FieldDef INPUT_FIELDS[] = {
    { "placeholder", 0, 0, 0, 0, FIELD_STRING },
    { "submit", 0, 0, 0, 0, FIELD_STRING },
    // 127 is the ceiling because UiTextState.text is 128 bytes including its
    // terminator. Stating it in the FieldDef means the inspector will not
    // offer a number the storage cannot honour.
    { "max_len", 64000, 1000, 127000, 1000 },
    { "readonly", 0, 0, 1000, 1000 },
};
static const FieldDef SCROLL_FIELDS[] = {
    { "scroll_x", 0, -4000000, 4000000, 1000 },
    { "scroll_y", 0, -4000000, 4000000, 1000 },
    { "wheel_step", 60000, 1000, 400000, 1000 },
    // APPENDED 2026-12-16: the scroll bar's colour
    { "bar_r", 1000, 0, 1000, 10 }, { "bar_g", 1000, 0, 1000, 10 }, { "bar_b", 1000, 0, 1000, 10 },
};
// APPENDED (2026-11-25), after UiScroll: rich, paginated text and the named styles it uses.
static const FieldDef RICH_FIELDS[] = {
    { "text", 0, 0, 0, 0, FIELD_STRING },
    { "font", -1, 0, 0, 0, FIELD_STRING },
    { "size", 16000, 4000, 400000, 1000 },
    { "fg_r", 900, 0, 1000, 10 }, { "fg_g", 900, 0, 1000, 10 },
    { "fg_b", 900, 0, 1000, 10 }, { "fg_a", 1000, 0, 1000, 10 },
    { "weight", 400000, 100000, 900000, 100000 },
    { "italic", 0, 0, 1000, 1000 },
    { "align", 0, 0, 3000, 1000 },
    { "line_height", 1300, 500, 4000, 50 },
    { "para_space", 6000, 0, 400000, 1000 },
    { "indent", 0, 0, 400000, 1000 },
    { "drop_cap", 0, 0, 8000, 1000 },
    { "page", 0, 0, 100000000, 1000 },
    // APPENDED (2026-11-30): the ink's blend, 1000 = multiply (the document view)
    { "blend", 0, 0, 1000, 1000 },
};
static const FieldDef STYLE_FIELDS[] = {
    { "name", -1, 0, 0, 0, FIELD_STRING },
    { "attrs", -1, 0, 0, 0, FIELD_STRING },
};
// APPENDED (2026-11-28), after UiTextStyle: the multi-line text field (UiTextAreaState)
static const FieldDef TA_FIELDS[] = {
    { "placeholder", 0, 0, 0, 0, FIELD_STRING },
    { "change", 0, 0, 0, 0, FIELD_STRING },
    { "submit", 0, 0, 0, 0, FIELD_STRING },
    { "max_len", 4000000, 1000, 16384000, 1000 },
    { "readonly", 0, 0, 1000, 1000 },
    { "wrap", 1000, 0, 1000, 1000 },
    { "line_height", 1300, 800, 4000, 50 },
    { "scroll_y", 0, 0, 100000000, 1000 },
    // APPENDED (the same day): pushed when the field loses focus
    { "commit", 0, 0, 0, 0, FIELD_STRING },
    // APPENDED 2026-12-16: the selection's colour
    { "sel_r", 290, 0, 1000, 10 }, { "sel_g", 565, 0, 1000, 10 }, { "sel_b", 886, 0, 1000, 10 },
};

// ---- rich text: per-node layouts, named styles, the measurer ----------------------------
// A node's layout is kept here, keyed by its entity, beside the component (whose state is
// fixed-size i32 fields and cannot hold a vector). The text is the authored string unless a
// script set one (`live`), in which case this holds it and intern_strings writes it back.
struct RichEntry {
    std::string text;
    bool live = false;
    i32 idx = -2;                 // the authored text_idx this text was read from
    u32 text_rev = 1;
    u64 key = 0;
    bool laid = false;
    RichLayout layout;
};
struct RichStore final : RichStyleSheet {
    std::unordered_map<i32, RichEntry> nodes;
    std::unordered_map<std::string, std::string> styles;   // define_text_style
    u32 style_rev = 1, measure_rev = 1;
    u32 layout_serial = 0;   // every layout's revision is unique, so a reused node id never matches a stale cache
    RichMeasureFn fn = nullptr;
    void* user = nullptr;
    ComponentSystem* comps = nullptr;
    DataTable* table = nullptr;
    int t_style = -1;
    const char* lookup(const char* name, int len) const override {
        const std::string key(name, usize(len < 0 ? 0 : len));
        auto it = styles.find(key);
        if (it != styles.end()) return it->second.c_str();
        if (!comps || !table || t_style < 0) return nullptr;
        for (u32 i = 0; i < comps->instance_count(u32(t_style)); ++i) {
            const auto* st = static_cast<const UiTextStyleState*>(comps->instance_state(u32(t_style), i));
            if (key == table->get_str(u32(st->name_idx))) return table->get_str(u32(st->attrs_idx));
        }
        return nullptr;
    }
};
static RichStore* g_rich = nullptr;
// a node's layout starts again with the component (a reused entity id must not inherit one)
static void rich_attach(i32 e, void*) { if (g_rich) g_rich->nodes.erase(e); }
static void rich_destroy(i32 e, void*) { if (g_rich) g_rich->nodes.erase(e); }
// any change to a scene's named style re-lays out the text that might use it
static void style_changed(i32, void*, u32) { if (g_rich) ++g_rich->style_rev; }
static void style_attach(i32, void*) { if (g_rich) ++g_rich->style_rev; }

static inline bool utf8_cont(char c) { return (u8(c) & 0xC0u) == 0x80u; }

// ---- the text area: per-node values and layouts (UiTextArea; text_area.h) -----------------
// The value lives here, keyed by its entity, like rich text's: unbounded, where a label's buffer
// is 255 bytes. `live` once a player or a script wrote it (intern_strings writes it back into the
// node's UiText `text` on save); until then it is the authored UiText text.
struct TaEntry {
    std::string text;
    bool live = false;
    bool seen = false;            // read from the node's UiText once
    i32 idx = -2;                 // the authored text_idx it was read from
    u32 text_rev = 1;
    u64 key = 0;
    bool laid = false;
    TaLayout layout;
    bool changed = false;         // a player's edit since the last `change` event
    bool follow = false;          // bring the caret into view at the next layout
    float line_px = 18.f, view_h = 0.f, box_w = 0.f;   // reference px, as of the last layout
    std::string family;           // what the lines were measured with
    RichFont font{ "", 14.f, 400, false };
};
struct TaStore { std::unordered_map<i32, TaEntry> nodes; };
static TaStore* g_ta = nullptr;
// a node's value starts again with the component (a reused entity id must not inherit one)
static void ta_attach(i32 e, void*) { if (g_ta) g_ta->nodes.erase(e); }

// Writing an authored string field (any loader: .bsb, editor XML, the
// compiler) publishes it straight into the component's runtime buffer.
// Nothing has to remember to "sync after load" — the component system's
// own change hook does it.
static DataTable* g_ui_table = nullptr;
// The live-label revision. A file static rather than a member because the
// component system's change hook below is a free function with no UiSystem to
// hand — and there is one UI system per process, so there is nothing to confuse.
static u32 g_text_rev = 0;
static void text_field_changed(i32, void* st, u32 f) {
    if (f != 0 || !g_ui_table) return;
    auto* s = static_cast<UiTextState*>(st);
    const char* v = g_ui_table->get_str(u32(s->text_idx));
    std::strncpy(s->text, v, sizeof(s->text) - 1);
    s->text[sizeof(s->text) - 1] = 0;
    ++g_text_rev;   // authored text reaching the live buffer is a change too
}
// Placeholder and submit-event publish into their runtime buffers on any
// authored write, exactly as a label and a click event do. There is no runtime
// SETTER for either — unlike a label, neither is per-frame churn — so nothing
// has to be interned back on save and .bsb round-trips are untouched.
static void input_field_changed(i32, void* st, u32 f) {
    if (!g_ui_table) return;
    auto* s = static_cast<UiInputState*>(st);
    if (f == 0) {
        std::strncpy(s->placeholder, g_ui_table->get_str(u32(s->placeholder_idx)),
                     sizeof(s->placeholder) - 1);
        s->placeholder[sizeof(s->placeholder) - 1] = 0;
    } else if (f == 1) {
        std::strncpy(s->submit, g_ui_table->get_str(u32(s->submit_idx)),
                     sizeof(s->submit) - 1);
        s->submit[sizeof(s->submit) - 1] = 0;
    }
}
static void ta_field_changed(i32, void* st, u32 f) {
    if (!g_ui_table || (f > 2 && f != 8)) return;
    auto* s = static_cast<UiTextAreaState*>(st);
    const i32 idx = f == 0 ? s->placeholder_idx : f == 1 ? s->change_idx : f == 2 ? s->submit_idx : s->commit_idx;
    char* dst = f == 0 ? s->placeholder : f == 1 ? s->change : f == 2 ? s->submit : s->commit;
    const usize cap = f == 0 ? sizeof(s->placeholder) : f == 1 ? sizeof(s->change)
                    : f == 2 ? sizeof(s->submit) : sizeof(s->commit);
    const char* v = g_ui_table->get_str(u32(idx));
    usize n = std::strlen(v);
    if (n > cap - 1) n = cap - 1;
    std::memcpy(dst, v, n);
    dst[n] = 0;
}
static void button_field_changed(i32, void* st, u32 f) {
    if (f != 0 || !g_ui_table) return;
    auto* s = static_cast<UiButtonState*>(st);
    const char* v = g_ui_table->get_str(u32(s->event_idx));
    std::strncpy(s->event, v, sizeof(s->event) - 1);
    s->event[sizeof(s->event) - 1] = 0;
}

void UiSystem::set_max_nodes(int n) {
    if (n < 64) n = 64;
    if (n > MAX_NODES_LIMIT) n = MAX_NODES_LIMIT;
    max_nodes_ = n;
}
// Boot-time scratch sized by the node cap: allocated once per system, like the
// fixed arrays it replaces (a re-registration with a different cap reallocates).
void UiSystem::alloc_scratch() {
    std::free(solved_); std::free(sub_);
    solved_ = static_cast<i32*>(std::calloc(usize(max_nodes_), sizeof(i32)));
    sub_ = static_cast<i32*>(std::calloc(usize(max_nodes_), sizeof(i32)));
    n_solved_ = 0;
}
UiSystem::~UiSystem() {
    std::free(solved_); std::free(sub_);
    if (g_rich == rich_) g_rich = nullptr;
    delete rich_;
    if (g_ta == ta_) g_ta = nullptr;
    delete ta_;
}

void UiSystem::register_types(ComponentSystem& cs) {
    ComponentTypeDef d{};
    alloc_scratch();
    const u32 MAX_NODES = u32(max_nodes_);
    d.name = "Canvas";
    d.fields = CANVAS_FIELDS; d.field_count = 3;
    d.state_size = sizeof(CanvasState);
    d.capacity = 8;
    t_canvas_ = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "RectTransform";
    d.fields = RECT_FIELDS; d.field_count = 14;
    d.state_size = sizeof(RectTransformState);
    d.capacity = MAX_NODES;
    t_rect_ = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "UiImage";
    d.fields = IMAGE_FIELDS; d.field_count = sizeof(IMAGE_FIELDS) / sizeof(IMAGE_FIELDS[0]);
    d.state_size = sizeof(UiImageState);
    d.capacity = MAX_NODES;
    t_image_ = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "UiText";
    d.fields = TEXT_FIELDS; d.field_count = sizeof(TEXT_FIELDS) / sizeof(TEXT_FIELDS[0]);
    d.state_size = sizeof(UiTextState);
    d.capacity = MAX_NODES;
    d.on_field_changed = text_field_changed;
    t_text_ = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "UiButton";
    d.fields = BUTTON_FIELDS; d.field_count = sizeof(BUTTON_FIELDS) / sizeof(BUTTON_FIELDS[0]);
    d.state_size = sizeof(UiButtonState);
    d.capacity = MAX_NODES;
    d.on_field_changed = button_field_changed;
    t_button_ = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "UiInput";
    d.fields = INPUT_FIELDS; d.field_count = 4;
    d.state_size = sizeof(UiInputState);
    d.capacity = MAX_NODES;
    d.on_field_changed = input_field_changed;
    t_input_ = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "UiScroll";
    d.fields = SCROLL_FIELDS; d.field_count = sizeof(SCROLL_FIELDS) / sizeof(SCROLL_FIELDS[0]);
    d.state_size = sizeof(UiScrollState);
    d.capacity = MAX_NODES;
    t_scroll_ = cs.register_type(d);

    // APPENDED (2026-11-25): registration order is serialized, so these go last in the block
    d = ComponentTypeDef{};
    d.name = "UiRichText";
    d.fields = RICH_FIELDS; d.field_count = 16;
    d.state_size = sizeof(UiRichTextState);
    d.capacity = MAX_NODES < 256 ? MAX_NODES : 256;
    d.on_attach = rich_attach;
    d.on_destroy = rich_destroy;
    t_rich_ = cs.register_type(d);

    d = ComponentTypeDef{};
    d.name = "UiTextStyle";
    d.fields = STYLE_FIELDS; d.field_count = 2;
    d.state_size = sizeof(UiTextStyleState);
    d.capacity = 128;
    d.on_attach = style_attach;
    d.on_destroy = style_attach;
    d.on_field_changed = style_changed;
    t_style_ = cs.register_type(d);

    // APPENDED (2026-11-28): the multi-line text field, after the block above
    d = ComponentTypeDef{};
    d.name = "UiTextArea";
    d.fields = TA_FIELDS; d.field_count = sizeof(TA_FIELDS) / sizeof(TA_FIELDS[0]);
    d.state_size = sizeof(UiTextAreaState);
    d.capacity = MAX_NODES < 64 ? MAX_NODES : 64;
    d.on_attach = ta_attach;
    d.on_destroy = ta_attach;
    d.on_field_changed = ta_field_changed;
    t_ta_ = cs.register_type(d);
}

void UiSystem::init(EntityPool* entities, ComponentSystem* comps, DataTable* table) {
    if (!rich_) rich_ = new RichStore();
    rich_->nodes.clear();
    rich_->comps = comps; rich_->table = table; rich_->t_style = t_style_;
    ++rich_->style_rev;
    g_rich = rich_;
    if (!ta_) ta_ = new TaStore();
    ta_->nodes.clear();
    g_ta = ta_;
    ta_focus_was_ = -1;
    exclusive_ = -1;
    beside_ = beside_for_ = -1;
    g_ui_table = table;
    ents_ = entities;
    comps_ = comps;
    table_ = table;
    n_solved_ = 0;
    hot_ = pressed_ = focus_ = -1; nav_hot_ = flash_ = -1;
    press_latch_ = fpress_ = -1;
    link_node_ = link_idx_ = link_press_node_ = link_press_idx_ = link_last_node_ = -1;
    link_last_.clear(); link_open_.clear();
    ev_head_ = ev_tail_ = 0;
}

// ---- the uniform field surface ----------------------------------------------
// One flat float namespace over five components. Each entry is
// (component selector, field index, milli scale) — the selector picks which
// component carries it; values are milli-quantized on the way in.
enum UiComp : u8 { UC_RECT = 0, UC_IMAGE, UC_TEXT, UC_BUTTON, UC_CANVAS,
                   UC_INPUT, UC_SCROLL, UC_RICH, UC_TA };
struct UiFieldMap { u8 comp; u8 field; };
static const UiFieldMap UI_FIELD_MAP[UIF_COUNT] = {
    { UC_RECT, 0 }, { UC_RECT, 1 },                       // visible, interactive
    { UC_RECT, 2 }, { UC_RECT, 3 }, { UC_RECT, 4 }, { UC_RECT, 5 },
    { UC_RECT, 6 }, { UC_RECT, 7 }, { UC_RECT, 8 }, { UC_RECT, 9 },
    { UC_RECT, 10 }, { UC_RECT, 11 },
    { UC_IMAGE, 0 }, { UC_IMAGE, 1 }, { UC_IMAGE, 2 }, { UC_IMAGE, 3 },
    { UC_TEXT, 1 }, { UC_TEXT, 2 }, { UC_TEXT, 3 }, { UC_TEXT, 4 },
    { UC_IMAGE, 4 }, { UC_IMAGE, 5 }, { UC_IMAGE, 6 }, { UC_IMAGE, 7 },
    { UC_IMAGE, 8 }, { UC_IMAGE, 9 },
    { UC_TEXT, 5 }, { UC_TEXT, 6 },
    { UC_CANVAS, 0 }, { UC_CANVAS, 1 }, { UC_CANVAS, 2 },
    { UC_TEXT, 7 },                                       // text_weight
    { UC_IMAGE, 11 },                                     // img_fit
    { UC_IMAGE, 12 }, { UC_IMAGE, 13 }, { UC_IMAGE, 14 }, { UC_IMAGE, 15 },
    { UC_INPUT, 2 }, { UC_INPUT, 3 },                     // max_len, readonly
    { UC_RECT, 12 },                                      // clip
    { UC_SCROLL, 0 }, { UC_SCROLL, 1 }, { UC_SCROLL, 2 },
    { UC_RECT, 13 },                                      // rotation
    { UC_RICH, 2 }, { UC_RICH, 3 }, { UC_RICH, 4 }, { UC_RICH, 5 }, { UC_RICH, 6 },   // rich size, rgba
    { UC_RICH, 7 }, { UC_RICH, 8 }, { UC_RICH, 9 }, { UC_RICH, 10 },  // weight, italic, align, line_height
    { UC_RICH, 11 }, { UC_RICH, 12 }, { UC_RICH, 13 }, { UC_RICH, 14 },  // para_space, indent, drop_cap, page
    { UC_TA, 5 }, { UC_TA, 6 }, { UC_TA, 7 },             // text area: wrap, line_height, scroll_y
    { UC_RICH, 15 },                                      // rich: the ink's blend
    { UC_TEXT, 9 },                                       // letter_spacing
    { UC_IMAGE, 16 }, { UC_BUTTON, 1 },                   // border_dash, button plain
    { UC_SCROLL, 3 }, { UC_SCROLL, 4 }, { UC_SCROLL, 5 }, // scroll bar colour
    { UC_TA, 9 }, { UC_TA, 10 }, { UC_TA, 11 },           // text area: selection colour
};

int UiSystem::type_of(int e) const {
    if (!comps_ || !ents_->is_object(e)) return -1;
    if (comps_->has(u32(t_canvas_), e)) return UI_CANVAS;
    if (t_rich_ >= 0 && comps_->has(u32(t_rich_), e)) return UI_RICH;
    if (t_ta_ >= 0 && comps_->has(u32(t_ta_), e)) return UI_TEXTAREA;
    // BEFORE the text and image tests: an input node carries UiText and UiImage
    // too (it is composition, not a class), so whichever component is the most
    // specific has to be asked first or every field would report as a label.
    if (comps_->has(u32(t_input_), e)) return UI_INPUT;
    if (comps_->has(u32(t_scroll_), e)) return UI_SCROLL;
    if (comps_->has(u32(t_button_), e)) return UI_BUTTON;
    if (comps_->has(u32(t_text_), e)) return UI_TEXT;
    if (comps_->has(u32(t_image_), e)) return UI_PANEL;
    return comps_->has(u32(t_rect_), e) ? UI_PANEL : -1;
}

bool UiSystem::valid(int e) const {
    return comps_ && ents_->is_object(e) && comps_->has(u32(t_rect_), e);
}

int UiSystem::parent_of(int e) const {
    if (!valid(e)) return -1;
    i32 p = ents_->parent(e);
    return (p != EntityPool::ROOT && valid(p)) ? p : -1;
}

RectTransformState* UiSystem::rect_state(int e) const {
    return static_cast<RectTransformState*>(comps_->state(u32(t_rect_), e));
}
UiInputState* UiSystem::input_state(int e) const {
    return static_cast<UiInputState*>(comps_->state(u32(t_input_), e));
}
UiTextState* UiSystem::text_state(int e) const {
    return static_cast<UiTextState*>(comps_->state(u32(t_text_), e));
}
UiTextAreaState* UiSystem::ta_state(int e) const {
    return t_ta_ >= 0 ? static_cast<UiTextAreaState*>(comps_->state(u32(t_ta_), e)) : nullptr;
}

// ---- authoring: widget presets over objects + components --------------------
int UiSystem::add(int parent, int type) {
    if (!comps_) return -1;
    if (type == UI_CANVAS) {
        if (parent != -1) return -1;                    // canvases are roots
    } else if (!valid(parent)) return -1;

    i32 e = ents_->create_ui(type == UI_CANVAS ? EntityPool::ROOT : parent);
    if (e < 0) return -1;
    // UI objects show up in the one scene hierarchy — give them a name
    static const char* const TYPE_NAME[8] = { "Canvas", "Panel", "Text", "Button",
                                              "Input", "Scroll", "Rich Text", "Text Area" };
    if (table_ && type >= 0 && type < 8)
        ents_->set_name_idx(e, table_->add_str_side(TYPE_NAME[type]));
    if (comps_->attach(u32(t_rect_), e) < 0) { ents_->destroy(e); return -1; }
    if (type == UI_CANVAS) {
        comps_->attach(u32(t_canvas_), e);
        // a canvas fills the viewport: anchors apart, no insets
        comps_->set_field(u32(t_rect_), e, 4, 1000);
        comps_->set_field(u32(t_rect_), e, 5, 1000);
        comps_->set_field(u32(t_rect_), e, 8, 0);
        comps_->set_field(u32(t_rect_), e, 9, 0);
    }
    if (type == UI_PANEL || type == UI_BUTTON || type == UI_INPUT ||
        type == UI_SCROLL || type == UI_TEXTAREA)
        comps_->attach(u32(t_image_), e);
    if (type == UI_TEXT || type == UI_BUTTON || type == UI_INPUT || type == UI_TEXTAREA) {
        comps_->attach(u32(t_text_), e);
        if (type == UI_BUTTON) comps_->set_field(u32(t_text_), e, 6, UI_ALIGN_CENTER * 1000);
    }
    if (type == UI_BUTTON) {
        comps_->attach(u32(t_button_), e);
        comps_->set_field(u32(t_rect_), e, 1, 1000);    // interactive
    }
    if (type == UI_SCROLL) {
        comps_->attach(u32(t_scroll_), e);
        // A viewport that does not clip is not a viewport — it is a panel with
        // its contents spilling over the neighbours. So the preset turns the
        // scissor on, and a designer who wants an unclipped one can still
        // clear the flag.
        comps_->set_field(u32(t_rect_), e, 12, 1000);
        // Transparent by default: a scroll view is a hole you look through,
        // and the thing behind it is usually the panel that contains it.
        comps_->set_field(u32(t_image_), e, 3, 0);      // bg_a
        comps_->set_field(u32(t_image_), e, 8, 0);      // border_w
    }
    if (type == UI_RICH) {
        comps_->attach(u32(t_rich_), e);
        // a page, not a nameplate: 400 x 300 reference px
        comps_->set_field(u32(t_rect_), e, 8, -400000);
        comps_->set_field(u32(t_rect_), e, 9, -300000);
    }
    if (type == UI_TEXTAREA) {
        if (t_ta_ < 0 || comps_->attach(u32(t_ta_), e) < 0) { remove(e); return -1; }
        // a field to write in, not a nameplate: 360 x 200 reference px, and clickable
        comps_->set_field(u32(t_rect_), e, 1, 1000);
        comps_->set_field(u32(t_rect_), e, 8, -360000);
        comps_->set_field(u32(t_rect_), e, 9, -200000);
    }
    if (type == UI_INPUT) {
        comps_->attach(u32(t_input_), e);
        // Interactive, because a field you cannot click is not a field. The
        // preset is otherwise deliberately plain: an input IS a panel with a
        // label, so it inherits the same colours everything else has and a
        // designer restyles it with the fields they already know.
        comps_->set_field(u32(t_rect_), e, 1, 1000);
    }
    return e;
}

void UiSystem::remove(int e) {
    if (!valid(e)) return;
    // detach components across the subtree, then free the slots
    i32* sub = sub_;
    if (!sub) return;
    u32 n = 0;
    sub[n++] = e;
    for (u32 i = 0; i < n; ++i)
        for (i32 c = ents_->first_child(sub[i]); c != ENTITY_NONE && n < u32(max_nodes_);
             c = ents_->next_sibling(c))
            sub[n++] = c;
    // Focus can be inside the subtree that is going away; a stale focus id
    // would be handed the next entity that reuses the slot.
    for (u32 i = 0; i < n; ++i) if (focus_ == sub[i]) focus_ = -1;
    for (u32 i = n; i > 0; --i) comps_->detach_all(sub[i - 1]);
    ents_->destroy(e);
    hot_ = pressed_ = -1; nav_hot_ = flash_ = -1;
    press_latch_ = fpress_ = -1;
    n_solved_ = 0;
}

void UiSystem::clear() {
    if (!comps_) return;
    // every canvas subtree goes; the scene keeps everything else
    while (comps_->instance_count(u32(t_canvas_)) > 0)
        remove(comps_->instance_entity(u32(t_canvas_), 0));
    hot_ = pressed_ = focus_ = -1; nav_hot_ = flash_ = -1;
    press_latch_ = fpress_ = -1;
    link_node_ = link_idx_ = link_press_node_ = link_press_idx_ = link_last_node_ = -1;
    link_last_.clear(); link_open_.clear();
    ta_focus_was_ = -1;
    exclusive_ = -1;
    beside_ = beside_for_ = -1;
    ev_head_ = ev_tail_ = 0;
    n_solved_ = 0;
}

float UiSystem::get(int e, int field) const {
    if (!valid(e) || field < 0 || field >= UIF_COUNT) return 0;
    UiFieldMap m = UI_FIELD_MAP[field];
    // max_len and readonly are a text area's own on a text-area node
    if ((field == UIF_MAX_LEN || field == UIF_READONLY) && t_ta_ >= 0 && comps_->has(u32(t_ta_), e))
        m = UiFieldMap{ UC_TA, u8(field == UIF_MAX_LEN ? 3 : 4) };
    int t = m.comp == UC_RECT ? t_rect_ : m.comp == UC_IMAGE ? t_image_
          : m.comp == UC_TEXT ? t_text_ : m.comp == UC_BUTTON ? t_button_
          : m.comp == UC_INPUT ? t_input_ : m.comp == UC_SCROLL ? t_scroll_
          : m.comp == UC_RICH ? t_rich_ : m.comp == UC_TA ? t_ta_ : t_canvas_;
    if (!comps_->has(u32(t), e)) return 0;
    return float(comps_->get_field(u32(t), e, m.field)) / 1000.f;
}

void UiSystem::set(int e, int field, float v) {
    if (!valid(e) || field < 0 || field >= UIF_COUNT) return;
    UiFieldMap m = UI_FIELD_MAP[field];
    // max_len and readonly are a text area's own on a text-area node
    if ((field == UIF_MAX_LEN || field == UIF_READONLY) && t_ta_ >= 0 && comps_->has(u32(t_ta_), e))
        m = UiFieldMap{ UC_TA, u8(field == UIF_MAX_LEN ? 3 : 4) };
    int t = m.comp == UC_RECT ? t_rect_ : m.comp == UC_IMAGE ? t_image_
          : m.comp == UC_TEXT ? t_text_ : m.comp == UC_BUTTON ? t_button_
          : m.comp == UC_INPUT ? t_input_ : m.comp == UC_SCROLL ? t_scroll_
          : m.comp == UC_RICH ? t_rich_ : m.comp == UC_TA ? t_ta_ : t_canvas_;
    if (!comps_->has(u32(t), e)) return;   // field belongs to an absent component
    i32 milli = i32(v * 1000.f + (v >= 0 ? 0.5f : -0.5f));
    comps_->set_field(u32(t), e, m.field, milli);
}

const char* UiSystem::text_of(int e) const {
    if (!valid(e)) return "";
    if (t_ta_ >= 0 && comps_->has(u32(t_ta_), e)) {
        TaEntry* en = const_cast<UiSystem*>(this)->ta_entry(e);
        return en ? en->text.c_str() : "";
    }
    if (t_rich_ >= 0 && comps_->has(u32(t_rich_), e) && rich_) {
        auto it = rich_->nodes.find(e);
        if (it != rich_->nodes.end() && (it->second.live ||
            it->second.idx == static_cast<const UiRichTextState*>(comps_->state_c(u32(t_rich_), e))->text_idx))
            return it->second.text.c_str();
        const auto* r = static_cast<const UiRichTextState*>(comps_->state_c(u32(t_rich_), e));
        return table_ ? table_->get_str(u32(r->text_idx)) : "";
    }
    const auto* s = static_cast<const UiTextState*>(comps_->state_c(u32(t_text_), e));
    return s ? s->text : "";
}
void UiSystem::set_text(int e, const char* str) {
    if (!valid(e)) return;
    if (t_ta_ >= 0 && comps_->has(u32(t_ta_), e)) {
        // A SCRIPT's value: newlines normalised, capped at max_len, and no `change` event (that
        // is the player's). The caret goes to the end and the view to the top.
        TaEntry* en = ta_entry(e);
        UiTextAreaState* st = ta_state(e);
        if (!en || !st) return;
        std::string v;
        int cap = st->max_len / 1000;
        if (cap > TA_MAX_CHARS) cap = TA_MAX_CHARS;
        int chars = 0;
        for (const char* p = str ? str : ""; *p; ++p) {
            char c = *p;
            if (c == '\r') { if (p[1] == '\n') ++p; c = '\n'; }
            else if (c == '\t') c = ' ';
            else if ((u8(c) < 0x20u && c != '\n') || u8(c) == 0x7Fu) continue;
            if (!utf8_cont(c) && ++chars > cap) break;
            v += c;
        }
        if (en->live && en->text == v) return;
        en->text = v; en->live = true; ++en->text_rev;
        st->caret = st->anchor = int(v.size());
        st->scroll_y = 0; st->goal_x = -1.f;
        en->follow = false;           // a follow an edit left pending would scroll to the new end
        ++g_text_rev;
        return;
    }
    if (t_rich_ >= 0 && comps_->has(u32(t_rich_), e) && rich_) {
        // a rich node's text is unbounded and kept beside the component (RichEntry)
        RichEntry& en = rich_->nodes[e];
        const char* v = str ? str : "";
        if (en.live && en.text == v) return;
        en.text = v; en.live = true; ++en.text_rev;
        ++g_text_rev;
        return;
    }
    auto* s = static_cast<UiTextState*>(comps_->state(u32(t_text_), e));
    if (!s) return;
    // Only a CHANGE bumps the revision. A screen that rewrites every label
    // every tick — which is the honest way to drive a HUD off state — would
    // otherwise invalidate a shell's cache every frame and the cache would
    // buy nothing.
    if (std::strncmp(s->text, str ? str : "", sizeof(s->text) - 1) == 0) return;
    std::strncpy(s->text, str ? str : "", sizeof(s->text) - 1);
    s->text[sizeof(s->text) - 1] = 0;
    ++g_text_rev;
}
u32 UiSystem::text_rev() const { return g_text_rev; }
const char* UiSystem::font_of(int e) const {
    if (!valid(e) || !table_) return "";
    const auto* s = static_cast<const UiTextState*>(comps_->state_c(u32(t_text_), e));
    return s ? table_->get_str(u32(s->font_idx)) : "";
}
void UiSystem::set_font(int e, const char* family) {
    if (!valid(e) || !table_) return;
    auto* s = static_cast<UiTextState*>(comps_->state(u32(t_text_), e));
    if (!s) return;
    const u32 idx = table_->add_str_side(family ? family : "");
    if (idx == DATATABLE_NO_ENTRY || s->font_idx == i32(idx)) return;
    s->font_idx = i32(idx);
    ++g_text_rev;                 // a shell caching labels by text_rev re-reads the family too
}
const char* UiSystem::event_of(int e) const {
    if (!valid(e)) return "";
    const auto* s = static_cast<const UiButtonState*>(comps_->state_c(u32(t_button_), e));
    return s ? s->event : "";
}
void UiSystem::set_event(int e, const char* str) {
    if (!valid(e)) return;
    auto* s = static_cast<UiButtonState*>(comps_->state(u32(t_button_), e));
    if (!s) return;
    std::strncpy(s->event, str ? str : "", sizeof(s->event) - 1);
    s->event[sizeof(s->event) - 1] = 0;
}

// The texture name. No runtime buffer twin (as UiText and UiButton have),
// because a texture name is not per-frame churn: it is authored, and the rare
// script that swaps one interns it into the table, which dedups. That is the
// same deal SpriteRenderer takes for exactly the same reason.
const char* UiSystem::image_of(int e) const {
    if (!valid(e) || !table_) return "";
    const auto* s = static_cast<const UiImageState*>(comps_->state_c(u32(t_image_), e));
    return s ? table_->get_str(u32(s->sprite_idx)) : "";
}
void UiSystem::set_image(int e, const char* name) {
    if (!valid(e) || !table_) return;
    auto* s = static_cast<UiImageState*>(comps_->state(u32(t_image_), e));
    if (!s) return;
    // "" means NO TEXTURE, and it must stay distinguishable from "a texture
    // whose name happens to be interned at index 0" — so the empty name goes
    // back to -1 rather than interning an empty string that a later reader
    // would have to special-case anyway.
    s->sprite_idx = (name && name[0]) ? i32(table_->add_str_side(name)) : -1;
}

const float* UiSystem::rect_of(int e) const {
    const RectTransformState* r = valid(e) ? rect_state(e) : nullptr;
    return r ? r->rect : nullptr;
}

// ---- text entry ---------------------------------------------------------------
// UTF-8 boundary walking. Every caret movement and every deletion goes through
// these two, so a caret can never come to rest inside a multi-byte character
// and Backspace can never leave half a sequence behind. A continuation byte is
// exactly 10xxxxxx; everything else starts a code point. (utf8_cont is above, with the store.)
static int utf8_prev(const char* s, int i) {
    if (i <= 0) return 0;
    --i;
    while (i > 0 && utf8_cont(s[i])) --i;
    return i;
}
static int utf8_next(const char* s, int i, int len) {
    if (i >= len) return len;
    ++i;
    while (i < len && utf8_cont(s[i])) ++i;
    return i;
}
// A "word" for ctrl-arrow purposes: runs of non-space. Deliberately the crude
// definition — every editor disagrees about punctuation and none of them is
// wrong, so the one nobody has to learn wins.
static inline bool word_char(char c) {
    return !(c == ' ' || c == '\t' || c == '\n');
}

int UiSystem::caret_of(int e) const {
    if (valid(e)) if (const UiTextAreaState* ta = ta_state(e)) return ta->caret;
    const UiInputState* in = valid(e) ? input_state(e) : nullptr;
    return in ? in->caret : -1;
}
const char* UiSystem::placeholder_of(int e) const {
    if (valid(e)) if (const UiTextAreaState* ta = ta_state(e)) return ta->placeholder;
    const UiInputState* in = valid(e) ? input_state(e) : nullptr;
    return in ? in->placeholder : "";
}
void UiSystem::set_placeholder(int e, const char* s) {
    if (!valid(e) || !table_) return;
    const int t = ta_state(e) ? t_ta_ : input_state(e) ? t_input_ : -1;
    if (t >= 0) comps_->set_field(u32(t), e, 0, i32(table_->add_str_side(s ? s : "")));
}
void UiSystem::set_event_of(int e, int which, const char* name) {
    if (!valid(e) || !table_) return;
    if (ta_state(e)) {
        const int f = which == 0 ? 8 : which == 1 ? 1 : which == 2 ? 2 : -1;
        if (f >= 0) comps_->set_field(u32(t_ta_), e, u32(f), i32(table_->add_str_side(name ? name : "")));
    } else if (input_state(e)) {
        if (which == 0) comps_->set_field(u32(t_input_), e, 1, i32(table_->add_str_side(name ? name : "")));
    } else if (which == 0) set_event(e, name);
}
bool UiSystem::focusable(int e) const {
    return valid(e) && (input_state(e) || ta_state(e));
}

void UiSystem::set_focus(int e) {
    if (e < 0) { focus_ = -1; return; }
    // Only a UiInput can hold focus, and only while it is actually reachable:
    // focusing a hidden or deactivated field would swallow every keystroke
    // with nothing on screen to show for it.
    if (!valid(e) || !focusable(e) || !visible_chain(e) || in_beside(e)) return;
    if (UiTextAreaState* ta = ta_state(e)) {
        // a text area keeps its caret when focus comes back (the shell places it from a click),
        // brought into view
        if (focus_ == e) return;
        focus_ = e;
        if (TaEntry* en = ta_entry(e)) {
            const int len = int(en->text.size());
            if (ta->caret > len) ta->caret = len;
            if (ta->anchor > len) ta->anchor = len;
            en->follow = true;
        }
        return;
    }
    focus_ = e;
    // Landing on a field selects nothing and puts the caret at the end, which
    // is what a shell gets if it cannot measure text. A shell that CAN (both
    // of ours do) immediately overrides this with set_caret from the click.
    if (UiInputState* in = input_state(e)) {
        const UiTextState* t = text_state(e);
        int len = t ? int(std::strlen(t->text)) : 0;
        in->caret = in->anchor = len;
    }
}

void UiSystem::set_caret(int e, int byte_index, bool extend) {
    if (!valid(e)) return;
    if (UiTextAreaState* ta = ta_state(e)) {
        TaEntry* en = ta_entry(e);
        if (!en) return;
        const int len = int(en->text.size());
        int i = byte_index < 0 ? 0 : byte_index > len ? len : byte_index;
        while (i > 0 && i < len && utf8_cont(en->text[usize(i)])) --i;
        ta->caret = i;
        if (!extend) ta->anchor = i;
        ta->goal_x = -1.f;
        en->follow = true;
        return;
    }
    UiInputState* in = input_state(e);
    UiTextState* t = text_state(e);
    if (!in || !t) return;
    int len = int(std::strlen(t->text));
    int i = byte_index < 0 ? 0 : byte_index > len ? len : byte_index;
    while (i > 0 && i < len && utf8_cont(t->text[i])) --i;   // snap to a boundary
    in->caret = i;
    if (!extend) in->anchor = i;
}

int UiSystem::selection_text(char* out, int cap) const {
    if (cap <= 0) return 0;
    out[0] = 0;
    if (focus_ >= 0 && valid(focus_) && ta_state(focus_)) {
        std::string sel;
        if (!selection_string(sel)) return 0;
        int n = int(sel.size());
        if (n > cap - 1) { n = cap - 1; while (n > 0 && utf8_cont(sel[usize(n)])) --n; }
        std::memcpy(out, sel.data(), usize(n));
        out[n] = 0;
        return n;
    }
    const UiInputState* in = focus_ >= 0 && valid(focus_) ? input_state(focus_) : nullptr;
    const UiTextState* t = in ? text_state(focus_) : nullptr;
    if (!in || !t || in->caret == in->anchor) return 0;
    int lo = in->caret < in->anchor ? in->caret : in->anchor;
    int hi = in->caret < in->anchor ? in->anchor : in->caret;
    int n = hi - lo;
    if (n > cap - 1) n = cap - 1;
    std::memcpy(out, t->text + lo, usize(n));
    out[n] = 0;
    return n;
}

bool UiSystem::selection_string(std::string& out) const {
    out.clear();
    if (focus_ < 0 || !valid(focus_)) return false;
    if (const UiTextAreaState* ta = ta_state(focus_)) {
        TaEntry* en = const_cast<UiSystem*>(this)->ta_entry(focus_);
        if (!en || ta->caret == ta->anchor) return false;
        const int lo = ta->caret < ta->anchor ? ta->caret : ta->anchor;
        const int hi = ta->caret < ta->anchor ? ta->anchor : ta->caret;
        out.assign(en->text, usize(lo), usize(hi - lo));
        return true;
    }
    const UiInputState* in = input_state(focus_);
    const UiTextState* t = in ? text_state(focus_) : nullptr;
    if (!in || !t || in->caret == in->anchor) return false;
    const int lo = in->caret < in->anchor ? in->caret : in->anchor;
    const int hi = in->caret < in->anchor ? in->anchor : in->caret;
    out.assign(t->text + lo, usize(hi - lo));
    return true;
}

// The one mutation both editing and insertion go through: replace [lo,hi) with
// `ins`. Kept in one place because every off-by-one in a text field lives at
// this boundary, and there is one of it to get right.
static bool splice(UiTextState* t, int lo, int hi, const char* ins, int ins_len,
                   int cap_chars, int* caret_out) {
    int len = int(std::strlen(t->text));
    if (lo < 0) lo = 0;
    if (hi > len) hi = len;
    if (hi < lo) hi = lo;
    int room = cap_chars - (len - (hi - lo));
    if (room < 0) room = 0;
    if (ins_len > room) {
        ins_len = room;
        // Never cut a code point in half on the way in: back off to the last
        // boundary that fits, so a truncated paste is still decodable.
        while (ins_len > 0 && utf8_cont(ins[ins_len])) --ins_len;
    }
    if (hi == lo && ins_len == 0) return false;
    char tail[sizeof(t->text)];
    int tail_len = len - hi;
    std::memcpy(tail, t->text + hi, usize(tail_len));
    std::memcpy(t->text + lo, ins, usize(ins_len));
    std::memcpy(t->text + lo + ins_len, tail, usize(tail_len));
    t->text[lo + ins_len + tail_len] = 0;
    *caret_out = lo + ins_len;
    return true;
}

bool UiSystem::insert_text(const char* utf8) {
    if (focus_ < 0 || !valid(focus_)) return false;
    if (ta_state(focus_)) return ta_insert(focus_, utf8);
    UiInputState* in = input_state(focus_);
    UiTextState* t = text_state(focus_);
    if (!in || !t || in->readonly >= 500) return false;

    // Strip control bytes. A shell hands us whatever the platform produced,
    // and a stray \r or \n in a single-line field is a character the renderer
    // draws as a box and the caret then cannot step over sensibly.
    char clean[sizeof(t->text)];
    int n = 0;
    for (const char* p = utf8; p && *p && n < int(sizeof(clean)) - 1; ++p)
        if (u8(*p) >= 0x20u && u8(*p) != 0x7Fu) clean[n++] = *p;
    clean[n] = 0;
    if (!n) return false;

    int cap = in->max_len / 1000;
    if (cap > int(sizeof(t->text)) - 1) cap = int(sizeof(t->text)) - 1;
    if (cap < 0) cap = 0;
    int lo = in->caret < in->anchor ? in->caret : in->anchor;
    int hi = in->caret < in->anchor ? in->anchor : in->caret;
    int caret = in->caret;
    if (!splice(t, lo, hi, clean, n, cap, &caret)) return false;
    in->caret = in->anchor = caret;
    // A shell caches decoded labels by node id and drops the cache when this
    // moves. Typing that did not bump it would draw the value it had when the
    // field was first painted, forever.
    ++g_text_rev;
    return true;
}

bool UiSystem::key(int code, bool shift, bool ctrl) {
    if (focus_ < 0 || !valid(focus_)) return false;
    if (ta_state(focus_)) return ta_key(focus_, code, shift, ctrl);
    UiInputState* in = input_state(focus_);
    UiTextState* t = text_state(focus_);
    if (!in || !t) return false;
    const int len = int(std::strlen(t->text));
    const bool ro = in->readonly >= 500;
    const bool has_sel = in->caret != in->anchor;
    const int lo = in->caret < in->anchor ? in->caret : in->anchor;
    const int hi = in->caret < in->anchor ? in->anchor : in->caret;
    int caret = in->caret;

    auto move = [&](int to) {
        in->caret = to;
        if (!shift) in->anchor = to;      // no shift = the selection collapses
    };
    auto word_left = [&](int i) {
        while (i > 0 && !word_char(t->text[utf8_prev(t->text, i)])) i = utf8_prev(t->text, i);
        while (i > 0 && word_char(t->text[utf8_prev(t->text, i)])) i = utf8_prev(t->text, i);
        return i;
    };
    // Windows/GTK order: out of the current word, then over the gap, so
    // ctrl-Right lands on the START of the next word. (macOS stops at the end
    // of the current one; both are defensible, and matching the platform the
    // editor actually runs on is the tie-breaker.) word_left is its mirror.
    auto word_right = [&](int i) {
        while (i < len && word_char(t->text[i])) i = utf8_next(t->text, i, len);
        while (i < len && !word_char(t->text[i])) i = utf8_next(t->text, i, len);
        return i;
    };

    switch (code) {
    case UIK_LEFT:
        // With a selection and no shift, Left goes to the START of it rather
        // than one character back from the caret — the behaviour every text
        // field has, and the one people notice is missing.
        if (has_sel && !shift && !ctrl) { move(lo); return true; }
        move(ctrl ? word_left(in->caret) : utf8_prev(t->text, in->caret));
        return true;
    case UIK_RIGHT:
        if (has_sel && !shift && !ctrl) { move(hi); return true; }
        move(ctrl ? word_right(in->caret) : utf8_next(t->text, in->caret, len));
        return true;
    case UIK_HOME: move(0); return true;
    case UIK_END:  move(len); return true;
    case UIK_SELECT_ALL: in->anchor = 0; in->caret = len; return true;
    case UIK_BACKSPACE:
        if (ro) return true;                       // consumed, refused
        if (has_sel) { if (!splice(t, lo, hi, "", 0, len, &caret)) return true; }
        else if (in->caret > 0) {
            int from = ctrl ? word_left(in->caret) : utf8_prev(t->text, in->caret);
            if (!splice(t, from, in->caret, "", 0, len, &caret)) return true;
        } else return true;
        in->caret = in->anchor = caret;
        ++g_text_rev;
        return true;
    case UIK_DELETE:
        if (ro) return true;
        if (has_sel) { if (!splice(t, lo, hi, "", 0, len, &caret)) return true; }
        else if (in->caret < len) {
            int to = ctrl ? word_right(in->caret) : utf8_next(t->text, in->caret, len);
            if (!splice(t, in->caret, to, "", 0, len, &caret)) return true;
        } else return true;
        in->caret = in->anchor = caret;
        ++g_text_rev;
        return true;
    case UIK_ENTER:
        // COMMIT. The submit name goes into the SAME FIFO a button click uses,
        // so game code that already drains world_ui_poll_event handles "the
        // player finished typing" with no new mechanism to learn. Focus is
        // kept: Enter in a form is not the same act as clicking away.
        if (in->submit[0]) push_event(in->submit);
        return true;
    case UIK_ESCAPE:
        // Give the keyboard back. Without this a field could trap every key on
        // a page whose only other exit is a mouse.
        focus_ = -1;
        return true;
    default:
        return false;
    }
}

// ---- serialization support ---------------------------------------------------
// Runtime label churn must never grow the scene's string table, so live text
// lives in the component's runtime buffer and is interned only on write.
void UiSystem::intern_strings() {
    if (!comps_ || !table_) return;
    for (u32 i = 0; i < comps_->instance_count(u32(t_text_)); ++i) {
        auto* s = static_cast<UiTextState*>(comps_->instance_state(u32(t_text_), i));
        s->text_idx = i32(table_->add_str_side(s->text));
    }
    for (u32 i = 0; i < comps_->instance_count(u32(t_button_)); ++i) {
        auto* s = static_cast<UiButtonState*>(comps_->instance_state(u32(t_button_), i));
        s->event_idx = i32(table_->add_str_side(s->event));
    }
    // a text area's value too, whole (the UiText loop above wrote its first 255 bytes)
    if (ta_ && t_ta_ >= 0)
        for (u32 i = 0; i < comps_->instance_count(u32(t_ta_)); ++i) {
            const i32 e = comps_->instance_entity(u32(t_ta_), i);
            auto it = ta_->nodes.find(e);
            UiTextState* t = text_state(e);
            if (it == ta_->nodes.end() || !it->second.live || !t) continue;
            t->text_idx = i32(table_->add_str_side(it->second.text.c_str()));
            it->second.idx = t->text_idx;
        }
    // a script's rich text is written back as authored text, as a label's is
    if (rich_ && t_rich_ >= 0)
        for (u32 i = 0; i < comps_->instance_count(u32(t_rich_)); ++i) {
            const i32 e = comps_->instance_entity(u32(t_rich_), i);
            auto it = rich_->nodes.find(e);
            if (it == rich_->nodes.end() || !it->second.live) continue;
            auto* s = static_cast<UiRichTextState*>(comps_->instance_state(u32(t_rich_), i));
            s->text_idx = i32(table_->add_str_side(it->second.text.c_str()));
            it->second.idx = s->text_idx;
        }
}

// ---- rich text ---------------------------------------------------------------------------
void UiSystem::set_measure(RichMeasureFn fn, void* user) {
    if (!rich_) rich_ = new RichStore();
    rich_->fn = fn; rich_->user = user;
    ++rich_->measure_rev;
}
void UiSystem::rich_invalidate() { if (rich_) ++rich_->measure_rev; }
void UiSystem::define_text_style(const char* name, const char* attrs) {
    if (!rich_ || !name || !name[0]) return;
    if (attrs && attrs[0]) rich_->styles[name] = attrs;
    else rich_->styles.erase(name);
    ++rich_->style_rev;
}

static u64 fnv64(u64 h, const void* p, usize n) {
    const u8* b = static_cast<const u8*>(p);
    for (usize i = 0; i < n; ++i) h = (h ^ b[i]) * 1099511628211ull;
    return h;
}

void UiSystem::rich_ensure(int e) {
    if (!rich_ || t_rich_ < 0 || !valid(e)) return;
    auto* st = static_cast<UiRichTextState*>(comps_->state(u32(t_rich_), e));
    const RectTransformState* rt = rect_state(e);
    if (!st || !rt) return;
    RichEntry& en = rich_->nodes[e];
    // the authored text, read again only when its string-table index moves
    if (!en.live && en.idx != st->text_idx) {
        en.text = table_ ? table_->get_str(u32(st->text_idx)) : "";
        en.idx = st->text_idx;
        ++en.text_rev;
    }
    // the box in REFERENCE px, so pagination does not change with the window
    const float sc = rt->scale > 0.f ? rt->scale : 1.f;
    const float bw = std::floor(rt->rect[2] / sc * 4.f + 0.5f) / 4.f;
    const float bh = std::floor(rt->rect[3] / sc * 4.f + 0.5f) / 4.f;
    if (bw < 2.f || bh < 2.f) return;                   // not laid out yet: no box to fill
    u64 key = 1469598103934665603ull;
    key = fnv64(key, st, sizeof(i32) * 14);             // every field but the page
    key = fnv64(key, &bw, sizeof bw); key = fnv64(key, &bh, sizeof bh);
    key = fnv64(key, &en.text_rev, sizeof en.text_rev);
    key = fnv64(key, &rich_->style_rev, sizeof rich_->style_rev);
    key = fnv64(key, &rich_->measure_rev, sizeof rich_->measure_rev);
    if (!en.laid || key != en.key) {
        RichBase b;
        b.family = table_ ? table_->get_str(u32(st->font_idx)) : "";
        b.size = float(st->size) / 1000.f;
        b.r = float(st->fg_r) / 1000.f; b.g = float(st->fg_g) / 1000.f;
        b.b = float(st->fg_b) / 1000.f; b.a = float(st->fg_a) / 1000.f;
        b.weight = st->weight / 1000;
        b.italic = st->italic >= 500;
        b.align = (st->align + 500) / 1000;
        b.line_height = float(st->line_height) / 1000.f;
        b.para_after = float(st->para_space) / 1000.f;
        b.indent = float(st->indent) / 1000.f;
        b.drop_lines = (st->drop_cap + 500) / 1000;
        rich_layout(en.text.c_str(), b, bw, bh, rich_, rich_->fn, rich_->user, en.layout);
        en.key = key; en.laid = true;
        st->rev = ++rich_->layout_serial;
        st->page_count = int(en.layout.pages.size());
    }
    const int last = st->page_count > 0 ? st->page_count - 1 : 0;
    if (st->page < 0) st->page = 0;
    if (st->page / 1000 > last) st->page = last * 1000;
}
void UiSystem::rich_layout_all() {
    if (!rich_ || t_rich_ < 0 || !comps_) return;
    for (u32 i = 0; i < comps_->instance_count(u32(t_rich_)); ++i)
        rich_ensure(comps_->instance_entity(u32(t_rich_), i));
}
int UiSystem::rich_page_count(int e) {
    rich_ensure(e);
    const auto* st = (t_rich_ >= 0 && valid(e)) ? static_cast<const UiRichTextState*>(comps_->state_c(u32(t_rich_), e)) : nullptr;
    return st ? st->page_count : 0;
}
int UiSystem::rich_page(int e) const {
    const auto* st = (t_rich_ >= 0 && valid(e)) ? static_cast<const UiRichTextState*>(comps_->state_c(u32(t_rich_), e)) : nullptr;
    return st ? st->page / 1000 : 0;
}
void UiSystem::rich_set_page(int e, int page) {
    if (t_rich_ < 0 || !valid(e) || !comps_->has(u32(t_rich_), e)) return;
    rich_ensure(e);
    auto* st = static_cast<UiRichTextState*>(comps_->state(u32(t_rich_), e));
    const int last = st->page_count > 0 ? st->page_count - 1 : 0;
    st->page = (page < 0 ? 0 : page > last ? last : page) * 1000;
}
const RichLayout* UiSystem::rich_layout_of(int e) {
    if (t_rich_ < 0 || !valid(e) || !comps_->has(u32(t_rich_), e) || !rich_) return nullptr;
    rich_ensure(e);
    auto it = rich_->nodes.find(e);
    return (it != rich_->nodes.end() && it->second.laid) ? &it->second.layout : nullptr;
}
int UiSystem::rich_page_of_byte(int e, int byte) {
    const RichLayout* L = rich_layout_of(e);
    return L ? L->page_of_byte(byte) : 0;
}
int UiSystem::rich_page_start(int e, int page) {
    const RichLayout* L = rich_layout_of(e);
    if (!L || page < 0 || page >= int(L->pages.size())) return -1;
    return L->pages[usize(page)].byte_begin;
}
u32 UiSystem::rich_rev(int e) const {
    const auto* st = (t_rich_ >= 0 && valid(e)) ? static_cast<const UiRichTextState*>(comps_->state_c(u32(t_rich_), e)) : nullptr;
    return st ? st->rev : 0;
}

// ---- layout ------------------------------------------------------------------
// Intersect two scissors. w < 0 on either side means "unclipped", which is the
// identity here rather than a special case at every call.
static void clip_meet(const float* a, const float* b, float* out) {
    if (a[2] < 0) { out[0] = b[0]; out[1] = b[1]; out[2] = b[2]; out[3] = b[3]; return; }
    if (b[2] < 0) { out[0] = a[0]; out[1] = a[1]; out[2] = a[2]; out[3] = a[3]; return; }
    float x0 = a[0] > b[0] ? a[0] : b[0];
    float y0 = a[1] > b[1] ? a[1] : b[1];
    float x1 = (a[0] + a[2]) < (b[0] + b[2]) ? a[0] + a[2] : b[0] + b[2];
    float y1 = (a[1] + a[3]) < (b[1] + b[3]) ? a[1] + a[3] : b[1] + b[3];
    out[0] = x0; out[1] = y0;
    out[2] = x1 - x0 < 0 ? 0 : x1 - x0;
    out[3] = y1 - y0 < 0 ? 0 : y1 - y0;
}

// ---- rotation ------------------------------------------------------------------
// A node's transform is its parent's, then its own turn about its pivot. Solved
// with the layout because the pivot is a point OF the solved rect.
static void xf_compose(const float* p, const float* l, float* out) {
    const float a = p[0] * l[0] + p[2] * l[1], b = p[1] * l[0] + p[3] * l[1];
    const float c = p[0] * l[2] + p[2] * l[3], d = p[1] * l[2] + p[3] * l[3];
    const float e = p[0] * l[4] + p[2] * l[5] + p[4], f = p[1] * l[4] + p[3] * l[5] + p[5];
    out[0] = a; out[1] = b; out[2] = c; out[3] = d; out[4] = e; out[5] = f;
}
// screen point -> the node's unrotated layout space (what its rect is written in)
static void xf_unapply(const float* m, float x, float y, float* lx, float* ly) {
    const float det = m[0] * m[3] - m[1] * m[2];
    if (det == 0) { *lx = x; *ly = y; return; }
    const float x0 = x - m[4], y0 = y - m[5];
    *lx = ( m[3] * x0 - m[2] * y0) / det;
    *ly = (-m[1] * x0 + m[0] * y0) / det;
}
static bool xf_identity(const float* m) {
    return m[0] == 1 && m[1] == 0 && m[2] == 0 && m[3] == 1 && m[4] == 0 && m[5] == 0;
}

void UiSystem::solve_subtree(i32 e, const float* parent_rect, float scale,
                             const float* clip, const float* parent_xf) {
    RectTransformState* n = rect_state(e);
    if (!n) return;
    const float s = scale;
    float ax0 = parent_rect[0] + parent_rect[2] * (float(n->anchor_min_x) / 1000.f);
    float ay0 = parent_rect[1] + parent_rect[3] * (float(n->anchor_min_y) / 1000.f);
    float ax1 = parent_rect[0] + parent_rect[2] * (float(n->anchor_max_x) / 1000.f);
    float ay1 = parent_rect[1] + parent_rect[3] * (float(n->anchor_max_y) / 1000.f);
    // offsets: positive = inward inset from the anchored edge (px); a
    // NEGATIVE right/bottom offset extends past a point anchor — with
    // anchors together, l..(-r) spans an absolute-size box.
    float x0 = ax0 + (float(n->offset_l) / 1000.f) * s;
    float y0 = ay0 + (float(n->offset_t) / 1000.f) * s;
    float x1 = ax1 - (float(n->offset_r) / 1000.f) * s;
    float y1 = ay1 - (float(n->offset_b) / 1000.f) * s;
    n->rect[0] = x0; n->rect[1] = y0;
    n->rect[2] = x1 - x0 < 0 ? 0 : x1 - x0;
    n->rect[3] = y1 - y0 < 0 ? 0 : y1 - y0;
    n->scale = s;
    n->clip_rect[0] = clip[0]; n->clip_rect[1] = clip[1];
    n->clip_rect[2] = clip[2]; n->clip_rect[3] = clip[3];
    if (n->rotation == 0) {
        for (int k = 0; k < 6; ++k) n->xf[k] = parent_xf[k];
    } else {
        const float rad = float(n->rotation) / 1000.f * 3.14159265358979f / 180.f;
        const float cs = std::cos(rad), sn = std::sin(rad);
        const float px = n->rect[0] + n->rect[2] * (float(n->pivot_x) / 1000.f);
        const float py = n->rect[1] + n->rect[3] * (float(n->pivot_y) / 1000.f);
        const float local[6] = { cs, sn, -sn, cs, px - cs * px + sn * py, py - sn * px - cs * py };
        xf_compose(parent_xf, local, n->xf);
    }
    if (n_solved_ < max_nodes_ && solved_) solved_[n_solved_++] = e;

    // The scissor my CHILDREN inherit: what I inherited, met with my own rect
    // when I clip. Intersection and not replacement, or a clipped node inside
    // a clipped node would escape its grandparent.
    float child_clip[4];
    if (n->clip >= 500) clip_meet(clip, n->rect, child_clip);
    else { child_clip[0] = clip[0]; child_clip[1] = clip[1];
           child_clip[2] = clip[2]; child_clip[3] = clip[3]; }

    UiScrollState* sc = static_cast<UiScrollState*>(comps_->state(u32(t_scroll_), e));
    if (!sc) {
        for (i32 c = ents_->first_child(e); c != ENTITY_NONE; c = ents_->next_sibling(c))
            solve_subtree(c, n->rect, s, child_clip, n->xf);
        return;
    }

    // ---- a scroll viewport --------------------------------------------------
    // Children are laid out against the viewport rect TRANSLATED by -scroll,
    // so anchoring still means what it means (a row anchored to the left edge
    // stays at the left edge) and only the origin moves. Godot's
    // ScrollContainer, not Unity's separately-sized Content rect.
    const int start = n_solved_;
    auto solve_children = [&](float sx, float sy) {
        const float origin[4] = { n->rect[0] - sx, n->rect[1] - sy,
                                  n->rect[2], n->rect[3] };
        for (i32 c = ents_->first_child(e); c != ENTITY_NONE; c = ents_->next_sibling(c))
            solve_subtree(c, origin, s, child_clip, n->xf);
    };
    auto measure = [&](float sx, float sy) {
        float right = n->rect[0] - sx, bottom = n->rect[1] - sy;
        for (int i = start; i < n_solved_; ++i) {
            const RectTransformState* k = rect_state(solved_[i]);
            if (!k) continue;
            if (k->rect[0] + k->rect[2] > right)  right = k->rect[0] + k->rect[2];
            if (k->rect[1] + k->rect[3] > bottom) bottom = k->rect[1] + k->rect[3];
        }
        sc->content_w = (right - (n->rect[0] - sx)) / (s > 0 ? s : 1.f);
        sc->content_h = (bottom - (n->rect[1] - sy)) / (s > 0 ? s : 1.f);
    };

    float sx = (float(sc->scroll_x) / 1000.f) * s;
    float sy = (float(sc->scroll_y) / 1000.f) * s;
    solve_children(sx, sy);
    measure(sx, sy);

    // CLAMP AFTER MEASURING, because the limit is the content size and the
    // content size is not known until the children have been laid out. A
    // second pass only runs when the clamp actually moved something — which is
    // a window resize or a list that shrank, not every frame.
    const float view_w = n->rect[2] / (s > 0 ? s : 1.f);
    const float view_h = n->rect[3] / (s > 0 ? s : 1.f);
    float max_x = sc->content_w - view_w; if (max_x < 0) max_x = 0;
    float max_y = sc->content_h - view_h; if (max_y < 0) max_y = 0;
    i32 cx = sc->scroll_x, cy = sc->scroll_y;
    if (cx < 0) cx = 0; else if (float(cx) / 1000.f > max_x) cx = i32(max_x * 1000.f);
    if (cy < 0) cy = 0; else if (float(cy) / 1000.f > max_y) cy = i32(max_y * 1000.f);
    if (cx != sc->scroll_x || cy != sc->scroll_y) {
        sc->scroll_x = cx; sc->scroll_y = cy;
        n_solved_ = start;
        sx = (float(cx) / 1000.f) * s;
        sy = (float(cy) / 1000.f) * s;
        solve_children(sx, sy);
        measure(sx, sy);
    }
}

void UiSystem::solve(float vw, float vh) {
    n_solved_ = 0;
    if (flash_frames_ > 0 && --flash_frames_ == 0) { flash_ = -1; apply_states(); }
    if (!comps_) return;
    const float viewport[4] = { 0, 0, vw, vh };
    if (exclusive_ >= 0 && !(valid(exclusive_) && comps_->has(u32(t_canvas_), exclusive_))) exclusive_ = -1;
    if (beside_ >= 0 && (!(valid(beside_) && comps_->has(u32(t_canvas_), beside_)) || exclusive_ != beside_for_)) beside_ = -1;   // (it ends with its exclusive canvas)
    // one canvas only (set_exclusive), and the one beside it after it, so it is drawn over it; else every canvas in order
    const u32 count = exclusive_ >= 0 ? (beside_ >= 0 && beside_ != exclusive_ ? 2u : 1u) : comps_->instance_count(u32(t_canvas_));
    for (u32 i = 0; i < count; ++i) {
        const i32 e = exclusive_ >= 0 ? (i == 0 ? exclusive_ : beside_) : comps_->instance_entity(u32(t_canvas_), i);
        RectTransformState* n = rect_state(e);
        if (!n) continue;
        const auto* cv = static_cast<const CanvasState*>(
            comps_->state_c(u32(t_canvas_), e));
        float scale = (cv->scale_mode >= 500 && cv->ref_h > 1000)
                    ? vh / (float(cv->ref_h) / 1000.f) : 1.f;
        if (cv->scale_mode >= 1500 && cv->ref_w > 1000) {     // FIT: the smaller ratio
            const float sw = vw / (float(cv->ref_w) / 1000.f);
            if (sw < scale) scale = sw;
        }
        scale *= player_scale_;                                 // the player's UI scale (accessibility)
        // the canvas itself IS the viewport rect
        n->rect[0] = viewport[0]; n->rect[1] = viewport[1];
        n->rect[2] = viewport[2]; n->rect[3] = viewport[3];
        n->scale = scale;
        // A canvas is the viewport; nothing above it clips.
        const float none[4] = { 0, 0, -1, -1 };
        n->clip_rect[0] = none[0]; n->clip_rect[1] = none[1];
        n->clip_rect[2] = none[2]; n->clip_rect[3] = none[3];
        float child_clip[4] = { none[0], none[1], none[2], none[3] };
        if (n->clip >= 500) clip_meet(none, n->rect, child_clip);
        const float ident[6] = { 1, 0, 0, 1, 0, 0 };
        for (int k = 0; k < 6; ++k) n->xf[k] = ident[k];   // a canvas never turns: it is the viewport
        if (n_solved_ < max_nodes_ && solved_) solved_[n_solved_++] = e;
        for (i32 c = ents_->first_child(e); c != ENTITY_NONE; c = ents_->next_sibling(c))
            solve_subtree(c, n->rect, scale, child_clip, ident);
    }
    // rich text lays out against the rects just solved (only what changed)
    rich_layout_all();
    // ...and so do text areas, which also send their `change` events here, once a frame
    ta_layout_all();
    // A TEXT AREA THAT LOST FOCUS since the last solve says so (`commit`), after its last `change`.
    // One place for every way focus goes (Esc, a click away, Back, set_focus), so none is missed.
    if (ta_focus_was_ >= 0 && focus_ != ta_focus_was_ && valid(ta_focus_was_))
        if (const UiTextAreaState* was = ta_state(ta_focus_was_))
            if (was->commit[0]) push_event(was->commit);
    ta_focus_was_ = (focus_ >= 0 && valid(focus_) && ta_state(focus_)) ? focus_ : -1;
}

// ---- the text area (UiTextArea) -------------------------------------------------------------
static int cp_count(const char* s, int n) {
    int c = 0;
    for (int i = 0; i < n; ++i) if (!utf8_cont(s[i])) ++c;
    return c;
}

TaEntry* UiSystem::ta_entry(int e) {
    if (!ta_ || t_ta_ < 0 || !valid(e) || !comps_->has(u32(t_ta_), e)) return nullptr;
    TaEntry& en = ta_->nodes[e];
    const UiTextState* t = text_state(e);
    const i32 idx = t ? t->text_idx : 0;
    // THE AUTHORED VALUE is the node's UiText text. A label's live buffer holds what a load wrote
    // (cut at 255 bytes), so the whole string is read from the table, and only when there is one:
    // a fresh node's text_idx is 0, which names whatever the table's first string is.
    if (!en.live && (!en.seen || en.idx != idx)) {
        en.text = (t && t->text[0] && table_) ? table_->get_str(u32(idx)) : "";
        en.idx = idx; en.seen = true; ++en.text_rev;
        if (UiTextAreaState* st = ta_state(e)) {
            const int len = int(en.text.size());
            if (st->caret > len) st->caret = len;
            if (st->anchor > len) st->anchor = len;
        }
    }
    return &en;
}

RichFont UiSystem::ta_font(int e, std::string& family) const {
    const UiTextState* t = static_cast<const UiTextState*>(comps_->state_c(u32(t_text_), e));
    const RectTransformState* rt = rect_state(e);
    family = (t && table_) ? table_->get_str(u32(t->font_idx)) : "";
    float size = t ? float(t->text_size) / 1000.f : 14.f;
    // the player's floor on drawn text (accessibility), in reference px at this scale
    const float sc = rt && rt->scale > 0.f ? rt->scale : 1.f;
    const float floor_ref = text_floor() / sc;
    if (size < floor_ref) size = floor_ref;
    RichFont f{ family.c_str(), size, t ? t->text_weight / 1000 : 400, false };
    return f;
}

void UiSystem::ta_ensure(int e, bool events) {
    TaEntry* en = ta_entry(e);
    UiTextAreaState* st = ta_state(e);
    const RectTransformState* rt = valid(e) ? rect_state(e) : nullptr;
    if (!en || !st || !rt) return;
    const float sc = rt->scale > 0.f ? rt->scale : 1.f;
    const float bw = std::floor((rt->rect[2] / sc - 2.f * TA_INSET) * 4.f + 0.5f) / 4.f;
    const float bh = rt->rect[3] / sc - 2.f * TA_INSET;
    std::string fam;
    const RichFont f = ta_font(e, fam);
    const int wrap = st->wrap >= 500 ? 1 : 0;
    u64 key = 1469598103934665603ull;
    key = fnv64(key, &en->text_rev, sizeof en->text_rev);
    key = fnv64(key, &bw, sizeof bw);
    key = fnv64(key, &wrap, sizeof wrap);
    key = fnv64(key, &f.size, sizeof f.size);
    key = fnv64(key, &f.weight, sizeof f.weight);
    key = fnv64(key, fam.data(), fam.size());
    if (rich_) key = fnv64(key, &rich_->measure_rev, sizeof rich_->measure_rev);
    if (!en->laid || key != en->key) {
        en->family = fam;
        en->font = f;
        en->font.family = en->family.c_str();
        ta_layout(en->text.c_str(), int(en->text.size()), en->font, bw, wrap != 0,
                  rich_ ? rich_->fn : nullptr, rich_ ? rich_->user : nullptr, en->layout);
        en->key = key; en->laid = true;
    }
    en->box_w = bw;
    en->view_h = bh > 0.f ? bh : 0.f;
    en->line_px = en->font.size * float(st->line_height) / 1000.f;
    if (en->line_px < 1.f) en->line_px = 1.f;
    st->content_h = float(en->layout.lines.size()) * en->line_px;
    // THE VIEW: brought to the caret after an edit or a move, then held inside the content
    float scroll = float(st->scroll_y) / 1000.f;
    if (en->follow) {
        const float y = float(ta_line_of(en->layout, st->caret)) * en->line_px;
        if (y < scroll) scroll = y;
        else if (y + en->line_px > scroll + en->view_h) scroll = y + en->line_px - en->view_h;
        en->follow = false;
    }
    float max_s = st->content_h - en->view_h;
    if (max_s < 0.f) max_s = 0.f;
    if (scroll > max_s) scroll = max_s;
    if (scroll < 0.f) scroll = 0.f;
    st->scroll_y = i32(scroll * 1000.f + 0.5f);
    // A PLAYER's edits since the last frame: one `change`, however many keys made them
    if (events && en->changed) {
        en->changed = false;
        if (st->change[0]) push_event(st->change);
    }
}

void UiSystem::ta_layout_all() {
    if (!ta_ || t_ta_ < 0 || !comps_) return;
    for (u32 i = 0; i < comps_->instance_count(u32(t_ta_)); ++i)
        ta_ensure(comps_->instance_entity(u32(t_ta_), i), true);
}

void UiSystem::ta_edited(int e) {
    TaEntry* en = ta_entry(e);
    UiTextAreaState* st = ta_state(e);
    if (!en || !st) return;
    en->live = true;
    ++en->text_rev;
    en->changed = true;
    en->follow = true;
    st->goal_x = -1.f;
    ++g_text_rev;
}

bool UiSystem::ta_insert(int e, const char* utf8) {
    TaEntry* en = ta_entry(e);
    UiTextAreaState* st = ta_state(e);
    if (!en || !st || st->readonly >= 500) return false;
    // Newlines are kept (\r\n and \r become \n), a tab is a space, other control bytes go
    std::string clean;
    for (const char* p = utf8; p && *p; ++p) {
        const char c = *p;
        if (c == '\r') { clean += '\n'; if (p[1] == '\n') ++p; }
        else if (c == '\t') clean += ' ';
        else if ((u8(c) < 0x20u && c != '\n') || u8(c) == 0x7Fu) continue;
        else clean += c;
    }
    const int len = int(en->text.size());
    const int lo = st->caret < st->anchor ? st->caret : st->anchor;
    const int hi = st->caret < st->anchor ? st->anchor : st->caret;
    int cap = st->max_len / 1000;
    if (cap > TA_MAX_CHARS) cap = TA_MAX_CHARS;
    if (cap < 0) cap = 0;
    const int kept = cp_count(en->text.c_str(), len) - cp_count(en->text.c_str() + lo, hi - lo);
    int room = cap - kept;
    if (room < 0) room = 0;
    // at most `room` code points, never half of one
    int cut = 0, n = 0;
    while (cut < int(clean.size())) {
        int next = cut + 1;
        while (next < int(clean.size()) && utf8_cont(clean[usize(next)])) ++next;
        if (n + 1 > room) break;
        ++n; cut = next;
    }
    clean.resize(usize(cut));
    if (clean.empty() && lo == hi) return false;
    en->text.replace(usize(lo), usize(hi - lo), clean);
    st->caret = st->anchor = lo + int(clean.size());
    ta_edited(e);
    return true;
}

bool UiSystem::ta_key(int e, int code, bool shift, bool ctrl) {
    TaEntry* en = ta_entry(e);
    UiTextAreaState* st = ta_state(e);
    if (!en || !st) return false;
    std::string& t = en->text;
    const char* s = t.c_str();
    const int len = int(t.size());
    const bool ro = st->readonly >= 500;
    const bool has_sel = st->caret != st->anchor;
    const int lo = st->caret < st->anchor ? st->caret : st->anchor;
    const int hi = st->caret < st->anchor ? st->anchor : st->caret;
    auto move = [&](int to, bool keep_goal = false) {
        st->caret = to < 0 ? 0 : to > len ? len : to;
        if (!shift) st->anchor = st->caret;
        if (!keep_goal) st->goal_x = -1.f;
        en->follow = true;
    };
    auto word_left = [&](int i) {
        while (i > 0 && !word_char(s[utf8_prev(s, i)])) i = utf8_prev(s, i);
        while (i > 0 && word_char(s[utf8_prev(s, i)])) i = utf8_prev(s, i);
        return i;
    };
    auto word_right = [&](int i) {
        while (i < len && word_char(s[i])) i = utf8_next(s, i, len);
        while (i < len && !word_char(s[i])) i = utf8_next(s, i, len);
        return i;
    };
    auto erase = [&](int a, int b) {
        if (ro) return;
        if (b <= a) return;
        t.erase(usize(a), usize(b - a));
        st->caret = st->anchor = a;
        ta_edited(e);
    };
    // by visual line: the layout as it stands (laid out again if the text moved since)
    auto vertical = [&](int lines) {
        ta_ensure(e, false);
        const TaLayout& L = en->layout;
        const RichMeasureFn fn = rich_ ? rich_->fn : nullptr;
        void* user = rich_ ? rich_->user : nullptr;
        const int cur = ta_line_of(L, st->caret);
        if (st->goal_x < 0.f) st->goal_x = ta_x_of(s, L, cur, st->caret, en->font, fn, user);
        const int last = int(L.lines.size()) - 1;
        const int to = cur + lines;
        if (to < 0) { move(0, true); return; }
        if (to > last) { move(len, true); return; }
        move(ta_byte_at(s, L, to, st->goal_x, en->font, fn, user), true);
    };
    auto page = [&]() {
        ta_ensure(e, false);
        int n = en->line_px > 0.f ? int(en->view_h / en->line_px) - 1 : 1;
        return n < 1 ? 1 : n;
    };
    switch (code) {
    case UIK_LEFT:
        if (has_sel && !shift && !ctrl) { move(lo); return true; }
        move(ctrl ? word_left(st->caret) : utf8_prev(s, st->caret));
        return true;
    case UIK_RIGHT:
        if (has_sel && !shift && !ctrl) { move(hi); return true; }
        move(ctrl ? word_right(st->caret) : utf8_next(s, st->caret, len));
        return true;
    case UIK_UP:   vertical(-1); return true;
    case UIK_DOWN: vertical(1); return true;
    case UIK_PAGE_UP: {
        const int n = page();
        vertical(-n);
        st->scroll_y -= i32(float(n) * en->line_px * 1000.f);   // the view moves with it
        if (st->scroll_y < 0) st->scroll_y = 0;
        return true;
    }
    case UIK_PAGE_DOWN: {
        const int n = page();
        vertical(n);
        st->scroll_y += i32(float(n) * en->line_px * 1000.f);   // clamped by the next solve
        return true;
    }
    case UIK_HOME:
    case UIK_END: {
        if (ctrl) { move(code == UIK_HOME ? 0 : len); return true; }
        ta_ensure(e, false);
        const TaLine& ln = en->layout.lines[usize(ta_line_of(en->layout, st->caret))];
        // a wrapped line's end is the next line's start: End stops before it (on its last space)
        int end = ln.wrapped ? utf8_prev(s, ln.end) : ln.end;
        if (end < ln.start) end = ln.start;
        move(code == UIK_HOME ? ln.start : end);
        return true;
    }
    case UIK_SELECT_ALL: st->anchor = 0; st->caret = len; st->goal_x = -1.f; return true;
    case UIK_BACKSPACE:
        if (has_sel) erase(lo, hi);
        else if (st->caret > 0) erase(ctrl ? word_left(st->caret) : utf8_prev(s, st->caret), st->caret);
        return true;
    case UIK_DELETE:
        if (has_sel) erase(lo, hi);
        else if (st->caret < len) erase(st->caret, ctrl ? word_right(st->caret) : utf8_next(s, st->caret, len));
        return true;
    case UIK_ENTER:
        // A NEW LINE; Ctrl+Enter is the commit (its `submit`), as a chat box's Enter would be
        if (ctrl) { if (st->submit[0]) push_event(st->submit); return true; }
        if (!ro) ta_insert(e, "\n");
        return true;
    case UIK_ESCAPE:
        focus_ = -1;
        return true;
    default:
        return false;
    }
}

const TaLayout* UiSystem::text_area_layout(int e) {
    TaEntry* en = ta_entry(e);
    if (!en) return nullptr;
    if (!en->laid) ta_ensure(e, false);
    return en->laid ? &en->layout : nullptr;
}

bool UiSystem::text_area_metrics(int e, float out[8]) {
    TaEntry* en = ta_entry(e);
    UiTextAreaState* st = ta_state(e);
    const RectTransformState* rt = valid(e) ? rect_state(e) : nullptr;
    if (!en || !st || !rt || !en->laid) return false;
    const float s = rt->scale > 0.f ? rt->scale : 1.f;
    const float scroll = float(st->scroll_y) / 1000.f;
    const int ln = ta_line_of(en->layout, st->caret);
    const float cx = ta_x_of(en->text.c_str(), en->layout, ln, st->caret, en->font,
                             rich_ ? rich_->fn : nullptr, rich_ ? rich_->user : nullptr);
    out[0] = float(en->layout.lines.size());
    out[1] = en->line_px * s;
    out[2] = TA_INSET * s;
    out[3] = scroll * s;
    out[4] = st->content_h * s;
    out[5] = rt->rect[0] + (TA_INSET + cx) * s;
    out[6] = rt->rect[1] + (TA_INSET + float(ln) * en->line_px - scroll) * s;
    out[7] = en->font.size * s;
    return true;
}

void UiSystem::text_area_hit(int e, float x_, float y_, bool extend) {
    TaEntry* en = ta_entry(e);
    UiTextAreaState* st = ta_state(e);
    const RectTransformState* rt = valid(e) ? rect_state(e) : nullptr;
    if (!en || !st || !rt) return;
    ta_ensure(e, false);
    float x = x_, y = y_;
    if (!xf_identity(rt->xf)) xf_unapply(rt->xf, x_, y_, &x, &y);
    const float s = rt->scale > 0.f ? rt->scale : 1.f;
    const float lx = (x - rt->rect[0]) / s - TA_INSET;
    const float ly = (y - rt->rect[1]) / s - TA_INSET + float(st->scroll_y) / 1000.f;
    int line = en->line_px > 0.f ? int(std::floor(ly / en->line_px)) : 0;
    const int last = int(en->layout.lines.size()) - 1;
    int byte;
    if (line < 0) byte = 0;
    else if (line > last) byte = int(en->text.size());
    else byte = ta_byte_at(en->text.c_str(), en->layout, line, lx, en->font,
                           rich_ ? rich_->fn : nullptr, rich_ ? rich_->user : nullptr);
    st->caret = byte;
    if (!extend) st->anchor = byte;
    st->goal_x = -1.f;
    en->follow = true;
}

// ---- input -------------------------------------------------------------------
// A UI node is live only if it and every UI ancestor are visible AND the
// objects themselves are effectively active — deactivating the object hides
// its interface, like any other scene content.
// a node of the canvas drawn beside the exclusive one (set_beside_exclusive): drawn, never hit, navigated, focused or scrolled
bool UiSystem::in_beside(int e) const {
    if (beside_ < 0) return false;
    for (i32 a = e; a != EntityPool::ROOT && ents_->is_object(a); a = ents_->parent(a))
        if (comps_->has(u32(t_canvas_), a)) return a == beside_;
    return false;
}
bool UiSystem::visible_chain(int e) const {
    for (i32 a = e; a != EntityPool::ROOT && ents_->is_object(a); a = ents_->parent(a)) {
        const RectTransformState* n = rect_state(a);
        if (!n) return false;
        if (n->visible < 500 || !ents_->active_world(a)) return false;
        if (comps_->has(u32(t_canvas_), a)) return true;
    }
    return false;
}

int UiSystem::hit_test(float sx_, float sy_) const {
    for (int i = n_solved_ - 1; i >= 0; --i) {          // topmost = drawn last
        i32 e = solved_[i];
        const RectTransformState* n = rect_state(e);
        if (!n || n->interactive < 500) continue;
        if (!visible_chain(e) || in_beside(e)) continue;
        // a turned node is hit where it is DRAWN: undo its transform first
        float x = sx_, y = sy_;
        if (!xf_identity(n->xf)) xf_unapply(n->xf, sx_, sy_, &x, &y);
        // A widget scrolled out of its viewport is NOT THERE. Without this a
        // list would hand clicks to rows nobody can see, which is what makes
        // hand-rolled scroll views feel haunted.
        if (n->clip_rect[2] >= 0 &&
            (x < n->clip_rect[0] || x > n->clip_rect[0] + n->clip_rect[2] ||
             y < n->clip_rect[1] || y > n->clip_rect[1] + n->clip_rect[3])) continue;
        if (x >= n->rect[0] && x <= n->rect[0] + n->rect[2] &&
            y >= n->rect[1] && y <= n->rect[1] + n->rect[3]) return e;
    }
    return -1;
}

void UiSystem::apply_states() {
    for (int i = 0; i < n_solved_; ++i) {
        RectTransformState* n = rect_state(solved_[i]);
        if (n) n->state = u8(solved_[i] == pressed_ || solved_[i] == flash_ ? UI_PRESSED
                            : solved_[i] == hot_ ? UI_HOVER : UI_NORMAL);
    }
}

bool UiSystem::pointer_move(float x, float y) {
    // navigation holds the hover until the real pointer actually MOVES (a shell re-sending
    // the same position, or a button press where the pointer already was, does not count)
    const bool moved = std::fabs(x - last_px_) + std::fabs(y - last_py_) >= 1.f;
    last_px_ = x; last_py_ = y;
    if (nav_hot_ >= 0 && valid(nav_hot_) && !moved && pressed_ < 0) return hot_ >= 0;
    nav_hot_ = -1;
    hot_ = hit_test(x, y);
    link_idx_ = hot_ < 0 ? link_at(x, y, &link_node_) : -1;      // (a widget over the text takes the point)
    if (link_idx_ < 0) link_node_ = -1;
    apply_states();
    return hot_ >= 0 || pressed_ >= 0 || link_node_ >= 0 || link_press_node_ >= 0;
}

// ---- links (rich_text.h <a href=...>) ---------------------------------------------
// The topmost node under the point that would take it: an interactive one ends the search (it is not a link), a rich node
// is asked for a link on its current page, and anything else lets the point through, as hit_test does
int UiSystem::link_at(float sx_, float sy_, int* node_out) {
    if (node_out) *node_out = -1;
    if (t_rich_ < 0 || !rich_) return -1;
    for (int i = n_solved_ - 1; i >= 0; --i) {
        const i32 e = solved_[i];
        const RectTransformState* n = rect_state(e);
        if (!n || !visible_chain(e) || in_beside(e)) continue;
        const bool rich = comps_->has(u32(t_rich_), e);
        if (!rich && n->interactive < 500) continue;
        float x = sx_, y = sy_;
        if (!xf_identity(n->xf)) xf_unapply(n->xf, sx_, sy_, &x, &y);
        if (n->clip_rect[2] >= 0 &&
            (x < n->clip_rect[0] || x > n->clip_rect[0] + n->clip_rect[2] ||
             y < n->clip_rect[1] || y > n->clip_rect[1] + n->clip_rect[3])) continue;
        if (x < n->rect[0] || x > n->rect[0] + n->rect[2] || y < n->rect[1] || y > n->rect[1] + n->rect[3]) continue;
        if (!rich) return -1;
        const RichLayout* L = rich_layout_of(e);
        if (!L || L->links.empty()) continue;
        const float s = n->scale > 0.f ? n->scale : 1.f;
        const int k = L->link_at(rich_page(e), (x - n->rect[0]) / s, (y - n->rect[1]) / s);
        if (k >= 0) { if (node_out) *node_out = e; return k; }
    }
    return -1;
}
const char* UiSystem::take_link_open() {
    if (link_open_.empty()) return nullptr;
    static std::string out;                                   // (valid until the next call)
    out.swap(link_open_);
    link_open_.clear();
    return out.c_str();
}

// ---- navigation hooks ------------------------------------------------------------
bool UiSystem::navigable(int e) const {
    if (!valid(e)) return false;
    const RectTransformState* n = rect_state(e);
    if (!n || n->interactive < 500 || !visible_chain(e) || in_beside(e)) return false;
    const int t = type_of(e);
    if (t != UI_BUTTON && t != UI_INPUT && t != UI_TEXT && t != UI_TEXTAREA) return false;
    float r[4];
    return visible_rect(e, r);
}

bool UiSystem::visible_rect(int e, float out[4]) const {
    if (!valid(e)) return false;
    const RectTransformState* n = rect_state(e);
    if (!n || !visible_chain(e)) return false;
    float r[4] = { n->rect[0], n->rect[1], n->rect[2], n->rect[3] };
    if (n->clip_rect[2] >= 0) { float m[4]; clip_meet(n->clip_rect, r, m); for (int k = 0; k < 4; ++k) r[k] = m[k]; }
    if (r[2] < 0.5f || r[3] < 0.5f) return false;
    if (!xf_identity(n->xf)) {
        const float* m = n->xf;
        float x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        const float cx[4] = { r[0], r[0] + r[2], r[0], r[0] + r[2] }, cy[4] = { r[1], r[1], r[1] + r[3], r[1] + r[3] };
        for (int k = 0; k < 4; ++k) {
            const float sx = m[0] * cx[k] + m[2] * cy[k] + m[4], sy = m[1] * cx[k] + m[3] * cy[k] + m[5];
            if (sx < x0) x0 = sx; if (sx > x1) x1 = sx; if (sy < y0) y0 = sy; if (sy > y1) y1 = sy;
        }
        r[0] = x0; r[1] = y0; r[2] = x1 - x0; r[3] = y1 - y0;
    }
    for (int k = 0; k < 4; ++k) out[k] = r[k];
    return true;
}

void UiSystem::set_beside_exclusive(int e) {
    if (e >= 0 && !(valid(e) && comps_ && comps_->has(u32(t_canvas_), e))) return;
    beside_ = exclusive_ >= 0 ? e : -1;
    beside_for_ = exclusive_;
}

void UiSystem::set_exclusive(int e) {
    if (e >= 0 && !(valid(e) && comps_->has(u32(t_canvas_), e))) return;
    exclusive_ = e;
    if (e < 0) return;
    // what the hidden canvases held goes: a focus, a hover, a press (their nodes are not laid out)
    auto under = [&](int n) {
        for (int a = n; a >= 0 && valid(a); a = parent_of(a)) if (a == e) return true;
        return false;
    };
    if (focus_ >= 0 && !under(focus_)) focus_ = -1;
    if (hot_ >= 0 && !under(hot_)) hot_ = -1;
    if (pressed_ >= 0 && !under(pressed_)) pressed_ = -1;
    if (nav_hot_ >= 0 && !under(nav_hot_)) nav_hot_ = -1;
    n_solved_ = 0;
}

void UiSystem::nav_hover(int e) {
    nav_hot_ = (e >= 0 && valid(e)) ? e : -1;
    hot_ = nav_hot_;
    apply_states();
}
int UiSystem::nav_hovered() const { return (nav_hot_ >= 0 && valid(nav_hot_)) ? nav_hot_ : -1; }

bool UiSystem::activate(int e) {
    if (!navigable(e)) return false;
    // what a press and release on it would do: focus follows, the event goes out
    set_focus(focusable(e) ? e : -1);
    flash_ = e; flash_frames_ = 6;
    apply_states();
    const char* ev = event_of(e);
    if (ev && ev[0]) push_event(ev);
    return true;
}

void UiSystem::scroll_into_view(int e) {
    if (!valid(e)) return;
    const RectTransformState* n = rect_state(e);
    if (!n) return;
    float r[4] = { n->rect[0], n->rect[1], n->rect[2], n->rect[3] };
    for (i32 a = ents_->parent(e); a != EntityPool::ROOT && ents_->is_object(a); a = ents_->parent(a)) {
        auto* sc = static_cast<UiScrollState*>(comps_->state(u32(t_scroll_), a));
        const RectTransformState* v = rect_state(a);
        if (!sc || !v) continue;
        const float s = v->scale > 0 ? v->scale : 1.f;
        float dx = 0, dy = 0;
        if (r[1] < v->rect[1]) dy = r[1] - v->rect[1];
        else if (r[1] + r[3] > v->rect[1] + v->rect[3]) dy = (r[1] + r[3]) - (v->rect[1] + v->rect[3]);
        if (r[0] < v->rect[0]) dx = r[0] - v->rect[0];
        else if (r[0] + r[2] > v->rect[0] + v->rect[2]) dx = (r[0] + r[2]) - (v->rect[0] + v->rect[2]);
        sc->scroll_x += i32(dx / s * 1000.f);
        sc->scroll_y += i32(dy / s * 1000.f);
        if (sc->scroll_x < 0) sc->scroll_x = 0;
        if (sc->scroll_y < 0) sc->scroll_y = 0;      // the far end is clamped by solve()
        r[0] -= dx; r[1] -= dy;                       // where it will be, for the viewport above
    }
}

bool UiSystem::pointer_button(bool down, float x, float y) {
    nav_hot_ = -1;                         // a real press is where the pointer is, never the nav focus
    pointer_move(x, y);
    if (down && hot_ < 0 && link_node_ >= 0) {                  // a press on a link: held until the release (LINKS)
        set_focus(-1);
        link_press_node_ = link_node_; link_press_idx_ = link_idx_;
        return true;
    }
    if (!down && link_press_node_ >= 0) {                      // ...released: a click when it is still on the same link
        const int pn = link_press_node_, pk = link_press_idx_;
        link_press_node_ = link_press_idx_ = -1;
        if (pn == link_node_ && pk == link_idx_ && valid(pn)) {
            const RichLayout* L = rich_layout_of(pn);
            if (L && pk < int(L->links.size())) {
                link_last_ = L->links[usize(pk)];
                link_last_node_ = pn;
                link_open_ = link_last_;
                char ev[24];
                std::snprintf(ev, sizeof ev, "link:%d", pn);
                push_event(ev);
            }
        }
        return true;
    }
    if (down) {
        // FOCUS FOLLOWS THE PRESS. Landing on a field focuses it; landing
        // anywhere else — another widget, or the world behind the UI — takes
        // focus away, which is what makes "click out to finish typing" work
        // without any shell tracking it. Note this runs even when the press
        // hits nothing (hot_ < 0), because that is the click-away case.
        set_focus(hot_ >= 0 && focusable(hot_) ? hot_ : -1);
        pressed_ = hot_;
        if (pressed_ >= 0) {
            press_latch_ = pressed_;                       // held for the next frame, released or not
            if (RectTransformState* n = rect_state(pressed_)) n->state = UI_PRESSED;
        }
        return pressed_ >= 0;
    }
    int was = pressed_;
    pressed_ = -1;
    if (was >= 0 && valid(was)) {
        if (RectTransformState* n = rect_state(was))
            n->state = u8(was == hot_ ? UI_HOVER : UI_NORMAL);
        const char* ev = event_of(was);
        if (was == hot_ && ev[0]) push_event(ev);   // click = press+release inside
        return true;
    }
    return was >= 0;
}

float UiSystem::content_size(int e, int axis) const {
    if (!valid(e)) return 0;
    const auto* sc = static_cast<const UiScrollState*>(
        comps_->state_c(u32(t_scroll_), e));
    return sc ? (axis == 0 ? sc->content_w : sc->content_h) : 0;
}

bool UiSystem::wheel(float x, float y, float dx, float dy) { return scroll_at(x, y, dx, dy, false); }
bool UiSystem::pan(float x, float y, float dx, float dy) { return scroll_at(x, y, -dx, -dy, true); }

bool UiSystem::scroll_at(float x_, float y_, float dx, float dy, bool pixels) {
    if (!comps_) return false;
    // TOPMOST FIRST, so a list inside a scrolling panel takes the wheel and
    // the panel behind it does not also move. Deliberately NOT gated on
    // `interactive`: that flag is about clicks, and a viewport you can plainly
    // see should answer a wheel without a designer having to arm it.
    for (int i = n_solved_ - 1; i >= 0; --i) {
        i32 e = solved_[i];
        if (UiTextAreaState* ta = ta_state(e)) {
            // A TEXT AREA scrolls its own lines: three a notch
            const RectTransformState* n = rect_state(e);
            if (!n || !visible_chain(e) || in_beside(e)) continue;
            float x = x_, y = y_;
            if (!xf_identity(n->xf)) xf_unapply(n->xf, x_, y_, &x, &y);
            if (x < n->rect[0] || x > n->rect[0] + n->rect[2] ||
                y < n->rect[1] || y > n->rect[1] + n->rect[3]) continue;
            if (n->clip_rect[2] >= 0 &&
                (x < n->clip_rect[0] || x > n->clip_rect[0] + n->clip_rect[2] ||
                 y < n->clip_rect[1] || y > n->clip_rect[1] + n->clip_rect[3])) continue;
            TaEntry* en = ta_entry(e);
            if (!en || (dy == 0 && !pixels) || ta->content_h <= en->view_h + 0.5f) continue;
            ta->scroll_y += pixels ? i32(dy / (n->scale > 0 ? n->scale : 1.f) * 1000.f)
                                   : i32((dy > 0 ? 3.f : -3.f) * en->line_px * 1000.f);
            if (ta->scroll_y < 0) ta->scroll_y = 0;   // the far end is clamped by solve()
            return true;
        }
        auto* sc = static_cast<UiScrollState*>(comps_->state(u32(t_scroll_), e));
        if (!sc) continue;
        const RectTransformState* n = rect_state(e);
        if (!n || !visible_chain(e) || in_beside(e)) continue;
        float x = x_, y = y_;
        if (!xf_identity(n->xf)) xf_unapply(n->xf, x_, y_, &x, &y);
        if (x < n->rect[0] || x > n->rect[0] + n->rect[2] ||
            y < n->rect[1] || y > n->rect[1] + n->rect[3]) continue;
        if (n->clip_rect[2] >= 0 &&
            (x < n->clip_rect[0] || x > n->clip_rect[0] + n->clip_rect[2] ||
             y < n->clip_rect[1] || y > n->clip_rect[1] + n->clip_rect[3])) continue;
        const float s = n->scale > 0 ? n->scale : 1.f;
        const float step = float(sc->wheel_step) / 1000.f;
        // A wheel notch is a NOTCH, not a pixel count: browsers report wildly
        // different deltas for the same physical gesture (and a trackpad
        // reports pixels), so the sign and a magnitude capped at one notch is
        // the portable reading of it.
        auto notches = [](float d) { return d > 0 ? 1.f : d < 0 ? -1.f : 0.f; };
        float mx = pixels ? dx / s : notches(dx) * step, my = pixels ? dy / s : notches(dy) * step;
        // Nothing to scroll on this axis = not consumed, so a page-tall list
        // that fits does not silently eat the camera's zoom.
        const float view_w = n->rect[2] / s, view_h = n->rect[3] / s;
        bool can_x = sc->content_w > view_w + 0.5f;
        bool can_y = sc->content_h > view_h + 0.5f;
        if (pixels ? !can_x && !can_y : (!can_x || mx == 0) && (!can_y || my == 0)) continue;
        if (can_x) sc->scroll_x += i32(mx * 1000.f);
        if (can_y) sc->scroll_y += i32(my * 1000.f);
        // The clamp lives in solve(), where the content size is known; this
        // only has to not run away before the next one.
        if (sc->scroll_x < 0) sc->scroll_x = 0;
        if (sc->scroll_y < 0) sc->scroll_y = 0;
        return true;
    }
    return false;
}

void UiSystem::push_event(const char* ev) {
    if ((ev_head_ + 1) % MAX_EVENTS == ev_tail_) return;   // full: drop
    // memcpy and not strncpy: strncpy(dst, src, 23) on a 24-byte buffer is
    // correct only because of the terminator written on the next line, and
    // GCC cannot see that, so it warns about truncation at every call site.
    // Measuring first says the same thing without the compiler having to
    // guess — and this file has to stay warning-clean in two toolchains.
    usize n = std::strlen(ev);
    if (n > sizeof(events_[0]) - 1) n = sizeof(events_[0]) - 1;
    std::memcpy(events_[ev_head_], ev, n);
    events_[ev_head_][n] = 0;
    ev_head_ = (ev_head_ + 1) % MAX_EVENTS;
}

int UiSystem::poll_event(char* out, int cap) {
    if (ev_tail_ == ev_head_ || cap <= 0) return 0;
    int n = int(std::strlen(events_[ev_tail_]));
    if (n > cap - 1) n = cap - 1;
    std::memcpy(out, events_[ev_tail_], usize(n));
    out[n] = 0;
    ev_tail_ = (ev_tail_ + 1) % MAX_EVENTS;
    return n;
}

int UiSystem::find_by_event(const char* ev) const {
    if (!comps_) return -1;
    for (u32 i = 0; i < comps_->instance_count(u32(t_button_)); ++i) {
        const auto* s = static_cast<const UiButtonState*>(
            comps_->instance_state(u32(t_button_), i));
        if (std::strcmp(s->event, ev) == 0)
            return comps_->instance_entity(u32(t_button_), i);
    }
    return -1;
}

float UiSystem::text_width(int e) const {
    const int type = valid(e) ? type_of(e) : -1;
    if (type != UI_TEXT && type != UI_BUTTON) return 0.f;
    const UiTextState* t = text_state(e);
    const int len = t ? int(std::strlen(t->text)) : 0;
    if (!len) return 0.f;
    float size = float(t->text_size) / 1000.f;
    const RectTransformState* n = rect_state(e);
    if (n && n->scale > 0.f) {                              // the floor build_draw_list puts under it
        const float floor_px = text_floor() / n->scale;
        if (size < floor_px) size = floor_px;
    }
    const RichFont f{ table_ ? table_->get_str(u32(t->font_idx)) : "", size, t->text_weight / 1000, false,
                      float(t->letter_spacing) / 1000.f * size };
    const float w = rich_ && rich_->fn ? rich_->fn(f, t->text, len, rich_->user) : -1.f;
    return w >= 0.f ? w : rich_measure_approx(f, t->text, len, nullptr);
}

// ---- readable text (accessibility) ------------------------------------------------
namespace {
float srgb_lin(float c) { return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f); }
float rel_lum(const float* c) { return 0.2126f * srgb_lin(c[0]) + 0.7152f * srgb_lin(c[1]) + 0.0722f * srgb_lin(c[2]); }
} // namespace
float UiSystem::contrast_ratio(const float* a, const float* b) {
    const float la = rel_lum(a), lb = rel_lum(b);
    return (la > lb ? la + 0.05f : lb + 0.05f) / (la > lb ? lb + 0.05f : la + 0.05f);
}
// The plate a label is drawn on: its own UiImage's, or the nearest UI ancestor's, when it is
// mostly opaque (alpha >= 0.6). Its colour composited over nothing (a translucent plate over a
// scene is taken as itself: the scene behind it is unknown and the plate dominates).
bool UiSystem::label_backdrop(int e, float* rgb) const {
    for (int k = 0, n = e; k < 32 && n >= 0 && valid(n); ++k, n = parent_of(n)) {
        const auto* img = static_cast<const UiImageState*>(comps_->state_c(u32(t_image_), n));
        if (img && img->bg_a >= 600) {
            rgb[0] = float(img->bg_r) / 1000.f; rgb[1] = float(img->bg_g) / 1000.f; rgb[2] = float(img->bg_b) / 1000.f;
            return true;
        }
    }
    return false;
}

// ---- draw list ---------------------------------------------------------------
int UiSystem::build_draw_list(float* out, int max_nodes) const {
    int w = 0;
    for (int i = 0; i < n_solved_ && w < max_nodes; ++i) {
        i32 e = solved_[i];
        int type = type_of(e);
        if (type < 0 || type == UI_CANVAS || !visible_chain(e)) continue;
        const RectTransformState* n = rect_state(e);
        const auto* img = static_cast<const UiImageState*>(comps_->state_c(u32(t_image_), e));
        const auto* txt = static_cast<const UiTextState*>(comps_->state_c(u32(t_text_), e));
        const auto* rich = type == UI_RICH ? static_cast<const UiRichTextState*>(comps_->state_c(u32(t_rich_), e)) : nullptr;
        float* o = out + w * UI_DRAW_FLOATS;
        o[0] = float(type);
        o[1] = n->rect[0]; o[2] = n->rect[1]; o[3] = n->rect[2]; o[4] = n->rect[3];
        o[5] = img ? float(img->bg_r) / 1000.f : 0;
        o[6] = img ? float(img->bg_g) / 1000.f : 0;
        o[7] = img ? float(img->bg_b) / 1000.f : 0;
        o[8] = img ? float(img->bg_a) / 1000.f : 0;
        o[9]  = txt ? float(txt->fg_r) / 1000.f : 1.f;
        o[10] = txt ? float(txt->fg_g) / 1000.f : 1.f;
        o[11] = txt ? float(txt->fg_b) / 1000.f : 1.f;
        o[12] = txt ? float(txt->fg_a) / 1000.f : 1.f;
        o[13] = img ? float(img->border_r) / 1000.f : 0;
        o[14] = img ? float(img->border_g) / 1000.f : 0;
        o[15] = img ? float(img->border_b) / 1000.f : 0;
        o[16] = img ? float(img->border_a) / 1000.f : 0;
        // canvas scale applies to stroke/radius/text like every other px unit
        o[17] = (img ? float(img->border_w) / 1000.f : 0) * n->scale;
        o[18] = (img ? float(img->radius) / 1000.f : 0) * n->scale;
        o[19] = (txt ? float(txt->text_size) / 1000.f : 0) * n->scale;
        if (rich) {                                     // the base style, for a shell that wants it
            o[9] = float(rich->fg_r) / 1000.f; o[10] = float(rich->fg_g) / 1000.f;
            o[11] = float(rich->fg_b) / 1000.f; o[12] = float(rich->fg_a) / 1000.f;
            o[19] = float(rich->size) / 1000.f * n->scale;
        }
        // READABLE TEXT: the player's floor on the drawn size, and the contrast they asked for
        if (txt && (type == UI_TEXT || type == UI_BUTTON || type == UI_INPUT || type == UI_TEXTAREA)) {
            const float floor_px = text_floor();          // (the player's minimum, or the game's floor)
            if (o[19] < floor_px) o[19] = floor_px;
            if (text_contrast_ > 0) {
                const float target = text_contrast_ >= 2 ? 7.f : 4.5f;
                float fg[3] = { o[9], o[10], o[11] }, bg[3];
                if (!label_backdrop(e, bg)) {
                    // no plate under it: a label gets one (its fill drawn by the shell); a
                    // button or a field has its own image, so its own colour is the plate
                    const bool light = rel_lum(fg) > 0.18f;
                    bg[0] = light ? 0.039f : 0.949f; bg[1] = light ? 0.039f : 0.918f; bg[2] = light ? 0.055f : 0.847f;
                    if (type == UI_TEXT) { o[5] = bg[0]; o[6] = bg[1]; o[7] = bg[2]; o[8] = text_contrast_ >= 2 ? 0.92f : 0.78f; }
                }
                // toward white on a dark plate, black on a light one, until the ratio holds
                const float to = rel_lum(bg) < 0.18f ? 1.f : 0.f;
                for (int step = 0; step < 24 && contrast_ratio(fg, bg) < target; ++step)
                    for (int c = 0; c < 3; ++c) fg[c] += (to - fg[c]) * 0.15f;
                if (contrast_ratio(fg, bg) < target) { fg[0] = fg[1] = fg[2] = to; }
                o[9] = fg[0]; o[10] = fg[1]; o[11] = fg[2];
                if (o[12] < 0.95f) o[12] = 0.95f;           // nor faded below it
            }
        }
        o[20] = txt ? float(txt->align) / 1000.f : 0;
        o[21] = float(n->state);
        if (type == UI_BUTTON) {                        // a plain button: no look of the shell's own
            const auto* bt = static_cast<const UiButtonState*>(comps_->state_c(u32(t_button_), e));
            if (bt && bt->plain >= 500) o[21] = float(UI_NORMAL);
        }
        o[22] = float(e);
        // NOT scaled by n->scale: a weight is not a pixel measurement.
        o[23] = txt ? float(txt->text_weight) / 1000.f : 400.f;
        // THE TEXTURE. Resolved to -1 here when there is nothing to draw, so a
        // shell's per-frame loop can branch on a float instead of decoding a
        // string for every node just to find out it is empty. An index that
        // survives is handed over raw: the shells already turn a DataTable
        // index into art for SpriteRenderer, and this is the same library.
        {
            i32 idx = img ? img->sprite_idx : -1;
            const char* nm = (idx >= 0 && table_) ? table_->get_str(u32(idx)) : "";
            o[24] = nm[0] ? float(idx) : -1.f;
        }
        o[25] = img ? float(img->img_fit) / 1000.f : 0;
        o[26] = img ? float(img->img_r) / 1000.f : 1.f;
        o[27] = img ? float(img->img_g) / 1000.f : 1.f;
        o[28] = img ? float(img->img_b) / 1000.f : 1.f;
        o[29] = img ? float(img->img_a) / 1000.f : 1.f;
        // CARET AND SELECTION. -1 for "not focused" rather than a separate
        // focused flag: a shell draws a caret at slot 30 or it does not, and
        // there is no second number that could disagree with the first.
        {
            const auto* in = static_cast<const UiInputState*>(
                comps_->state_c(u32(t_input_), e));
            bool on = in && e == focus_;
            o[30] = on ? float(in->caret) : -1.f;
            o[31] = in ? float(in->caret < in->anchor ? in->caret : in->anchor) : 0.f;
            o[32] = in ? float(in->caret < in->anchor ? in->anchor : in->caret) : 0.f;
        }
        o[33] = n->clip_rect[0]; o[34] = n->clip_rect[1];
        o[35] = n->clip_rect[2]; o[36] = n->clip_rect[3];
        {
            const auto* sc = static_cast<const UiScrollState*>(
                comps_->state_c(u32(t_scroll_), e));
            // SCALED, like every other measurement in this list (rect,
            // border_w, radius, text_size). A shell computes a scrollbar from
            // these against `rect`, and the two have to be in the same units
            // or the thumb is the wrong size on any canvas that scales.
            // The AUTHORED values (UIF_SCROLL_Y, bliss_ui_content) stay in
            // reference px, like every other authored offset.
            if (sc && type == UI_SCROLL) {
                o[9] = float(sc->bar_r) / 1000.f; o[10] = float(sc->bar_g) / 1000.f; o[11] = float(sc->bar_b) / 1000.f;
            }
            o[37] = sc ? sc->content_w * n->scale : 0.f;
            o[38] = sc ? sc->content_h * n->scale : 0.f;
            o[39] = sc ? (float(sc->scroll_x) / 1000.f) * n->scale : 0.f;
            o[40] = sc ? (float(sc->scroll_y) / 1000.f) * n->scale : 0.f;
        }
        // A TEXT AREA's caret and selection go in the same slots as an input's, and its lines'
        // height and scroll in a viewport's (content h, scroll y): scaled, as those are
        if (const UiTextAreaState* ta = type == UI_TEXTAREA ? static_cast<const UiTextAreaState*>(
                comps_->state_c(u32(t_ta_), e)) : nullptr) {
            o[30] = e == focus_ ? float(ta->caret) : -1.f;
            o[31] = float(ta->caret < ta->anchor ? ta->caret : ta->anchor);
            o[32] = float(ta->caret < ta->anchor ? ta->anchor : ta->caret);
            o[37] = 0.f;
            o[38] = ta->content_h * n->scale;
            o[39] = 0.f;
            o[40] = (float(ta->scroll_y) / 1000.f) * n->scale;
        }
        // THE TRANSFORM (rotation): identity for every node nothing turns, so a
        // shell tests one slot (41 == 1 && 42 == 0 ...) or just applies it.
        for (int k = 0; k < 6; ++k) o[41 + k] = n->xf[k];
        o[47] = txt ? float(txt->letter_spacing) / 1000.f : 0.f;
        o[48] = img ? float(img->border_dash) / 1000.f * n->scale : 0.f;
        o[49] = o[50] = o[51] = 0.f;
        if (type == UI_TEXTAREA) if (const UiTextAreaState* ta = ta_state(e)) {
            o[49] = float(ta->sel_r) / 1000.f; o[50] = float(ta->sel_g) / 1000.f; o[51] = float(ta->sel_b) / 1000.f;
        }
        ++w;
    }
    return w;
}

// ---- schema ------------------------------------------------------------------
struct UiFieldSchema { const char* name; float mn, mx, step; };
static const UiFieldSchema UI_SCHEMA[UIF_COUNT] = {
    { "visible", 0, 1, 1 }, { "interactive", 0, 1, 1 },
    { "anchor_min_x", 0, 1, 0.05f }, { "anchor_min_y", 0, 1, 0.05f },
    { "anchor_max_x", 0, 1, 0.05f }, { "anchor_max_y", 0, 1, 0.05f },
    { "offset_l", -4000, 4000, 1 }, { "offset_t", -4000, 4000, 1 },
    { "offset_r", -4000, 4000, 1 }, { "offset_b", -4000, 4000, 1 },
    { "pivot_x", 0, 1, 0.05f }, { "pivot_y", 0, 1, 0.05f },
    { "bg_r", 0, 1, 0.01f }, { "bg_g", 0, 1, 0.01f },
    { "bg_b", 0, 1, 0.01f }, { "bg_a", 0, 1, 0.01f },
    { "fg_r", 0, 1, 0.01f }, { "fg_g", 0, 1, 0.01f },
    { "fg_b", 0, 1, 0.01f }, { "fg_a", 0, 1, 0.01f },
    { "border_r", 0, 1, 0.01f }, { "border_g", 0, 1, 0.01f },
    { "border_b", 0, 1, 0.01f }, { "border_a", 0, 1, 0.01f },
    { "border_w", 0, 20, 0.5f }, { "radius", 0, 4000, 1 },
    { "text_size", 4, 200, 1 }, { "align", 0, 2, 1 },
    { "ref_w", 100, 8000, 10 }, { "ref_h", 100, 8000, 10 },
    { "scale_mode", 0, 2, 1 },
    { "text_weight", 100, 900, 100 },
    { "img_fit", 0, 2, 1 },
    { "img_r", 0, 1, 0.01f }, { "img_g", 0, 1, 0.01f },
    { "img_b", 0, 1, 0.01f }, { "img_a", 0, 1, 0.01f },
    { "max_len", 1, 127, 1 }, { "readonly", 0, 1, 1 },
    { "clip", 0, 1, 1 },
    { "scroll_x", -4000, 4000, 1 }, { "scroll_y", -4000, 4000, 1 },
    { "wheel_step", 1, 400, 1 },
    { "rotation", -360, 360, 1 },
    { "rich_size", 4, 400, 1 },
    { "rich_r", 0, 1, 0.01f }, { "rich_g", 0, 1, 0.01f }, { "rich_b", 0, 1, 0.01f }, { "rich_a", 0, 1, 0.01f },
    { "rich_weight", 100, 900, 100 }, { "rich_italic", 0, 1, 1 },
    { "rich_align", 0, 3, 1 }, { "rich_line_height", 0.5f, 4, 0.05f },
    { "rich_para_space", 0, 400, 1 }, { "rich_indent", 0, 400, 1 },
    { "rich_drop_cap", 0, 8, 1 }, { "page", 0, 100000, 1 },
    { "ta_wrap", 0, 1, 1 }, { "ta_line_height", 0.8f, 4, 0.05f }, { "ta_scroll_y", 0, 100000, 1 },
    { "rich_blend", 0, 1, 1 },
    { "letter_spacing", -0.5f, 2, 0.01f },
    { "border_dash", 0, 200, 0.5f }, { "button_plain", 0, 1, 1 },
    { "bar_r", 0, 1, 0.01f }, { "bar_g", 0, 1, 0.01f }, { "bar_b", 0, 1, 0.01f },
    { "sel_r", 0, 1, 0.01f }, { "sel_g", 0, 1, 0.01f }, { "sel_b", 0, 1, 0.01f },
};

const char* ui_schema_json() {
    static char buf[8192];
    static bool built = false;
    if (built) return buf;
    int n = std::snprintf(buf, sizeof(buf),
        "{\"types\":[\"canvas\",\"panel\",\"text\",\"button\",\"input\",\"scroll\",\"rich\",\"text_area\"],"
        "\"fields\":[");
    for (int i = 0; i < UIF_COUNT; ++i)
        n += std::snprintf(buf + n, sizeof(buf) - n,
            "%s{\"id\":%d,\"name\":\"%s\",\"min\":%g,\"max\":%g,\"step\":%g}",
            i ? "," : "", i, UI_SCHEMA[i].name, double(UI_SCHEMA[i].mn),
            double(UI_SCHEMA[i].mx), double(UI_SCHEMA[i].step));
    std::snprintf(buf + n, sizeof(buf) - n, "]}");
    built = true;
    return buf;
}

} // namespace bliss
