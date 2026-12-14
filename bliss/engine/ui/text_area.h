// Bliss Engine — THE TEXT AREA's LAYOUT: multi-line plain text, word-wrapped (2026-11-28).
//
// A UiTextArea (ui.h) holds plain text a player types: a journal's notes, a letter, a long answer.
// Editing it needs to know where its lines break: Up and Down keep a column across wrapped lines,
// PageUp/PageDown move by what is in view, a click lands on the glyph under it, and the view
// follows the caret. So the engine lays the text out (in REFERENCE px, with the same measurer rich
// text uses: rich_text.h), and the shells draw the lines it gives them. Nothing here is hashed.
//
// THE LINES. A hard line ends at '\n'. With wrap, a hard line wider than the box breaks after the
// last space that fits (the spaces hang at the end of the line, not the start of the next); a
// word wider than the box alone breaks between code points. A line is a byte range [start, end)
// of the text, end excluding its '\n', and its width without the hanging spaces. A caret byte
// belongs to the LAST line starting at or before it, so a caret at a wrap is shown at the start
// of the next line, and one at the end of a hard line stays on it.
#pragma once

#include "../core/bliss.h"
#include "rich_text.h"

#include <vector>

namespace bliss {

struct TaLine {
    int start = 0, end = 0;       // bytes of the text; end excludes a '\n'
    float w = 0;                  // reference px, without the hanging spaces
    bool wrapped = false;         // ends at a wrap (the text goes on with the next line)
};

struct TaLayout {
    std::vector<TaLine> lines;    // at least one, even for no text
    float content_w = 0;          // the widest line, reference px
};

// Lay `len` bytes of `text` out in a box `box_w` reference px wide (wrap off: lines run on).
void ta_layout(const char* text, int len, const RichFont& f, float box_w, bool wrap,
               RichMeasureFn fn, void* user, TaLayout& out);
// The line showing a caret at `byte` (see above).
int   ta_line_of(const TaLayout& L, int byte);
// A caret's x on line `line`, reference px from the line's left.
float ta_x_of(const char* text, const TaLayout& L, int line, int byte, const RichFont& f,
              RichMeasureFn fn, void* user);
// The caret byte on line `line` nearest x (reference px). A wrapped line's last byte is the next
// line's first, so the answer stops short of it: a click at a wrapped line's end stays on it.
int   ta_byte_at(const char* text, const TaLayout& L, int line, float x, const RichFont& f,
                 RichMeasureFn fn, void* user);
// A width, through the measurer or its approximation.
float ta_measure(const RichFont& f, const char* s, int len, RichMeasureFn fn, void* user);

} // namespace bliss
