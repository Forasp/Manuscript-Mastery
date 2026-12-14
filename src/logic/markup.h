// BOOK TEXT MARKUP -> what the reader draws.
//
// Books are written in the writing stream's small markup (writing/books/SCHEMA.md): blank line =
// paragraph, *italic*, **bold**, # Heading, ## Subheading, "> " quotation lines, "---" alone on a
// line = page turn, ~~struck~~, and the tokens {cut} (a razored hole) and {illegible} (a smudge).
// ({lore} is substituted when the catalogue loads.)
//
//   markup_to_rich   the engine's rich-text tags (engine branch mm/rich-text: UiRichText):
//                    <b> <i> <color=#hex> <p=style> <pagebreak>, with < > & escaped. Paragraph
//                    styles it uses (the HUD defines them): title, byline, heading, subheading,
//                    quote, body, first (the opening paragraph: a drop cap).
//                    A single newline inside a paragraph stays a line break (verse).
//   markup_to_plain  for the single-line fallback reader: the marks dropped, the tokens drawn
//                    as plain characters, line breaks inside a paragraph as spaces (it wraps),
//                    page turns as a blank line.
// Both write at most cap-1 bytes and NUL-terminate; they return the length written.
#pragma once

#include <cstdint>

namespace mm {

int markup_to_rich(const char* src, char* out, int cap);
// A book's text with the margin notes that show (mask bit k = its k-th note) set after their
// paragraphs, as quotation lines: "> *<hand label>:* <note>". Paragraphs are counted as the
// writing schema counts them (blank-line blocks; a "---" page turn is not one).
struct Catalog;
// hand_tags: for the rich reader, each note is its own paragraph "{hand:<id>}<note>", which
// markup_to_rich draws in the paragraph style "hand_<id>" (the hand's font and colour).
int text_with_notes(const Catalog& cat, int item, uint32_t mask, char* out, int cap, bool hand_tags = false);
int markup_to_plain(const char* src, char* out, int cap);

} // namespace mm
