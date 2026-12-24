// Bliss Engine — BlissUI: user interface as ORDINARY SCENE OBJECTS.
//
// The model (the standard one, deliberately parallel to Unity's uGUI):
//   * A CANVAS is an object carrying the Canvas component. Everything under
//     it renders in fixed screen/camera space — a flat tree of rectangles
//     drawn over the 3D viewport — instead of in world space.
//   * Every UI object carries a RECT TRANSFORM component: anchors (min/max
//     fractions of the parent rect), pixel offsets from the anchored edges,
//     and a pivot. Anchors together = fixed-size element anchored to a
//     point; anchors apart = element stretches with its parent. Y grows
//     DOWN (screen space).
//   * Widgets are components too: UiImage (colored/rounded rect + border),
//     UiText (label), UiButton (named click EVENT + hover/pressed states).
//     A "button" is just an object carrying RectTransform + UiImage +
//     UiText + UiButton — composition, not a widget class hierarchy.
//   * Canvas scaling: scale_mode 1 scales every pixel unit by
//     viewport_height / ref_h ("scale with screen size"), 0 = constant px.
//
// There is ONE scene graph. UI objects are created, parented, named,
// activated, serialized and inspected exactly like any other object — the
// editor's hierarchy, the .bsb format and the agent API needed no special
// cases. Two rules keep it honest:
//   * UI is PRESENTATION: none of these components is sim_hashed, so UI
//     never enters the state hash and never rides the lockstep wire.
//   * UI objects allocate from the entity pool's PRESENTATION BAND
//     (entity.h), so one peer's per-user HUD can never shift the ids a
//     later sim spawn takes on another peer.
//
// Pointer input is offered to the UI FIRST (pointer_* return true =
// consumed); world gestures only see what the UI declines.
#pragma once

#include "../core/bliss.h"
#include "rich_text.h"
#include "text_area.h"

namespace bliss {

class EntityPool;
class ComponentSystem;
class DataTable;

// APPENDED (UI_INPUT). The numbering is a serialized contract: a .bscene
// records a widget by the components it carries, but the op protocol's
// ui.add {type} and every shell's draw-list switch address it by NUMBER.
enum UiType : u8 { UI_CANVAS = 0, UI_PANEL = 1, UI_TEXT = 2, UI_BUTTON = 3,
                   UI_INPUT = 4, UI_SCROLL = 5,
                   UI_RICH = 6,     // APPENDED (2026-11-25): rich, paginated text (rich_text.h)
                   UI_TEXTAREA = 7 };   // APPENDED (2026-11-28): multi-line text entry (UiTextArea)

// Keys a focused widget acts on. NOT browser key codes and not scan codes: a
// tiny editing vocabulary the shells translate INTO, so the engine owns what
// Backspace means and every shell agrees, rather than each shell deciding.
// Printable characters do not appear here at all - they arrive as UTF-8
// through insert_text, which is also how a paste and an IME commit arrive.
// (SDL splits its input the same way, for the same reason: a keysym cannot
// describe a composed character.)
enum UiKey : u8 {
    UIK_NONE = 0, UIK_BACKSPACE, UIK_DELETE, UIK_LEFT, UIK_RIGHT,
    UIK_HOME, UIK_END, UIK_ENTER, UIK_ESCAPE, UIK_SELECT_ALL,
    // APPENDED (2026-11-28, the text area): by visual line, and by a view of them. A single-line
    // UiInput does not take them (not consumed: a shell leaves them to whatever else wants them).
    UIK_UP, UIK_DOWN, UIK_PAGE_UP, UIK_PAGE_DOWN,
};
enum UiAlign : u8 { UI_ALIGN_LEFT = 0, UI_ALIGN_CENTER = 1, UI_ALIGN_RIGHT = 2 };
enum UiState : u8 { UI_NORMAL = 0, UI_HOVER = 1, UI_PRESSED = 2 };

// How a UiImage's texture fills its rect. Unity's Image has Simple/Sliced/
// Tiled/Filled plus a preserveAspect flag; Godot's TextureRect has seven
// stretch modes. Three is what earns its place today, and each one answers a
// question a designer actually asks:
//   STRETCH — fill the rect, ignore the art's shape. The default because it
//     is what a rect already does, and it is right for a gradient or a plain
//     colour wash.
//   CONTAIN — fit inside, centred, ART'S OWN ASPECT RATIO kept. An icon in a
//     square button must not be squashed by a rect that is not square. This
//     is the same bug SpriteRenderer had (art drawn `size, size` regardless
//     of the image) and it is not being reintroduced here.
//   COVER — fill the rect, aspect kept, overflow CROPPED. A portrait or a
//     background plate. Cropping needs a scissor, which is why this only
//     became honest once UiImage could clip (UIF_CLIP).
// DELIBERATELY NOT BUILT: 9-slice/sliced and tiled. Both need per-texture
// border metadata (Unity keeps it on the sprite asset, Godot on
// NinePatchRect), and Bliss has no sprite asset — a SpriteRenderer names a
// PNG and nothing else. Adding four border numbers to every UiImage to serve
// the minority that are 9-slice is the wrong shape; the right one is a sprite
// asset record, which is a bigger change than this.
enum UiImageFit : u8 { UI_FIT_STRETCH = 0, UI_FIT_CONTAIN = 1, UI_FIT_COVER = 2 };

// The uniform float-field surface (unchanged ids): one flat namespace over
// the UI components, used by the editor inspector, tools and agents. Each
// id maps to a (component, field) pair — see UI_FIELD_MAP in ui.cpp.
enum UiField : int {
    UIF_VISIBLE = 0, UIF_INTERACTIVE,
    UIF_ANCHOR_MIN_X, UIF_ANCHOR_MIN_Y, UIF_ANCHOR_MAX_X, UIF_ANCHOR_MAX_Y,
    UIF_OFFSET_L, UIF_OFFSET_T, UIF_OFFSET_R, UIF_OFFSET_B,
    UIF_PIVOT_X, UIF_PIVOT_Y,
    UIF_BG_R, UIF_BG_G, UIF_BG_B, UIF_BG_A,
    UIF_FG_R, UIF_FG_G, UIF_FG_B, UIF_FG_A,
    UIF_BORDER_R, UIF_BORDER_G, UIF_BORDER_B, UIF_BORDER_A,
    UIF_BORDER_W, UIF_RADIUS, UIF_TEXT_SIZE, UIF_ALIGN,
    UIF_REF_W, UIF_REF_H, UIF_SCALE_MODE,
    // APPENDED. The ids above are a serialized contract (docs/decisions.md:
    // registration order, and the same argument applies to a flat id surface a
    // project file addresses by number) — a new field goes on the END or every
    // scene authored before it means something different.
    UIF_TEXT_WEIGHT,
    // APPENDED (UiImage textures). The texture NAME is not here because this
    // surface is floats; it goes through bliss_ui_image/bliss_ui_set_image,
    // exactly as a label goes through bliss_ui_text.
    UIF_IMG_FIT, UIF_IMG_R, UIF_IMG_G, UIF_IMG_B, UIF_IMG_A,
    // APPENDED (UiInput). The placeholder and submit-event STRINGS are absent
    // for the same reason a label is: this surface is floats.
    UIF_MAX_LEN, UIF_READONLY,
    // APPENDED (clip + scroll).
    UIF_CLIP, UIF_SCROLL_X, UIF_SCROLL_Y, UIF_WHEEL_STEP,
    // APPENDED (rotation): degrees, clockwise, about the pivot.
    UIF_ROTATION,
    // APPENDED (rich text, UiRichText): its base style, paragraph defaults and the page shown.
    // The text and the font family are strings and go through set_text / the component field.
    UIF_RICH_SIZE, UIF_RICH_R, UIF_RICH_G, UIF_RICH_B, UIF_RICH_A,
    UIF_RICH_WEIGHT, UIF_RICH_ITALIC, UIF_RICH_ALIGN, UIF_RICH_LINE_HEIGHT,
    UIF_RICH_PARA_SPACE, UIF_RICH_INDENT, UIF_RICH_DROP, UIF_RICH_PAGE,
    // APPENDED (2026-11-28, UiTextArea). Its max_len and readonly are UIF_MAX_LEN / UIF_READONLY,
    // which address a text area's own fields on a text-area node.
    UIF_TA_WRAP, UIF_TA_LINE_HEIGHT, UIF_TA_SCROLL_Y,
    // APPENDED (2026-11-30): a rich node's ink blend (UiRichTextState::blend)
    UIF_RICH_BLEND,
    // APPENDED (2026-12-16): a label's letter spacing, em (UiText.letter_spacing)
    UIF_LETTER_SPACING,
    // APPENDED (2026-12-16): the border's dash length, px (UiImage.border_dash, 0 = solid), and a button
    // without the shell's own hover and press look (UiButton.plain)
    UIF_BORDER_DASH, UIF_BUTTON_PLAIN,
    // APPENDED (2026-12-16): a scroll viewport's bar colour (white by default)
    UIF_BAR_R, UIF_BAR_G, UIF_BAR_B,
    // APPENDED (2026-12-16): a text area's selection colour
    UIF_SEL_R, UIF_SEL_G, UIF_SEL_B,
    UIF_COUNT,
};

// ---- component state structs (field prefix + private runtime) --------------
struct CanvasState {
    i32 ref_w = 1600000, ref_h = 900000;   // milli px
    // 1000 = scale with viewport height; 0 = constant px; 2000 = FIT: the smaller of
    // width/ref_w and height/ref_h, so a canvas authored for a wide screen still fits a
    // phone held upright (Unity's CanvasScaler "match", at its minimum)
    i32 scale_mode = 1000;
};

struct RectTransformState {
    i32 visible = 1000, interactive = 0;
    i32 anchor_min_x = 0, anchor_min_y = 0;      // milli fractions
    i32 anchor_max_x = 0, anchor_max_y = 0;
    i32 offset_l = 0, offset_t = 0;              // milli px
    i32 offset_r = -160000, offset_b = -40000;   // default 160x40 box
    i32 pivot_x = 500, pivot_y = 500;
    // APPENDED: CLIP MY CHILDREN TO MY RECT. Unity spells this RectMask2D and
    // Godot spells it Control.clip_contents; it is a flag on the node either
    // way, because clipping is a property of a rectangle and not a widget.
    //
    // 0 by default, so every UI that already exists draws exactly as it did —
    // and a panel that has never needed a scissor never pays for one.
    //
    // The clip is INHERITED as an intersection: a clipped node inside a
    // clipped node sees the overlap of both, which is the only definition
    // under which nesting means anything. It also governs HIT TESTING, so a
    // button scrolled out of sight cannot be clicked — the bug that makes
    // hand-rolled scroll views feel haunted.
    i32 clip = 0;
    // APPENDED: ROTATION, milli-degrees CLOCKWISE on screen, about the node's
    // pivot. It turns the node AND ITS SUBTREE, as Unity's RectTransform and
    // Godot's Control.rotation do: layout is solved unrotated (anchors and
    // offsets mean exactly what they mean without it), and the turn is applied
    // on top as a transform the shells draw under and hit testing undoes. 0 by
    // default, so every UI that exists draws exactly as it did.
    //
    // It exists because a radial menu is a ring of identical wedges, and without
    // it every wedge had to be its own pre-turned bitmap: one per slot, per slot
    // count. With it, one wedge image is enough.
    i32 rotation = 0;
    // runtime (solved every frame)
    float rect[4] = {};
    // The scissor this node draws under, in the same screen px as `rect`.
    // w < 0 means UNCLIPPED, which is one number to test rather than a
    // separate flag that could disagree with the rectangle beside it.
    float clip_rect[4] = { 0, 0, -1, -1 };
    // The layout-to-screen TRANSFORM this node draws under, the product of its
    // ancestors' rotations and its own: x' = a x + c y + e, y' = b x + d y + f
    // (canvas setTransform order). Identity when nothing above turns. A clip
    // rect is in the layout space of the node that clipped; with no rotation
    // between the two, that is this node's layout space too.
    float xf[6] = { 1, 0, 0, 1, 0, 0 };
    float scale = 1;
    u8 state = UI_NORMAL;
    u8 _pad[3] = {};
};

struct UiImageState {
    i32 bg_r = 50, bg_g = 90, bg_b = 160, bg_a = 850;        // milli
    i32 border_r = 230, border_g = 360, border_b = 580, border_a = 1000;
    i32 border_w = 1000, radius = 3000;
    // ---- APPENDED: THE TEXTURE. -------------------------------------------
    // A UiImage used to be a rounded rectangle with a colour and no way at all
    // to show an image, which is the one thing its name promises. Meanwhile
    // SpriteRenderer had named a texture since the beginning, so the engine
    // could plainly do it — the capability simply was not reachable from UI,
    // and a port evaluating "build the board out of UI nodes" ruled the whole
    // option out on this alone.
    //
    // Same namespace as SpriteRenderer's `sprite`: a name resolved against
    // assets/sprites (and against the EMBEDDED pack in a standalone build), so
    // there is one art library and not two, and a designer who knows how to
    // put art on an object already knows how to put art in a panel.
    //
    // -1 AND NOT 0. 0 is a perfectly valid DataTable index — usually the
    // scene's first interned string — so a default of 0 would make every panel
    // that already exists start asking for a texture called "Environment".
    // -1 reads back as "" through get_str, and serializes to the empty
    // string, which is the same "no texture" either way.
    i32 sprite_idx = -1;     // FIELD_STRING: data-table index of the art's name
    i32 img_fit = 0;         // UiImageFit
    // The texture's TINT, and it MULTIPLIES the art — white leaves it exactly
    // as painted. Separate from bg_* on purpose, and defaulting to white,
    // because bg_* has a blue default that predates textures: reusing it would
    // mean every piece of full-colour art a designer dropped in arrived
    // stained blue until they found the field. It is also genuinely a second
    // thing: bg is the plate BEHIND the art, so one node can be a tinted icon
    // on a coloured button without a second node to hold the backing.
    //
    // Multiply and not replace, for the reason shell/game.html records about
    // sprite tints: `source-in` throws the art's colour away and turns every
    // full-colour texture into a flat silhouette of the tint.
    i32 img_r = 1000, img_g = 1000, img_b = 1000, img_a = 1000;
    // A DASHED BORDER: the length of a dash and of the gap after it, milli px, fitted to the outline
    // so it closes evenly on any shape. 0 = solid. APPENDED 2026-12-16.
    i32 border_dash = 0;
};

struct UiTextState {
    i32 text_idx = 0;                       // FIELD_STRING (authored value)
    i32 fg_r = 810, fg_g = 890, fg_b = 1000, fg_a = 1000;
    i32 text_size = 14000, align = 0;
    // CSS numeric font weight ×1000: 100..900 in steps of 100, 400 = normal,
    // 700 = bold. A number and not an enum because that is what every font
    // stack in reach actually takes, so nothing has to translate: the shells
    // put it straight into a canvas font string, and a variable font gets the
    // in-between values for free.
    //
    // 400 is the default because that is what a font string with no weight in
    // it renders as, so every UI authored before this field looks exactly as
    // it did. Bold is opt-in, per text node, like every other authored field.
    i32 text_weight = 400000;
    // FIELD_STRING: the font FAMILY the label is drawn in ("" = the UI font). APPENDED
    // 2026-11-27 (project fonts, docs/project-json.md ▸ Fonts): a family a project lists in
    // project.json "fonts", or any the browser has. The shells build the canvas font from this,
    // text_weight and text_size, as rich text does from its own family; a variable font's
    // weight axis gives every text_weight. An older scene carries no value and gets "".
    i32 font_idx = 0;
    // LETTER SPACING, milli-em, added after every character. APPENDED 2026-12-16. For a label and a
    // button's label; the text fields do not use it. 0 = the font's own.
    i32 letter_spacing = 0;
    // RUNTIME: the live label. Authored text is text_idx above; this is what is
    // actually drawn, and UiSystem::set_text is how a script writes one.
    //
    // 128 AND NOT 64. The buffer was 64 characters, which is a nameplate. The
    // first screen to write live labels from game code was a level editor's
    // validation panel, whose own messages are up to 95 characters ("No water
    // sits beside the drawbridge, so nothing can swim under it and it can never
    // come down.") — so a diagnostic silently lost its last third, which is the
    // worst possible thing for a diagnostic to do. 128 costs 64 bytes per text
    // node against a 512-node cap, i.e. 32 KB in the worst case that has never
    // been approached. A subtitle line in a platformer wants this too.
    // 256 AND NOT 128 (2026-09-25, a playtest): a control-hint strip ran 130
    // characters and a line of dialogue 140, and both lost their ends the same
    // silent way. 128 KB at
    // the 512-node cap; presentation, never hashed or saved.
    char text[256] = {};
};

struct UiButtonState {
    i32 event_idx = 0;                      // FIELD_STRING (authored value)
    // 1000 = PLAIN: drawn the same whatever the pointer does (the draw list says UI_NORMAL), for a
    // game that draws its own hover and press. The button still hovers, presses, clicks and takes
    // navigation. APPENDED 2026-12-16.
    i32 plain = 0;
    char event[24] = {};                    // runtime: live event name
};

// A TEXT ENTRY FIELD. BlissUI had none, and the cost of that was concrete: a
// level editor that ships inside the game could not let a player name a level
// or type a level code, so the port authored those as FIELD_STRINGs edited
// through the Bliss inspector - which means the SHIPPED GAME cannot edit them
// at all, only a designer with the editor open. A game that ships a level
// editor with no way to type is not shipping a level editor.
//
// COMPOSITION, NOT A WIDGET CLASS. An input node is RectTransform + UiImage +
// UiText + UiInput, exactly as a button is Rect + Image + Text + Button. The
// VALUE is the UiText live buffer - so the value is read with bliss_ui_text
// like any other label, styled with the text fields a designer already knows
// (size, colour, weight, align), serialized into the .bscene as authored text,
// and bounded by that buffer at 127 bytes. No parallel string storage and no
// second styling surface.
struct UiInputState {
    // The greyed hint shown when the value is empty. Authored, like a label.
    i32 placeholder_idx = 0;   // FIELD_STRING
    // The event name pushed on Enter, read exactly as a UiButton click event
    // is read - so "the player finished typing" reaches game code through the
    // ONE queue that already exists rather than a second mechanism.
    i32 submit_idx = 0;        // FIELD_STRING
    // Milli CHARACTERS, so 64000 = 64. Clamped by the UiText buffer whatever
    // it says: a field cannot hold more than the thing that stores it.
    i32 max_len = 64000;
    i32 readonly = 0;          // 0/1000 - shows and selects, refuses edits
    // ---- runtime ----
    char placeholder[64] = {};
    char submit[24] = {};
    // BYTE offsets into the UiText live buffer. `caret` is where typing lands
    // and where the bar is drawn; `anchor` is the other end of the selection,
    // equal to caret when nothing is selected. Two indices rather than
    // (start, length) because that is what shift-arrow actually manipulates:
    // the anchor stays put and the caret moves, in either direction.
    //
    // BYTES, moved a WHOLE CODE POINT at a time. A caret that could land in
    // the middle of a multi-byte character would let Backspace cut a UTF-8
    // sequence in half and hand the shell a string it cannot decode.
    i32 caret = 0;
    i32 anchor = 0;
};

// A MULTI-LINE TEXT FIELD (2026-11-28): a journal's notes, a letter, a long answer. Its own
// component and not a flag on UiInput, because a single line is what a name, a code and a search
// box need, and its value is a label's 255-byte buffer; a text area's is UNBOUNDED there (up to
// max_len, kept beside the component like rich text's), wraps, scrolls and takes Up and Down.
//
// COMPOSITION, as an input is: RectTransform + UiImage (the plate) + UiText (the STYLE the text is
// drawn in: size, colour, weight, font family; its authored `text` is the area's authored value)
// + UiTextArea. The engine lays the lines out (text_area.h) with the measurer rich text uses, in
// reference px inside an 8 px inset, and the shells draw what it laid out.
//
// THE VALUE is set_text / text_of, like a label's. A PLAYER's edit (typing, a paste, a cut, a
// deletion, an IME commit) pushes the `change` event, AT MOST ONCE A FRAME per node (solve()
// sends it), so a fast typist does not flood the 16-slot queue; a script's set_text sends none.
// Ctrl+Enter pushes `submit`; Enter is a new line. When the field LOSES FOCUS (Esc, a click
// elsewhere, the pad's Back, set_focus to another node or -1) solve() pushes `commit`: the moment a
// game saves what was typed. Presentation: never hashed, never on the wire.
// A game that keeps what was typed saves it itself (text_of).
struct UiTextAreaState {
    i32 placeholder_idx = 0;   // FIELD_STRING: the greyed hint while the value is empty
    i32 change_idx = 0;        // FIELD_STRING: the event a player's edit pushes
    i32 submit_idx = 0;        // FIELD_STRING: the event Ctrl+Enter pushes
    i32 max_len = 4000000;     // milli CHARACTERS (code points): 4000; at most 16384
    i32 readonly = 0;          // 0/1000: shows, scrolls and selects; refuses edits
    i32 wrap = 1000;           // 0/1000: word wrap; off, a line runs on past the box (clipped)
    i32 line_height = 1300;    // milli x the text size
    i32 scroll_y = 0;          // milli REFERENCE px: the view's top, clamped by solve()
    i32 commit_idx = 0;        // FIELD_STRING: the event pushed when the field LOSES FOCUS (any way)
    i32 sel_r = 290, sel_g = 565, sel_b = 886;   // milli: the selection's colour (APPENDED 2026-12-16)
    // ---- runtime ----
    char placeholder[64] = {};
    char change[24] = {};
    char submit[24] = {};
    char commit[24] = {};
    i32 caret = 0, anchor = 0; // BYTE offsets into the value, on code-point boundaries
    float goal_x = -1.f;       // the column Up/Down keep (reference px), -1 = the caret's own
    float content_h = 0.f;     // reference px, measured at the last layout
};

// A SCROLLING VIEWPORT. Unity composes this from a ScrollRect plus a Mask
// plus a separately-sized Content rect; Godot's ScrollContainer just moves its
// children and measures them itself. Godot's shape is the one that fits here:
// a designer who has to author a second rectangle whose size must be kept in
// agreement with what is inside it has been handed a bug to maintain.
//
// So CONTENT SIZE IS MEASURED, never authored — it is the union of the solved
// child rects, recomputed every frame. Nothing to keep in step, and a list
// that grows by one row scrolls one row further with no other edit.
struct UiScrollState {
    // Milli REFERENCE px (canvas units), so a scroll position means the same
    // thing at every window size, exactly like every offset in RectTransform.
    i32 scroll_x = 0, scroll_y = 0;
    // How far one wheel notch moves it. A field and not a constant because
    // "one notch" is a different distance in a chat log and in a map of tiles.
    i32 wheel_step = 60000;
    // THE BAR'S COLOUR, milli (a text area's bar takes its text's colour). APPENDED 2026-12-16.
    i32 bar_r = 1000, bar_g = 1000, bar_b = 1000;
    // ---- runtime: MEASURED from the children, in reference px ----
    float content_w = 0, content_h = 0;
};

// RICH, PAGINATED TEXT (2026-11-25; the layout is rich_text.h). A node carrying UiRichText
// shows ONE PAGE of its text, laid out in its rect: inline markup (bold, italic, size, colour,
// font), paragraph styles, drop caps, and as many pages as the text takes. The game turns
// pages (`page`, or rich_set_page) and asks how many there are; how a page LOOKS — vellum, a
// border, a spread of two — is the panels and images around it, i.e. the game's.
//
// The text is UNBOUNDED, unlike a label's 256-byte buffer: the authored markup lives in the
// scene's string table, and a script's set_text keeps its own copy (interned on save, like a
// label). Layout runs when the text, a style field, the box or a style it names changes — not
// per frame — in REFERENCE px, so pagination does not change with the window size.
struct UiRichTextState {
    i32 text_idx = 0;                          // FIELD_STRING: the markup (authored)
    i32 font_idx = -1;                         // FIELD_STRING: the base font family ("" = UI font)
    i32 size = 16000;                          // milli reference px
    i32 fg_r = 900, fg_g = 900, fg_b = 900, fg_a = 1000;
    i32 weight = 400000;
    i32 italic = 0;
    i32 align = 0;                             // RichAlign x1000: left, center, right, justify
    i32 line_height = 1300;                    // milli x the size
    i32 para_space = 6000;                     // milli px after each paragraph
    i32 indent = 0;                            // milli px, each paragraph's first line
    i32 drop_cap = 0;                          // the first paragraph's drop cap, lines x1000 (0 off)
    i32 page = 0;                              // the page shown, x1000 (clamped to the count)
    // APPENDED (2026-11-30, the document view): 1000 = the ink MULTIPLIES what it is drawn on, as ink
    // on paper does (the grain shows through the letters); 0 = drawn over it. Not layout: changing it
    // re-lays out nothing.
    i32 blend = 0;
    // ---- runtime ----
    i32 page_count = 1;
    u32 rev = 0;                               // bumps on every re-layout (shells cache by it)
};
// A NAMED TEXT STYLE a scene carries (rich_text.h ▸ named styles): a name and an attribute
// string ("align=justify indent=18 lh=1.4"). On any object; the editor authors it like any
// component. Styles defined by game code (define_text_style) win over a scene's.
struct UiTextStyleState {
    i32 name_idx = -1;                         // FIELD_STRING
    i32 attrs_idx = -1;                        // FIELD_STRING
};

// Draw-list stride exported to the render backend, floats:
// [0] type [1..4] rect xywh [5..8] bg rgba [9..12] fg rgba [13..16] border
// [17] border_w [18] radius [19] text_size [20] align [21] state [22] node id
// [23] text weight (100..900, CSS numeric)
// [24] texture: DataTable index of the art's name, or -1 for NO TEXTURE
//      (resolved here so a shell never pays a string decode per node per
//      frame just to discover there is nothing to draw)
// [25] fit (UiImageFit)  [26..29] texture tint rgba
// [30] caret BYTE offset, or -1 when this node does not hold keyboard focus
// [31] selection start byte  [32] selection end byte (equal = no selection)
// [33..36] clip rect xywh — w < 0 means DRAW UNCLIPPED
// [37] content w  [38] content h  [39] scroll x  [40] scroll y — reference px,
//      all zero unless this node is a scroll viewport. Carried in the list so
//      a shell can draw a scrollbar from the same numbers the layout used,
//      instead of calling back per node per frame to ask.
// [41..46] the node's transform (rotation), layout to screen
// (a scroll viewport has no text: its fg, [9..11], is its scroll bar's colour)
// [47] letter spacing, em of the text size
// [48] border dash length (0 = solid)
// [49..51] a text area's selection colour rgb (0 for any other node)
inline constexpr int UI_DRAW_FLOATS = 52;

struct RichStore;

class UiSystem {
public:
    // THE NODE CAP IS THE PROJECT'S (project.json "caps": {"ui_nodes": n}). A HUD
    // with a map of a few hundred labelled markers needs more than a menu does, and
    // every pool below is sized by it, so a game that needs few pays for few.
    // set_max_nodes() before register_types(); default 512, at most 8192.
    static constexpr int DEFAULT_MAX_NODES = 512;
    static constexpr int MAX_NODES_LIMIT = 8192;
    static constexpr int MAX_EVENTS = 16;
    void set_max_nodes(int n);
    int  max_nodes() const { return max_nodes_; }
    UiSystem() = default;
    ~UiSystem();
    UiSystem(const UiSystem&) = delete;
    UiSystem& operator=(const UiSystem&) = delete;

    // Registered with the engine's built-in components, before any scene.
    void register_types(ComponentSystem& cs);
    void init(EntityPool* entities, ComponentSystem* comps, DataTable* table);

    // component type ids (valid after register_types)
    int type_canvas() const { return t_canvas_; }
    int type_rect() const { return t_rect_; }
    int type_image() const { return t_image_; }
    int type_text() const { return t_text_; }
    int type_button() const { return t_button_; }
    int type_input() const { return t_input_; }
    int type_scroll() const { return t_scroll_; }
    int type_rich() const { return t_rich_; }
    int type_text_style() const { return t_style_; }
    int type_text_area() const { return t_ta_; }

    // ---- authoring surface (widget presets over objects + components) -----
    int  add(int parent, int type);          // creates the OBJECT, -1 on fail
    void remove(int node);                   // destroys the subtree
    void clear();                            // removes every canvas subtree
    bool valid(int node) const;
    int  type_of(int node) const;            // UiType, -1 if not a UI object
    int  parent_of(int node) const;          // -1 for canvases / non-UI parent

    // solved-order enumeration (parent before child; canvases included)
    int  count() const { return n_solved_; }
    int  at(int i) const { return i >= 0 && i < n_solved_ ? solved_[i] : -1; }

    // ---- the uniform float-field surface ----------------------------------
    float get(int node, int field) const;
    void  set(int node, int field, float v);
    const char* text_of(int node) const;
    void set_text(int node, const char* s);
    // a UiText node's font family ("" = the UI font); a change bumps text_rev like a label's
    const char* font_of(int node) const;
    void set_font(int node, const char* family);
    // Bumped by every set_text that CHANGES a label. A shell that caches decoded
    // strings per frame (shell/game.html does, to avoid a UTF8ToString per text
    // node per frame) must drop its cache when this moves, or a live label reads
    // the value it had the first time it was drawn and never changes again.
    u32 text_rev() const;
    const char* event_of(int node) const;
    void set_event(int node, const char* s);
    // The UiImage texture NAME. Authored through the component's string field
    // like any other; these are the runtime door, and set_image interns into
    // the scene's data table (which dedups, so a script swapping between a
    // handful of names cannot grow it without bound).
    const char* image_of(int node) const;
    void set_image(int node, const char* name);
    const float* rect_of(int node) const;    // 4 floats, null if not solved
    // HOW WIDE A LABEL'S TEXT IS (a UiText's or a button's), in its canvas's reference px: its
    // text, font, weight, spacing and size as drawn, the player's minimum text size included. 0 for
    // any other node and for an empty label. Measured by the host (rich_text.h), so it changes when
    // a font finishes loading.
    float text_width(int node) const;

    // layout: solve every rect for the given viewport (CSS px)
    void solve(float vw, float vh);

    // input (screen px). Return true = the UI consumed it.
    bool pointer_move(float x, float y);
    bool pointer_button(bool down, float x, float y);
    bool pointer_over() const { return hot_ >= 0 || link_node_ >= 0; }
    // LINKS (2026-12-23; rich_text.h <a href=...>): a link span in a UiRichText's current page is hovered when the pointer is
    // over its text and no interactive node above takes the point; a press and a release on the same link is a CLICK. A
    // click pushes the event "link:<node>" (poll_event), keeps the link's value for link_last(), and leaves it for the
    // shell's take_link_open() ONCE: a web shell reads that in the same pointer handler and opens an http(s) URL in a new
    // tab (window.open inside the click's own user gesture: a later frame would be blocked as a popup). Presentation only
    int  link_hovered() const { return link_node_; }               // the rich node whose link is under the pointer, or -1
    const char* link_last() const { return link_last_.c_str(); }   // the last clicked link's value ("" none)
    int  link_last_node() const { return link_last_node_; }
    const char* take_link_open();                                  // the link just clicked, once, else nullptr
    int  link_at(float x, float y, int* node_out);                 // the link (its index in the node's layout) at a point, or -1
    // The interactive node under the pointer (-1 none), and the node a press is
    // holding down (-1 when no button is down on the UI). Game code reads the
    // second to DRAG something (a window by its title bar) without a second
    // input path: the press already went to the UI, so the world never saw it.
    int  hovered() const { return hot_; }
    int  pressed() const { return pressed_; }
    // THE PRESS SINCE THE LAST FRAME (2026-12-14): the node a press landed on between the last two
    // latch_frame() calls, or -1, even when the press was RELEASED before the frame came (a fast tap at
    // a low frame rate: down and up both land between two frames, and pressed() is -1 again by then).
    // The shell calls latch_frame() at the top of every frame, as InputSystem::swap_frame latches its
    // buttons; what pressed_since() returns holds for that whole frame. A node removed since: -1.
    int  pressed_since() const { return (fpress_ >= 0 && valid(fpress_)) ? fpress_ : -1; }
    void latch_frame() { fpress_ = press_latch_; press_latch_ = -1; }

    // ---- hooks for a NAVIGATION system (engine/ui/ui_nav.h, or a game's) ----
    // These are what pointer_* already does, aimed at a NODE instead of a screen point,
    // so a D-pad's focus lights the same hover a mouse does and fires the same click.
    // The automatic rule for a navigation stop: shown, interactive, not clipped away, and a
    // button, a text field or an interactive label (an interactive PANEL only catches clicks).
    bool navigable(int node) const;
    // The node's box as drawn: its rect met with its clip, through its rotation (axis-aligned
    // bounds), screen px. false when hidden or clipped out entirely.
    bool visible_rect(int node, float out[4]) const;
    // HOVER FROM NAVIGATION: hovered() becomes `node` (-1 clears) with the states a pointer
    // over it would set. A real pointer that MOVES takes hover back.
    void nav_hover(int node);
    int  nav_hovered() const;
    // A CLICK ON A NODE: focus if it is a text field (else focus clears), the pressed look
    // for a few frames, its event pushed. false if the node is not navigable.
    bool activate(int node);
    // Scroll every scroll viewport above the node the least that brings it into view.
    void scroll_into_view(int node);
    // ONE CANVAS ONLY (2026-11-30, the document view): while set, solve() lays out, and so draws,
    // hit-tests, scrolls and navigates, only this canvas's subtree; every other canvas (a HUD, a
    // menu) is left exactly as it is, not laid out and not drawn, until it is cleared. -1 clears;
    // a node that is not a canvas is refused. Focus in a hidden canvas is dropped.
    void set_exclusive(int canvas);
    int  exclusive() const { return exclusive_; }
    // ONE MORE BESIDE IT (2026-12-20): a canvas laid out and drawn along with the exclusive one, drawn after (over) it (a game's
    // key bar under its document view). Set it after set_exclusive: it ends when the exclusive canvas changes (or none is set). Its
    // nodes are drawn only: never hit-tested, navigated, focused or scrolled. -1 none; a node that is not a canvas is refused
    void set_beside_exclusive(int canvas);
    int  beside_exclusive() const { return beside_; }
    // THE PLAYER'S UI SCALE (2026-11-28, accessibility): every canvas's scale is multiplied by it,
    // so offsets, sizes, text, borders and radii all grow together and hit-testing follows. The
    // player's, kept by the shell (world_ui_set_scale): never sim state, never saved or hashed
    // (UI layout is solved per client, against its own viewport, every frame). 0.5..3, default 1.
    void set_player_scale(float s) { player_scale_ = (s != s) ? 1.f : s < 0.5f ? 0.5f : s > 3.f ? 3.f : s; }
    float player_scale() const { return player_scale_; }
    // READABLE TEXT (2026-11-28, accessibility; the player's, kept by the shell, never sim state):
    //   min_text_px   a floor on every label's drawn size (UiText, a button's label, a text field),
    //                 in CSS px, itself grown by the player's UI scale; 0 = none (the default)
    //   text_contrast 0 as authored (the default); 1 ENHANCED: every label reaches 4.5:1 against
    //                 what it is drawn on (WCAG AA), 2 HIGH: 7:1 (AAA). A label with no opaque
    //                 plate of its own or under it gets one (ink under light text, cream under
    //                 dark), and its colour is pushed toward white or black until the ratio holds.
    // Applied in build_draw_list: what a shell draws, not what a scene says.
    void set_min_text_px(float px) { min_text_px_ = (px != px || px < 0.f) ? 0.f : px > 48.f ? 48.f : px; }
    float min_text_px() const { return min_text_px_; }
    //   text_floor_px the game's presentation floor (world_ui_set_min_text_floor): CSS px on screen, NOT grown
    //                 by the UI scale, never saved nor shown as a setting; 0 = none. The drawn floor is the
    //                 larger of it and the player's min_text_px x the UI scale (text_floor()).
    void set_text_floor_px(float px) { text_floor_px_ = (px != px || px < 0.f) ? 0.f : px > 48.f ? 48.f : px; }
    float text_floor_px() const { return text_floor_px_; }
    float text_floor() const { const float p = min_text_px_ * player_scale_; return p > text_floor_px_ ? p : text_floor_px_; }
    void set_text_contrast(int mode) { text_contrast_ = mode < 0 ? 0 : mode > 2 ? 2 : mode; }
    int text_contrast() const { return text_contrast_; }
    // the WCAG contrast ratio of two sRGB colours (0..1 each), 1..21
    static float contrast_ratio(const float* a, const float* b);

    // A wheel over a scroll viewport (screen px + CSS-px deltas). Returns true
    // = consumed, so the camera behind the UI does not also zoom. Finds the
    // topmost scroll node under the pointer, which is what makes a nested list
    // inside a scrolling panel behave.
    bool wheel(float x, float y, float dx, float dy);
    // A finger dragging what it lies on: the scroll viewport (or text area) at the point moves by
    // dx, dy SCREEN px. True: there is one there with more than it shows; with 0, 0 only asks.
    bool pan(float x, float y, float dx, float dy);
    // Content size measured last solve, in reference px. 0 = not a viewport.
    float content_size(int node, int axis) const;

    // ---- keyboard focus and text entry ------------------------------------
    // WHERE KEY EVENTS GO. Exactly one node can hold focus, and only a UiInput
    // can. A pointer press sets it - or clears it, when the press lands
    // anywhere else - which is the rule every desktop toolkit uses and the
    // reason a shell does not have to track "is a field active" itself.
    //
    // A shell asks focus() before deciding whether a keystroke is a game
    // binding or a character: with a field focused, WASD is a word, not
    // movement. That test is the whole contract, and it is one integer.
    int  focus() const { return focus_; }
    void set_focus(int node);              // -1 clears; non-inputs are refused
    bool focusable(int node) const;        // a UiInput or a UiTextArea

    // An editing key. Returns true = consumed, and a consumed key must not
    // also reach the game. See UiKey for why printable characters are not
    // here. `ctrl` turns Left/Right into word jumps and Home/End into the
    // ends of the value; `shift` extends the selection instead of collapsing.
    bool key(int code, bool shift, bool ctrl);

    // Insert UTF-8 at the caret, replacing any selection. THE ONLY DOOR for
    // characters, deliberately: a typed letter, a clipboard paste and an IME
    // commit are the same event to a text field, and giving them one entry
    // point is why composed input works without the engine knowing what
    // composition is. Control bytes are dropped; the result is capped at
    // max_len and at the UiText buffer, never overrun.
    bool insert_text(const char* utf8);

    // The selected substring, for a shell implementing copy/cut. 0 = nothing
    // selected. The clipboard itself stays the shell's: the engine has no
    // business asking a browser for permission to read it.
    int  selection_text(char* out, int cap) const;
    // ...the same, unbounded (a text area's selection can be pages)
    bool selection_string(std::string& out) const;

    // Put the caret at a BYTE offset, snapped to a code-point boundary.
    // extend = keep the anchor, i.e. a drag-select. This exists because caret
    // placement from a CLICK needs text metrics and the engine has no font:
    // the shell measures its own glyphs and says where the caret goes. Both
    // shells do, so click-to-position and drag-select work in both.
    void set_caret(int node, int byte_index, bool extend);
    int  caret_of(int node) const;         // -1 if not an input
    const char* placeholder_of(int node) const;
    // THE STRINGS OF A FIELD MADE AT RUN TIME: its hint (63 bytes), and the event it pushes (23 bytes): a
    // button's click, a text field's submit, a text area's commit (0), change (1) or submit (2).
    void set_placeholder(int node, const char* s);
    void set_event_of(int node, int which, const char* name);

    // ---- the text area (UiTextArea; see the state struct above) -----------------
    // Its layout, as of the last solve (lines are byte ranges of text_of); null if not one.
    const TaLayout* text_area_layout(int node);
    // What a shell draws it with, in the node's LAYOUT px (its rect's space, before rotation):
    //   [0] line count  [1] line height  [2] inset  [3] scroll (the view's top)  [4] content height
    //   [5] caret x  [6] caret top (both absolute; the caret is the focus's, else of the value's end)
    //   [7] text size, px (what the lines were measured at, times the scale)
    // false when it is not a laid-out text area.
    bool text_area_metrics(int node, float out[8]);
    // A press or a drag at a point (screen px): the caret goes to the glyph under it. extend =
    // keep the anchor (a drag-select).
    void text_area_hit(int node, float x, float y, bool extend);
    static constexpr float TA_INSET = 8.f;       // reference px between the plate's edge and the text
    static constexpr int TA_MAX_CHARS = 16384;

    // ---- rich text (UiRichText; see the state struct above) ----------------
    // A node's text is set and read with set_text / text_of, like a label (unbounded here).
    // The measurer the layout asks for widths (rich_text.h); null = the approximation.
    void set_measure(RichMeasureFn fn, void* user);
    void rich_invalidate();                      // fonts changed (one loaded): lay everything out again
    int  rich_page_count(int node);              // lays out first if anything changed
    int  rich_page(int node) const;
    void rich_set_page(int node, int page);      // clamped to 0..count-1
    int  rich_page_of_byte(int node, int byte);  // the page showing plain-text byte `byte`
    int  rich_page_start(int node, int page);    // the plain-text byte a page begins at
    const RichLayout* rich_layout_of(int node);  // the whole layout (null when not rich)
    u32  rich_rev(int node) const;
    // Named styles, game-defined (they win over a scene's UiTextStyle components).
    void define_text_style(const char* name, const char* attrs);

    // click events (button event names), FIFO
    int  poll_event(char* out, int cap);     // 0 = none, else length
    void push_event(const char* ev);

    // packed draw list (visible nodes, parent-before-child order)
    int  build_draw_list(float* out, int max_nodes) const;
    int  find_by_event(const char* ev) const;   // -1 if absent

    // Serialization support: live labels are held in the components'
    // runtime buffers (so per-frame text churn never grows the scene's
    // string table) and interned into the authored string fields on write.
    // The reverse direction needs no call: writing an authored string field
    // publishes it to the runtime buffer through the component system's
    // on_field_changed hook.
    void intern_strings();                   // runtime buffers → table fields

private:
    EntityPool* ents_ = nullptr;
    ComponentSystem* comps_ = nullptr;
    DataTable* table_ = nullptr;
    int t_canvas_ = -1, t_rect_ = -1, t_image_ = -1, t_text_ = -1, t_button_ = -1;
    int t_input_ = -1, t_scroll_ = -1;
    int t_rich_ = -1, t_style_ = -1;
    int t_ta_ = -1;
    RichStore* rich_ = nullptr;           // per-node layouts, styles, the measurer (ui.cpp)
    struct TaStore* ta_ = nullptr;        // per-node text-area values and layouts (ui.cpp)
    UiTextAreaState* ta_state(int e) const;
    struct TaEntry* ta_entry(int e);      // its value and layout (null when not a text area)
    bool scroll_at(float x, float y, float dx, float dy, bool pixels);   // wheel and pan
    void ta_ensure(int e, bool events);   // re-lay out if anything changed; clamp/follow the scroll
    void ta_layout_all();
    RichFont ta_font(int e, std::string& family) const;
    bool ta_key(int e, int code, bool shift, bool ctrl);
    bool ta_insert(int e, const char* utf8);
    void ta_edited(int e);
    void rich_ensure(int node);                  // re-lay out `node` if its inputs changed
    void rich_layout_all();

    void alloc_scratch();
    int max_nodes_ = DEFAULT_MAX_NODES;
    i32* solved_ = nullptr;          // max_nodes_ entries (register_types allocates)
    i32* sub_ = nullptr;             // remove()'s subtree scratch, max_nodes_ entries
    int n_solved_ = 0;
    int hot_ = -1, pressed_ = -1, focus_ = -1;
    int link_node_ = -1, link_idx_ = -1;                          // LINKS: the hovered link
    int link_press_node_ = -1, link_press_idx_ = -1;              // ...and the one a press is holding
    std::string link_last_, link_open_;                           // the last clicked link's value; one waiting for the shell
    int link_last_node_ = -1;
    int press_latch_ = -1, fpress_ = -1;   // pressed_since(): latched on a press, swapped by latch_frame()
    int nav_hot_ = -1;                       // hover set by navigation (nav_hover)
    int ta_focus_was_ = -1;                  // the text area focused at the last solve (its `commit`)
    int exclusive_ = -1;                     // set_exclusive: the one canvas laid out and drawn
    int beside_ = -1, beside_for_ = -1;      // set_beside_exclusive: drawn with it, while the exclusive canvas is still beside_for_
    float player_scale_ = 1.f;               // set_player_scale
    float min_text_px_ = 0.f;                // set_min_text_px
    float text_floor_px_ = 0.f;              // set_text_floor_px
    int text_contrast_ = 0;                  // set_text_contrast
    bool label_backdrop(int e, float* rgb) const;   // the opaque plate a label is drawn on, if any
    float last_px_ = -1e9f, last_py_ = -1e9f; // the real pointer's last position
    int flash_ = -1, flash_frames_ = 0;      // activate()'s pressed look
    void apply_states();
    char events_[MAX_EVENTS][24];
    int ev_head_ = 0, ev_tail_ = 0;

    RectTransformState* rect_state(int e) const;
    UiInputState* input_state(int e) const;
    UiTextState* text_state(int e) const;
    bool visible_chain(int e) const;
    bool in_beside(int e) const;
    int  hit_test(float x, float y) const;
    void solve_subtree(i32 e, const float* parent_rect, float scale,
                       const float* clip, const float* parent_xf);
};

// schema for editors/agents: [{id,name,min,max,step}]
const char* ui_schema_json();

} // namespace bliss
