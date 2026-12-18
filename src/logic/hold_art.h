#pragma once
// ART'S ROWS: how a mesh is held, where its size alone does not say it well (logic/hold.h has the default). `form` holds it as a book of
// that form instead ('q' ...). A thing that states its own hold in the data goes by that, and takes a row's seat only where the two agree: one mesh
// stands in for things of several sizes. The seat is the thing's offset on its socket in metres and its turn in degrees
#include "hold.h"

namespace mm {

struct HoldRow { const char* mesh; HoldKind kind; char form; Seat seat; };
inline constexpr HoldRow HOLD_ROWS[] = {
    { "SM_Book_Scroll", HOLD_AUTO, 'r', {} },               // (the log: a roll)
    { "SM_Key_LampRoom",       HOLD_THIN, 0, { 0, -0.004f, -0.045f, 0, -90.f, 0 } },   // by its bow
    { "SM_Key_Bindery",        HOLD_THIN, 0, { 0, -0.004f, -0.02f, 0, -90.f, 0 } },    // by the shank, at the bow (its SOCKET_Grip)
    { "SM_Spectacles",         HOLD_THIN, 0, { -0.05f, -0.021f, -0.098f, 0, 0, 0 } },   // by the end of one arm
    { "SM_WakefulCollar",      HOLD_THIN, 0, { 0, -0.007f, -0.038f, 0, 0, 0 } },   // by the band
    { "SM_TuningFork",         HOLD_THIN, 0, { 0, -0.004f, -0.045f, 0, 0, 0 } },   // by its stem
    { "SM_Quill",              HOLD_THIN, 0, { 0, -0.001f, 0.055f, 180.f, 0, 180.f } },   // above the nib, the feather up
    { "SM_Bookmark",           HOLD_THIN, 0, { 0, 0, -0.02f, -90.f, 0, 180.f } },   // by its foot
    { "SM_WickCoil",           HOLD_THIN, 0, { 0, -0.004f, -0.036f, 0, 90.f, 0 } },   // by its edge
    { "SM_DelftPlate",         HOLD_THIN, 0, { 0, -0.02f, -0.117f, 0, 90.f, 0 } },   // by its rim
    { "SM_Cord_Straw",         HOLD_THIN, 0, { -0.094f, -0.107f, 0.134f, 142.6f, 24.9f, 170.3f } },   // by one end, hanging
    { "SM_Cord_Ochre",         HOLD_THIN, 0, { -0.094f, -0.107f, 0.134f, 142.6f, 24.9f, 170.3f } },   // by one end, hanging
    { "SM_Cord_Rust",          HOLD_THIN, 0, { -0.094f, -0.107f, 0.134f, 142.6f, 24.9f, 170.3f } },   // by one end, hanging
    { "SM_Cord_Green",         HOLD_THIN, 0, { -0.094f, -0.107f, 0.134f, 142.6f, 24.9f, 170.3f } },   // by one end, hanging
    { "SM_Slipper",            HOLD_THIN, 0, { -0.048f, -0.076f, 0.074f, 142.6f, 24.9f, 170.3f } },   // by the heel, hanging
    { "SM_Slipper_R",          HOLD_THIN, 0, { -0.048f, -0.076f, 0.074f, 142.6f, 24.9f, 170.3f } },   // the same
    { "SM_SeaGlass",           HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },   // flat in the palm
    { "SM_Mug",                HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },   // the handle toward the eye
    { "SM_Cup",                HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },   // the same
    { "SM_Cruet",              HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },
    { "SM_SaltDish",           HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },
    { "SM_Inkwell",            HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },
    { "SM_OilJar",             HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },   // the brass weights
    { "SM_Bread_Cut",          HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },
    { "SM_GluePot",            HOLD_SMALL, 0, { 0, 0, 0, 0, 0, 0 } },
    { "SM_Candle",             HOLD_FIST, 0, { 0, -0.07f, 0, 0, 0, 0 } },   // low on the candle
    { "SM_Candlestick",        HOLD_FIST, 0, { 0, -0.07f, 0, 0, 0, 0 } },   // round its stem
    { "SM_OilLamp_Desk",       HOLD_FIST, 0, { 0, -0.095f, 0, 0, 0, 0 } },   // round its waist
    { "SM_Bottle_Port",        HOLD_FIST, 0, { 0, -0.258f, 0, 0, 0, 0 } },   // by the neck
    { "SM_Bottle_Whiskey",     HOLD_FIST, 0, { 0, -0.268f, 0, 0, 0, 0 } },   // by the neck
    { "SM_Teapot",             HOLD_FIST, 0, { 0, -0.073f, -0.121f, 0, 0, 0 } },   // by its handle, the spout away
    { "SM_Jug_White",          HOLD_FIST, 0, { -0.15f, -0.15f, 0, 0, 0, 0 } },   // by its handle
    { "SM_Lantern",            HOLD_FIST, 0, { 0, -0.372f, 0, 0, 0, 0 } },   // by its ring
    { "SM_HearthBrush",        HOLD_FIST, 0, { 0, 0.095f, -0.016f, 90.f, 0, 0 } },   // by its handle, the bristles up
    { "SM_SaltScoop",          HOLD_FIST, 0, { 0, 0.07f, -0.062f, 90.f, 0, 0 } },   // by its handle
    { "SM_Crowbar",            HOLD_FIST, 0, { 0, -0.25f, -0.014f, 90.f, 0, 0 } },   // near its upper end
    { "SM_CandleBundle",       HOLD_FIST, 0, { 0, -0.06f, -0.008f, 90.f, 0, -90.f } },   // round the middle (herbs, kindling)
    { "SM_BindersKnife",       HOLD_FIST, 0, { 0, 0.193f, -0.032f, 90.f, 0, -90.f } },   // the sword: by its grip (drawn 3.5 times its size)
    { "SM_CatalogueCard",      HOLD_FLAT, 0, { 0, 0, -0.075f, 90.f, 0, 0 } },
    { "SM_ImageBoard_Lamp",    HOLD_FLAT, 0, { 0, 0.003f, -0.075f, 90.f, 0, 0 } },
    { "SM_ImageBoard_Key",     HOLD_FLAT, 0, { 0, 0.003f, -0.075f, 90.f, 0, 0 } },
    { "SM_ImageBoard_Ship",    HOLD_FLAT, 0, { 0, 0.003f, -0.075f, 90.f, 0, 0 } },
    { "SM_ImageBoard_Bell",    HOLD_FLAT, 0, { 0, 0.003f, -0.075f, 90.f, 0, 0 } },
    { "SM_ImageBoard_Thread",  HOLD_FLAT, 0, { 0, 0.003f, -0.075f, 90.f, 0, 0 } },
    { "SM_ImageBoard_Gate",    HOLD_FLAT, 0, { 0, 0.003f, -0.075f, 90.f, 0, 0 } },
    { "SM_ImageBoard_Hand",    HOLD_FLAT, 0, { 0, 0.003f, -0.075f, 90.f, 0, 0 } },
    { "SM_ScoreFolio",         HOLD_FLAT, 0, { 0, 0, -0.085f, 0, 0, 0 } },   // its top level with a letter's
    { "SM_BlankPage",          HOLD_FLAT, 0, { 0, 0, -0.075f, 0, 0, 0 } },   // the same
};
inline const HoldRow* hold_row(const char* mesh) {
    if (mesh) for (const HoldRow& r : HOLD_ROWS) if (!std::strcmp(r.mesh, mesh)) return &r;
    return nullptr;
}

}  // namespace mm
