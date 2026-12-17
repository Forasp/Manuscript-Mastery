#pragma once
// ART'S ROWS: how a mesh is held, where its size alone does not say it well (logic/hold.h has the default). `form` holds it as a book of
// that form instead ('q' ...). The seat is the thing's offset on its socket in metres and its turn in degrees
#include "hold.h"

namespace mm {

struct HoldRow { const char* mesh; HoldKind kind; char form; Seat seat; };
inline constexpr HoldRow HOLD_ROWS[] = {
    { "SM_Book_Scroll", HOLD_AUTO, 'r', {} },               // (the log: a roll)
};
inline const HoldRow* hold_row(const char* mesh) {
    if (mesh) for (const HoldRow& r : HOLD_ROWS) if (!std::strcmp(r.mesh, mesh)) return &r;
    return nullptr;
}

}  // namespace mm
