// Bliss Engine — RICH TEXT: inline markup, paragraph styles, drop caps, and LONG TEXT LAID
// OUT ACROSS PAGES (2026-11-25).
//
// A label is one line in one style. A document, a letter, a journal or a codex entry is pages of
// paragraphs in several: italics for a quotation, a coloured initial, a heading, a chapter that
// runs to twelve pages and turns one at a time. How a page LOOKS (vellum, ruling, a margin
// illustration) is the game's — it is the panels and images behind the text. Laying the text
// out across the pages is the engine's, because every game with long text needs exactly this
// and none of them should write a line breaker.
//
// THE ENGINE HAS NO FONT. Widths come from a MEASURER the host supplies (the shells measure with
// the browser's canvas, which is what then draws the text); without one, a deterministic
// APPROXIMATION is used — native tests, headless tools — so layout always runs and always ends.
// Everything here is presentation: floats, never hashed, never on the wire.
//
// MARKUP. Plain text is plain text: a blank line starts a paragraph, a single newline breaks a
// line, and anything that is not a known tag is literal ("a < b" stays "a < b"). Tags, close
// with </name>:
//   <b> <i> <u>                bold, italic, underline
//   <size=24>  <size=150%>     px (reference units) or relative to the size in force
//   <color=#8a1c1c>            #rgb, #rrggbb, #rrggbbaa
//   <font=Old Serif Face>      a font family (the rest of the tag is the name; quotes allowed)
//   <w=600>                    a numeric weight
//   <s=name>                   a NAMED STYLE's inline attributes (style sheet, below)
//   <p ...> / <p=name ...>     paragraph attributes for the paragraph it opens (or a named
//                              style's, overridden by the ones written here)
//   <br>  <pagebreak>          a line break; start the next paragraph on a new page (also \f)
//   <a href=URL>...</a>        a LINK (2026-12-23): the text between is one span, drawn in the link style (a named style
//                              "link" where the game defines one -- its inline attributes, e.g. "color=#7aa8ff u" --
//                              else underlined in #4f8ef7). <a=URL> is the same. The value is any text (quotes allowed);
//                              a shell opens it in a new tab only if it is an http(s) URL, and the game hears every click
//                              (UiSystem ▸ LINKS)
//   <icon=NAME scale=1 tint=1> an INLINE ICON (2026-12-08): the sprite NAME (the name a UiImage or
//                              SpriteRenderer takes), a square scale x the size in force, sitting on
//                              the baseline like a glyph (a fifth of it below, as a descender). tint=1
//                              (the default) draws white-on-transparent art in the colour in force;
//                              tint=0 in its own colours. No closing tag. In the plain text it is
//                              U+FFFC; with no space beside it, it keeps to the word it touches.
//                              <img=NAME> is the same tag (fp-art-ui's spelling), and size=20 (px)
//                              or size=120% (of the size in force) sets it instead of scale=. A
//                              sprite not loaded yet keeps its box, so nothing reflows when it does
//   &lt; &gt; &amp; &nbsp; &shy; &#NNN;   entities; a soft hyphen (&shy;, U+00AD) is where a
//                              long word may break with a hyphen
// Paragraph attributes: align=left|center|right|justify  indent=N (first line, px)
//   before=N after=N (px)  lh=1.35 (line height, x size)  drop=N (a DROP CAP N lines tall)
//   dropcolor=#hex  dropfont=Family  keep=0|1 (widow/orphan control, default 1)
//   keep_next (a heading: it starts the next page rather than end this one without two lines of what follows)
// Inline attributes, usable in <p> and in named styles too: b i u size= color= font= w=
//   ls=0.05 (LETTER SPACING, em of the size in force: -0.5 to 2; a title's, a heading's).
//
// A NAMED STYLE is an attribute string ("align=justify indent=18 lh=1.4"). The game defines
// them (UiSystem::define_text_style, world_ui_text_style) and a scene may carry them as
// UiTextStyle components, so a designer authors a document's styles in the editor like any other
// object. <p=body> applies one's paragraph AND inline attributes; <s=body> only its inline ones.
#pragma once

#include "../core/bliss.h"

#include <string>
#include <vector>

namespace bliss {

// What a measurer is asked: a font and a run of UTF-8.
struct RichFont {
    const char* family;   // "" = the host's default UI font
    float size;           // px
    int weight;           // CSS numeric
    bool italic;
    float spacing = 0.f;  // px added after every character (letter spacing); the width includes it
};
// Width of `len` bytes of `utf8` in `f`, px. A negative answer means "cannot measure": the
// approximation is used instead.
using RichMeasureFn = float (*)(const RichFont& f, const char* utf8, int len, void* user);
// The fallback: deterministic per-character advances scaled by size (a little wider bold).
float rich_measure_approx(const RichFont& f, const char* utf8, int len, void* user);

enum RichAlign : u8 { RICH_LEFT = 0, RICH_CENTER = 1, RICH_RIGHT = 2, RICH_JUSTIFY = 3 };
enum : u16 { RICH_FRAG_DROP = 1, RICH_FRAG_HYPHEN = 2,     // a drop cap; ends with a break hyphen
             RICH_FRAG_ICON = 4 };                         // an inline icon (RichLayout::icon_at its start)

// A resolved inline style. Shells build a font string from it.
struct RichStyle {
    int family = 0;               // index into RichLayout::families (0 = the node's)
    float size = 16.f;            // reference px
    int weight = 400;
    bool italic = false, underline = false;
    float r = 1, g = 1, b = 1, a = 1;
    float spacing = 0.f;          // letter spacing, em
    int link = -1;                // the link this text is part of: an index into RichLayout::links (-1 none)
};

// One piece of text placed on a page. Coordinates are reference px from the box's top-left;
// y is the BASELINE. A fragment that ends where a word broke at a soft hyphen draws a hyphen
// after its text (RICH_FRAG_HYPHEN) that is not in the plain text.
struct RichFrag {
    float x, y, w;
    int style;
    int start, len;               // bytes into RichLayout::plain
    u16 flags;
    int line;                     // the line's index on its page
};

struct RichPage {
    int frag_begin = 0, frag_end = 0;
    int byte_begin = 0, byte_end = 0;   // the plain text this page shows
    int lines = 0;
};

// The node's defaults (UiRichText's fields).
struct RichBase {
    std::string family;
    float size = 16.f;
    int weight = 400;
    bool italic = false;
    float r = 1, g = 1, b = 1, a = 1;
    int align = RICH_LEFT;
    float line_height = 1.3f;     // x the largest size on the line
    float para_after = 6.f;       // px after each paragraph
    float indent = 0.f;           // px, every paragraph's first line
    int drop_lines = 0;           // the FIRST paragraph opens with a drop cap this many lines tall
};

// Named styles: name → attribute string.
struct RichStyleSheet {
    virtual ~RichStyleSheet() = default;
    virtual const char* lookup(const char* name, int len) const = 0;   // null when unknown
};

// An inline icon (<icon=...>): at plain-text byte `byte` (its U+FFFC), drawn `size` px square.
struct RichIcon {
    int byte = 0;
    std::string name;
    float scale = 1.f;            // x the size in force (size=N% too)
    float px = 0.f;               // size=N: reference px, when set (0: by scale)
    bool tint = true;
    float size(float in_force) const { return px > 0.f ? px : in_force * scale; }
};

struct RichLayout {
    std::string plain;                    // the text without its markup; frags index it
    std::vector<RichIcon> icons;          // in byte order
    std::vector<std::string> families;    // [0] = the base family
    std::vector<RichStyle> styles;
    std::vector<RichFrag> frags;
    std::vector<RichPage> pages;          // at least one, even for no text
    std::vector<std::string> links;       // each <a href=...>'s value, by RichStyle::link
    int page_of_byte(int byte) const;     // the page showing plain-text byte `byte`
    const RichIcon* icon_at(int byte) const;   // the icon whose U+FFFC is at `byte`, or null
    // the link under (x, y) on page `page` (reference px from the box's top-left), or -1: a link fragment whose box -- its
    // width, from a little above the size in force over its baseline to a quarter below -- holds the point
    int link_at(int page, float x, float y) const;
};

// Lay `markup` out in a box_w x box_h box (reference px), as many pages as it takes.
void rich_layout(const char* markup, const RichBase& base, float box_w, float box_h,
                 const RichStyleSheet* sheet, RichMeasureFn measure, void* user,
                 RichLayout& out);

} // namespace bliss
