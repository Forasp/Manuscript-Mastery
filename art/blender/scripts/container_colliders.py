# SPDX-License-Identifier: MIT
# SPDX-FileCopyrightText: 2026 Forasp
"""Hollow colliders for the containers that hold a revealed prop (game core, round 41: a prop placed inside a solid COL_
box is pushed out). Each container is a set of COL_ boxes: a floor, four walls and, where it closes, a lid. The lid is
its own box (COL_<name>_Lid) so the game can drop it in the open state. The first box keeps the old name
(COL_<name>), the floor or base. Coordinates are Blender's: x across, y depth (front -Y), z up; metres, from the
mesh's origin.

Pure Python (no bpy): build scripts call boxes(name) through mm.collider_box, and art/tools/glb_container_colliders.py patches
the exported GLBs with the same boxes."""


def _shell(prefix, x0, y0, x1, y1, z_floor, z_top, wall, lid_top=None, front_top=None):
    """A floor up to z_floor, four walls from z_floor to z_top (wall thick), and a lid z_top..lid_top if given.
    front_top raises the front wall (a drawer's front panel stands taller than its sides)."""
    b = [(f'COL_{prefix}', (x0, y0, 0.0), (x1, y1, z_floor)),
         (f'COL_{prefix}_Front', (x0, y0, z_floor), (x1, y0 + wall, front_top or z_top)),
         (f'COL_{prefix}_Back', (x0, y1 - wall, z_floor), (x1, y1, z_top)),
         (f'COL_{prefix}_Left', (x0, y0 + wall, z_floor), (x0 + wall, y1 - wall, z_top)),
         (f'COL_{prefix}_Right', (x1 - wall, y0 + wall, z_floor), (x1, y1 - wall, z_top))]
    if lid_top is not None:
        b.append((f'COL_{prefix}_Lid', (x0, y0, z_top), (x1, y1, lid_top)))
    return b


def display_case_lid(W=0.9, D=0.6, H=0.195, top=0.02):
    # the glass case's lid, from its hinge (its origin, at the back): the brass frame's four walls and the lattice over them
    # (dream-gallery.sleeping-lock opens it); the case under it is solid up to the baize the book rests on
    b = _shell('DisplayCase_Lid', -W / 2, -D, W / 2, 0.0, 0.0, H - top, 0.03, lid_top=H)[1:]
    return [(b[-1][0].replace('_Lid_Lid', '_Lid'), *b[-1][1:])] + b[:-1]


def tea_chest_open(W=0.5, D=0.45, H=0.36):
    # chest 117 prised open: no lid; the notebook and Tull's note lie on its floor
    return _shell('TeaChest_117_Open', -W / 2, -D / 2, W / 2, D / 2, 0.016, H, 0.015)


def sea_chest(W0=0.92, D0=0.48, H=0.42, LH=0.07):
    # Flett's sea-chest (keepers-quarters.sea-chest): the letter drafts and reckonings inside; the lid its own box
    return _shell('SeaChest', -W0 / 2, -D0 / 2, W0 / 2, D0 / 2, 0.025, H, 0.03, lid_top=H + LH)


def map_drawer(W=1.24, D=0.86, h=0.11):
    # a plan-chest drawer (its front panel -0.02..0 in y, the tray 0..D): Drawer Four holds the drowned-coast chart
    b = _shell('MapDrawer', -W / 2, 0.0, W / 2, D, 0.012, h * 0.6, 0.02)
    b[1] = ('COL_MapDrawer_Front', (-W / 2 - 0.01, -0.02, 0.0), (W / 2 + 0.01, 0.0, h))      # the front panel, full height
    b[3] = ('COL_MapDrawer_Left', (-W / 2, 0.0, 0.012), (-W / 2 + 0.02, D - 0.02, h * 0.6))   # the sides run to the panel
    b[4] = ('COL_MapDrawer_Right', (W / 2 - 0.02, 0.0, 0.012), (W / 2, D - 0.02, h * 0.6))
    return b


def chair_drawer(W=0.54, h=0.14, D=0.34, t=0.018, x1=0.245, z0=0.012, z1=0.1):
    # the reading chair's drawer (chronicle-stacks.chair-drawer): its front -t..0 in y, its tray 0..D; all but the front is inside
    # the chair's base while it is shut
    b = _shell('ChairDrawer', -x1, 0.0, x1, D, z0 + 0.008, z1, 0.012)
    b[1] = ('COL_ChairDrawer_Front', (-W / 2, -t, 0.0), (W / 2, 0.0, h))
    b[3] = ('COL_ChairDrawer_Left', (-x1, 0.0, z0 + 0.008), (-x1 + 0.012, D - 0.012, z1))    # the sides run to the front
    b[4] = ('COL_ChairDrawer_Right', (x1 - 0.012, 0.0, z0 + 0.008), (x1, D - 0.012, z1))
    return b


def great_lectern(W=0.7, D=0.544, bed=0.956, lid0=1.157, wall=0.015):
    # the Reading Room's Great Lectern (reading-room.lectern-case): its base and column as before; the sloped glass case,
    # a solid hull till round 41, hollowed: solid up to the bed the Falconer's Word lies on (its underside, 0.956), walls
    # round it up to the lid's underside, where SM_GreatLectern_Lid closes it (its own body; hidden when the wheels open it)
    x0, x1, y0, y1 = -W / 2, W / 2, -D / 2, D / 2
    return [('COL_GreatLectern_Base', (-0.38, -0.38, 0.0), (0.38, 0.38, 0.14)),
            ('COL_GreatLectern_Case', (x0, y0, 0.844), (x1, y1, bed)),
            ('COL_GreatLectern_Column', (-0.12, -0.12, 0.14), (0.12, 0.12, 0.9)),
            ('COL_GreatLectern_Case_Front', (x0, y0, bed), (x1, y0 + wall, lid0)),
            ('COL_GreatLectern_Case_Back', (x0, y1 - wall, bed), (x1, y1, lid0)),
            ('COL_GreatLectern_Case_Left', (x0, y0 + wall, bed), (x0 + wall, y1 - wall, lid0)),
            ('COL_GreatLectern_Case_Right', (x1 - wall, y0 + wall, bed), (x1, y1 - wall, lid0))]


CONTAINERS = {'SM_DisplayCase_Lid': display_case_lid, 'SM_TeaChest_117_Open': tea_chest_open, 'SM_SeaChest': sea_chest,
              'SM_MapDrawer': map_drawer, 'SM_ChairDrawer': chair_drawer, 'SM_GreatLectern': great_lectern}


def boxes(mesh):
    return CONTAINERS[mesh]()
