// HOME SLOT RULES: what a slot accepts, as a designer writes it in the HomeSlot's `rule` field.
//
//   shelf:<room>/<bay>     a book whose Keeper's Order destination is this room and bay
//                          (bay: 0, I, II, III, IV, oversize, forbidden, or * for any bay)
//   shelf:<room>/<bay>/<form>   ... on a row cut for one form (the art kit's rows: o octavo,
//                          q quarto — which also takes c, a codex case — f, s, t)
//   call:<pattern>         a book whose call number matches; any part may be *:
//                          "call:II 6.42 ALX f", "call:* 6.* * *", "call:I 2.10 *"
//   id:<item id>           exactly this item
//   kind:<kind>            any item of this kind (candlestick, key, ...)
//   any                    anything
//
// A slot holding an item the rule accepts is CORRECT; one holding anything else is WRONG
// (allowed: PLAN §4.11 — wrong guesses yield less and may provoke curses). A correct book that
// breaks its run's order is MISORDERED.
#pragma once

#include "keepers_order.h"

#include <cstdint>

namespace mm {

struct Catalog;
struct ItemDef;

enum SlotStatus : uint8_t { SLOT_EMPTY = 0, SLOT_CORRECT = 1, SLOT_WRONG = 2, SLOT_MISORDERED = 3 };

enum RuleKind : uint8_t { RULE_ANY = 0, RULE_SHELF, RULE_CALL, RULE_ID, RULE_KIND, RULE_BAD };
struct SlotRule {
    RuleKind kind = RULE_ANY;
    int32_t room = -1;           // RULE_SHELF: room index in the catalogue
    int8_t bay = BAY_ANY;
    int8_t shelf_form = -1;      // RULE_SHELF: -1 any row, 0 octavo, else the form letter
    // RULE_CALL: a pattern; -1 / 0 / BAY_ANY = wildcard
    int8_t stratum = -1, klass = -1;
    int16_t division = -1;
    char mark[4] = {};           // "" = any
    int8_t form = -1;            // -1 any, 0 octavo, else the letter
    char text[64] = {};          // RULE_ID: item id; RULE_KIND: kind
};

// Parse a rule. False (and kind RULE_BAD) when malformed; `err` (>= 128 chars) says why.
bool slot_rule_parse(const char* s, const Catalog& cat, SlotRule* out, char* err);
// Does the rule accept this catalogue item?
bool slot_rule_accepts(const SlotRule& r, const Catalog& cat, const ItemDef& item);
// the same, with the item's destination already worked out (item_destination): a shelf rule does not work it out again
bool slot_rule_accepts(const SlotRule& r, const Catalog& cat, const ItemDef& item, const Destination& known);

} // namespace mm
