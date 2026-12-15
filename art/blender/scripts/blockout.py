# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""Room block-outs at the ruled scale (GDD §4.1: rooms of 186 m² and more,
several floors, rooms within rooms, portal doors), from writing/rooms.md's
"Scale and layout" blocks and its door graph.

Each room is described here as data: wall runs of typed segments (topped up
to the room height automatically), galleries, mezzanines, stairs, bookcase
bays, sub-rooms, furniture, lights and portal ends. `build(room)` assembles
it in Blender from the kit .blend files (linked, so nothing is copied) and
`write(room)` saves art/layouts/<room>.json for game core:

  {room, size_m: [W, D, H], area_m2, floors, origin, pieces: [{mesh, pos, yaw}],
   portals: [{id, door, to, lock, pos, yaw, spawn_m, z}], lights: [...],
   capacity: {cases, slots}, notes}

Frame: Blender metres, Z up, origin at the main floor's centre, north = +Y,
east = +X. Engine (−x, z, y). Wall segments run west→east (north and south
walls) or south→north (east and west walls); every wall's room side faces in.
"""
import json
import math
import os
import re

import bpy
from mathutils import Vector

import mm_common as mm

KITS = ['kit_architecture', 'kit_bigrooms', 'kit_bookcase', 'kit_furniture', 'kit_rooms', 'kit_rooms_4_8', 'kit_closed_stacks',
        'kit_props_9_24', 'kit_portal_classes', 'kit_bedroom', 'kit_novel', 'kit_returns_door',
        'kit_gallery_fit', 'kit_lamp_lens', 'kit_shelf_frames', 'kit_dressing', 'kit_props_17_22', 'kit_props_23_31']
LAYOUTS = os.path.join(mm.ART, 'layouts')
T = 0.3                                     # wall thickness
WALL_GAP = 0.06                             # a wall case's back off the wall's face: clear of the 5 cm string course
CASE_SLOTS = {'SM_Bookcase_Standard': 112, 'SM_Bookcase_Oversize': 105, 'SM_LedgerBay_Bowed': 25}   # 2q x16 + 4o x20; 2f x13 + 2t x26 + 3s x12
YAW = {'N': 0, 'S': 180, 'E': -90, 'W': 90}
# Rooms that are single-stratum wings with a stratum colour (writing/rooms.md index: strata [4]). A door
# into one is coloured on both faces (the iron leaves' IV ward plate); every other door stays uncoloured.
# Flett's shelves and your own timeline's wing are single-stratum too, but Stratum 0 has no door colour.
STRATUM_WINGS = {'ash-stack': 4, 'lead-stack': 4, 'loop-stack': 4, 'lodestone-stack': 4}
DOOR_CLASSES = ('oak', 'hidden', 'iron', 'curtain', 'trapdoor')


def rot(yaw, x, y):
    a = math.radians(yaw)
    return x * math.cos(a) - y * math.sin(a), x * math.sin(a) + y * math.cos(a)


class Room:
    def __init__(self, rid, W, D, H, title, floors=2):
        self.id, self.W, self.D, self.H, self.title, self.floors = rid, W, D, H, title, floors
        self.pieces, self.portals, self.lights, self.notes, self.cases = [], [], [], [], {}
        self.markers, self.decals, self.particles, self.env = [], [], [], {}

    # ---- primitives
    def put(self, mesh, x, y, z=0.0, yaw=0.0, **meta):
        self.pieces.append(dict(mesh=mesh, pos=[round(x, 3), round(y, 3), round(z, 3)], yaw=round(yaw, 2), **meta))

    def marker(self, mid, x, y, z, yaw=0.0, note=''):
        """A named point for game core to hang a game object on (a peg, a hook):
        no mesh; yaw is the way it faces (into the room)."""
        self.markers.append(dict(id=mid, pos=[round(x, 3), round(y, 3), round(z, 3)], yaw=round(yaw, 2), note=note))

    def decal(self, name, x, y, z, yaw, size, on='floor', note=''):
        """A decal from project/assets/decal_variants.json: size [w, h] metres; on floor (projected down)
        or wall/case (projected along -Y of yaw)."""
        self.decals.append(dict(decal=name, pos=[round(x, 3), round(y, 3), round(z, 3)], yaw=round(yaw, 2), size_m=size, on=on, note=note))

    def wall_frame(self, side, s):
        """Wall line point for position s along a side, and the wall yaw."""
        W, D = self.W / 2, self.D / 2
        return {'N': (s, D), 'S': (s, -D), 'E': (W, s), 'W': (-W, s)}[side], YAW[side]

    def at(self, side, s, lx=0.0, ly=0.0):
        """World (x, y) of a point given in a wall's local frame (x along the
        wall's own +X, y = -inside)."""
        (cx, cy), yaw = self.wall_frame(side, s)
        dx, dy = rot(yaw, lx, ly)
        return cx + dx, cy + dy, yaw

    def topup(self, side, s, w, z0, z1=None):
        names = {4: {6: 'SM_Wall_Plaster_4m_6', 3: 'SM_Wall_Plaster_4m_3'}, 2: {6: 'SM_Wall_Plaster_2m_Tall', 3: 'SM_Wall_Plaster_2m'}}[w]
        z, top = z0, self.H if z1 is None else z1
        while z < top - 0.01:
            step = 6 if top - z >= 6 else 3
            x, y, yaw = self.at(side, s)
            self.put(names[step], x, y, z, yaw)
            z += step

    def portal(self, side, s, z, end, door, to, lock, cls='oak', wall='SM_Wall_Portal_P1_4m'):
        x, y, yaw = self.at(side, s)
        self.put(wall, x, y, z, yaw)
        if cls == 'curtain':                      # design ruling 2026-11-26: heavy drawn curtains (build_portal_classes.py)
            self.put('SM_PortalCurtain_Rod', x, y, z, yaw)
            for mesh, lx in (('SM_PortalCurtain_L', -1.35), ('SM_PortalCurtain_R', 1.35)):
                px, py, _ = self.at(side, s, lx, -T / 2 - 0.34)
                self.put(mesh, px, py, z, yaw)
        else:
            leaves = ('SM_IronDoor_Leaf_L', 'SM_IronDoor_Leaf_R') if cls == 'iron' else ('SM_PortalDoor_Leaf_L', 'SM_PortalDoor_Leaf_R')
            for mesh, lx in zip(leaves, (-1.2, 1.2)):
                px, py, _ = self.at(side, s, lx, -0.19)
                self.put(mesh, px, py, z, yaw)
        self.put('SM_Portal_Threshold', x, y, z, yaw)
        sx, sy, _ = self.at(side, s, 0, -1.6 - T / 2)
        self.portals.append(dict(id=f'{self.id}.{end}', door=door, to=to, lock=lock, pos=[round(x, 3), round(y, 3), z],
                                 yaw=yaw, spawn=[round(sx, 3), round(sy, 3), z], spawn_m=1.6, door_class=cls))

    def wall(self, side, segs):
        """segs: [(kind, width, opts)], west→east / south→north. Kinds:
        p (panelled), pl (plaster), l (lancet W4), c (clerestory W3), w (W2
        tall window, 2 m), a (A2 arch, opts alcove=True), d (D1 door), D (D2
        great door), h (book drop, 2 m), P (portal, opts end/door/to/lock/z)."""
        L = self.W if side in 'NS' else self.D
        s = -L / 2
        for kind, w, *o in segs:
            o = o[0] if o else {}
            c = s + w / 2                         # world x (N/S walls) or world y (E/W walls)
            x, y, yaw = self.at(side, c)
            H = self.H
            if kind in ('p', 'pl'):
                pan = 'Panelled' if kind == 'p' else 'Plaster'
                if w == 4:
                    hh = 9 if H >= 9 else 6 if H >= 6 else 3
                    self.put(f'SM_Wall_{pan}_4m_{hh}' if hh != 3 else 'SM_Wall_Plaster_4m_3', x, y, 0, yaw)
                    self.topup(side, c, 4, hh)
                else:
                    self.put(f'SM_Wall_{pan}_2m_Tall', x, y, 0, yaw)
                    self.topup(side, c, 2, 6)
            elif kind == 'l':
                self.put('SM_Wall_Lancet_W4_4m_9', x, y, 0, yaw); self.put('SM_Window_W4', x, y, 1.2, yaw)
                wx, wy, _ = self.at(side, c, 0, -1.2); self.lights.append(dict(kind='window', pos=[round(wx, 2), round(wy, 2), 4.2], yaw=yaw, colour='#E9E4D6', strength=1.6, range=12))
                self.topup(side, c, 4, 9)
            elif kind == 'c':                     # z: the 9 m clerestory piece raised (plain wall below it)
                zc = o.get('z', 0)
                if zc:
                    self.topup(side, c, 4, 0, zc)
                self.put('SM_Wall_Clerestory_W3_4m_9', x, y, zc, yaw); self.put('SM_Window_W3', x, y, zc + 6.6, yaw)
                wx, wy, _ = self.at(side, c, 0, -1.2); self.lights.append(dict(kind='window', pos=[round(wx, 2), round(wy, 2), zc + 7.5], yaw=yaw, colour='#E9E4D6', strength=1.4, range=14))
                self.topup(side, c, 4, zc + 9)
            elif kind == 'w':
                self.put('SM_Wall_Window_W2_2m_Tall', x, y, 0, yaw); self.put('SM_Window_W2', x, y, 0.9, yaw)
                wx, wy, _ = self.at(side, c, 0, -1.2); self.lights.append(dict(kind='window', pos=[round(wx, 2), round(wy, 2), 3.0], yaw=yaw, colour='#E9E4D6', strength=1.4, range=10))
                self.topup(side, c, 2, 6)
            elif kind == 'v':                         # a small W1 window (1.0 x 1.8, sill 0.9) in a 2 m wall
                self.put('SM_Wall_Window_W1_2m', x, y, 0, yaw); self.put('SM_Window_W1', x, y, 0.9, yaw)
                wx, wy, _ = self.at(side, c, 0, -1.0); self.lights.append(dict(kind='window', pos=[round(wx, 2), round(wy, 2), 1.8], yaw=yaw, colour='#E9E4D6', strength=1.1, range=8))
                self.topup(side, c, 2, 3)
            elif kind == 'a':                     # low: under a 3 m gallery, the crown under its deck (A2G, 2.75 m)
                self.put('SM_Wall_Arch_A2G_4m_6' if o.get('low') else 'SM_Wall_Arch_A2_4m_6', x, y, 0, yaw)
                if o.get('alcove', True):
                    self.put('SM_Alcove_4m', x, y, 0, yaw)
                self.topup(side, c, 4, 6)
            elif kind == 'd':
                if w == 4:
                    self.put('SM_Wall_Door_D1_4m_6', x, y, 0, yaw); self.topup(side, c, 4, 6)
                else:
                    self.put('SM_Wall_Door_D1_Panelled_2m', x, y, 0, yaw); self.topup(side, c, 2, 3)
            elif kind == 'D':
                self.put('SM_Wall_Door_D2_4m', x, y, 0, yaw)
                for lx in (-1.2, 1.2):
                    px, py, _ = self.at(side, c, lx, 0)
                    self.put('SM_Door_D2_Leaf', px, py, 0, yaw + (0 if lx < 0 else 180))
                self.topup(side, c, 4, 3)
            elif kind == 'h':
                self.put('SM_Wall_BookDrop_2m', x, y, 0, yaw)
                px, py, _ = self.at(side, c, 0, -T / 2)
                self.put('SM_BookDrop_Plate', px, py, 1.0, yaw)
                self.topup(side, c, 2, 3)
            elif kind == 'P':
                z = o.get('z', 0)
                self.topup(side, c, 4, 0, z)                 # plain wall below a raised portal
                self.portal(side, c, z, o['end'], o['door'], o['to'], o['lock'], o.get('cls', 'oak'),
                            o.get('wall', 'SM_Wall_Portal_P1_4m'))
                self.topup(side, c, 4, z + 6)
            s += w
        assert abs(s - L / 2) < 1e-6, (side, s, L)

    def floor(self, mesh4, z=0.0, skip=()):
        for x in self.grid(self.W):
            for y in self.grid(self.D):
                if (x, y) in skip:
                    continue
                if self.cell(x, self.W) == 4 and self.cell(y, self.D) == 4:
                    self.put(mesh4, x, y, z)
                else:
                    self.put_2m(mesh4.replace('_4m', '_2m'), x, y, z)

    def ceiling(self, skylights=()):
        for x in self.grid(self.W):
            for y in self.grid(self.D):
                if self.cell(x, self.W) == 4 and self.cell(y, self.D) == 4:
                    self.put('SM_Ceiling_Skylight_4m' if (x, y) in skylights else 'SM_Ceiling_Coffered_4m', x, y, self.H)
                else:
                    self.put_2m('SM_Ceiling_Plaster_2m', x, y, self.H)
        for (x, y) in skylights:
            self.lights.append(dict(kind='skylight', pos=[x, y, self.H - 1.0], colour='#E9E4D6', strength=3.0, range=self.H + 6, shaft=True))

    def grid(self, L):
        """Cell centres covering [-L/2, L/2]: 4 m cells, a 2 m cell at the + end if L % 4 == 2."""
        out, s = [], -L / 2
        while s < L / 2 - 1e-6:
            w = 4 if L / 2 - s >= 4 else 2
            out.append(s + w / 2)
            s += w
        return out

    def cell(self, c, L):
        return 4 if c + 2 <= L / 2 + 1e-6 and c - 2 >= -L / 2 - 1e-6 else 2

    def put_2m(self, mesh2, x, y, z):
        """A 4 x 2 / 2 x 4 / 2 x 2 cell made of 2 m tiles."""
        xs = [x] if self.cell(x, self.W) == 2 else [x - 1, x + 1]
        ys = [y] if self.cell(y, self.D) == 2 else [y - 1, y + 1]
        for xx in xs:
            for yy in ys:
                self.put(mesh2, xx, yy, z)

    def gallery(self, side, s0, s1, z, depth, rail=True, cases=False):
        """A gallery run along a wall from s0 to s1 (4 m pieces), railed."""
        mesh = {1.5: 'SM_Gallery_4m', 2.0: 'SM_Gallery_4m_D2', 2.5: 'SM_Gallery_4m_D25'}[depth]
        s = s0
        while s < s1 - 1e-6:
            cc = s + 2
            x, y, yaw = self.at(side, cc, 0, -T / 2)
            self.put(mesh, x, y, z, yaw)
            if rail:
                rx, ry, _ = self.at(side, cc, 0, -T / 2 - depth + 0.04)
                self.put('SM_Railing_4m', rx, ry, z, yaw)
            s += 4

    def bay(self, side, s0, n, z=0.0, mesh='SM_Bookcase_Standard', stratum=None):
        """n bookcases (1 m each) against a wall from s0 along the side, their backs WALL_GAP off the wall's face
        (the playtest 2026-11-27b: backs on the face z-fought with it, and the tall walls' wainscot (3.5 cm proud
        to 2.5 m) and string course (5 cm proud at 3 m) came through the cases)."""
        for i in range(n):
            x, y, yaw = self.at(side, s0 + 0.5 + i, 0, -T / 2 - WALL_GAP)
            self.put(mesh, x, y, z, yaw, stratum=stratum)
        self.cases[mesh] = self.cases.get(mesh, 0) + n

    def row(self, x0, y0, n, yaw=0.0, z=0.0, mesh='SM_Bookcase_Standard', back_to_back=True):
        """A free-standing run of n cases from (x0, y0) along the run's +X."""
        for i in range(n):
            dx, dy = rot(yaw, 0.5 + i, 0)
            self.put(mesh, x0 + dx, y0 + dy, z, yaw)
            if back_to_back:
                bx, by = rot(yaw, 0.5 + i, 0.02)
                self.put(mesh, x0 + bx, y0 + by, z, yaw + 180)
        self.cases[mesh] = self.cases.get(mesh, 0) + n * (2 if back_to_back else 1)

    def box(self, x0, y0, x1, y1, h=3.0, floor='SM_Floor_Stone_4m', open_sides=''):
        """A small walled sub-room (outside the main hall), 4 m modules, with a ceiling."""
        for x in [x0 + 2 + 4 * i for i in range(int(round((x1 - x0) / 4)))]:
            for y in [y0 + 2 + 4 * j for j in range(int(round((y1 - y0) / 4)))]:
                if floor:
                    self.put(floor, x, y, 0)
                self.put('SM_Ceiling_Coffered_4m', x, y, h)
        sides = {'N': [(x0 + 2 + 4 * i, y1, 0) for i in range(int(round((x1 - x0) / 4)))],
                 'S': [(x0 + 2 + 4 * i, y0, 180) for i in range(int(round((x1 - x0) / 4)))],
                 'E': [(x1, y0 + 2 + 4 * j, -90) for j in range(int(round((y1 - y0) / 4)))],
                 'W': [(x0, y0 + 2 + 4 * j, 90) for j in range(int(round((y1 - y0) / 4)))]}
        for sd, pts in sides.items():
            if sd in open_sides:
                continue
            for x, y, yaw in pts:
                self.put('SM_Wall_Plaster_4m_3', x, y, 0, yaw)

    def light(self, x, y, z, kind='point', colour='#FFB347', intensity=2.5, rng=6.0, **kw):
        self.lights.append(dict(kind=kind, pos=[x, y, z], colour=colour, intensity=intensity, range=rng, **kw))

    def capacity(self):
        return {'cases': dict(self.cases), 'slots': sum(CASE_SLOTS.get(m, 100) * n for m, n in self.cases.items())}

    def data(self):
        for p in self.portals:                    # design ruling 2026-11-26: door classes; stratum colour only into single-stratum wings
            p.setdefault('door_class', 'oak')
            ends = {self.id, p['to'].split('.')[0]}
            p['stratum_tint'] = max([STRATUM_WINGS.get(e, 0) for e in ends])
        return dict(room=self.id, title=self.title, size_m=[self.W, self.D, self.H], area_m2=self.W * self.D,
                    floors=self.floors, origin='main floor centre; north +Y, east +X; Blender metres (engine: -x, z, y)',
                    pieces=self.pieces, portals=self.portals, lights=self.lights, markers=self.markers,
                    decals=self.decals, particles=self.particles, environment=self.env,
                    capacity=self.capacity(), notes=self.notes,
                    source='art/blender/scripts/blockout.py')


def dress(r, items):
    """Set dressing (design ruling, round 34: "barren as heck"): small, low pieces that make a room look lived in and left in a
    hurry, clear of the paths, the portal spawns, the stair feet and 1 m in front of every case face. (mesh, x, y, z,
    yaw); z is the floor, deck or table top they stand on. build_dressing.py and the existing kit."""
    for mesh, x, y, z, yaw in items:
        r.put(mesh, x, y, z, yaw, note='dressing')


# =================================================================== rooms ==
def vestibule():
    r = Room('vestibule', 20, 16, 9, 'The Vestibule')
    r.notes.append('writing: ~300 m2 (20 x 15); snapped to 20 x 16 on the 2 m grid (320 m2).')
    r.floor('SM_Floor_Marble_4m', skip=[(-8, -6)])                      # the undercroft stair-head: a 2 x 2 m shaft
    for x, y in ((-7, -7), (-7, -5), (-9, -5)):
        r.put('SM_Floor_Marble_2m', x, y, 0)
    r.ceiling(skylights=[(0, -2), (0, 2)])
    r.wall('N', [('p', 4), ('p', 4), ('P', 4, dict(end='north-wall', door='vestibule-reading', to='reading-room.south-arch',
                                                    lock='flag:reading-room-open')),
                 ('p', 4), ('P', 4, dict(z=3, end='gallery-north-door', door='vestibule-catalogue', to='catalogue-hall.west-door',
                                         lock='flag:catalogue-open'))])
    r.wall('S', [('p', 4), ('l', 4), ('D', 4), ('l', 4), ('p', 4)])         # outer doors, barred (sealed until the ending)
    r.portals.append(dict(id='vestibule.outer-doors', door='vestibule-outer', to='own-timeline-wing.entrance',
                          lock='flag:ending-reached', pos=[0, -8.0, 0], yaw=180, spawn=[0, -6.25, 0], spawn_m=1.6,
                          note="the barred great doors (D2 leaves): sealed, they open onto your timeline's wing after the ending"))
    # (the arches are the low A2G: playtest 2026-11-27b, the 3.4 m arches came up through the gallery deck at 3 m)
    r.wall('W', [('p', 4), ('a', 4, dict(low=True)), ('h', 2), ('d', 2), ('a', 4, dict(low=True))])   # undercroft side, porter's alcove, drop slot, drop-room door, card alcove
    r.wall('E', [('c', 4), ('c', 4), ('p', 4), ('a', 4, dict(alcove=False, low=True))])   # east lobby arch at the north end
    # U-shaped gallery at 3 m, 2.5 m deep (west, north, east), twin stairs from the outer doors, landing decks
    # (playtest 2026-11-27: the landings overlapped the side galleries, a railing stood in a floor, the side galleries
    # stopped 1.35 m short of the north one, and open edges had no railing. Now the decks meet edge to edge and the
    # railings run along exactly the open edges, using build_gallery_fit.py's short pieces.)
    # (playtest 2026-11-27b: the north run crossed the north portal, whose 3.4 m opening and stone surround (to 4.1 m)
    # came up through the deck. The north gallery is now open in front of the portal, x -2 to 2, a railing across
    # each end; the west and east halves each have their own stair. Over the porter's alcove arch the west deck has
    # no middle bracket (_Arch), and the corner pieces over the north arches none at all (_Open).)
    r.gallery('N', -10, -2, 3, 2.5, rail=False)
    r.gallery('N', 2, 10, 3, 2.5, rail=False)
    for cc, mesh in ((-2, 'SM_Gallery_4m_D25_Arch'), (2, 'SM_Gallery_4m_D25')):
        x, y, yaw = r.at('W', cc, 0, -T / 2)
        r.put(mesh, x, y, 3, yaw)
    r.gallery('E', -4, 4, 3, 2.5, rail=False)
    gi, ni = 10 - T / 2 - 2.5, 8 - T / 2 - 2.5          # the side galleries' inner edge |x| 7.35, the north one's y 5.35
    for x in (-4.0, 4.0):                               # the north runs' inner edges: 4 + 1.35 each side of the opening
        r.put('SM_Railing_4m', x, ni + 0.04, 3, 0)
    for sx in (-1, 1):
        r.put('SM_Railing_1p35m', sx * (gi - 0.675), ni + 0.04, 3, 0)
        r.put('SM_Railing_2p5m', sx * (2 + 0.04), ni + 1.25, 3, 90)    # across the run's end at the portal opening
    # the stair foot stands 1.65 m off the south wall so it can be walked onto from the floor
    # (in round 4 it sat against the wall between its balustrades); foot y -6.35, top -0.95
    for sx in (-1, 1):
        side = 'E' if sx > 0 else 'W'
        cx, cy, cyaw = r.at(side, 4 + 0.675, 0, -T / 2)  # the corner piece closing the side gallery up to the north one
        r.put('SM_Gallery_D25_1p35m_Open', cx, cy, 3, cyaw)
        r.put('SM_Stair_Grand_3m', sx * 5.4, -6.35, 0, 0)
        r.put('SM_Mezzanine_4m', sx * 5.35, 1.05, 3)     # the landing: x 3.35-7.35, its outer edge on the gallery's inner one
        r.put('SM_Post_3m', sx * 3.47, -0.83, 0); r.put('SM_Post_3m', sx * 3.47, 2.93, 0)
        r.put('SM_Railing_4m', sx * 3.39, 1.05, 3, 90)                   # the landing's inner edge
        r.put('SM_Railing_4m', sx * 5.35, 3.01, 3, 0)                    # its north edge
        r.put('SM_Railing_0p85m', sx * 3.775, -0.91, 3, 0)              # either side of the stair head (x 4.2-6.6)
        r.put('SM_Railing_0p75m', sx * 6.975, -0.91, 3, 0)
        r.put('SM_Railing_3p05m', sx * (gi + 0.04), -2.475, 3, 90)      # the side gallery south of the landing
        r.put('SM_Railing_2p3m', sx * (gi + 0.04), 4.2, 3, 90)          # and north of it, to the north gallery
        r.put('SM_Railing_2p5m', sx * (gi + 1.25), -3.96, 3, 0)         # the side gallery's south end
    # bays: east wall ground floor (4 stratum bays), gallery overflow on the north and west arms
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('E', -7.6 + 3.05 * k, 3 if k < 3 else 2, stratum=st)   # 5 cm between bays (at 2.75 each ran 25 cm into the last)
    r.bay('N', -9.6, 7, z=3); r.bay('N', 2.4, 3, z=3); r.bay('W', -3.5, 9, z=3)
    r.bay('E', 3.6, 1, mesh='SM_Bookcase_Oversize')     # the oversize case: folios, scrolls (26 f + 36 s slots)
    # undercroft stair: an iron spiral down a 2 x 2 m shaft in the SW corner, railed with a screen,
    # to its portal at the foot (3 m down)
    # (the playtest 2026-11-27b: "that weird spiral staircase in the floor that's inaccessible and leads to nowhere".
    # A closed oak trapdoor now covers the shaft, hinged 5 cm off the south wall, opening when the Undercroft unlocks:
    # SM_Trapdoor_Shaft's open pose is +90 degrees about its hinge's X, standing against the wall. The spiral stops
    # under it (_Hatch), and the lattice screen on the north edge is gone: the leaf is the cover.)
    r.put('SM_Stair_Spiral_Iron_Hatch', -9.0, -7.0, -3.0, 0)
    r.put('SM_Trapdoor_Shaft', -8.91, -7.80, 0, 0, note='the undercroft hatch: closed; open = +90 about its hinge X (flag:bag)')
    # the shaft itself (playtest 2026-11-27: it had no walls or bottom, and the sky showed through the stair-head):
    # plaster on three sides under the floor, stone at the foot; the portal wall closes the south side
    r.put('SM_Floor_Stone_2m', -9.0, -7.0, -3.0)
    # (sunk 1 cm: with their tops at z = 0 they z-fought with the floor along the shaft's edge, playtest 2026-11-27b)
    r.put('SM_Wall_Plaster_2m', -9.0, -6.0 + T / 2, -3.01, 0)         # north side, facing into the shaft
    r.put('SM_Wall_Plaster_2m', -8.0 + T / 2, -7.0, -3.01, -90)       # east side
    r.put('SM_Wall_Plaster_2m', -10.0 - T / 2, -7.0, -3.01, 90)       # west side
    r.put('SM_Wall_Portal_P1_4m', -9.0, -7.9, -3.0, 180)
    r.portals.append(dict(id='vestibule.undercroft-stair', door='vestibule-undercroft', to='cellar-archive.stair-foot', lock='flag:bag',
                          pos=[-9.0, -7.9, -3.0], yaw=180, spawn=[-9.0, -6.6, -3.0], spawn_m=1.3,
                          note='at the foot of the spiral down; the shaft is 2 x 2 m'))
    # drop room behind the west wall (the hopper), east lobby passage with its lamp and the Long Stair portal
    r.box(-14.15, 0, -10.15, 4, open_sides='EW')
    r.put('SM_BookDrop_Hopper', -11.2, 1.0, 0, 90)
    r.put('SM_Wall_Portal_P1_Returns_4m', -14.15, 2.0, 0, 90)          # the Returns door: its drum and counterweights in the frame
    r.box(10.15, 4, 18.15, 8, open_sides='WE')
    r.put('SM_LampBracket', 14.0, 7.85, 1.7, 0)
    r.light(14.0, 7.4, 1.8, intensity=1.5, rng=5, note='the east lobby lamp to Kindle (dark until then)', kindle=True)
    r.put('SM_Wall_Portal_P1_4m', 18.15, 6.0, 0, -90)
    r.portals.append(dict(id='vestibule.east-lobby', door='vestibule-longstair', to='long-stair.foot', lock='flag:long-stair-open',
                          pos=[18.15, 6.0, 0], yaw=-90, spawn=[16.4, 6.0, 0], spawn_m=1.6))
    r.portals.append(dict(id='vestibule.drop-wall-door', door='vestibule-returns', to='returns.the-only-door',
                          lock='flag:three-stacks & clue:C-29', pos=[-14.15, 2.0, 0], yaw=90, spawn=[-12.4, 2.0, 0], spawn_m=1.6,
                          note='in the drop room, sharing the Book Drop wall (sealed)'))
    # furniture
    r.put('SM_CirculationDesk', 0, 0, 0, 0)
    r.put('SM_OilLamp_Desk', 0.6, -0.2, 0.95); r.light(0.6, -0.2, 1.3, intensity=2.0, rng=6, note='vestibule.desk-lamp')
    r.put('SM_RegisterCase', -4, 7.85 - 0.3, 0, 0)
    r.put('SM_CoatStand', -9.2, -0.6, 0)                             # the porter's alcove cot is retired (writing § 32)
    ax, ay, ayaw = r.at('W', -2, 0, T / 2 + 1.8 - 0.04)                # the back of the porter's alcove: your room's door
    r.put('SM_Door_D1', ax - 0.6 * math.cos(math.radians(ayaw)), ay - 0.6 * math.sin(math.radians(ayaw)), 0, ayaw,
          note="your room's door, flat on the alcove's back wall (a portal: solid behind)")
    px, py, _ = r.at('W', -2, 0, T / 2 + 1.8 - 0.1)
    r.put('SM_DoorPlate_Keeper', px, py, 1.62, ayaw, note='KEEPER over a blotted name (C-07)')
    sx, sy, _ = r.at('W', -2, 0, T / 2 + 1.8 - 1.4)
    r.portals.append(dict(id='vestibule.porters-alcove', door='vestibule-bedroom', to='bedroom.door', lock='none',
                          pos=[round(ax, 3), round(ay, 3), 0], yaw=ayaw, spawn=[round(sx, 3), round(sy, 3), 0], spawn_m=1.3,
                          door_class='oak', note="in the porter's alcove; never locked (your room, open from the start)"))
    r.marker('vestibule.coat-hook', -9.2 + 0.092, -0.6 + 0.092, 1.5, 0, 'the oilskin hook on SM_CoatStand (one of its four pegs)')
    r.put('SM_CardDrawer', -11.0, 6.0, 0, 90)
    r.put('SM_LetterRack', -0.9, 0.3, 0.95)
    for x, y in ((-5, -3), (5, -3), (-5, 3), (5, 3)):
        r.put('SM_HangingLamp', x, y, 6.5); r.light(x, y, 6.4, intensity=3.4, rng=13)
    dress(r, [('SM_Rug_Turkey', 0, -3.2, 0, 0),
              ('SM_Rug_Indigo', -6.6, 4.4, 0, 90),
              ('SM_Papers_Scatter_A', 1.9, -2.0, 0, 30),
              ('SM_Papers_Scatter_B', -2.8, 5.0, 0, -20),
              ('SM_LetterBundle', 2.4, -3.6, 0, 50),
              ('SM_Chair_Coat', -0.9, 1.25, 0, 0),
              ('SM_Chair_Toppled', 2.6, 1.8, 0, 200),
              ('SM_TeaChest_117_Open', 6.4, 1.1, 0, 12),
              ('SM_TeaChest_140', 5.3, 2.3, 0, -18),
              ('SM_CandleStubs', 5.3, 2.3, 0.374, 0),
              ('SM_BookBundle_Tied_A', 4.4, 0.6, 0, 25),
              ('SM_TeaChest_203', -6.2, 1.6, 0, -8),
              ('SM_BookBundle_Tied_B', -4.6, 0.4, 0, -10),
              ('SM_LedgerStack', -5.3, 2.5, 0, 30),
              ('SM_Papers_Scatter_B', -6.0, 6.5, 3, 70),
              ('SM_BookBundle_Tied_A', -2.5, 7.1, 3, 15)])
    r.bay('S', 1.3, 1, mesh='SM_Bookcase_Oversize')   # writing's 1,065 volumes need a second oversize case (art's capacity check, 2026-11-30)
    return r


def reading_room():
    r = Room('reading-room', 36, 16, 12, 'The Reading Room')
    r.notes.append('writing: ~520 m2 (36 x 14.5); snapped to 36 x 16 (576 m2), 12 m tall so the gallery back stair can rise to its portal.')
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(-8, -2), (-8, 2), (0, -2), (0, 2), (8, -2), (8, 2)])
    c, p = ('c', 4), ('p', 4)
    r.wall('S', [c, c, c, p, ('P', 4, dict(end='south-arch', door='vestibule-reading', to='vestibule.north-wall',
                                           lock='flag:reading-room-open')), p, c, c, c])
    r.wall('N', [c, p, c, p, ('a', 4, dict(low=True)), p, c, p, c])          # the inglenook at the centre (low: under the gallery)
    r.wall('W', [('l', 4), ('l', 4), p, ('P', 4, dict(z=6, end='gallery-back-stair', door='reading-scriptorium',
                                                         to='scriptorium.stair-head', lock='flag:scriptorium-open'))])
    r.wall('E', [('a', 4, dict(alcove=False, low=True)), p, p, p])             # the dark passage opens at the south end (low: under the gallery)
    # gallery round three sides at 3 m, 2 m deep; landing at 6 m in the NW corner with the back stair
    # (game core 2026-11-28: the north railing ran across the main stair's head, so the stair was a dead end, and the
    # side galleries stopped 1.85 m short of the north one. Now the stair head is open onto the north gallery, the
    # corners are closed and the railings run along exactly the open edges, as in the Vestibule.)
    r.gallery('N', -18, 18, 3, 2.0, rail=False)
    r.gallery('W', -8, 4, 3, 2.0, rail=False)
    r.gallery('E', -8, 4, 3, 2.0, rail=False)
    gi, ni = 18 - T / 2 - 2.0, 8 - T / 2 - 2.0          # the side galleries' inner edge |x| 15.85, the north one's y 5.85
    r.put('SM_Railing_0p65m', -gi + 0.325, ni + 0.04, 3, 0)      # the north run, west corner to the stair head (x 12.8)
    for k in range(7):
        r.put('SM_Railing_4m', -gi + 0.65 + 2.0 + 4.0 * k, ni + 0.04, 3, 0)
    r.put('SM_Railing_0p65m', gi - 0.325, ni + 0.04, 3, 0)       # the stair head (x 12.8-15.2) open; its east side to the corner
    for sx in (-1, 1):
        side = 'E' if sx > 0 else 'W'
        cx, cy, cyaw = r.at(side, 4 + 0.925, 0, -T / 2)        # the corner piece closing the side gallery up to the north one
        r.put('SM_Gallery_D2_1p85m', cx, cy, 3, cyaw)
        for y in (-6.0, -2.0, 2.0):                             # the side gallery's inner edge, the south wall to the corner
            r.put('SM_Railing_4m', sx * (gi + 0.04), y, 3, 90)
        r.put('SM_Railing_1p85m', sx * (gi + 0.04), 4.925, 3, 90)
    r.put('SM_Stair_Grand_3m', 14.0, 0.45, 0, 0)                              # main stair up to the north gallery
    r.put('SM_Mezzanine_4m', -16.0, 6.0, 6)
    r.put('SM_Railing_4m', -16.0, 3.96, 6)
    r.put('SM_Stair_Straight', -9.24, 6.85, 3, 90)                           # the gallery back stair, 3 -> 6 m, climbing west
    r.put('SM_RollingLadder_Broken', 16.4, -3.0, 0, -90)
    # bays: four stratum bays of 4 cases on the ground floor, the long gallery lined
    for k, (side, s0) in enumerate((('N', -11.6), ('N', 7.6), ('S', -6.5), ('S', 2.5))):
        r.bay(side, s0, 4, stratum=('0', 'I', 'II', 'III')[k])
    r.bay('N', -17.6, 15, z=3); r.bay('N', 2.6, 15, z=3)
    r.bay('N', 3.4, 1, mesh='SM_Bookcase_Oversize')     # the oversize case: the room's folios
    # middle: long tables and the great lectern; carrels along the south wall
    for x in (-13, -8, 8, 13):              # the east table 0.4 m south: at y 0 it ran 25 cm under the stair's first
        ty = -0.4 if x == 13 else 0.0       # step at (14, 0.45) (game core, 2026-11-28)
        r.put('SM_LibraryTable_4m', x, ty, 0)
        r.put('SM_OilLamp_Desk', x - 1, ty, 0.76); r.put('SM_OilLamp_Desk', x + 1, ty, 0.76)
    r.put('SM_GreatLectern', 0, 0, 0, 0)
    for k, x in enumerate((-15.2, -12.4, -9.6, 9.6, 12.4, 15.2)):
        r.put('SM_Carrel', x, -7.85, 0, 180)
        r.put('SM_LampBracket', x, -7.85, 1.8, 180)
        r.light(x, -7.3, 1.9, intensity=1.4, rng=4, note=f'reading carrel {k + 1} bracket lamp')
    r.put('SM_ReadingDesk', -16.2, -4.0, 0, 90)                               # desk-window slot, the window bay at the west end
    r.put('SM_Fireplace', 0, 7.85 + 1.9, 0, 0)                                # the inglenook, in the alcove
    r.put('SM_PortraitFrame', 0, 7.7, 4.2, 0)
    r.light(0, 7.0, 0.8, intensity=3.0, colour='#FF8A3D', rng=7, note='the hearth when lit', flicker=0.3)
    # the dark passage: 20 m with two lamps, the Bindery portal at its end
    r.box(18.15, -8, 38.15, -4, open_sides='WE')
    for x in (24, 32):
        r.put('SM_LampBracket', x, -4.15, 1.7, 0); r.light(x, -4.6, 1.8, intensity=1.2, rng=5, kindle=True)
    r.put('SM_Wall_Portal_P1_4m', 38.15, -6.0, 0, -90)
    r.portals.append(dict(id='reading-room.passage-end', door='reading-bindery', to='bindery.west-door',
                          lock='ability:kindle & flag:bindery-key', pos=[38.15, -6.0, 0], yaw=-90, spawn=[36.4, -6.0, 0], spawn_m=1.6))
    for x in (-12, -4, 4, 12):
        r.put('SM_HangingLamp', x, 0, 8.0); r.light(x, 0, 7.9, intensity=3.4, rng=13)
    dress(r, [('SM_Rug_Turkey', 0, -2.3, 0, 0),
              ('SM_Rug_Rush', -10.5, 2.6, 0, 0),
              ('SM_Rug_Rag', 10.5, -2.6, 0, 15),
              ('SM_Chair', -13.6, -0.95, 0, 180),
              ('SM_Chair_Coat', -8.6, 0.95, 0, 0),
              ('SM_Chair', -7.0, -0.95, 0, 172),
              ('SM_Chair_Toppled', 7.2, -1.9, 0, 75),
              ('SM_Chair', 12.1, 0.55, 0, 8),
              ('SM_Chair', 14.2, -1.35, 0, 185),
              ('SM_Book_Open', -13.0, 0.1, 0.76, 0),
              ('SM_Book_Open', 8.6, -0.1, 0.76, 180),
              ('SM_CandleStubs', -7.4, 0.2, 0.76, 0),
              ('SM_Cup', 12.0, -0.15, 0.76, 0),
              ('SM_BookBundle_Tied_B', 13.3, -0.72, 0.76, 30),
              ('SM_Papers_Scatter_A', -8.2, -0.2, 0.76, 10),
              ('SM_Inkwell', -12.3, 0.35, 0.76, 0),
              ('SM_Quill', -11.95, 0.15, 0.765, 60),
              ('SM_Papers_Scatter_B', -11.0, -2.3, 0, 40),
              ('SM_LedgerStack', 9.9, 2.3, 0, 20),
              ('SM_TeaChest_117_Open', -16.8, 3.4, 0, 80),
              ('SM_TeaChest_112', 16.8, 5.4, 0, -10),
              ('SM_BookBundle_Tied_A', -4.4, 2.0, 0, -15),
              ('SM_LetterBundle', 4.6, -2.6, 0, 30),
              ('SM_Papers_Scatter_A', -5.0, 6.6, 3, 60)])
    return r


def bindery():
    r = Room('bindery', 20, 14, 6, 'The Bindery')
    r.notes.append('writing: ~240 m2 (18 x 13.5); snapped to 20 x 14 (280 m2), 6 m tall with the drying loft at 3 m.')
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(-4, 3), (0, 3)])
    p = ('p', 4)
    r.wall('N', [('a', 4), p, p, p, p])                                      # thread-cabinet alcove at the west end
    r.wall('S', [('w', 2), ('p', 2), ('w', 2), ('p', 2), ('w', 2), ('p', 2), ('w', 2), ('p', 2), ('w', 2), ('p', 2)])
    r.wall('W', [p, ('P', 4, dict(end='west-door', door='reading-bindery', to='reading-room.passage-end',
                                   lock='ability:kindle & flag:bindery-key')), p, ('p', 2)])
    r.wall('E', [p, ('P', 4, dict(end='back-door', door='bindery-chandlery', to='chandlery.draught-door',
                                   lock='flag:chandlery-sealed')), p, ('p', 2)])
    # drying loft: three 4 m decks along the south wall at 3 m, ladder up
    for x in (-8, -4, 0):
        r.put('SM_Mezzanine_4m', x, -5.0, 3)
        r.put('SM_Railing_4m', x, -2.96, 3)
    r.put('SM_Railing_4m', 2.04, -5.0, 3, 90)
    for x in (-6.0, -2.0, 1.88):
        r.put('SM_Post_3m', x, -3.12, 0)
    r.put('SM_Ladder_Fixed_3m', 1.0, -2.4, 0, 180)
    r.bay('S', -9.5, 6, z=3, mesh='SM_Bookcase_Oversize')                     # oversize book-arts folios in the loft
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('N', -5.6 + 2.2 * k, 2, stratum=st)
    # the press bay, the bench under the skylight, Wen's corner, paste kitchen
    r.put('SM_StandingPress', 0, -0.5, 0, 0)
    r.put('SM_Workbench', -4, 3, 0, 0); r.put('SM_Workbench', 0, 3, 0, 0)
    r.put('SM_SewingFrame', -4.4, 3.1, 0.9); r.put('SM_GluePot', -0.4, 3.0, 0.9); r.put('SM_CuttingBoard', 0.4, 3.0, 0.9)
    r.put('SM_ThreadCabinet', -8.0, 7.0 + 1.6, 0, 0)
    r.put('SM_FiveSlotShelf', 8.6, 6.4, 0, -90); r.put('SM_Stool', 7.8, 5.6, 0)
    r.put('SM_CandleStand', 7.6, -1.4, 0); r.light(7.6, -1.4, 1.4, intensity=2.2, rng=5, note='paste-kitchen brazier stand-in (no brazier piece yet)')
    for x in (-5, 5):
        r.put('SM_HangingLamp', x, 0.5, 4.6); r.light(x, 0.5, 4.5, intensity=3.4, rng=13)
    x, y, yaw = r.at('W', 1.6, 0, -T / 2 - 0.04)                         # on the plain wall just north of the west door
    r.marker('bindery.satchel-peg', x, y, 1.55, yaw, "Wen's satchel hangs here (rooms.md: on a peg by the west door)")
    r.bay('N', 3.0, 4)                   # (game core 2026-11-30, writing's re-cut at 23,174 volumes: quarto-heavy strata short; no stratum set, game core splits them)
    r.bay('E', 1.2, 1)
    return r


def long_stair():
    r = Room('long-stair', 16, 16, 18, 'The Long Stair', floors=5)
    r.notes += ['writing: ~800 m2 over four storeys, a stone tower 16 m across; here a 16 x 16 m square tower 18 m tall: '
                'the foot (0 m) and four landing rooms at 3, 6, 9 and 12 m, alternating north and south, round a central spiral.',
                'The toppled case lies across the flight to landing 2 (placed upright here, tilted 30 degrees: the game tips it over).',
                "Tull's spectacles are on the seventh step (SM_Spectacles placed there)."]
    r.floor('SM_Floor_Stone_4m')
    r.ceiling(skylights=[(-2, -2), (2, 2)])
    p = ('p', 4)
    r.wall('S', [p, ('P', 4, dict(end='foot', door='vestibule-longstair', to='vestibule.east-lobby', lock='flag:long-stair-open')), p, p])
    r.wall('N', [p, ('l', 4), ('l', 4), p])
    r.wall('E', [p, ('P', 4, dict(z=9, end='landing-3-door', door='longstair-chronicle', to='chronicle-stacks.south-door',
                                   lock='flag:chronicle-open')), ('l', 4),
                 ('P', 4, dict(z=12, end='top-door', door='longstair-mapgallery', to='map-gallery.east-door', lock='flag:stair-argued'))])
    r.wall('W', [p, ('l', 4), ('P', 4, dict(z=12, end='landing-4-door', door='longstair-dream', to='dream-gallery.stair-door',
                                             lock='flag:dream-open')), p])
    for k in range(4):                                                       # the spiral, one turn a storey
        r.put('SM_Stair_Spiral', 0, 0, 3 * k, 0)
    r.bay('W', -7.4, 1, mesh='SM_Bookcase_Oversize')     # the oversize case at the foot: the tower's folios
    for k in (1, 2, 3, 4):                                                   # landing rooms, alternating sides
        z, sy = 3 * k, (1 if k % 2 else -1)
        for x in (-6, -2, 2, 6):
            r.put('SM_Mezzanine_4m', x, sy * 6, z)
            r.put('SM_Railing_4m', x, sy * 3.96, z)
        r.put('SM_Mezzanine_4m', 0, sy * 3.6, z)                            # the bridge from the stair
        side = 'N' if sy > 0 else 'S'
        for k2, st in enumerate(('0', 'I', 'II', 'III')):
            r.bay(side, -7.6 + 3.9 * k2, 2, z=z, stratum=st)
        r.put('SM_ArmChair', -5, sy * 5.0, z, 0 if sy > 0 else 180)
        r.put('SM_CandleStand', -4, sy * 5.6, z)
        r.light(-4, sy * 5.6, z + 1.4, intensity=2.0, rng=6, note=f'landing {k}')
        for x in (-6, 6):
            r.put('SM_Post_3m', x, sy * 4.12, z - 3)
    a = 2 * math.pi * 7 / 16
    r.put('SM_Spectacles', 1.0 * math.cos(a), 1.0 * math.sin(a), 7 * 3 / 16, 0, note='the seventh step')
    r.put('SM_Bookcase_Standard', 1.2, -1.0, 4.6, 30, note='the toppled case across the flight to landing 2')
    # door landings: decks from each raised door to its landing (game core, round 4: the doors stood over the well)
    for x, y, z in ((6, -2, 9), (6, 2, 9), (6, 6, 12), (6, 2, 12), (6, -2, 12), (-6, 2, 12), (-6, -2, 12)):
        r.put('SM_Mezzanine_4m', x, y, z, note='door landing')
    for x, z in ((3.96, 9), (3.96, 12), (-3.96, 12)):
        for y in (-2, 2):
            r.put('SM_Railing_4m', x, y, z, 90, note='door landing rail, open over the well')
    return r


def map_gallery():
    r = Room('map-gallery', 50, 12, 9, 'The Map Gallery', floors=2)
    r.notes.append('writing: ~600 m2 (50 x 12) on one floor plus a chart loft.')
    r.floor('SM_Floor_Marble_4m')
    r.ceiling(skylights=[(-11, -4), (1, -4), (13, -4)])
    p, l = ('p', 4), ('l', 4)
    r.wall('N', [p, l, p, p, p, p, p, p, l, p, l, p, ('p', 2)])                # the chart rail on the north wall
    r.wall('S', [l, p, p, p, ('a', 4), p, l, p, p, p, l, p, ('p', 2)])         # the plan-chest room through the south arch
    r.wall('W', [p, ('P', 4, dict(end='globe-end-door', door='mapgallery-orrery', to='orrery.west-door', lock='flag:orrery-open')), p])
    r.wall('E', [p, ('P', 4, dict(end='east-door', door='longstair-mapgallery', to='long-stair.top-door', lock='flag:stair-argued')), p])
    # the globe rotunda at the west end: eight columns round the globe
    for k in range(8):
        a = 2 * math.pi * (k + 0.5) / 8
        r.put('SM_Column_6m', -19 + 4.2 * math.cos(a), 4.2 * math.sin(a), 0)
    r.put('SM_GlobeStand', -19, 0, 0)
    r.put('SM_Globe', -19, 0, 0.98)
    r.put('SM_HangingLamp', -19, 0, 6.5)
    r.light(-19, 0, 6.4, intensity=4, rng=14, note='over the globe')
    # chart rail with the five charts on the north wall; atlas stand; plan chests in the alcove room
    r.put('SM_ChartRail', -3, 5.85, 2.3, 0)
    for i in range(5):
        r.put(f'SM_Chart_{i + 1}', -3 - 1.2 + 0.6 * i, 5.79, 2.26, 0)
    r.put('SM_AtlasStand', 4, 1.5, 0, 180)
    r.put('SM_MapChest', -7, -6.15 - 1.1, 0, 180)                            # plan-chest room (the alcove behind the south arch)
    r.put('SM_MapChest', -11, 2.0, 0, 0)
    r.put('SM_MapChest', -7, 2.0, 0, 0)
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('N', 6.6 + 3.2 * k, 3, stratum=st)
    r.bay('S', 2.6, 4, mesh='SM_Bookcase_Oversize')                          # the folio stacks
    # the chart loft over the east end at 3 m, ladder
    for x in (17, 21):
        for y in (-4, 0):
            r.put('SM_Mezzanine_4m', x, y, 3)
    for y in (-4, 0):
        r.put('SM_Railing_4m', 14.96, y, 3, 90)
    for x in (17, 21):
        r.put('SM_Railing_4m', x, 1.96, 3)
    for x, y in ((15.12, -5.88), (15.12, 1.88), (19, 1.88)):
        r.put('SM_Post_3m', x, y, 0)
    r.put('SM_Ladder_Fixed_3m', 14.4, -2.0, 0, 90)
    r.bay('E', -5.6, 4, z=3, mesh='SM_Bookcase_Oversize')
    for x in (-10, 2, 8):
        r.put('SM_LibraryTable_4m', x, 0, 0)
    for x in (-7, 5, 17):
        r.put('SM_HangingLamp', x, 0, 6.0)
        r.light(x, 0, 5.9, intensity=3.4, rng=13)
    r.bay('N', -13.1, 2)                 # (art's shelf_capacity.py on writing bc68a5e6, 2026-11-30: slack past game core's dry run; no stratum set)
    return r


def chandlery():
    r = Room('chandlery', 20, 14, 6, 'The Chandlery', floors=2)
    r.notes.append('writing: ~260 m2 plus a wax-store loft; here 20 x 14 (280 m2), 6 m tall.')
    r.notes.append('The oil cistern cellar: an iron spiral down 3 m in the NE corner (no cellar room built yet).')
    r.floor('SM_Floor_Stone_4m')
    r.ceiling(skylights=[(0, -1)])
    p = ('p', 4)
    r.wall('N', [p, p, ('P', 4, dict(end='flue-door', door='chandlery-still', to='still-room.range-door',
                                      lock='flag:arms-set & ability:kindle')), p, p])           # behind the hearth
    r.wall('S', [('w', 2), ('p', 2)] * 5)
    r.wall('W', [p, ('P', 4, dict(end='draught-door', door='bindery-chandlery', to='bindery.back-door', lock='flag:chandlery-sealed')),
                 p, ('p', 2)])
    r.wall('E', [p, ('d', 4), p, ('p', 2)])                                   # the dye room door
    # hearth and vats along the north wall either side of the flue door
    for x in (-4.5, 4.5):
        r.put('SM_Fireplace', x, 6.85, 0, 0)
        r.put('SM_WaxVat', x, 5.6, 0)
        r.light(x, 5.6, 0.6, intensity=2.6, colour='#FF8A3D', rng=7, flicker=0.3, note='coals under a vat')
    # dipping-rack hall: three racks and the candle tree; the mould pantry screened in the SW corner
    for x in (-4, 0, 4):
        r.put('SM_DippingRack', x, 0.5, 0)
    r.put('SM_CandleStand', 0, -2.4, 0, note='the candle tree (four-flames)')
    for x, y, yaw in ((-6.0, -2.9, 0), (-8.0, -2.9, 0), (-5.05, -4.0, 90), (-5.05, -6.0, 90)):
        r.put('SM_Screen_Lattice_2m', x, y, 0, yaw)
    r.put('SM_CandleMould', -8.0, -5.0, 0.0, note='the good spares, in the mould pantry')
    r.bay('W', -6.9, 2)
    r.bay('W', 1.4, 1, mesh='SM_Bookcase_Oversize')     # the oversize case: the Mutina moulds' rolls in their cases (form c)
    r.bay('W', 4.4, 1)                   # (game core 2026-11-28, the director's re-cut: ~1,050 one-paragraph volumes a room, ~1,300 with slack; no stratum set, game core splits them)
    # wax-store loft over the east end at 3 m, ladder; oil cistern shaft in the NE corner
    for y in (-5, -1):
        r.put('SM_Mezzanine_4m', 8, y, 3)
        r.put('SM_Railing_4m', 5.96, y, 3, 90)
    r.put('SM_Railing_4m', 8, 0.96, 3)
    r.put('SM_Post_3m', 6.12, 0.88, 0)
    r.put('SM_Ladder_Fixed_3m', 5.4, -3.0, 0, 90)
    r.put('SM_Stair_Spiral_Iron', 8.6, 5.6, -3.0, 0)
    r.put('SM_Screen_Lattice_2m', 7.6, 4.5, 0, 0)
    # dye room: a box off the east wall through the D1 door
    r.box(10.15, -3, 14.15, 1, open_sides='W')
    r.put('SM_OilJar', 12.0, -0.4, 0)
    r.put('SM_Workbench', 12.2, -2.2, 0, -90)
    r.bay('E', 1.2, 5)
    r.put('SM_Lantern', -8.5, 3.0, 0)
    for x in (-5, 5):
        r.put('SM_HangingLamp', x, -2.0, 4.6)
        r.light(x, -2.0, 4.5, intensity=3.4, rng=13)
    r.bay('N', -9.7, 4)                  # (game core 2026-11-30, writing's re-cut at 23,174 volumes: quarto-heavy strata short; no stratum set, game core splits them)
    return r


def scriptorium():
    r = Room('scriptorium', 20, 16, 9, 'The Scriptorium', floors=2)
    r.notes.append('writing: ~320 m2 over two floors (copying floor, exemplar gallery above).')
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(0, -2), (0, 2)])
    p, l = ('p', 4), ('l', 4)
    r.wall('N', [p, l, l, l, p])                                              # the desk under the north windows
    r.wall('S', [p, p, ('P', 4, dict(z=3, end='stair-head', door='reading-scriptorium', to='reading-room.gallery-back-stair',
                                      lock='flag:scriptorium-open')), p, p])
    r.wall('W', [p, ('d', 4), p, p])                                          # the press cupboard room door
    r.wall('E', [p, p, ('d', 4), p])                                          # the ink room door
    # (2026-11-28, as the Reading Room: the south railing ran across the stair head and blocked the way onto the side
    # galleries, the stair stopped 0.2 m short of the gallery, and the side galleries' north ends were open drops.)
    r.gallery('S', -10, 10, 3, 2.0, rail=False)
    r.gallery('E', -5.85, 6.15, 3, 2.0, rail=False)             # from the south gallery's inner edge, no overlap
    r.gallery('W', -5.85, 6.15, 3, 2.0, rail=False)
    gi, si = 10 - T / 2 - 2.0, -(8 - T / 2 - 2.0)               # the side galleries' inner edge |x| 7.85, the south one's y -5.85
    for sx in (-1, 1):
        r.put('SM_Railing_4m', sx * (gi - 2.0), si - 0.04, 3, 0)        # the south run, the corner to the stair head (x 1.2)
        r.put('SM_Railing_2p65m', sx * (1.2 + 1.325), si - 0.04, 3, 0)
        for y in (-3.85, 0.15, 4.15):                            # the side gallery's inner edge
            r.put('SM_Railing_4m', sx * (gi + 0.04), y, 3, 90)
        r.put('SM_Railing_2m', sx * (gi + 1.0), 6.11, 3, 0)    # its north end
    r.put('SM_Stair_Grand_3m', 0, -0.45, 0, 180)                              # from the stair-head gallery down: its head on the gallery's edge
    r.bay('W', 4.4, 1, z=3, mesh='SM_Bookcase_Oversize')     # the folio rack in the gallery of exemplars (alphabets-for-sign-writers)
    r.bay('S', -9.6, 7, z=3)
    r.bay('S', 2.6, 7, z=3)
    for y in (-3, 0, 3):
        r.put('SM_ExemplarStand', 8.6, y, 3, -90)
        r.put('SM_ExemplarStand', -8.6, y, 3, 90)
    r.put('SM_ScribeDesk_Four', 0, 5.0, 0, 0)
    for x in (-6, 6):
        r.put('SM_ScribeDesk', x, 4.6, 0, 0)
    for x in (-7.5, -5.7, 5.7, 7.5):                     # 1.1 m clear of the wall cases' faces (game core's reach audit,
        r.put('SM_Carrel', x, -7.85, 0, 180)             # 2026-11-28: at x +-8.4 they stood 0.3 m in front of the first case)
    for k, (side, s0) in enumerate((('W', -7.6), ('W', 4.4), ('E', -7.6), ('E', 4.4))):
        r.bay(side, s0, 3, stratum=('0', 'I', 'II', 'III')[k])
    r.box(-18.15, -4, -10.15, 0, open_sides='EW')                             # press cupboard room
    r.put('SM_Wall_Portal_P1_4m', -18.15, -2.0, 0, 90)
    r.portals.append(dict(id='scriptorium.press-door', door='scriptorium-cipher', to='cipher-cabinet.panel-door',
                          lock='flag:cipher-card & flag:renown-4', pos=[-18.15, -2.0, 0], yaw=90, spawn=[-16.4, -2.0, 0], spawn_m=1.6,
                          note='in the press cupboard room (the drawn keyhole)'))
    r.box(10.15, 0, 14.15, 4, open_sides='W')                                 # ink room
    r.put('SM_InkRack', 12.0, 3.6, 0, 0)
    r.put('SM_Inkwell', 12.0, 1.0, 0.9)
    for x, y in ((-5, -3), (5, -3), (-5, 3), (5, 3)):
        r.put('SM_HangingLamp', x, y, 6.5)
        r.light(x, y, 6.4, intensity=3.4, rng=13)
    return r


def chronicle_stacks():
    r = Room('chronicle-stacks', 30, 30, 9, 'The Chronicle Stacks', floors=3)
    r.notes.append('writing: ~900 m2 over three floors of iron-grille stacks; here 30 x 30, floors at 0, 3 and 6 m.')
    r.floor('SM_Floor_Stone_4m')
    r.ceiling(skylights=[(-1, -1), (-1, 3), (3, -1), (3, 3)])
    p, c = ('p', 4), ('c', 4)
    r.wall('S', [p, c, p, ('P', 4, dict(end='south-door', door='longstair-chronicle', to='long-stair.landing-3-door',
                                         lock='flag:chronicle-open')), p, c, p, ('p', 2)])
    r.wall('N', [p, c, p, ('P', 4, dict(end='north-door', door='chronicle-hearth', to='hearth-hall.kitchen-door', lock='flag:hearth-open')),
                 p, c, p, ('p', 2)])
    r.wall('E', [p, c, p, ('P', 4, dict(end='east-door', door='chronicle-counting', to='counting-house.ledger-door', lock='flag:counting-open')),
                 p, c, p, ('p', 2)])
    r.wall('W', [p, c, ('a', 4, dict(low=True)), p, p, c, p, ('p', 2)])        # the annals alcove (low: under the galleries)
    # galleries at 3 and 6 m round all four walls (2.5 m deep), the stair hall on the east side.
    # (game core 2026-11-28: the two flights ran straight on into each other and left the top in mid-air, so neither
    # gallery could be reached. Now each storey has a landing joined to the east gallery, the galleries meet at the
    # corners without overlapping, and the railings run along exactly the open edges.)
    gi = 15 - T / 2 - 2.5                                   # every gallery's inner edge: |x| or |y| 12.35
    L1 = dict(x0=gi - 4.0, y0=-5.1, z=3)                    # the landings: x 8.35-12.35, flight 1 lands on the first,
    L2 = dict(x0=gi - 4.0, y0=4.3, z=6)                     # flight 2 rises from its north edge to the second
    for z in (3, 6):
        r.gallery('N', -15, 9, z, 2.5, rail=False)          # the north and south runs, west wall to the east gallery
        r.gallery('S', -15, 9, z, 2.5, rail=False)
        for side in ('N', 'S'):
            x, y, yaw = r.at(side, 9 + 1.675, 0, -T / 2)
            r.put('SM_Gallery_D25_3p35m', x, y, z, yaw)
        r.gallery('E', -15, 13, z, 2.5, rail=False)         # the east gallery, wall to wall
        x, y, yaw = r.at('E', 13 + 1.0, 0, -T / 2)
        r.put('SM_Gallery_D25_2m', x, y, z, yaw)
        r.gallery('W', -12.35, 11.65, z, 2.5, rail=False)   # the west gallery, between the north and south runs
        x, y, yaw = r.at('W', 11.65 + 0.35, 0, -T / 2)
        r.put('SM_Gallery_D25_0p7m', x, y, z, yaw)
        for sy in (-1, 1):                                   # north and south railings, x -12.35 to 12.35
            for k in range(6):
                r.put('SM_Railing_4m', -gi + 2.0 + 4.0 * k, sy * (gi - 0.04), z, 0)
            r.put('SM_Railing_0p7m', gi - 0.35, sy * (gi - 0.04), z, 0)
        for k in range(6):                                   # the west railing, y -12.35 to 12.35
            r.put('SM_Railing_4m', -(gi - 0.04), -gi + 2.0 + 4.0 * k, z, 90)
        r.put('SM_Railing_0p7m', -(gi - 0.04), gi - 0.35, z, 90)
        r.bay('N', -14.6, 12, z=z)
        r.bay('S', -14.6, 12, z=z)
        r.bay('W', -10.6, 18, z=z)
        r.bay('E', -10.6, 6, z=z)
    ex = gi - 0.04                                           # the east railing, open where each landing joins
    for y, mesh in ((-10.35, 'SM_Railing_4m'), (-6.725, 'SM_Railing_3p25m'), (0.9, 'SM_Railing_4m'), (4.9, 'SM_Railing_4m'),
                    (8.9, 'SM_Railing_4m'), (11.625, 'SM_Railing_1p45m')):
        r.put(mesh, ex, y, 3, 90)                            # at 3 m: open y -5.1 to -1.1
    for y, mesh in ((-10.35, 'SM_Railing_4m'), (-6.35, 'SM_Railing_4m'), (-2.35, 'SM_Railing_4m'), (1.65, 'SM_Railing_4m'),
                    (3.975, 'SM_Railing_0p65m'), (10.3, 'SM_Railing_4m')):
        r.put(mesh, ex, y, 6, 90)                            # at 6 m: open y 4.3 to 8.3
    for L in (L1, L2):
        x0, y0, z = L['x0'], L['y0'], L['z']
        r.put('SM_Mezzanine_4m', x0 + 2.0, y0 + 2.0, z)
        r.put('SM_Railing_4m', x0 + 0.04, y0 + 2.0, z, 90)  # its west edge
        r.put('SM_Railing_0p45m', 8.575, y0 + 0.04, z, 0)    # its south edge, either side of the stair (x 8.8-11.2)
        r.put('SM_Railing_1p15m', 11.775, y0 + 0.04, z, 0)
        for py in (y0 + 0.12, y0 + 3.88):                    # posts under its west corners, down to the floor
            for pz in range(0, z, 3):
                r.put('SM_Post_3m', x0 + 0.12, py, pz)
    r.put('SM_Railing_0p45m', 8.575, L1['y0'] + 3.96, 3, 0)  # the first landing's north edge, beside flight 2
    r.put('SM_Railing_1p15m', 11.775, L1['y0'] + 3.96, 3, 0)
    r.put('SM_Railing_4m', L2['x0'] + 2.0, L2['y0'] + 3.96, 6, 0)   # the second landing's north edge
    r.put('SM_Stair_Grand_3m', 10.0, -10.5, 0, 0)                     # flight 1: floor to the first landing
    r.put('SM_Stair_Grand_3m', 10.0, L1['y0'] + 4.0, 3, 0)            # flight 2: first landing to the second
    # ground floor: rows of stacks (back to back), the cage and chair nook at the far (north) end
    for y in (-8, -4, 0):
        r.row(-11, y, 8, yaw=0)
    r.put('SM_CageBay', -4, 12.35, 0, 0)
    r.put('SM_CageDoor', -4, 12.0, 0, 0)
    r.put('SM_ArmChair', 1.5, 10.5, 0, 200)
    r.put('SM_HangingLamp', 1.5, 10.5, 3.0)
    r.put('SM_LetterBundle', 1.5, 10.4, 0.45, 0, note="Flett's letter 1 on the chair")
    r.light(1.5, 10.5, 2.4, intensity=2.2, rng=5, note='the cage lamp (lights_on set:flett-letters)')
    r.put('SM_DocumentBox', -13.0, 0, 0)
    r.bay('W', 2.0, 1, mesh='SM_Bookcase_Oversize')     # the oversize case: the Punic waxed leaves and the Timbuktu wallet (form c)
    for x, y in ((-6, -6), (6, -6), (-6, 6), (6, 6)):
        r.put('SM_HangingLamp', x, y, 8.0)
        r.light(x, y, 7.9, intensity=3.4, rng=13)
    return r


ROOMS = {'vestibule': vestibule, 'reading-room': reading_room, 'bindery': bindery, 'long-stair': long_stair,
         'map-gallery': map_gallery, 'chandlery': chandlery, 'scriptorium': scriptorium, 'chronicle-stacks': chronicle_stacks}



def orrery():
    r = Room('orrery', 20, 18, 9, 'The Orrery', floors=2)
    r.notes += ['writing: ~350 m2, a round domed room with an observing-gallery ring; here 20 x 18 (360 m2) square, '
                'gallery round all four walls at 3 m. A dome / curved-wall kit piece is a follow-up.',
                'The great orrery (SM_Orrery) stands on its brass circle (SM_BrassCircle_6m) under the skylight.']
    r.floor('SM_Floor_Marble_4m')
    r.ceiling(skylights=[(0, 1)])
    p, c = ('p', 4), ('c', 4)
    r.wall('W', [p, ('P', 4, dict(end='west-door', door='mapgallery-orrery', to='map-gallery.globe-end-door', lock='flag:orrery-open')),
                 p, p, ('p', 2)])
    r.wall('E', [p, p, ('P', 4, dict(end='clock-door', door='orrery-automaton', to='automaton-workshop.gear-door', lock='flag:wound-key')),
                 p, ('p', 2)])
    r.wall('N', [p, c, ('P', 4, dict(z=3, end='dome-stair', door='orrery-lens', to='lens-room.bench-door', lock='flag:lens-open')), c, p])
    r.wall('S', [p, c, c, c, p])
    # (2026-11-28, as the Reading Room: the north railing crossed the stair head and the side galleries stopped short)
    r.gallery('N', -10, 10, 3, 2.0, rail=False)
    r.gallery('S', -10, 10, 3, 2.0, rail=False)
    r.gallery('W', -6.85, 5.15, 3, 2.0, rail=False)          # from the south gallery's inner edge
    r.gallery('E', -6.85, 5.15, 3, 2.0, rail=False)
    gi, ni = 10 - T / 2 - 2.0, 9 - T / 2 - 2.0              # the side galleries' inner edge |x| 7.85, the north and south ones' |y| 6.85
    for sx in (-1, 1):
        side = 'E' if sx > 0 else 'W'
        cx, cy, cyaw = r.at(side, 5.15 + 0.85, 0, -T / 2)    # the corner piece up to the north gallery
        r.put('SM_Gallery_D2_1p7m', cx, cy, 3, cyaw)
        for y in (-4.85, -0.85, 3.15):                       # the side gallery's inner edge, the south gallery to the north one
            r.put('SM_Railing_4m', sx * (gi + 0.04), y, 3, 90)
        r.put('SM_Railing_1p7m', sx * (gi + 0.04), 6.0, 3, 90)
    for x in (-5.85, -1.85, 2.15):                           # the north run to the stair head (x 4.15-6.55), then on to the corner
        r.put('SM_Railing_4m', x, ni - 0.04, 3, 0)
    r.put('SM_Railing_1p35m', gi - 0.675, ni - 0.04, 3, 0)
    for x in (-5.85, -1.85, 2.15):                           # the south run, corner to corner
        r.put('SM_Railing_4m', x, -(ni - 0.04), 3, 0)
    r.put('SM_Railing_3p7m', gi - 1.85, -(ni - 0.04), 3, 0)
    r.put('SM_Stair_Grand_3m', 5.35, 1.45, 0, 0)                              # up to the gallery under the dome stair
    r.bay('W', 3.5, 1, mesh='SM_Bookcase_Oversize')          # the oversize case: Iuty's rolls (form c)
    r.put('SM_BrassCircle_6m', 0, 1, 0.003, 0, note='the brass circle under the skylight')
    r.put('SM_Orrery', 0, 1, 0, 0, note='the great orrery, on its circle (SOCKET_Planet_n, SOCKET_Crank)')
    r.put('SM_ReadingDesk', 4.0, -5.0, 0, 180, note='the ephemeris desk')
    r.put('SM_AtlasStand', -4.0, -5.0, 0, 180)
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('S', -9.6 + 4.9 * k, 3, stratum=st)
    r.bay('N', -9.6, 6, z=3)
    r.bay('S', 0.4, 9, z=3)
    r.light(0, 1, 0.1, kind='spot', colour='#E9E4D6', intensity=3.0, rng=10, note='the skylight on the brass circle')
    for x, y in ((-5, -4), (5, -4), (-5, 5), (5, 5)):
        r.put('SM_HangingLamp', x, y, 6.5)
        r.light(x, y, 6.4, intensity=3.4, rng=13)
    return r


def still_room():
    r = Room('still-room', 16, 14, 6, 'The Still Room', floors=2)
    r.notes += ['writing: ~230 m2 plus a herb-drying attic; here 16 x 14 (224 m2), 6 m tall, the attic a loft at 3 m.',
                'Alembics: SM_Alembic either side of the range. The drawer wall (four hands) is four SM_DrawerCabinet_1m. STAND-IN: '
                'the seed press = SM_StandingPress. The lemon-juice wall is the plaster above the range (a decal).',
                'The cool cellar: an iron spiral down 3 m in the SE corner (no cellar room built).']
    r.floor('SM_Floor_Stone_4m')
    r.ceiling(skylights=[(-2, -1)])
    p = ('p', 4)
    r.wall('N', [p, ('P', 4, dict(end='range-door', door='chandlery-still', to='chandlery.flue-door',
                                   lock='flag:arms-set & ability:kindle')), ('pl', 4), p])
    r.wall('S', [('w', 2), ('p', 2)] * 4)
    r.wall('W', [p, ('d', 4), p, ('p', 2)])                                   # the seed-press room
    r.wall('E', [p, p, p, ('p', 2)])
    r.put('SM_Fireplace', 2.0, 6.85, 0, 0)                                    # the range under the lemon-juice wall
    for x in (-4.6, -0.2, 4.2):                                              # writing: three alembics
        r.put('SM_Alembic', x, 5.9, 0, 0, note='alembic on its stove (SOCKET_Flame, SOCKET_Receiver)')
    r.light(2.0, 6.2, 0.6, intensity=2.4, colour='#FF8A3D', rng=6, flicker=0.3, note='the range')
    for y in (-4.6, -2.8, -1.0, 0.8):
        r.put('SM_DrawerCabinet_1m', 7.85, y + 0.5, 0, -90, note='the drawer wall (four hands)')
    for x in (-6, -2):
        r.put('SM_Mezzanine_4m', x, -5.0, 3)
        r.put('SM_Railing_4m', x, -2.96, 3)
    r.put('SM_Railing_4m', -0.04 + 0.0, -5.0, 3, 90)
    r.put('SM_Post_3m', -0.12, -3.12, 0)
    r.put('SM_Ladder_Fixed_3m', -1.0, -2.4, 0, 180)
    r.put('SM_LibraryTable_4m', -2, 1.5, 0)
    r.box(-12.15, -3, -8.15, 1, open_sides='E')
    r.put('SM_StandingPress', -10.2, -1.0, 0, 90, note='the seed press (stand-in)')
    r.put('SM_Stair_Spiral_Iron', 6.6, -5.6, -3.0, 0)
    r.put('SM_Screen_Lattice_2m', 5.6, -4.5, 0, 0)
    r.bay('W', -6.6, 2)
    r.bay('E', 2.4, 4)
    r.bay('W', 2.0, 1, mesh='SM_Bookcase_Oversize')      # the oversize case: the laborant's receipts (form c)
    r.bay('W', 3.4, 2)                   # (game core 2026-11-28, the director's re-cut: ~1,050 one-paragraph volumes a room, ~1,300 with slack; no stratum set, game core splits them)
    r.put('SM_HangingLamp', -3, 1, 4.6)
    r.light(-3, 1, 4.5, intensity=3.4, rng=13)
    r.bay('W', -4.6, 4)                  # (game core 2026-11-30, writing's re-cut at 23,174 volumes: quarto-heavy strata short; no stratum set, game core splits them)
    return r


def cipher_cabinet():
    r = Room('cipher-cabinet', 16, 14, 9, 'The Cipher Cabinet', floors=1)
    r.notes += ['writing: ~200 m2, a cabinet scaled up until the drawers are cupboards; here 16 x 14 (224 m2), 9 m tall.',
                'The drawer wall: 26 SM_DrawerCabinet_1m (wardrobe-sized drawers, brass letter plates) in two rows. '
                'The cipher wheel on the desk is SM_CipherWheel.']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, ('P', 4, dict(end='panel-door', door='scriptorium-cipher', to='scriptorium.press-door',
                                   lock='flag:cipher-card & flag:renown-4')), p, p])
    r.wall('N', [p, p, p, p])
    r.wall('W', [p, ('a', 4), p, ('p', 2)])                                   # the desk alcove
    r.wall('E', [p, p, p, ('p', 2)])
    for row, z in ((0, 0), (1, 2.25)):
        for i in range(13):
            x, y, yaw = r.at('N', -6.5 + i, 0, -T / 2)
            r.put('SM_DrawerCabinet_1m', x, y, z, yaw, note=f'drawer {1 + i + 13 * row} (SOCKET_Drawer, SOCKET_Letter)')
    r.box(1, -3, 5, 1, floor=None, open_sides='S')                                         # the inner cabinet, walk-in
    r.put('SM_VaultDoor', 2.4, -3.0, 0, 0, note="Jaladri's lock")
    for k, st in enumerate(('0', 'I', 'II')):
        r.bay('E', -6.6 + 3.6 * k, 3, stratum=st)
    r.bay('E', 4.2, 2, stratum='III')                                         # unbreakable-letters is III
    r.bay('W', 2.0, 1, mesh='SM_Bookcase_Oversize')      # the oversize case: the room's one cased work (form c)
    r.put('SM_ReadingDesk', -9.6, -1.0, 0, 90)
    r.put('SM_Chair', -9.0, -1.0, 0, -90, note='the chair nobody sits in')
    r.put('SM_CipherWheel', -9.6, -1.0, 0.8, 90, note='the cipher wheel (SOCKET_Inner, 26 steps)')
    r.light(-9.6, -1.0, 1.6, intensity=1.6, rng=5, note='desk alcove')
    for x in (-4, 4):
        r.put('SM_HangingLamp', x, -2, 6.0)
        r.light(x, -2, 5.9, intensity=3.4, rng=13)
    r.bay('S', 0.2, 1)                   # (game core 2026-11-30, writing's re-cut at 23,174 volumes: quarto-heavy strata short; no stratum set, game core splits them)
    r.bay('S', 1.2, 1)                   # (art's shelf_capacity.py on writing bc68a5e6, 2026-11-30: slack past game core's dry run; no stratum set)
    return r


def dream_gallery():
    r = Room('dream-gallery', 40, 12, 9, 'The Dream Gallery', floors=1)
    r.notes += ['writing: ~450 m2, a long curtained gallery; here 40 x 12 (480 m2), 9 m tall.',
                'STAND-INS: daybeds = SM_Cot in the six alcoves (alcove 3 holds the sleeping lock); curtains are SM_Curtain_4m; the twelve painted ceiling panels are the coffered cells down the room (the twelfth, '
                'blank, over the west end where its door opens).']
    r.floor('SM_Floor_Marble_4m')
    r.ceiling()
    p, a, l = ('p', 4), ('a', 4), ('l', 4)
    r.wall('N', [p, a, p, a, p, a, p, a, a, a])                               # six alcoves
    r.wall('S', [l, p, l, p, l, p, l, p, l, p])
    r.wall('E', [p, ('P', 4, dict(end='stair-door', door='longstair-dream', to='long-stair.landing-4-door', lock='flag:dream-open', cls='curtain')), p])
    r.wall('W', [p, ('P', 4, dict(end='twelfth-panel-door', door='dream-memory', to='memory-theatre.stage-door',
                                   lock='flag:panel-painted', cls='curtain')), p])
    for k, x in enumerate((-14, -6, 2, 10, 14, 18)):
        r.put('SM_Cot', x, 6.15 + 1.0, 0, 0, note=f'daybed, alcove {k + 1}' + (' (the sleeping lock)' if k == 2 else ''))
    for cx in (-14, -6, 2, 10, 14, 18):
        r.put('SM_Curtain_4m', cx, 5.8, 0, 0, note='alcove curtain (SOCKET_Draw)')
    r.put('SM_RegisterCase', 0, 0, 0, 0, note='the glass case')
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('S', -19.6 + 10 * k + (2 if k else 0), 2, stratum=st)
    r.bay('S', 0.9, 1, mesh='SM_Bookcase_Oversize')      # the oversize case: the room's one cased work (form c)
    for x in (-15, -5, 5, 15):
        r.put('SM_HangingLamp', x, 0, 6.5)
        r.light(x, 0, 6.4, intensity=1.8, rng=8)
    r.bay('N', -11.8, 3)                 # (art's shelf_capacity.py on writing bc68a5e6, 2026-11-30: slack past game core's dry run; no stratum set) between the first two alcoves
    return r


def memory_theatre():
    # (game core 2026-11-28: at 1.5 m steps a tier had 1.2 m under the deck above, so tiers 1-6 could not be walked.
    # Stepping them back stadium-style needs 10.5 m of a 16 m room, so they are spaced instead: 2.6 m apart, 2.44 m
    # under each deck, room for the keeper and for the 2.39 m locus doors. The room rises to 21 m and the clerestory
    # with it, so the window locus is still by the light.)
    TIER = 2.6
    r = Room('memory-theatre', 16, 16, 21, 'The Memory Theatre', floors=8)
    r.notes += ['writing: ~260 m2 across seven tiers, a round wooden theatre; here 16 x 16, horseshoe galleries on '
                'three walls at 2.6 m steps (2.6 ... 18.2 m), the stage on the south side, 21 m to the ceiling.',
                'Loci are SM_Door_D1 leaves set flat against each tier wall (painted doors); the empty locus is on tier 4, '
                'the window locus on tier 7 by the clerestory light.',
                'Tier access: fixed ladders (SM_Ladder_Fixed_2p6m), one a tier.']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(-2, 2)])
    p, c = ('p', 4), ('c', 4)
    r.wall('S', [('P', 4, dict(end='stage-door', door='dream-memory', to='dream-gallery.twelfth-panel-door', lock='flag:panel-painted', cls='curtain')),
                 p, p, p])
    r.wall('N', [p, ('c', 4, dict(z=12)), p, p])                             # the clerestory over tier 7 (window 18.6-20.4)
    r.wall('W', [p, p, p, p])
    r.wall('E', [p, p, p, p])
    for t in range(1, 8):
        z = TIER * t
        r.gallery('N', -8, 8, z, 1.5)
        r.gallery('W', -4, 4, z, 1.5)
        r.gallery('E', -4, 4, z, 1.5)
        for side, s in (('N', -4), ('N', 4), ('W', 0), ('E', 0)):
            if t == 4 and side == 'N' and s == 4:
                continue                                                      # the empty locus
            x, y, yaw = r.at(side, s, 0, -T / 2 - 0.05)
            r.put('SM_Door_D1', x - 0.6 * math.cos(math.radians(yaw)), y - 0.6 * math.sin(math.radians(yaw)), z, yaw,
                  note=f'locus, tier {t}' + (' (the window locus)' if t == 7 and side == 'N' and s == -4 else ''))
        r.put('SM_Ladder_Fixed_2p6m', 6.4, 8 - T / 2 - 1.5 - math.tan(math.radians(10)) * TIER, z - TIER, 0)
    for p_ in r.pieces:                     # tiers 2-7 bracketless: their brackets would hang through the loci below
        if p_['mesh'] == 'SM_Gallery_4m' and p_['pos'][2] > TIER + 0.1:
            p_['mesh'] = 'SM_Gallery_4m_NB'
    for x in (0, 4):
        r.put('SM_Mezzanine_4m', x, -6.0, 1.0)                                  # the stage (east of the stage door)
        r.put('SM_Railing_4m', x, -3.96, 1.0)
    for x in (-2.5, 6.5):
        r.put('SM_Screen_Lattice_2m', x, -5.0, 1.0, 90, note='the wings')
    # strata by case (game core 2026-11-28: Stratum 0 needs three cases' worth, packed spine-out by thickness): the west
    # bay is Stratum 0, the east cases I and II, and a back-to-back pair in the pit's north part III (its back free)
    r.bay('W', -7.6, 3, stratum='0')
    r.bay('W', -4.5, 1)                  # under the first tier (2.44 m clear) (game core 2026-11-28, the director's re-cut: ~1,050 one-paragraph volumes a room, ~1,300 with slack; no stratum set, game core splits them)
    r.bay('E', -7.6, 1, stratum='I')
    r.bay('E', -6.6, 1, stratum='II')
    r.bay('E', -5.55, 1, mesh='SM_Bookcase_Oversize')    # the oversize case: the room's one cased work (form c, 16 notebooks)
    r.bay('S', 0.5, 3, z=1.0)            # a backdrop of books on the stage's back wall, between the wings # (game core 2026-11-30, writing's re-cut at 23,174 volumes: quarto-heavy strata short; no stratum set, game core splits them)
    r.bay('S', -3.8, 1)                  # flanking the stage, west
    r.bay('S', 6.0, 1)                   # and east
    r.put('SM_Bookcase_Standard', 0.0, 3.98, 0, 180, stratum='III', note='the pit pair, facing the tiers (1.95 m clear)')
    r.put('SM_Bookcase_Standard', 0.0, 3.96, 0, 0, note='the pit pair, facing the stage: free capacity')
    r.cases['SM_Bookcase_Standard'] = r.cases.get('SM_Bookcase_Standard', 0) + 2
    r.light(0, -6, 4.0, kind='spot', colour='#FFE2B0', intensity=3.0, rng=10, note='stage light')
    r.light(-4, 7, 7 * TIER + 1.3, kind='window', colour='#E9E4D6', strength=1.2, note='tier 7, nearest the light')
    return r


ROOMS.update({'orrery': orrery, 'still-room': still_room, 'cipher-cabinet': cipher_cabinet,
              'dream-gallery': dream_gallery, 'memory-theatre': memory_theatre})


def counting_house():
    r = Room('counting-house', 20, 20, 6, 'The Counting House', floors=2)
    r.notes += ["writing: ~400 m2 over two floors (the counting floor and a clerks' gallery); here 20 x 20, 6 m, "
                "the clerks' gallery at 3 m along the north and west walls.",
                "The great balance is SM_GreatBalance. STAND-INS: clerks' high desks = SM_ScribeDesk on the gallery."]
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(-2, -2)])
    p = ('p', 4)
    r.wall('S', [('w', 2), ('p', 2)] * 5)
    r.wall('N', [p, p, p, p, p])
    r.wall('W', [p, ('P', 4, dict(end='ledger-door', door='chronicle-counting', to='chronicle-stacks.east-door',
                                   lock='flag:counting-open')), p, p, p])
    r.wall('E', [p, p, ('d', 4), p, p])                                       # the strongroom door
    # (game core 2026-11-28: from the stair head the keeper got 1.68 m at most. The north gallery's railing ran across
    # the landing's join, the landing stood 0.85 m off the west gallery behind its railing, and the two galleries
    # overlapped in the corner. Now the landing (x -7.85 to -3.85, y 3.85 to 7.85) sits edge to edge with both
    # galleries, the west gallery stops at the north one's inner edge, the stair head is open, and railings run along
    # exactly the open edges, as in the Reading Room.)
    gi = 10 - T / 2 - 2.0                                   # both galleries' inner edges: |x|, |y| 7.85
    r.gallery('N', -10, 10, 3, 2.0, rail=False)
    r.gallery('W', -0.15, 7.85, 3, 2.0, rail=False)          # y -0.15 to 7.85, meeting the north gallery
    r.put('SM_Stair_Grand_3m', -5.85, gi - 4.0 - 5.4, 0, 0)  # foot y -1.55; its head on the landing's south edge
    r.put('SM_Mezzanine_4m', -5.85, 5.85, 3)
    for py in (3.97, 7.73):                                  # posts under the landing's east corners
        r.put('SM_Post_3m', -3.97, py, 0)
    for k in range(3):                                       # the north gallery's inner edge, the landing to the east wall
        r.put('SM_Railing_4m', -3.85 + 2.0 + 4.0 * k, gi + 0.04, 3, 0)
    r.put('SM_Railing_1p7m', 9.0, gi + 0.04, 3, 0)
    r.put('SM_Railing_4m', -3.89, 5.85, 3, 90)               # the landing's east edge
    r.put('SM_Railing_0p75m', -7.475, 3.89, 3, 0)             # its south edge, either side of the stair head
    r.put('SM_Railing_0p75m', -4.225, 3.89, 3, 0)
    r.put('SM_Railing_4m', -(gi + 0.04), 1.85, 3, 90)         # the west gallery's inner edge, south of the landing
    r.put('SM_Railing_2m', -8.85, -0.11, 3, 0)                # and its south end
    r.bay('S', -7.5, 1, mesh='SM_Bookcase_Oversize')    # the oversize case: the room's cased work (letters-from-pingyao)
    for x in (-2.0, 7.6):                   # clear of the landing's join (x -7.85 to -3.85) and of the case runs on the
        r.put('SM_ScribeDesk', x, 8.2, 3, 180, note="clerk's high desk (stand-in)")   # gallery (game core's walk, 2026-11-28)
    # the strongroom: a walk-in box beyond the east wall, its door the vault door
    r.box(10.15, -4, 18.15, 4, open_sides='W')
    r.put('SM_VaultDoor', 10.3, 0.0, 0, -90, note='the strongroom door')
    r.put('SM_DocumentBox', 16.0, 0.0, 0.0, -90, note='the too-heavy ledger (counting-house H)')
    r.light(14.0, 0.0, 2.4, intensity=1.6, rng=6, note='strongroom lamp')
    # the scales bay (south-east), the counting tables down the middle
    r.put('SM_GreatBalance', 5.0, -6.0, 0, 0, note='the great balance, scales bay (SOCKET_PanL/R, SOCKET_Beam)')
    for x in (-5.0, 0.5):
        r.put('SM_LibraryTable_4m', x, -5.5, 0, 0, note='counting table')
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('N', -9.6 + 4.9 * k, 2, stratum=st)
    r.bay('N', -9.6, 4, z=3)
    r.bay('N', 1.4, 4, z=3)
    for x, y in ((-5, -5), (5, -5), (-5, 3), (5, 3)):
        r.put('SM_HangingLamp', x, y, 5.2)
        r.light(x, y, 5.1, intensity=3.4, rng=13)
    return r


def hearth_hall():
    r = Room('hearth-hall', 24, 20, 9, 'The Hearth Hall', floors=1)
    r.notes += ['writing: ~500 m2, a great hall round one huge hearth; here 24 x 20 (480 m2), 9 m, the hearth on the '
                'north wall, the kitchen and buttery as rooms off the east wall.',
                'The hearth is SM_Hearth_Great (4 m, chimney breast to 6 m). The festival table = four SM_LibraryTable_4m end to end.']
    r.floor('SM_Floor_Stone_4m')
    r.ceiling(skylights=[(-6, -6), (6, -6)])
    p, c = ('p', 4), ('c', 4)
    r.wall('N', [p, ('P', 4, dict(end='hearth-alcove-door', door='hearth-chapel', to='chapel-of-rites.west-porch',
                                   lock='flag:chapel-open')), ('pl', 4), ('pl', 4), p, p])
    r.wall('S', [p, c, p, c, p, c])
    r.wall('W', [p, p, p, p, p])
    r.wall('E', [p, ('d', 4), p, ('d', 4), p])                                 # kitchen, buttery
    r.put('SM_Hearth_Great', 0.0, 9.85, 0, 0, note='the great hearth (SOCKET_Fire: lay it, E puzzle; SOCKET_Hob)')
    r.light(0.0, 9.0, 1.2, intensity=3.2, colour='#FF8A3D', rng=14, flicker=0.3, note='the hearth (unlit until laid: E puzzle)')
    for x in (-6.0, -2.0, 2.0, 6.0):
        r.put('SM_LibraryTable_4m', x, -1.0, 0, 0, note='the festival table')
        for dy, yaw in ((-1.7, 0), (-0.3, 180)):
            r.put('SM_Chair', x, -1.0 + dy, 0, yaw)
    # kitchen (with the door to the Chronicle Stacks) and buttery, off the east wall
    r.box(12.15, -8, 20.15, 0, open_sides='WE')
    r.put('SM_Wall_Portal_P1_4m', 20.15, -6.0, 0, -90)
    r.put('SM_Wall_Plaster_4m_3', 20.15, -2.0, 0, -90)
    r.portals.append(dict(id='hearth-hall.kitchen-door', door='chronicle-hearth', to='chronicle-stacks.north-door',
                          lock='flag:hearth-open', pos=[20.15, -6.0, 0], yaw=-90, spawn=[18.4, -6.0, 0], spawn_m=1.6,
                          note='in the kitchen'))
    r.put('SM_Workbench', 16.0, -7.0, 0, 0, note='kitchen table')
    r.put('SM_OilJar', 17.0, -7.0, 0.9)
    r.box(12.15, 0, 20.15, 8, open_sides='W')
    r.put('SM_ThreadCabinet', 19.6, 4.0, 0, -90, note='buttery shelves (stand-in)')
    r.light(16.0, -4.0, 2.4, intensity=1.8, rng=6, note='kitchen')
    r.light(16.0, 4.0, 2.4, intensity=1.4, rng=6, note='buttery')
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('W', -9.6 + 4.9 * k, 2, stratum=st)
    r.bay('W', 7.8, 1)                   # (game core 2026-11-28, the director's re-cut: ~1,050 one-paragraph volumes a room, ~1,300 with slack; no stratum set, game core splits them)
    for x, y in ((-6, -5), (6, -5), (-6, 4), (6, 4)):
        r.put('SM_HangingLamp', x, y, 6.5)
        r.light(x, y, 6.4, intensity=3.4, rng=13)
    r.bay('W', -7.6, 2)                  # (art's shelf_capacity.py on writing bc68a5e6, 2026-11-30: slack past game core's dry run; no stratum set)
    r.bay('W', -2.7, 2)
    r.bay('W', 2.2, 1)
    return r


def lens_room():
    r = Room('lens-room', 16, 16, 6, 'The Lens Room', floors=1)
    r.notes += ['writing: ~240 m2; here 16 x 16 (256 m2), 6 m. The dark room is a box off the east wall that the '
                'bench lines up on.',
                'STAND-INS: the grinding bench = SM_Workbench + two SM_LibraryTable_4m; lenses are SM_LensStand; the lens store = SM_ThreadCabinet.']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, ('P', 4, dict(end='bench-door', door='orrery-lens', to='orrery.dome-stair', lock='flag:lens-open')), p, p])
    r.wall('N', [('w', 2), ('p', 2)] * 4)
    r.wall('W', [p, p, p, p])
    r.wall('E', [p, ('d', 4), p, p])                                           # the dark room
    r.put('SM_Workbench', -5.0, -2.0, 0, 90, note='the grinding bench')
    for x in (-1.0, 3.0):
        r.put('SM_LibraryTable_4m', x, -2.0, 0, 0, note='the lens bench: lenses align east toward the dark room wall')
    for x in (-2.4, 0.0, 2.4, 4.6):
        r.put('SM_LensStand', x, -2.0, 0.78, 90, note='a lens on the bench (SOCKET_Lens tilts)')
    r.box(8.15, -4, 12.15, 0, open_sides='W')
    r.marker('lens-room.projection-wall', 11.95, -2.0, 1.6, 90,
             'where the aligned lenses throw the word (the dark room east wall)')
    for y in (2.0, 4.0):
        r.put('SM_ThreadCabinet', -7.4, y, 0, 90, note='the lens store (stand-in)')
    # strata by case, sized to writing 5b27daa's 224 volumes as game core packs them (spine-out by thickness): 0 three
    # cases, I one, II two on the west wall (north of them the lens store), III two on the east wall's south panel,
    # and the oversize case for the cased work (the spectacle-pedlar's letters) on the east wall north of the dark room
    r.bay('W', -7.6, 3, stratum='0')
    r.bay('W', -4.5, 1, stratum='I')
    r.bay('W', -3.4, 2, stratum='II')
    r.bay('E', -7.6, 2, stratum='III')
    r.bay('E', 1.0, 1, mesh='SM_Bookcase_Oversize')
    r.bay('S', 4.4, 1)                                                         # Quist's still books, set apart (H)
    for x, y in ((-4, 3), (4, 3)):
        r.put('SM_HangingLamp', x, y, 4.6)
        r.light(x, y, 4.5, intensity=3.4, rng=13)
    r.bay('E', -5.6, 3)                  # (game core 2026-11-30, writing's re-cut at 23,174 volumes: quarto-heavy strata short; no stratum set, game core splits them)
    return r


def automaton_workshop():
    r = Room('automaton-workshop', 24, 18, 6, 'The Automaton Workshop', floors=2)
    r.notes += ['writing: ~450 m2 over two floors (the assembly floor and a gear gallery); here 24 x 18 (432 m2), 6 m, '
                'the gear gallery an 8 x 8 m deck at 3 m in the middle, the Returns-door model under it.',
                'The Returns-door model is SM_ReturnsDoorModel on a table; the clocks wall is SM_ClockFace_Wall; STAND-IN: the clockwork reader = SM_ReadingDesk + SM_Chair.']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(-8, 6), (8, 6)])
    p = ('p', 4)
    r.wall('W', [p, p, p, ('P', 4, dict(end='gear-door', door='orrery-automaton', to='orrery.clock-door', lock='flag:wound-key')),
                 ('p', 2)])                                                     # north of the stair foot
    r.wall('E', [p, p, p, p, ('p', 2)])
    r.wall('N', [('w', 2), ('p', 2)] * 6)
    r.wall('S', [p] * 6)
    for x, y in ((-2, -2), (2, -2), (-2, 2), (2, 2)):
        r.put('SM_Mezzanine_4m', x, y, 3, note='the gear gallery')
    for x, y in ((-3.88, -3.88), (3.88, -3.88), (-3.88, 3.88), (3.88, 3.88)):
        r.put('SM_Post_3m', x, y, 0)
    for x, y, yaw in ((-2, 3.96, 0), (2, 3.96, 0), (-2, -3.96, 0), (2, -3.96, 0), (3.96, -2, 90), (3.96, 2, 90), (-3.96, 2, 90)):
        r.put('SM_Railing_4m', x, y, 3, yaw)
    r.put('SM_Stair_Grand_3m', -9.4, -2.0, 0, -90)                              # climbs east onto the deck's west edge
    r.put('SM_LibraryTable_4m', 0.0, 0.0, 0, 0, note='the model table, under the gear gallery')
    r.put('SM_ReturnsDoorModel', 0.0, 0.0, 0.78, 0, note='the cutaway model of the Returns door (H); its card at SOCKET_Card')
    r.put('SM_ReadingDesk', 8.0, -5.5, 0, 0, note="Mekhitar's clockwork reader (stand-in, E puzzle)")
    r.put('SM_Chair', 8.0, -6.3, 0, 0)
    for y in (-6.0, -3.0, 0.0, 3.0, 6.0):
        r.put('SM_ClockFace_Wall', 11.85, y, 2.2, -90, note='a clock on the clocks wall (SOCKET_HourHand/MinuteHand)')
    for x in (-7.0, 7.0):
        r.put('SM_Workbench', x, 5.5, 0, 0, note='assembly bay')
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('S', -11.6 + 5.5 * k, 2, stratum=st)
    r.bay('S', 9.0, 1)                   # (game core 2026-11-28, the director's re-cut: ~1,050 one-paragraph volumes a room, ~1,300 with slack; no stratum set, game core splits them)
    for x, y in ((-7, -3), (7, -3), (-7, 3), (7, 3)):
        r.put('SM_HangingLamp', x, y, 5.2)
        r.light(x, y, 5.1, intensity=3.4, rng=13)
    r.light(0, 0, 2.6, intensity=2.0, rng=6, note='under the gear gallery, on the model')
    r.bay('W', -8.4, 2)                  # (game core 2026-11-30, writing bc68a5e6 at 32,455 volumes: its dry run's gaps; no stratum set, game core splits them)
    return r


def chapel_of_rites():
    r = Room('chapel-of-rites', 30, 20, 9, 'The Chapel of Rites', floors=1)
    r.notes += ['writing: ~600 m2, a nave of shelving with side chapels, one per section of Class 2; here 30 x 20, 9 m, '
                'ten side chapels (A2 alcoves, five a side) for 2.0-2.9, west to east.',
                'The memorial candles: eleven lit stands by the bell door (one per surviving register), then the long '
                'unlit row along the north wall, longer than the chapel is wide.',
                'Tablets and rolls go to the Tablet Vault (no oversize bays here).']
    r.floor('SM_Floor_Stone_4m')
    r.ceiling()
    a, l = ('a', 4), ('l', 4)
    r.wall('N', [a, a, l, a, a, l, a, ('p', 2)])
    r.wall('S', [a, a, l, a, a, l, a, ('p', 2)])
    r.wall('W', [('p', 4), ('P', 4, dict(end='west-porch', door='hearth-chapel', to='hearth-hall.hearth-alcove-door',
                                          lock='flag:chapel-open')), ('p', 4), ('p', 4), ('p', 4)])
    r.wall('E', [('p', 4), ('p', 4), ('P', 4, dict(end='bell-door', door='chapel-music', to='music-room.south-door',
                                                    lock='flag:tuning-fork')), ('p', 4), ('p', 4)])
    alc = []
    for side in ('S', 'N'):
        s = -15
        for kind in ('a', 'a', 'l', 'a', 'a', 'l', 'a'):
            if kind == 'a':
                alc.append((side, s + 2))
            s += 4
    alc = sorted(alc, key=lambda t: (t[1], t[0] != 'S'))[:10]
    for i, (side, s) in enumerate(alc):
        x, y, yaw = r.at(side, s, 0, T / 2 + 1.0)
        r.put('SM_Lectern', x, y, 0, yaw + 180,
              note=f'side chapel for 2.{i}' + (' - the shrine, by the west porch' if i == 0 else ''))
    # the nave: two runs of stacks either side of the aisle
    for y in (-4.5, 4.5):
        r.row(-10, y, 8, yaw=0)
    for k in range(11):
        r.put('SM_CandleStand', 12.0 + 0.6 * (k % 4), -3.0 + 0.6 * (k // 4), 0, note='memorial candle, lit')
    r.light(13.0, -2.4, 1.6, intensity=1.6, rng=6, colour='#FFB347', flicker=0.25, note='the lit memorial candles')
    for k in range(28):
        r.put('SM_CandleStand', -13.5 + k, 7.6, 0, note='memorial candle, unlit (the long row)')
    for x in (-10, 0, 10):
        r.put('SM_HangingLamp', x, 0, 6.5)
        r.light(x, 0, 6.4, intensity=3.4, rng=13)
    return r


ROOMS.update({'counting-house': counting_house, 'hearth-hall': hearth_hall, 'lens-room': lens_room,
              'automaton-workshop': automaton_workshop, 'chapel-of-rites': chapel_of_rites})


# ======================================================= the Closed Stacks ==
# rooms.md 25-27, 29 and art/concepts/closed_stacks/lookdev.json. design ruling 2026-11-27 (writing 559bb4e): no anterooms.
# Each Stack's iron door (the Lodestone's filings door) opens straight into its hall through the south wall, and
# handling is by spell (Douse, Levitate, Fasten, Quell): no ward niche holds a key. Decals, particles and the
# Environment are written into the layout for game core (decals: project/assets/decal_variants.json; particles:
# ParticleEmitter fields on top of the named editor preset).
def stack_door(end, door, to, lock):
    """The south wall's middle segment: the Stack's iron portal, straight into the hall."""
    return ('P', 4, dict(end=end, door=door, to=to, lock=lock, cls='iron'))


def ash_stack():
    r = Room('ash-stack', 20, 20, 6, 'The Ash Stack', floors=1)
    r.notes += ['writing: ~400 m2; here 20 x 20, 6 m. The iron door opens straight into the hall (no anteroom).',
                'Two salt-kerbed trenches of embers run east-west with the stacks standing over them (charred hoods on '
                'standard bays); the north end is the cooling floor (salt bins). No windows: the light is the trenches.']
    r.env = dict(ambient=0.15, tint='#5A2418', fog='warm, thin', on_solved=dict(ambient=0.3, tint='#FFFFFF', trench_intensity=0.8))
    r.floor('SM_Floor_Stone_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, p, stack_door('iron-door', 'cellar-ash', 'cellar-archive.iron-door-1', 'flag:ash-open'), p, p])
    r.wall('N', [p] * 5)
    r.wall('W', [p] * 5)
    r.wall('E', [p] * 5)
    # the door bay: an empty tong rack (dressing: whatever hung there is gone) and a bin of coarse salt
    r.put('SM_WardNiche', -3.0, -10.0 + T / 2, 0, 180, note='the empty tong rack, just inside the iron door (dressing only)')
    r.put('SM_SaltBin', 3.0, -9.0, 0, 0, note="the door bay's bin of coarse salt")
    for ty in (-4.0, 2.0):
        for x in (-6.0, -2.0, 2.0, 6.0):
            r.put('SM_AshTrench_4m', x, ty, 0, 0)
        for x in (-6.0, -2.0, 2.0, 6.0):
            r.light(x, ty, 0.3, colour='#FF5A1F', intensity=2.5, rng=6, flicker=0.35, note='trench embers')
        for sy in (-1, 1):
            for x in (-5.0, -3.0, -1.0, 1.0, 3.0, 5.0):       # every room 200+ (design ruling, 2026-11-28): the trench's length
                yaw = 0 if sy < 0 else 180
                y = ty + sy * 0.9
                r.put('SM_Bookcase_Standard', x, y, 0, yaw + 180, stratum='IV')
                r.put('SM_StackHood_Charred', x, y, 0, yaw + 180)
                r.cases['SM_Bookcase_Standard'] = r.cases.get('SM_Bookcase_Standard', 0) + 1
        r.particles.append(dict(preset='Embers', pos=[0, ty, 0.2], extent=8.0, note='along the trench',
                                fields=dict(rate=50, col_r=1.0, col_g=0.35, col_b=0.12, col_end_r=0.9, col_end_g=0.2, col_end_b=0.05)))
        r.decal('salt_line', 0, ty - 0.55, 0, 0, [16.0, 0.12], note='the salt kerb that banks the heat (E puzzle)')
    for x in (-6.0, 0.0, 6.0):
        r.put('SM_SaltBin', x, 7.6, 0, 0, note='the cooling floor')
    r.particles.append(dict(preset='Dust Motes', pos=[0, 0, 2.5], extent=9.0, note='drifting ash',
                            fields=dict(rate=30, gravity=0.02, col_r=0.55, col_g=0.52, col_b=0.5, col_end_r=0.55, col_end_g=0.52, col_end_b=0.5)))
    r.decal('ash_drift', 0, -9.7, 0, 0, [0.3, 0.1], note='under the door, the shape of a name slip (H puzzle)')
    for x, y in ((-8.6, 6.0), (8.6, -6.0), (-8.6, -7.0)):
        r.decal('soot_bloom', x, y, 1.2, 90 if x < 0 else -90, [1.0, 1.4], on='wall')
    for x, y in ((-4.0, 5.0), (5.0, -1.0), (0.0, 8.0)):
        r.decal('scorch_crescent', x, y, 0, 0, [0.6, 0.6])
    return r


def lead_stack():
    r = Room('lead-stack', 20, 20, 6, 'The Lead Stack', floors=1)
    r.notes += ['writing: ~400 m2; here 20 x 20, 6 m (the iron door straight into the hall). Sixteen bowed ledger bays (2 m, five shelves of '
                'five lead ledgers lying flat: 400 slots) stand back to back in two runs over bowed floor cells.',
                'The Clerk\'s Release lies on the clerk\'s desk just inside the iron door (Levitate is a spell; no prop ward).',
                'One high window on the west wall; no flicker anywhere.']
    r.env = dict(ambient=0.25, tint='#C8D4E0', on_solved=dict(ambient=0.35, floor='SM_Floor_Stone_4m (the floor un-bows)'))
    bowed = [(x, y) for x in (-4, 0, 4) for y in (-4, 4)]
    r.floor('SM_Floor_Stone_4m', skip=bowed)
    for x, y in bowed:
        r.put('SM_Floor_Bowed_4m', x, y, 0, note='bowed (swap for SM_Floor_Stone_4m when solved)')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, p, stack_door('iron-door', 'cellar-lead', 'cellar-archive.iron-door-2', 'flag:lead-open'), p, p])
    r.wall('N', [p] * 5)
    r.wall('W', [p, p, ('w', 2), ('p', 2), p, p])
    r.wall('E', [p] * 5)
    yc = -7.4                                           # the clerk's desk, just inside the iron door
    r.put('SM_ScribeDesk', 3.2, yc, 0, -90, note="the clerk's desk (lead-stack.clerks-desk)")
    r.put('SM_BayLamp_Shaded', 3.5, yc + 1.1, 0)
    r.light(3.5, yc + 1.1, 1.46, intensity=2.0, rng=4, colour='#FFB347', flicker=0, note="the clerk's reading lamp")
    r.marker('lead-stack.clerks-release', 3.2, yc, 1.05, -90, "the Clerk's Release, signed at the desk (E puzzle)")
    for y, yaw in ((-4.0, 0), (4.0, 0)):
        for x in (-5.0, -3.0, -1.0, 1.0, 3.0, 5.0):       # every room 200+: the runs over all the bowed cells
            for side in (0, 180):
                dy = -0.02 if side == 0 else 0.02
                r.put('SM_LedgerBay_Bowed', x, y + dy, 0, side)
            r.decal('floor_strain', x, y, 0, 0, [3.0, 3.0])
    # wall runs of ledger bays, 2 m each (game core 2026-11-28, the director's re-cut: ~1,050 ledgers a room, ~1,300 with slack):
    # the north and east walls whole, the west either side of the high window, the south either side of the iron door
    # and clear of the clerk's desk; 31 more bays, 55 in all
    walls = {'N': (-8, -6, -4, -2, 0, 2, 4, 6, 8), 'E': (-8, -6, -4, -2, 0, 2, 4, 6, 8),
             'W': (-8, -6, -4, 2, 4, 6, 8), 'S': (-8, -6, -4, 4, 6, 8)}
    for side, ss in walls.items():
        for s_ in ss:
            x, y, yaw = r.at(side, s_, 0, -T / 2 - WALL_GAP)
            r.put('SM_LedgerBay_Bowed', x, y, 0, yaw, note='a wall run of ledger bays')
    r.cases['SM_LedgerBay_Bowed'] = 24 + sum(len(v) for v in walls.values())
    for x, y in ((-7.0, 7.5), (7.0, -2.0), (-7.5, -6.0)):
        r.put('SM_LedgerStack', x, y, 0, 15)
    r.put('SM_LedgerStack', 6.5, 7.5, 0, 0, note='the Survey entry for the Margin: a blank page (H)')
    for L in r.lights:
        if L.get('kind') == 'window':
            L.update(colour='#C8D4E0', strength=1.4, flicker=0, note='the one high window')
    for x, y in ((-5, 0), (5, 0)):
        r.put('SM_HangingLamp', x, y, 5.2)
        r.light(x, y, 5.1, intensity=2.6, rng=11, flicker=0)
    r.particles.append(dict(preset='Dust Motes', pos=[0, 0, 3.0], extent=9.0, note='dust that falls straight down and stays',
                            fields=dict(rate=8, gravity=0.06, drag=0.9, turbulence=0.0, speed=0.0)))
    for x, y in ((-8.0, -8.0), (8.0, 8.0), (0.0, 0.0), (8.0, -7.0)):
        r.decal('dust_patch', x, y, 0, 0, [2.0, 2.0])
    r.decal('water_tide', 9.8, 5.0, 0.4, -90, [1.0, 0.5], on='wall')
    return r


def loop_stack():
    r = Room('loop-stack', 20, 20, 6, 'The Loop Stack', floors=1)
    r.notes += ['writing: ~400 m2, capacity ~600 and growing; here 20 x 20, 6 m (the iron door straight into the hall).',
                'Five W2 windows on the north wall: snow on four sills, the third (x = 0) bare (H puzzle). Diary stacks '
                'in frost-hooded bays; a writing desk with candles. On S the window light warms and the snow fades.']
    r.env = dict(ambient=0.3, tint='#8A96A3', on_solved=dict(window_colour='#FFE2B0', snow='fade out (1817, one minute)'))
    r.floor('SM_Floor_Planks_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, p, stack_door('iron-door', 'cellar-loop', 'cellar-archive.iron-door-3', 'flag:loop-open'), p, p])
    r.wall('N', [('w', 2), ('p', 2)] * 5)
    r.wall('W', [p] * 5)
    r.wall('E', [p] * 5)
    for L in r.lights:
        if L.get('kind') == 'window':
            L.update(colour='#DDE6F0', strength=1.2)
    r.put('SM_RibbonStand', -2.6, -9.2, 0, 0, note='the bare ribbon hook just inside the iron door (dressing only)')
    for k, x in enumerate((-9.0, -5.0, -1.0, 3.0, 7.0)):
        if x == -1.0:
            r.marker('loop-stack.bare-sill', x, 9.6, 0.9, 0, 'the one window without snow (H puzzle)')
            continue
        r.put('SM_SnowSill_W2', x, 10.0, 0, 0)
        r.decal('snow_sill', x, 9.75, 0.9, 0, [1.2, 0.3], on='wall')
        r.decal('frost_rime', x, 9.84, 2.2, 0, [1.2, 1.2], on='wall')
    for y in (-3.0, 2.0):                                # every room 200+: eight bays a row, the same bay again and again
        r.row(-4, y, 8, yaw=0)
        for i in range(8):
            for side, dy in ((0, 0.0), (180, 0.02)):
                r.put('SM_StackHood_Frost', -4 + 0.5 + i, y + dy, 0, side)
    r.put('SM_ReadingDesk', 6.5, -6.0, 0, 0, note='the diary desk (the New Year page, E puzzle)')
    r.put('SM_Chair', 6.5, -6.8, 0, 0)
    for x in (6.0, 7.0):
        r.put('SM_CandleStand', x, -5.4, 0)
        r.light(x, -5.4, 1.4, intensity=3.0, rng=6, colour='#FFB347', flicker=0.25, note='desk candle')
        r.particles.append(dict(preset='Candle Smoke', pos=[x, -5.4, 1.45], note='at the desk candle'))
    r.particles.append(dict(preset='Dust Motes', pos=[0, 8.0, 2.5], extent=9.0, note='indoor snow near the windows',
                            fields=dict(rate=35, gravity=0.12, drag=0.9, turbulence=0.1, size=0.02, size_end=0.02,
                                        col_r=0.93, col_g=0.95, col_b=0.96, col_end_r=0.93, col_end_g=0.95, col_end_b=0.96)))
    r.decal('water_tide', -3.0, -2.6, 0.6, 180, [1.0, 0.5], on='case', note='melt on a shelf')
    for x, y in ((-5, -6), (5, 0)):
        r.put('SM_HangingLamp', x, y, 5.2)
        r.light(x, y, 5.1, intensity=2.4, rng=11, flicker=0.1)
    return r


def lodestone_stack():
    r = Room('lodestone-stack', 16, 22, 6, 'The Lodestone Stack', floors=1)
    r.notes += ['writing: ~350 m2; here 16 x 22 (352 m2), 6 m; the filings door straight into the hall. The compass floor fills the middle; four '
                'hooded stacks stand on its points in the Directed Order, each with its own steady shaded lamp.',
                "The Commissioner's desk stands just inside the door, the Minority Report on it (the dead chain is cut).",
                'Almost no dust; Magic Wisps drift toward the books.']
    r.env = dict(ambient=0.3, tint='#8FA3BF', flicker=0, undo_glow=dict(colour='#E8C872', strength=0.6, seconds=30),
                 on_solved=dict(ambient_tint='#FFFFFF', hum='stops'))
    r.floor('SM_Floor_Stone_4m', skip=[(-2, -1), (2, -1), (-2, 3), (2, 3)])
    r.put('SM_CompassFloor_8m', 0, 1.0, 0, 0)
    r.light(0, 1.0, 3.2, colour='#8FA3BF', intensity=1.6, rng=7, flicker=0, note='cool, even light on the compass rose')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, ('p', 2), stack_door('filings-door', 'tablets-lodestone', 'tablet-vault.filings-door', 'flag:filings-door'),
                 ('p', 2), p])
    r.wall('N', [p] * 4)
    r.wall('W', [p] * 5 + [('p', 2)])
    r.wall('E', [p] * 5 + [('p', 2)])
    dy = -11.0 + 1.8                                     # the Commissioner's desk, just inside the filings door
    r.put('SM_ReadingDesk', 3.0, dy, 0, -90, note="the Commissioner's desk (lodestone-stack.desk)")
    r.put('SM_Chair', 3.7, dy, 0, -90)
    r.marker('lodestone-stack.desk', 3.0, dy, 0.78, -90, "the Commissioner's desk: what quiets them lies on it")
    r.marker('lodestone-stack.minority-report', 3.0, dy, 0.8, -90, "the Commissioner's Minority Report, on the desk")
    for (x, y, yaw) in ((0, 6.6, 0), (5.6, 1.0, -90), (-5.6, 1.0, 90), (0, -4.6, 180)):    # fronts face the rose
        for k in (-3, -1, 1, 3):                         # every room 200+: four hooded cases on each point
            dx, dy = rot(yaw, 0.5 * k, 0)
            r.put('SM_Bookcase_Standard', x + dx, y + dy, 0, yaw, stratum='IV')
            r.put('SM_StackHood_Lodestone', x + dx, y + dy, 0, yaw)
        r.cases['SM_Bookcase_Standard'] = r.cases.get('SM_Bookcase_Standard', 0) + 4
        lx, ly = rot(yaw, 2.6, -0.6)
        r.put('SM_BayLamp_Shaded', x + lx, y + ly, 0)
        r.light(x + lx, y + ly, 1.46, intensity=1.6, rng=4, colour='#FFB347', flicker=0, note='bay lamp, too steady')
        fx, fy = rot(yaw, 0, -0.8)
        r.decal('filings_fern', x + fx, y + fy, 0, yaw, [1.6, 1.0], note='spines toward the fern base')
        r.particles.append(dict(preset='Magic Wisps', pos=[x, y, 1.2], note='drifting toward the stack',
                                fields=dict(rate=6, speed=0.15, col_r=0.56, col_g=0.64, col_b=0.75, col_end_r=0.56, col_end_g=0.64, col_end_b=0.75)))
    for x, y in ((-5, 8), (5, -6)):
        r.put('SM_HangingLamp', x, y, 5.2)
        r.light(x, y, 5.1, intensity=2.0, rng=10, flicker=0)
    return r


ROOMS.update({'ash-stack': ash_stack, 'lead-stack': lead_stack, 'loop-stack': loop_stack, 'lodestone-stack': lodestone_stack})


# ============================================== rooms 19-24, 28, 30, 31 ==
def iron_portal(r, x, y, yaw, end, door, to, lock, note=''):
    """A P1 portal with the Closed Stacks' iron leaves, free-standing in a wall line."""
    r.put('SM_Wall_Portal_P1_4m', x, y, 0, yaw)
    for mesh, lx in (('SM_IronDoor_Leaf_L', -1.2), ('SM_IronDoor_Leaf_R', 1.2)):
        dx, dy = rot(yaw, lx, -0.19)
        r.put(mesh, x + dx, y + dy, 0, yaw)
    r.put('SM_Portal_Threshold', x, y, 0, yaw)
    sx, sy = rot(yaw, 0, -1.75)
    r.portals.append(dict(id=f'{r.id}.{end}', door=door, to=to, lock=lock, pos=[round(x, 3), round(y, 3), 0], yaw=yaw,
                          spawn=[round(x + sx, 3), round(y + sy, 3), 0], spawn_m=1.6, note=note, door_class='iron'))


def music_room():
    r = Room('music-room', 20, 20, 9, 'The Music Room', floors=1)
    r.notes += ['writing: ~400 m2; here 20 x 20, 9 m. The bell frame at the north end, the recital floor in the middle, '
                'the instrument store off the west wall, the gramophone nook an alcove on the east wall.',
                'The bell frame and the drowned bell are SM_BellFrame + SM_Bell_Drowned; the gramophone SM_Gramophone.']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(0, 2)])
    p, c = ('p', 4), ('c', 4)
    r.wall('S', [p, ('P', 4, dict(end='south-door', door='chapel-music', to='chapel-of-rites.bell-door', lock='flag:tuning-fork')), p, c, p])
    r.wall('N', [p, c, p, c, p])
    r.wall('W', [p, ('d', 4), p, p, p])
    r.wall('E', [p, ('P', 4, dict(end='green-room-door', door='music-theatre', to='little-theatre.wings', lock='flag:theatre-open')),
                 p, ('a', 4), p])
    r.put('SM_BellFrame', 0.0, 7.0, 0, 0, note='the bell frame')
    r.put('SM_Bell_Drowned', 0.0, 7.0, 4.2, 0, note='the drowned bell (SOCKET_Clapper)')
    r.marker('music-room.bell-frame', 0.0, 7.0, 4.5, 180, "the drowned bell's peal (E puzzle)")
    for row in range(3):
        for k in range(6):
            r.put('SM_Chair', -3.75 + 1.5 * k, -1.0 - 1.4 * row, 0, 0, note='recital floor')
    r.put('SM_ReadingDesk', 8.6, 4.0, 0, -90, note='the gramophone nook (alcove)')
    r.put('SM_ArmChair', 7.8, 3.0, 0, -120)
    r.put('SM_Gramophone', 8.6, 4.0, 0.78, -90)
    r.marker('music-room.gramophone', 8.6, 4.0, 1.0, -90, 'the record: "the one I play when the house is too quiet" (H)')
    r.box(-18.15, -6, -10.15, -2, open_sides='E')
    r.put('SM_ThreadCabinet', -17.6, -4.0, 0, 90, note='the instrument store (stand-in)')
    # strata by case, sized to writing da5f17d's 220 volumes: stratum 0 (4.3 m of books) two cases, I, II, III one each
    r.bay('W', 1.4, 2, stratum='0')
    for k, st in enumerate(('I', 'II', 'III')):
        r.bay('W', 3.5 + 1.1 * k, 1, stratum=st)
    r.bay('W', -9.5, 3)                  # (game core 2026-11-28, the director's re-cut: ~1,050 one-paragraph volumes a room, ~1,300 with slack; no stratum set, game core splits them)
    r.bay('W', 7.0, 1)
    for x, y in ((-5, 3), (5, 3), (-5, -6), (5, -6)):
        r.put('SM_HangingLamp', x, y, 6.5)
        r.light(x, y, 6.4, intensity=3.4, rng=13)
    r.bay('S', -1.8, 3)                  # (game core 2026-11-30, writing bc68a5e6 at 32,455 volumes: its dry run's gaps; no stratum set, game core splits them) south wall between the door and the alcove
    return r


def little_theatre():
    r = Room('little-theatre', 24, 20, 9, 'The Little Theatre', floors=1)
    r.notes += ['writing: ~450 m2; here 24 x 20 (480 m2), 9 m. The stage (a 1 m deck) across the north end with its '
                'proscenium, the auditorium to the south, the portrait corridor a long room off the west wall, the green '
                'room off the east wall where the wings door is.',
                'The backdrop (a lighthouse at dusk) is SM_Backdrop_8m on the stage, painted by art/tools/prop_textures.py.']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, p, ('D', 4), p, p, p])
    r.wall('N', [p] * 6)
    r.wall('W', [p, ('d', 4), p, p, p])
    r.wall('E', [p, ('d', 4), p, ('P', 4, dict(end='wings', door='music-theatre', to='music-room.green-room-door', lock='flag:theatre-open')), p])
    for x in (-8, -4, 0, 4, 8):
        r.put('SM_Mezzanine_4m', x, 8.0, 1.0, note='the stage')
    for x in (-6.0, -2.0, 2.0, 6.0):
        r.put('SM_Column_6m', x, 5.8, 0)
    for x in (-7.8, 7.8):
        r.put('SM_Screen_Lattice_2m', x, 7.0, 1.0, 90, note='the wings')
    r.put('SM_Arch_Span_4m', -4.0, 5.8, 0, 0, note='proscenium (with the span east)')
    r.put('SM_Arch_Span_4m', 0.0, 5.8, 0, 0)
    r.put('SM_Arch_Span_4m', 4.0, 5.8, 0, 0)
    r.put('SM_Backdrop_8m', 0.0, 9.6, 1.0, 0, note='the painted backdrop (SOCKET_Reveal)')
    r.marker('little-theatre.backdrop', 0.0, 9.5, 3.5, 180, 'the painted backdrop: a lighthouse at dusk (shown when the footlights light, S)')
    for k in range(9):
        x = -6.0 + 1.5 * k
        r.put('SM_Candle', x, 6.1, 1.0, note='footlight')
        r.light(x, 6.1, 1.2, intensity=0.8, rng=3, colour='#FFB347', kindle=True, note='footlight (dark until lit)')
    for row in range(5):
        for k in range(10):
            r.put('SM_Chair', -6.75 + 1.5 * k, 1.0 - 1.4 * row, 0, 0, note='auditorium')
    r.box(-20.15, -6, -12.15, 2, open_sides='E')
    for y in (-5.0, -3.0, -1.0, 1.0):
        r.put('SM_PortraitFrame', -20.0, y, 1.5, -90, note="portrait of a keeper whose register survives (Flett's: pencil, no face)")
    r.box(12.15, -6, 16.15, -2, open_sides='W')
    r.put('SM_ArmChair', 14.0, -4.0, 0, 180, note='the green room')
    # strata by case, sized to writing 0bdb8b2's 224 volumes: stratum 0 (4.7 m of books) two cases, I, II, III one each
    r.bay('S', 1.4, 2, stratum='0')
    for k, st in enumerate(('I', 'II', 'III')):
        r.bay('S', 3.5 + 1.1 * k, 1, stratum=st)
    r.bay('S', -11.6, 4)                 # west of the great door, behind the auditorium (game core 2026-11-28, the director's re-cut: ~1,050 one-paragraph volumes a room, ~1,300 with slack; no stratum set, game core splits them)
    for x, y in ((-6, -3), (6, -3)):
        r.put('SM_HangingLamp', x, y, 6.5)
        r.light(x, y, 6.4, intensity=2.8, rng=12)
    r.light(0, 4.0, 5.0, kind='spot', colour='#FFE2B0', intensity=3.0, rng=10, note='stage light')
    r.bay('W', 1.2, 4)                   # (game core 2026-11-30, writing bc68a5e6 at 32,455 volumes: its dry run's gaps; no stratum set, game core splits them) west wall north of the doorway
    return r


def catalogue_hall():
    r = Room('catalogue-hall', 40, 30, 9, 'The Catalogue Hall', floors=3)
    r.notes += ['writing: ~1,200 m2 over three floors, the largest room; here 40 x 30, galleries at 3 and 6 m on all walls.',
                'The circle: twelve stacks in a ring 7 m round the Complete Catalogue lectern, all turned to face the '
                'one point. Card catalogues in banks down both sides of the floor.',
                'STAND-IN: the Complete Catalogue lectern = SM_GreatLectern.']
    r.floor('SM_Floor_Marble_4m')
    r.ceiling(skylights=[(-14, -9), (14, -9), (-14, 9), (14, 9)])
    p, c = ('p', 4), ('c', 4)
    r.wall('W', [p, c, ('P', 4, dict(end='west-door', door='vestibule-catalogue', to='vestibule.gallery-north-door',
                                       lock='flag:catalogue-open')), c, p, c, p, ('p', 2)])
    r.wall('E', [p, c, p, c, ('P', 4, dict(end='small-door', door='catalogue-quarters', to='keepers-quarters.front-door',
                                            lock='flag:quarters-key')), c, p, ('p', 2)])
    r.wall('N', [p, c] * 5)
    r.wall('S', [p, c] * 5)
    # (game core 2026-11-28: the stair overshot the south gallery's edge into its railing, and no gallery could be
    # reached; the north galleries had no way up at all, and the iron spiral rose into the 6 m deck. Now the galleries
    # run on all four walls, as the notes say: north and south wall to wall, west and east between them, meeting edge to
    # edge at the corners. The west and east 3 m galleries are open in front of the ground-floor portals, as in the
    # Vestibule. The stair's head meets the south gallery's edge. The spiral stands in the east 3 m gallery and rises
    # into a 2.7 m opening in the east 6 m gallery, its top step facing the deck. Railings run along exactly the open
    # edges.)
    gy, gx = 15 - T / 2 - 2.5, 20 - T / 2 - 2.5          # the galleries' inner edges: |y| 12.35 (N, S), |x| 17.35 (W, E)
    FIT = {0.7: 'SM_Gallery_D25_0p7m', 1.35: 'SM_Gallery_D25_1p35m', 2.0: 'SM_Gallery_D25_2m', 3.35: 'SM_Gallery_D25_3p35m'}
    RAILS = (0.45, 0.65, 0.7, 0.75, 0.85, 1.15, 1.35, 1.45, 1.7, 1.85, 2.0, 2.3, 2.5, 2.65, 3.05, 3.25, 3.7)

    def deck(side, s0, s1, z):                          # a side gallery from s0 to s1: 4 m pieces, then one fitting piece
        s = s0
        while s1 - s > 4 - 1e-6:
            x, y, yaw = r.at(side, s + 2, 0, -T / 2)
            r.put('SM_Gallery_4m_D25', x, y, z, yaw)
            s += 4
        rest = round(s1 - s, 2)
        if rest > 0.01:
            x, y, yaw = r.at(side, s + rest / 2, 0, -T / 2)
            r.put(FIT[rest], x, y, z, yaw)

    def rails(along_x, at, a0, a1, z):                  # railings along a line, a0 to a1: 4 m pieces, then the longest fit
        a = a0
        while a1 - a > 4 - 1e-6:
            r.put('SM_Railing_4m', *((a + 2, at) if along_x else (at, a + 2)), z, 0 if along_x else 90)
            a += 4
        rest = a1 - a
        fit = [L for L in RAILS if L <= rest + 0.005]
        if fit and rest > 0.4:
            L = fit[-1]
            r.put(f"SM_Railing_{f'{L:g}'.replace('.', 'p')}m", *((a + L / 2, at) if along_x else (at, a + L / 2)), z,
                  0 if along_x else 90)

    for z in (3, 6):
        r.gallery('N', -20, 20, z, 2.5, rail=False)
        r.gallery('S', -20, 20, z, 2.5, rail=False)
        r.bay('N', -19.6, 16, z=z)
        r.bay('S', -19.6, 16, z=z)
        rails(True, gy + 0.04, -gx, gx, z)                                   # the north gallery's inner edge
    # 3 m: west and east open in front of the ground-floor portals (west y -7 to -3, east y 1 to 5)
    deck('W', -gy, -7.0, 3); deck('W', -3.0, gy, 3)
    deck('E', -gy, 1.0, 3); deck('E', 5.0, gy, 3)
    rails(True, -gy - 0.04, -14.8, gx, 3)                                    # south edge, from the stair head east
    rails(False, -gx - 0.04, -gy, -7.0, 3); rails(False, -gx - 0.04, -3.0, gy, 3)
    rails(False, gx + 0.04, -gy, 1.0, 3); rails(False, gx + 0.04, 5.0, gy, 3)
    for yy in (-7.04, -2.96):                                                # across the west gallery's ends at the portal
        r.put('SM_Railing_2p5m', -(gx + 1.25), yy, 3, 0)
    for yy in (0.96, 5.04):                                                  # and the east one's
        r.put('SM_Railing_2p5m', gx + 1.25, yy, 3, 0)
    r.put('SM_Stair_Grand_3m', -16.0, -gy + 5.4, 0, 180)                    # climbs south; its head on the south edge
    # 6 m: the east deck with the first spiral's opening (y -12.35 to -9.65), the west deck with the second's (y 9.65 to
    # 12.35). The portals' openings at 3 m cut that ring in two: the grand stair reaches the south half, and the north
    # half (the north gallery's 140 home slots, the west and east pieces beyond the portals) was an island (physics'
    # walk audit, 2026-11-28). The second spiral, on the west 3 m gallery's north piece, joins the north half to the
    # 6 m ring, and the first joins the ring to the south half and the stair.
    deck('W', -gy, 9.65, 6)
    deck('E', -9.65, gy, 6)
    rails(True, -gy - 0.04, -gx, gx, 6)
    rails(False, -gx - 0.04, -gy, gy, 6)
    rails(False, gx + 0.04, -9.65, gy, 6)
    r.put('SM_Railing_2p65m', gx + 0.04, -11.0, 6, 90)                      # the first opening's west side
    r.put('SM_Railing_2p5m', gx + 1.25, -gy - 0.04, 6, 0)                    # its south side, on the south gallery
    r.put('SM_Railing_2p5m', -(gx + 1.25), gy + 0.04, 6, 0)                  # the second's north side, on the north gallery
    r.put('SM_Stair_Spiral_Iron', 18.6, -11.0, 3, 144, note='3 m gallery to 6 m gallery: its top step faces north, onto the east deck')
    r.put('SM_Stair_Spiral_Iron', -18.6, 11.0, 3, -36, note='the north half\'s 3 m gallery to 6 m: its foot faces the room, its top step south onto the west deck')
    r.put('SM_GreatLectern', 0, 0, 0, 0, note='the Complete Catalogue lectern, at the centre of the circle')
    r.marker('catalogue-hall.circle-centre', 0, 0, 0, 0, 'the point every shelf in the circle was pulled toward (H)')
    r.decal('floor_strain', 0, 0, 0, 0, [14.0, 14.0], note='the circle on the floor')
    for k in range(12):
        a = 2 * math.pi * k / 12
        x, y = 7.0 * math.sin(a), 7.0 * math.cos(a)
        r.put('SM_Bookcase_Standard', x, y, 0, math.degrees(-a), note='pulled toward the centre')
    r.cases['SM_Bookcase_Standard'] = r.cases.get('SM_Bookcase_Standard', 0) + 12
    for sx in (-1, 1):
        for k in range(6):
            r.put('SM_CardDrawer', sx * 12.0, -7.0 + 2.8 * k, 0, -90 * sx, note='card catalogue bank')
    for x, y in ((-10, 0), (10, 0), (0, -9), (0, 9)):
        r.put('SM_HangingLamp', x, y, 8.0)
        r.light(x, y, 7.9, intensity=3.4, rng=14)
    return r


def keepers_quarters():
    r = Room('keepers-quarters', 16, 14, 6, "The Keepers' Study", floors=2)
    r.notes += ["writing: ~220 m2 over two floors, Flett's rooms kept as left; here 16 x 14 (224 m2), 6 m: the study "
                'west, the small kitchen east, the bedroom on a loft at 3 m.',
                "STAND-INS: Flett's sea-chest = SM_MapChest; the kettle = SM_OilJar on the range (SM_Fireplace)."]
    r.floor('SM_Floor_Planks_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, ('P', 4, dict(end='front-door', door='catalogue-quarters', to='catalogue-hall.small-door', lock='flag:quarters-key')), p, p])
    r.wall('N', [('w', 2), ('p', 2)] * 4)
    r.wall('W', [p, ('P', 4, dict(end='study-door', door='quarters-flett', to='flett-shelves.entrance', lock='clue:C-26')), p, ('p', 2)])
    r.wall('E', [p, p, p, ('p', 2)])
    r.put('SM_MapChest', -5.5, 3.0, 0, 90, note="Flett's sea-chest (stand-in, E puzzle)")
    r.put('SM_ReadingDesk', -6.0, 5.6, 0, 180, note='the study')
    r.put('SM_Chair', -6.0, 4.8, 0, 0)
    r.put('SM_Fireplace', 7.85, 4.0, 0, -90, note='the small kitchen range')
    r.put('SM_OilJar', 7.4, 4.0, 0.9, note='the kettle (stand-in; it boils on S)')
    r.marker('keepers-quarters.kettle', 7.4, 4.0, 0.9, -90, 'the kettle that boils when the room is set as Flett left it (S)')
    x, y, yaw = r.at('S', 0.8, 0, -T / 2 - 0.04)
    r.marker('keepers-quarters.oilskin-peg', x, y, 1.6, yaw, 'the empty peg where the oilskin should hang (H)')
    for x in (2.0, 6.0):
        r.put('SM_Mezzanine_4m', x, -5.0, 3)
    r.put('SM_Railing_4m', 2.0, -2.96, 3); r.put('SM_Railing_4m', 6.0, -2.96, 3)
    r.put('SM_Post_3m', 0.12, -3.12, 0)
    r.put('SM_Ladder_Fixed_3m', 1.0, -2.4, 0, 180)
    r.put('SM_Cot', 4.0, -6.0, 3, 0, note='the bedroom (loft)')
    r.bay('E', -2.6, 2)
    # the director, "every room 200+" (2026-11-28, via the lead): the Quarters keep ~220 volumes, Flett's own books in his own
    # rooms: a pair of study cases in the south-west corner, a pair under the loft on the east wall (the deck's
    # underside at 2.7 m clears a 2.25 m case), and the bedroom's cases on the loft either side of the cot
    r.bay('W', -6.8, 2)
    r.bay('E', -6.6, 2)
    r.bay('S', 0.4, 2, z=3)
    r.bay('S', 5.6, 2, z=3)
    r.light(-4, 2, 2.6, intensity=2.2, rng=7, note='study lamp')
    r.light(7.2, 4.0, 1.0, intensity=1.6, colour='#FF8A3D', rng=5, flicker=0.25, note='the range (unlit until S)')
    r.put('SM_HangingLamp', 0, 1, 4.6)
    r.light(0, 1, 4.5, intensity=2.6, rng=10)
    r.bay('S', 0.2, 1)                   # (game core 2026-11-30, writing's re-cut at 23,174 volumes: quarto-heavy strata short; no stratum set, game core splits them) (under the loft's cases)
    # the lead, 2026-11-30: the Study goes to 1,000+ volumes like the other rooms. Flett's study wall: four cases on the
    # west wall north of the study door, behind the desk and the sea-chest (15 standard, ~1,680 slots; no stratum set)
    r.bay('W', 1.2, 4)
    r.bay('S', -7.4, 3)                  # (game core 2026-11-30, writing bc68a5e6 at 32,455 volumes: its dry run's gaps; no stratum set, game core splits them) south-west corner
    r.bay('S', 1.2, 2)                   # under the loft's deck (2.7 m clear)
    # the keepers' reading nook mid-room (the lead, 2026-11-30: rooms must not look barren): two study desks worked at
    # and left, a lamp on each, papers and letters out, chairs pushed back; clear of the door lanes, the ladder and
    # the sea-chest's sightline
    r.put('SM_Rug_Indigo', -1.5, 0.9, 0, 90, note='the nook')
    r.put('SM_ReadingDesk', -1.6, 1.0, 0, 90, note="a keeper's study desk, side-on")
    r.put('SM_Chair', -0.85, 0.75, 0, 68, note='pushed back from the desk')
    r.put('SM_OilLamp_Desk', -1.75, 1.42, 0.762)
    r.put('SM_Papers_Scatter_A', -1.55, 0.85, 0.762, 105)
    r.put('SM_LetterBundle', -1.8, 0.55, 0.762, 20)
    r.put('SM_Inkwell', -1.38, 1.3, 0.762)
    r.put('SM_Quill', -1.32, 1.18, 0.762, 140)
    r.put('SM_BookBundle_Tied_A', -2.3, 0.35, 0, 30, note='set down by the desk')
    r.put('SM_ReadingDesk', 1.2, 2.3, 0, 0, note="a keeper's study desk")
    r.put('SM_Chair', 1.35, 1.45, 0, -18, note='pushed back, askew')
    r.put('SM_OilLamp_Desk', 0.75, 2.45, 0.762)
    r.put('SM_Papers_Scatter_A', 1.35, 2.25, 0.762, -10)
    r.put('SM_Mug', 1.65, 2.5, 0.762, 30, note='cold tea')
    r.put('SM_Candlestick', 1.72, 2.12, 0.762)
    return r


def cellar_archive():
    r = Room('cellar-archive', 30, 30, 9, 'The Cellar Archive', floors=1)
    r.notes += ['writing: ~1,000 m2, a vaulted undercroft hall with a long iron-door corridor; here a 30 x 30 x 9 m hall '
                '(columns and arches every 8 m) and a 4 x 24 m corridor off the east wall with the three iron doors on '
                'its north side (Ash, Lead, Loop).',
                "STAND-INS: Tull's tea chests = SM_DocumentBox stacks under the high west window; the pump is a marker."]
    r.floor('SM_Floor_Stone_4m')
    r.ceiling()
    p, c = ('p', 4), ('c', 4)
    r.wall('S', [p, p, p, ('P', 4, dict(end='stair-foot', door='vestibule-undercroft', to='vestibule.undercroft-stair', lock='flag:bag')),
                 p, p, p, ('p', 2)])
    r.wall('N', [p, p, p, ('P', 4, dict(end='vault-arch', door='cellar-tablets', to='tablet-vault.arch', lock='flag:tablets-open')),
                 p, p, p, ('p', 2)])
    r.wall('W', [p, p, p, p, c, p, p, ('p', 2)])                       # the high window above the chests
    r.wall('E', [p, p, p, ('d', 4), p, p, p, ('p', 2)])
    for x in (-8, 0, 8):
        for y in (-8, 0, 8):
            if (x, y) == (0, 0):
                continue
            r.put('SM_Column_6m', x, y, 0)
    for x in (-8, 8):
        r.put('SM_Arch_Span_4m', x, -4, 0, 90); r.put('SM_Arch_Span_4m', x, 4, 0, 90)
    # the iron-door corridor: floor, 6 m walls, three iron portals on its north side
    for k in range(6):
        x = 17.15 + 4 * k
        r.put('SM_Floor_Stone_4m', x, -1.0, 0)
        r.put('SM_Ceiling_Coffered_4m', x, -1.0, 6)
        r.put('SM_Wall_Plaster_4m_6', x, -3.0, 0, 180)
        if k in (1, 3, 5):
            n = (k + 1) // 2
            to = {1: 'ash-stack', 2: 'lead-stack', 3: 'loop-stack'}[n]
            iron_portal(r, x, 1.0, 0, f'iron-door-{n}', f'cellar-{to.split("-")[0]}', f'{to}.iron-door', f'flag:{to.split("-")[0]}-open',
                        note=f'iron door {n} ({to})')
        else:
            r.put('SM_Wall_Plaster_4m_6', x, 1.0, 0, 0)
        if k % 2 == 0:
            r.light(x, -1.0, 4.5, intensity=1.4, rng=6, note='corridor lamp')
    r.put('SM_Wall_Plaster_4m_6', 39.15, -1.0, 0, -90)
    r.marker('cellar-archive.iron-door-plate', 17.15, 0.83, 1.55, 0,
             "the-iron-door-plates (SM_Doc_TheIronDoorPlates): the brass plate upright on the wall at the corridor's head, facing -Y")
    r.decal('water_tide', -8.0, -4.0, 0, 0, [8.0, 3.0], note='the flooded aisle (E: pump it)')
    r.marker('cellar-archive.flooded-aisle', -8.0, -4.0, 0, 0, 'the flooded aisle; the pump from the Automaton Workshop sets here')
    for k in range(6):
        r.put('SM_DocumentBox', -13.6, 4.0 + 0.5 * (k % 3), 0.3 * (k // 3), 90, note="Tull's tea chest" + (' ("the next one but one")' if k == 0 else ''))
    r.marker('cellar-archive.chest-stair', -14.0, 4.5, 0, 90, 'the chests stack into a stair to the high window (S)')
    for k, st in enumerate(('0', 'I', 'II', 'III')):
        r.bay('S', -14.6 + 2.3 * k, 2, stratum=st)
    r.bay('N', 2.4, 3)
    for x, y in ((-12, -12), (12, -12), (-12, 12), (12, 12), (-4, 4), (4, -4)):
        r.put('SM_HangingLamp', x, y, 7.0)
        r.light(x, y, 6.9, intensity=3.0, rng=12)
    r.bay('E', -14.7, 1)                 # (art's shelf_capacity.py on writing bc68a5e6, 2026-11-30: slack past game core's dry run; no stratum set)
    return r


def tablet_vault():
    r = Room('tablet-vault', 20, 16, 6, 'The Tablet Vault', floors=1)
    r.notes += ["writing: ~300 m2; here 20 x 16 (320 m2), 6 m. Oversize bays hold the Chapel's and the Chronicle "
                'Stacks\' tablets and rolls; the filings wall (the hidden Lodestone door) is the north wall.']
    r.floor('SM_Floor_Stone_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, p, ('P', 4, dict(end='arch', door='cellar-tablets', to='cellar-archive.vault-arch', lock='flag:tablets-open')), p, p])
    r.wall('N', [p, p, ('P', 4, dict(end='filings-door', door='tablets-lodestone', to='lodestone-stack.filings-door',
                                      lock='flag:filings-door', cls='hidden')), p, p])
    r.wall('W', [p, p, p, p])
    r.wall('E', [p, p, p, p])
    r.decal('filings_door', 0.0, 7.8, 1.7, 0, [3.0, 3.6], on='wall', note='iron filings drawing the door (H in the Lodestone Stack)')
    r.decal('filings_fern', 0.0, 7.4, 0, 0, [3.0, 1.0])
    r.row(-4, -1.0, 3, yaw=0, mesh='SM_Bookcase_Oversize')
    r.row(1, -1.0, 3, yaw=0, mesh='SM_Bookcase_Oversize')
    r.marker('tablet-vault.first-keeper-tablet', 3.5, -1.3, 1.0, 180, "the First Keeper's tablet, in the end tray (C-34)")
    r.put('SM_HangingLamp', 0, -4, 4.8, note='the vault lamp')
    r.light(0, -4, 4.7, intensity=3.0, rng=11, note="the vault lamp (shows the Green Hand's longest note on S)")
    r.marker('tablet-vault.lamp', 0, -4, 4.8, 0, 'the vault lamp')
    r.bay('N', -9.7, 2, mesh='SM_Bookcase_Oversize')   # (game core 2026-11-30, writing bc68a5e6 at 32,455 volumes: its dry run's gaps; no stratum set, game core splits them) 134 tablets past the 12 oversize cases
    r.bay('N', -7.7, 2, mesh='SM_Bookcase_Oversize')   # (art's shelf_capacity.py on writing bc68a5e6, 2026-11-30: slack past game core's dry run; no stratum set)
    r.bay('N', 2.2, 2, mesh='SM_Bookcase_Oversize')   # east of the filings door: 18 oversize in all
    return r


def returns():
    r = Room('returns', 14, 14, 9, 'The Returns', floors=1)
    r.notes += ['writing: ~200 m2 of almost nothing; here 14 x 14 (196 m2), 9 m, bare: the slot in the far (north) wall, '
                'one chair, the only door. No shelves, one cold light.',
                'rooms.md 28 (the endings check by writing, 2026-11-28): a bare room of PALE BOARDS (SM_Floor_Deal_*); the chair '
                'set facing the slot a little to one side; on the boards beside it the tin tea tray with the brown teapot, the '
                'enamel mug and the clean cup; the ledger stand (a plain sloped desk) by the slot; the ledge for the green card '
                'beside the slot and the plate above it (markers).']
    r.floor('SM_Floor_Deal_4m')
    r.ceiling()
    r.wall('S', [('pl', 4), ('pl', 2), ('P', 4, dict(end='the-only-door', door='vestibule-returns', to='vestibule.drop-wall-door',
                                                     lock='flag:three-stacks & clue:C-29', wall='SM_Wall_Portal_P1_Returns_4m')), ('pl', 4)])
    r.wall('N', [('pl', 4), ('pl', 2), ('h', 2), ('pl', 2), ('pl', 4)])
    r.wall('W', [('pl', 4), ('pl', 4), ('pl', 4), ('pl', 2)])
    r.wall('E', [('pl', 4), ('pl', 4), ('pl', 4), ('pl', 2)])
    r.marker('returns.slot', 0.0, 6.8, 1.0, 180, 'the slot: the ending choice is a placement here')
    r.marker('returns.slot-ledge', 0.62, 6.78, 1.0, 180, 'the narrow ledge beside the slot: the last green card stands here')
    r.marker('returns.slot-plate', 0.0, 6.83, 1.45, 180, 'the brass plate above the slot')
    r.put('SM_Chair', -1.0, 3.6, 0, -17, note='the single chair, facing the slot a little to one side')
    r.marker('returns.chair', -1.0, 3.6, 0.46, -17, "the chair's seat: Flett's card")
    r.put('SM_TeaTray', -1.75, 3.75, 0, 8, note='the tin tea tray on the boards beside the chair')
    r.put('SM_Teapot', -1.83, 3.78, 0.03, 30, note='the brown teapot, cold')
    r.put('SM_Mug', -1.62, 3.66, 0.03, 0, note='the enamel mug')
    r.put('SM_Cup', -1.63, 3.86, 0.03, 0, note='the clean cup (Hold the wheel: tea is poured into it)')
    r.marker('returns.tray', -1.75, 3.75, 0.03, 8, 'the tray: the teapot, the mug and the clean cup')
    r.put('SM_LedgerStand', 1.6, 6.0, 0, 180, note='the ledger stand by the slot: a plain sloped desk')
    r.marker('returns.ledger-stand', 1.6, 6.0, 1.0, 180, 'the ledger of returns, open on its stand')
    r.light(0.0, 4.0, 7.0, kind='spot', colour='#DDE6F0', intensity=2.0, rng=12, flicker=0, note='one cold light on the slot')
    return r


def flett_shelves():
    r = Room('flett-shelves', 18, 18, 12, "Flett's shelves", floors=4)
    r.notes += ['writing: ~250 m2, a round lighthouse lamp-room made enormous, shelves spiralling up the wall; here round, '
                'radius 9 m (254 m2), 12 m tall: eight SM_Wall_Round_R9_6 segments in two courses, SM_Gallery_Round_R9 '
                'rings at 3, 6 and 9 m (the 3 m ring open over the entrance), the stacks on each ring turned 15 deg on '
                'from the one below so they climb round the wall, iron spirals between the rings, the logbook lectern '
                'under the lamp-room light.',
                'Floor and ceiling are the square 18 x 18 grid under the round wall (the corners are outside the room).',
                'STAND-IN: the logbook lectern = SM_Lectern.']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling(skylights=[(-3, -3), (1, -3), (-3, 1), (1, 1)])
    for course in (0, 6):
        for k in range(8):
            r.put('SM_Wall_Round_R9_6', 0, 0, course, 45 * k)
    # the entrance: a portal frame set just inside the south segment
    r.put('SM_Wall_Portal_P1_4m', 0, -8.85, 0, 180)
    for mesh, lx in (('SM_PortalDoor_Leaf_L', -1.2), ('SM_PortalDoor_Leaf_R', 1.2)):
        r.put(mesh, -lx, -8.85 + 0.19, 0, 180)
    r.put('SM_Portal_Threshold', 0, -8.85, 0, 180)
    r.portals.append(dict(id='flett-shelves.entrance', door='quarters-flett', to='keepers-quarters.study-door', lock='clue:C-26',
                          pos=[0, -8.85, 0], yaw=180, spawn=[0, -7.1, 0], spawn_m=1.6, note='in the round wall, south'))
    for ring, z in enumerate((3, 6, 9)):
        for k in range(8):
            if z == 3 and k == 4:
                continue                                              # open over the entrance
            # the segment over each spiral below has a well (build_props_9_24.WELL_VARIANTS: the last spiral turns the
            # other way round its well, clear of the 9 m ring's case)
            well = 45 * k == (225 - 90 * (ring)) % 360
            r.put(('SM_Gallery_Round_R9_Well_B' if ring == 2 else 'SM_Gallery_Round_R9_Well') if well else 'SM_Gallery_Round_R9',
                  0, 0, z, 45 * k)
        for k in range(8):
            a = math.radians(45 * k + 15 * ring + 22.5)
            if z == 3 and abs(math.degrees(a) % 360 - 180) < 25:
                continue
            x, y = 8.55 * math.sin(a), 8.55 * math.cos(a)
            r.put('SM_Bookcase_Standard', x, y, z, -math.degrees(a), note=f'ring {ring + 1}: the timeline climbs round the wall')
            r.cases['SM_Bookcase_Standard'] = r.cases.get('SM_Bookcase_Standard', 0) + 1
    for k, a in enumerate((135, 225, 315)):
        rad = math.radians(a)
        r.put('SM_Stair_Spiral_Iron', 7.6 * math.sin(rad), 7.6 * math.cos(rad), 3 * k, (0, 270, 60)[k],
              note='the spiral up to the next ring')            # turned to land on its well's floor
    r.put('SM_Lectern', 0, 0, 0, 0, note='the logbook lectern (1937 missing)')
    r.marker('flett-shelves.logbook', 0, 0, 1.1, 0, 'the logbook: a gap where 1937 should continue (C-27)')
    r.light(0, 0, 11.0, kind='spot', colour='#FFE9C0', intensity=3.0, rng=14, note='the lamp-room light')
    r.put('SM_LampRoom_Lens', 0, 0, 11.0, 0, note='the lamp-room lens round the lamp (its origin the flame); cast_shadows 0, or it swallows the beam')
    for k in range(4):
        a = math.radians(90 * k + 45)
        r.light(5.5 * math.sin(a), 5.5 * math.cos(a), 7.5, intensity=2.4, rng=10, note='gallery lamp')
    return r


def own_timeline_wing():
    """Your timeline's wing (writing/rooms.md room 31, writing/epilogue.md): the house's fair copies of your own world's
    kept books, the last stretch of the turn and the library you can just enjoy. Its own look (the lead, 2026-11-28):
    not the house's dark panelling, marble and coffers but limewash, pale scrubbed deal and daylight, clerestories
    down both sides and a row of skylights; the books all alike in the house's dove-grey fair-copy cloth. Ten class
    bays, each a U of cases (a back of five, three deep each side) with a reading table before it, classes 0-9 crossing
    the aisle as you walk east (even north, odd south). The east end is still being set out: the house's bare
    plaster, stone flags and open beams, cases standing empty and chests of copies waiting."""
    r = Room('own-timeline-wing', 60, 24, 9, "Your timeline's wing", floors=1)
    r.notes += ['writing: ~1,500 m2, one long gallery of ten class bays off the Vestibule\'s outer doors; here 60 x 24 '
                '(1,440 m2), 9 m. Its own look (the lead, 2026-11-28): limewash, pale deal and daylight (the house\'s '
                'own pieces re-skinned: SM_Wall_Limewash_*, SM_Floor_Deal_4m, SM_Ceiling_Limewash_4m, '
                'SM_Ceiling_Skylight_Limewash_4m). Ten class bays, each a U of eleven cases with a reading table before '
                'it, even classes north and odd south, 0 nearest the entrance. East of x 22 the end still being set out: '
                'bare plaster, stone, open beams, four empty cases and chests of copies.']
    END = 22.0                                     # east of this: unfinished
    SKIN = {'SM_Wall_Plaster_4m_9': 'SM_Wall_Limewash_4m_9', 'SM_Wall_Plaster_4m_3': 'SM_Wall_Limewash_4m_3',
            'SM_Wall_Clerestory_W3_4m_9': 'SM_Wall_Limewash_Clerestory_W3_4m_9'}
    for x in r.grid(r.W):
        for y in r.grid(r.D):
            r.put('SM_Floor_Deal_4m' if x < END else 'SM_Floor_Stone_4m', x, y, 0,
                  **({} if x < END else {'note': 'the unfinished end'}))
            if x > END:
                r.put_2m('SM_Ceiling_Beamed_2m', x, y, r.H)
            elif abs(y) == 2 and int(x + 30) % 8 == 6:  # a skylight every 8 m down the middle
                r.put('SM_Ceiling_Skylight_Limewash_4m', x, y, r.H)
                r.lights.append(dict(kind='skylight', pos=[x, y, r.H - 1.0], colour='#EEF0EC', strength=3.2,
                                     range=r.H + 6, shaft=True))
            else:
                r.put('SM_Ceiling_Limewash_4m', x, y, r.H)
    p = pl = ('pl', 4)
    c = ('c', 4)
    r.wall('W', [p, p, ('P', 4, dict(end='entrance', door='vestibule-outer', to='vestibule.outer-doors', lock='flag:ending-reached')), p, p, p])
    r.wall('E', [pl] * 6)
    r.wall('N', [c] * 13 + [pl] * 2)
    r.wall('S', [c] * 13 + [pl] * 2)
    for q in r.pieces:                             # the gallery in limewash (the portal's stone surround stays the
        if q['mesh'] in SKIN and q['pos'][0] < END:  # house's); the unfinished end keeps the house's bare plaster
            q['mesh'] = SKIN[q['mesh']]
    for q in r.lights:                             # the clerestories' daylight, a little cooler than the house's
        if q.get('kind') == 'window':
            q['colour'], q['strength'] = '#EEF0EC', 1.7
    back, front = 12 - T / 2 - WALL_GAP, 12 - T / 2 - WALL_GAP - 0.36
    for k in range(10):
        x, side = -21 + 10 * (k // 2), (1 if k % 2 == 0 else -1)
        r.bay('N' if side > 0 else 'S', x - 2.5, 5)
        y_in = side * (front - 0.03)               # the wings run from just in front of the back row, 3 m out
        r.row(x - 2.86, y_in if side < 0 else y_in - 3, 3, yaw=90, back_to_back=False)       # west wing, facing east
        r.row(x + 2.86, y_in if side > 0 else y_in + 3, 3, yaw=-90, back_to_back=False)      # east wing, facing west
        for q in r.pieces[-11:]:
            if q['mesh'] == 'SM_Bookcase_Standard':
                q['note'] = f'class {k} bay'
        ty = side * 6.4
        r.put('SM_LibraryTable_4m', x, ty, 0, 0, note=f'reading table, class {k}')
        for cx, cy, cyaw in ((-1.2, -0.95, 0), (0.1, -0.95, 8), (1.3, -0.9, -6), (-0.6, 0.95, 180), (0.9, 0.95, 172)):
            r.put('SM_Chair', x + cx, ty + cy, 0, cyaw, note='dressing')
        r.put('SM_OilLamp_Desk', x + 1.2 * side, ty + 0.1, 0.76, 15, note='dressing')
        r.light(x + 1.2 * side, ty + 0.1, 1.2, colour='#FFC98A', intensity=1.4, rng=6, note='reading lamp')
        r.marker(f'own-timeline-wing.class-{k}', x, side * 10.4, 0, 0 if side > 0 else 180, f'class {k} bay')
    # down the middle, under the skylights, a lectern to read standing (clear of the lane from the door)
    for x in (-24, -16, -8, 0, 8, 16):
        for y in ((2.6,) if x < 0 else (2.6, -2.6)):
            r.put('SM_Lectern', x, y, 0, 90 if y > 0 else -90, note='dressing')
    # the end still being set out: four empty cases standing free, chests of copies, a cataloguing table
    for i, y in enumerate((-6.0, 5.0)):
        r.row(25.0, y, 2, yaw=90, back_to_back=True)
    for q in r.pieces[-8:]:
        q['note'] = 'the unfinished end: empty, waiting'
    dress(r, [('SM_TeaChest_140', 27.2, -2.2, 0, 8), ('SM_TeaChest_117_Open', 27.9, -1.2, 0, -14),
              ('SM_TeaChest_112', 26.6, -1.0, 0, 20), ('SM_TeaChest_Lid', 28.4, -2.4, 0, 70),
              ('SM_BookBundle_Tied_A', 27.0, 0.0, 0, 35), ('SM_BookBundle_Tied_B', 27.6, 0.4, 0, -10),
              ('SM_TeaChest_203', 23.6, 9.6, 0, -6), ('SM_TeaChest_117', 24.5, 9.8, 0, 12),
              ('SM_LibraryTable_4m', 27.0, 4.0, 0, 90), ('SM_CardDrawer', 27.0, 2.7, 0.76, 90),
              ('SM_Papers_Scatter_A', 27.1, 4.6, 0.76, 12), ('SM_Chair', 26.1, 4.2, 0, -90),
              ('SM_Ladder_Fixed_2p6m', 25.0, -3.4, 0, 0), ('SM_Lantern', 27.3, 5.2, 0.76, 0)])
    r.light(27.0, 4.0, 2.2, colour='#FFC98A', intensity=1.6, rng=8, note='the setting-out lamp')
    r.marker('own-timeline-wing.unfinished-end', 28.0, 0, 0, -90, 'the far end, unfinished: your timeline is still being recorded')
    return r


ROOMS.update({'music-room': music_room, 'little-theatre': little_theatre, 'catalogue-hall': catalogue_hall,
              'keepers-quarters': keepers_quarters, 'cellar-archive': cellar_archive, 'tablet-vault': tablet_vault,
              'returns': returns, 'flett-shelves': flett_shelves, 'own-timeline-wing': own_timeline_wing})


def bedroom():
    """32. The Keeper's Bedroom (writing/rooms.md § 32, `keepers-bedroom`): one floor,
    16 x 12 m (192 m2), 6 m to a flat ceiling. The bed with its head to the north wall
    between the two windows, the nightstand and the bedside shelf at its head; the window
    seat under the east window and the keepsake shelf beside it; the washstand on the west
    wall; the hearth corner (the grate, the reading chair, the side table); the wardrobe
    and its pegs by the door. No box room, no alcove, no long keeper's shelf (writing,
    2026-11-26). Pieces from kit_bedroom (build_bedroom.py); the three choices (quilt,
    curtains, rug) in bedroom_variants.json."""
    r = Room('bedroom', 16, 12, 6, "The Keeper's Bedroom", floors=1)
    r.notes += ['writing (rooms.md § 32): one floor, ~16 x 12 m (192 m2); here 16 x 12, 6 m to the flat ceiling.',
                'MESS STATE as placed (a small one): the bedclothes tumbled on the floor, the chest lid open and a blanket '
                'half out, the curtains down on the window seat, the reading chair on its back (rotate it -90 about X at '
                'its back legs). Made / hung pieces go on the sockets of SM_Bed_Keeper (sheet, blanket, pillow, bedspread, '
                'the cat) and the bedroom.curtain-rail / curtain-rail-2 markers.',
                'Two windows (W1 in the north wall either side of the bed), each with a curtain rail marker.',
                "The keepsake shelf by the east window: SM_KeepsakeShelf, four places (SOCKET_Slot_1..4). The bedside "
                "shelf over the nightstand: SM_BedsideShelf (SOCKET_Slot_1..3), the-furnishings-list's place.",
                'The nightstand: SM_Nightstand (SOCKET_Candle: the candlestick; SOCKET_Lamp). The wardrobe: SM_Wardrobe, '
                'with SM_PegRail on the wall beside it (SOCKET_Peg_1..3).']
    r.floor('SM_Floor_Planks_4m')
    r.ceiling()
    p = ('p', 4)
    r.wall('S', [p, p, p, p])
    r.wall('N', [p, ('v', 2), p, ('v', 2), p])                        # two windows, the bed between them
    r.wall('W', [p, p, p])
    r.wall('E', [p, p, p])
    dx, dy, dyaw = r.at('S', 2, 0, -T / 2 - 0.05)
    r.put('SM_Door_D1', dx - 0.6 * math.cos(math.radians(dyaw)), dy - 0.6 * math.sin(math.radians(dyaw)), 0, dyaw, note='the door')
    sx, sy, _ = r.at('S', 2, 0, -T / 2 - 1.6)
    r.portals.append(dict(id='bedroom.door', door='vestibule-bedroom', to='vestibule.porters-alcove', lock='none',
                          pos=[round(dx, 3), round(dy, 3), 0], yaw=dyaw, spawn=[round(sx, 3), round(sy, 3), 0], spawn_m=1.6,
                          door_class='oak'))
    fx, fy, _ = r.at('S', 2, 0.95, -T / 2 - 0.02)
    r.marker('bedroom.door-frame', fx, fy, 1.5, dyaw, 'the-keepers-room-card, framed inside the door')
    NW = 6 - T / 2                                                    # the north wall's face
    # the bed and its head
    r.put('SM_Bed_Keeper', 0.0, 4.75, 0, 0, note='head to the north wall; SOCKET_Sleep: eight hours')
    r.put('SM_Bedclothes_Tumbled', 1.9, 3.7, 0, 20, note='the mess: the bedclothes off the bed')
    r.put('SM_Plush_Calico', 0.3, 3.95, 0.86, 160, note="the cat on the bed, at its foot (the cat's spot; bedroom.wake-novel)")
    r.marker('bedroom.cat', 0.3, 3.95, 0.86, 160, 'the stuffed calico at the foot of the bed; on the pillow once the bed is made (SM_Bed_Keeper SOCKET_CatPillow)')
    r.put('SM_Nightstand', -1.3, NW - 0.21, 0, 0, note='SOCKET_Candle: the candlestick; SOCKET_Lamp')
    r.marker('bedroom.nightstand', -1.3, NW - 0.21, 0, 180, 'the nightstand (SM_Nightstand): Nightstand: Candlestick on SOCKET_Candle')
    r.put('SM_BedsideShelf', -1.3, NW - 0.16, 0, 0, note='the-furnishings-list on SOCKET_Slot_1 (keepers-bedroom.bedside-shelf)')
    r.marker('bedroom.bed-steps', 1.05, 4.5, 0, -90, 'beside the bed: the slippers (and the bed-steps variant)')
    r.put('SM_BlanketChest', 0.0, 3.25, 0, 0, note='at the foot; mess: lid open (SM_BlanketChest_Lid at SOCKET_Lid, -100 deg)')
    r.put('SM_BlanketChest_Lid', 0.0, 3.5, 0.48, 0)
    r.put('SM_Blanket_Folded_Grey', -1.0, 2.75, 0, 15, note='half out of the chest')
    r.put('SM_Blanket_Folded_Blue', 0.0, 3.25, 0.1, 0, note='in the chest (the blue one, for winter)')
    # the windows: the seat under the east one, the curtains' rails, the keepsake shelf beside it
    r.put('SM_WindowSeat', 3.0, 5.5, 0, 0)
    r.put('SM_WindowCurtains_Heap', 2.8, 5.5, 0.48, 0, note='the curtains down on the seat (bedroom.window)')
    r.marker('bedroom.curtain-rail', 3.0, 5.72, 0.71, 180, 'the east window: hang a curtains variant here (origin = rod centre at the floor line)')
    r.marker('bedroom.curtain-rail-2', -3.0, 5.72, 0.71, 180, 'the west window: the same curtains variant')
    r.put('SM_KeepsakeShelf', 5.6, NW - 0.22, 0, 0, note="four keepsakes (SOCKET_Slot_1..4); the Order does not keep it")
    r.marker('bedroom.keepsake-shelf', 5.6, NW - 0.22, 0, 180, 'the keepsake shelf by the window: SM_KeepsakeShelf SOCKET_Slot_1..4')
    # the washstand
    r.put('SM_Washstand', -7.55, 3.2, 0, 90, note='SOCKET_Card: aired-on-the-second (home slot bedroom.washstand)')
    r.put('SM_JugBasin_White', -7.53, 3.2, 0.8, 90, note='scenery pair; the items are SM_Jug_* / SM_Basin_* on SOCKET_Jug / SOCKET_Basin')
    r.marker('bedroom.washstand', -7.45, 2.9, 0.8, 90, 'aired-on-the-second, propped against the jug')
    # the hearth corner
    r.put('SM_Grate_Small', -7.6, -2.0, 0, 90)
    r.light(-7.2, -2.0, 0.4, intensity=1.6, rng=5, colour='#FF8A3A', note='the grate (dark until kindled)', kindle=True)
    r.put('SM_ReadingChair', -5.8, -2.9, 0, 115, note='the mess: on its back')
    r.put('SM_SideTable', -6.4, -0.5, 0, 0)
    r.put('SM_Lamp_PaperShade', -6.4, -0.5, 0.65, 0)
    r.light(-6.4, -0.5, 1.0, intensity=1.3, rng=5, colour='#F2C27A', note='the reading lamp')
    r.marker('bedroom.rug', -5.6, -2.0, 0.0, 90, "rug slot (writing's three: Turkey red, indigo, plain rush)")
    r.marker('bedroom.footstool', -5.0, -3.4, 0.0, 115, 'footstool slot')
    r.marker('bedroom.decor-wall-1', -7.84, -4.2, 1.7, 90, 'picture slot')
    r.marker('bedroom.decor-wall-2', -7.84, 0.4, 1.7, 90, 'picture slot')
    # the wardrobe and its pegs, by the door
    SW = -6 + T / 2                                                   # the south wall's face
    r.put('SM_Wardrobe', 5.9, SW + 0.31, 0, 180, note='the wardrobe; its pegs are the rail beside it')
    r.put('SM_PegRail', 4.25, SW, 1.6, 180, note='the wardrobe pegs: nightshirt and cardigan (SOCKET_Peg_1..3)')
    r.marker('bedroom.pegs', 4.25, SW, 1.6, 180, 'the peg rail (SM_PegRail), origin on the wall')
    r.light(0, 0, 5.2, intensity=1.2, rng=10, colour='#E9DCC0', note='a little room light: the house keeps it dim')
    return r


ROOMS.update({'bedroom': bedroom})

# ================================================================ blender ==
def link_kit():
    """Link every SM_* object from the kit .blend files (once)."""
    have = {o.name for o in bpy.data.objects}
    for k in KITS:
        path = os.path.join(mm.ART, 'blender', k + '.blend')
        with bpy.data.libraries.load(path, link=True) as (src, dst):
            dst.objects = [n for n in src.objects if n.startswith('SM_') and '_LOD' not in n and n not in have]
        have |= {o.name for o in bpy.data.objects}
    return {o.name: o for o in bpy.data.objects if o.library and o.type == 'MESH'}


def build(room, kit=None):
    kit = kit or link_kit()
    coll = bpy.data.collections.get(f'BO_{room.id}') or bpy.data.collections.new(f'BO_{room.id}')
    if coll.name not in bpy.context.scene.collection.children:
        bpy.context.scene.collection.children.link(coll)
    for o in list(coll.objects):
        bpy.data.objects.remove(o)
    missing = set()
    for p in room.pieces:
        src = kit.get(p['mesh'])
        if src is None:
            missing.add(p['mesh']); continue
        o = bpy.data.objects.new(p['mesh'], src.data)
        o.location = Vector(p['pos']); o.rotation_euler = (0, 0, math.radians(p['yaw']))
        coll.objects.link(o)
    return coll, sorted(missing)


# tall pieces that stand against a wall under a gallery: (half width, depth from the back, height)
UNDER_DECK = {'SM_Bookcase_Standard': (0.5, 0.39, 2.25), 'SM_Bookcase_Oversize': (0.5, 0.53, 2.25),
              'SM_Carrel': (0.8, 1.2, 2.2), 'SM_LedgerBay_Bowed': (1.02, 0.52, 2.26)}
BRACKET_DROP = 1.1                        # a gallery deck's wall brackets reach this far below its walking surface


def _plan_box(x, y, yaw, x0, x1, y0, y1):
    c, s = math.cos(math.radians(yaw)), math.sin(math.radians(yaw))
    pts = [(x + u * c - v * s, y + u * s + v * c) for u in (x0, x1) for v in (y0, y1)]
    return min(p[0] for p in pts), min(p[1] for p in pts), max(p[0] for p in pts), max(p[1] for p in pts)


def unbracket(room):
    """A gallery deck over a case run takes its bracketless twin (the gallery rests on the cases): the wall brackets
    reach 1.1 m below the deck and ran into the tops of 2.2 m cases, carrels and ledger bays (game core, 2026-11-28)."""
    tall = []
    for p in room.pieces:
        if p['mesh'] in UNDER_DECK:
            hw, dep, h = UNDER_DECK[p['mesh']]
            tall.append((_plan_box(p['pos'][0], p['pos'][1], p['yaw'], -hw, hw, -dep, 0), p['pos'][2], p['pos'][2] + h))
    n = 0
    for p in room.pieces:
        m = p['mesh']
        if not m.startswith('SM_Gallery_') or m.endswith(('_NB', '_Open')):
            continue
        if m.startswith('SM_Gallery_4m'):
            L, D = 4.0, {'SM_Gallery_4m': 1.5, 'SM_Gallery_4m_D2': 2.0}.get(m, 2.5)
            twin = {'SM_Gallery_4m_D25_Arch': 'SM_Gallery_4m_D25_NB'}.get(m, m + '_NB')
        else:                                                   # SM_Gallery_D25_1p35m and the other fitting pieces
            g = re.match(r'SM_Gallery_D(2|25)_(\d+(?:p\d+)?)m$', m)
            if not g:
                continue
            L, D = float(g.group(2).replace('p', '.')), (2.0 if g.group(1) == '2' else 2.5)
            twin = m + '_Open'
        z = p['pos'][2]
        bx = _plan_box(p['pos'][0], p['pos'][1], p['yaw'], -L / 2, L / 2, -D * 0.85, 0)
        for (a, z0, z1) in tall:
            if z0 < z and z1 > z - BRACKET_DROP and min(a[2], bx[2]) - max(a[0], bx[0]) > 0.05 and min(a[3], bx[3]) - max(a[1], bx[1]) > 0.05:
                p['mesh'] = twin
                n += 1
                break
    return n


AUTO_DRESSING = os.path.join(os.path.dirname(os.path.abspath(__file__)), 'dressing_auto.json')


def auto_dress(room):
    """The free-floor set dressing art/tools/dress_rooms.py chose for this room (lead, 2026-11-28: the rooms looked
    barren): themed clusters of kit props clear of the cases' reach, the doors, their lanes, the stairs and the
    puzzle markers. Laid once (a second call does nothing)."""
    if any(p.get('note') == 'dressing (auto)' for p in room.pieces) or not os.path.exists(AUTO_DRESSING):
        return 0
    items = json.load(open(AUTO_DRESSING, encoding='utf-8')).get(room.id, [])
    for mesh, x, y, z, yaw in items:
        room.put(mesh, x, y, z, yaw, note='dressing (auto)')
    return len(items)


def write(room):
    unbracket(room)
    auto_dress(room)
    os.makedirs(LAYOUTS, exist_ok=True)
    path = os.path.join(LAYOUTS, f'{room.id}.json')
    with open(path, 'w', encoding='utf-8', newline='\n') as f:
        json.dump(room.data(), f, indent=1)
    return path


def renders(room, coll):
    """A cutaway (no ceiling, no south wall) and a top plan."""
    for o in bpy.data.objects:
        if o.type == 'MESH':
            o.hide_render = o.users_collection[0] is not coll if o.users_collection else True
    hide = [o for o in coll.objects if o.name.startswith('SM_Ceiling') or (o.location.z >= room.H - 0.01)]
    south = [o for o in coll.objects if abs(o.location.y + room.D / 2) < 0.2 and abs(o.rotation_euler.z - math.pi) < 0.01]
    for o in hide + south:
        o.hide_render = True
    vis = [o for o in coll.objects if not o.hide_render]
    out = os.path.join(mm.ART, 'renders', f'blockout_{room.id}.png')
    mm.review_render(vis, out, yaw_deg=-25, pitch_deg=38, res=(1800, 1000), lens=22, floor=False)
    for o in south:                       # the plan shows everything but the ceiling
        o.hide_render = False
    sc = bpy.context.scene
    cam = sc.camera
    cam.data.type = 'ORTHO'
    cam.data.ortho_scale = max(room.W, room.D) * 1.25 + 6
    cam.location = (room.W * 0.08, 0, 60); cam.rotation_euler = (0, 0, 0)
    sc.render.resolution_x, sc.render.resolution_y = 1800, 1100
    sc.render.filepath = os.path.join(mm.ART, 'renders', f'blockout_{room.id}_plan.png')
    bpy.context.scene.render.use_stamp_filename = False; bpy.ops.render.render(write_still=True)
    cam.data.type = 'PERSP'
    return out
