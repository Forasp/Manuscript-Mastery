# SPDX-License-Identifier: GPL-3.0-or-later
# SPDX-FileCopyrightText: 2026 Forasp
"""The Reaction Mass pieces' heavily worn look, painted over the as-generated one (2026-12-21).

    blender -b --factory-startup -P art/blender/scripts/paint_rm_worn.py -- <as-generated src.glb> <plain.glb> <name> case|frame|rib|door|pedestal [--bake|--kept|--glow]

Tripo's own "heavily worn" pass came out flatter than its first one, so the wear is painted here, on the plain piece's
mesh and UVs, from its as-generated maps: paint chipped to bare metal along the real edges and in patches (a rust rim
round each chip), rust running down from the bolts and chips, grime in the recesses and up from the floor, scuffs at foot
and hand height. The edges and recesses come from the Tripo high mesh's curvature; everything is laid out in metres on
the piece's faces (not in UV space), so nothing breaks at a UV seam. No light is painted in (no AO: the recess mask only
places dirt). --bake first bakes the as-generated maps onto the piece (a piece whose only look is this one: the door, the
pedestal). --kept paints the opposite, a well-kept one (the cases' _Clean): the same paint, metal and lit strips with most
of the grime and rust taken off, and light wear left on the edges. --glow (name: the plain case) writes its lit strips' and lamps' emissive maps, one per look:
<name>_emissive as generated (dirt dims it), _Worn_emissive dimmer and patchy, _Clean_emissive even. Writes art/textures/baked/<name>_basecolor.png and _orm.png; tools/rm_materials.py takes them from there."""
import os
import sys
import zlib

import bpy
import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
BAKE = '--bake' in sys.argv
if BAKE:
    sys.argv.remove('--bake')
KEPT = '--kept' in sys.argv
if KEPT:
    sys.argv.remove('--kept')
GLOW = '--glow' in sys.argv
if GLOW:
    sys.argv.remove('--glow')
import bake_rm_wear as W              # noqa: E402  (reads the same four arguments)
import mm_common as mm                # noqa: E402

F, NAME, KIND = W.F, W.NAME, W.KIND
PLAIN = os.path.basename(W.PLAIN)[:-4]
N = 1024
RNG = np.random.default_rng(zlib.crc32(PLAIN.encode()))
MM = 0.002                            # the face grids' cell: 2 mm


# ---------------------------------------------------------------- maps off the meshes --
def emit_bake(low, src, kind):
    """position / normal of the low mesh, or the high mesh's curvature, as an N x N x 3 float array (rows bottom up)."""
    sc = bpy.context.scene
    sc.render.engine = 'CYCLES'; sc.cycles.device = 'CPU'; sc.cycles.samples = 1
    m = bpy.data.materials.new('_probe'); m.use_nodes = True
    nt = m.node_tree; nt.nodes.clear()
    out = nt.nodes.new('ShaderNodeOutputMaterial'); em = nt.nodes.new('ShaderNodeEmission'); g = nt.nodes.new('ShaderNodeNewGeometry')
    nt.links.new(g.outputs[{'position': 'Position', 'normal': 'True Normal', 'curve': 'Pointiness'}[kind]], em.inputs['Color'])
    nt.links.new(em.outputs[0], out.inputs[0])
    img = bpy.data.images.new('_' + kind, N, N, alpha=False, float_buffer=True); img.colorspace_settings.name = 'Non-Color'
    tm = m if kind != 'curve' else bpy.data.materials.new('_tgt')
    tm.use_nodes = True
    t = tm.node_tree.nodes.new('ShaderNodeTexImage'); t.image = img; tm.node_tree.nodes.active = t
    low.data.materials.clear(); low.data.materials.append(tm)
    low.data.polygons.foreach_set('material_index', [0] * len(low.data.polygons))
    bpy.ops.object.select_all(action='DESELECT')
    if kind == 'curve':
        src.data.materials.clear(); src.data.materials.append(m)
        src.data.polygons.foreach_set('material_index', [0] * len(src.data.polygons))
        src.select_set(True)
    low.select_set(True); bpy.context.view_layer.objects.active = low
    bpy.ops.object.bake(type='EMIT', use_selected_to_active=kind == 'curve', cage_extrusion=0.01, max_ray_distance=0.05,
                        margin=16, use_clear=True)
    a = np.empty(N * N * 4, np.float32); img.pixels.foreach_get(a)
    return a.reshape(N, N, 4)[..., :3]


def load(kind):
    im = bpy.data.images.load(os.path.join(mm.BAKED, f'{NAME if BAKE else PLAIN}_{kind}.png'), check_existing=False)
    im.colorspace_settings.name = 'Non-Color'          # the file's own values
    a = np.empty(im.size[0] * im.size[1] * 4, np.float32); im.pixels.foreach_get(a)
    a = a.reshape(im.size[1], im.size[0], 4)[..., :3]
    return a


def save(a, kind, look=''):
    im = mm._new_image(f'{NAME}{look}_{kind}_w', N, 'Non-Color')
    p = np.ones((N, N, 4), np.float32); p[..., :3] = a.clip(0, 1)
    im.pixels.foreach_set(p.ravel())
    im.filepath_raw = os.path.join(mm.BAKED, f'{NAME}{look}_{kind}.png'); im.file_format = 'PNG'; im.save()


# ------------------------------------------------------------------------- noise, blur --
def step(x, a, b):
    t = ((x - a) / (b - a)).clip(0, 1)
    return t * t * (3 - 2 * t)


def noise3(p, size, seed):
    """Value noise, 0-1, at points p (m); size: its feature size (m, or one per axis)."""
    q = p / np.asarray(size) + 100.0
    i = np.floor(q).astype(np.int64); f = q - i; f = f * f * (3 - 2 * f)
    out = 0.0
    for c in range(8):
        o = np.array([c & 1, c >> 1 & 1, c >> 2 & 1])
        k = i + o
        h = (k[..., 0] * 73856093 ^ k[..., 1] * 19349663 ^ k[..., 2] * 83492791 ^ seed * 2654435761) & 0xffffffff
        h = (h ^ h >> 15) * 2246822519 & 0xffffffff
        h = (h ^ h >> 13) * 3266489917 & 0xffffffff
        out = out + ((h ^ h >> 16) & 0xffff) / 65535.0 * np.prod(np.where(o, f, 1 - f), -1)
    return out


def fbm(p, size, seed, octaves=4):
    size = np.asarray(size, float); s = w = 0.0
    for k in range(octaves):
        a = 0.55 ** k
        s = s + a * noise3(p, size / 2 ** k, seed + k); w += a
    return s / w


def blur(a, r):
    """Three box passes each way (rows, columns): near a Gaussian of r cells."""
    r = max(1, int(round(r)))
    for ax in (0, 1):
        for _ in range(3):
            pad = [(0, 0), (0, 0)]; pad[ax] = (r + 1, r)
            c = np.cumsum(np.pad(a, pad, mode='edge'), ax)
            n = a.shape[ax]
            a = (np.take(c, np.arange(2 * r + 1, n + 2 * r + 1), ax) - np.take(c, np.arange(0, n), ax)) / (2 * r + 1)
    return a


# ---------------------------------------------------------------------- the face grids --
class Faces:
    """The piece's four upright sides as grids in metres (height x across): texels in, masks out."""
    def __init__(self, pos, nrm, ok):
        self.lo, self.hi = pos[ok].min(0), pos[ok].max(0)
        side = np.abs(nrm[..., 0]) > np.abs(nrm[..., 1])
        self.face = np.where(side, np.where(nrm[..., 0] > 0, 0, 1), np.where(nrm[..., 1] > 0, 2, 3))
        u = np.where(side, pos[..., 1] - self.lo[1], pos[..., 0] - self.lo[0])
        self.shape = tuple(int((self.hi[k] - self.lo[k]) / MM) + 3 for k in (2,)) + (int(max(self.hi[0] - self.lo[0], self.hi[1] - self.lo[1]) / MM) + 3,)
        self.r = ((pos[..., 2] - self.lo[2]) / MM).astype(int).clip(0, self.shape[0] - 1)
        self.c = (u / MM).astype(int).clip(0, self.shape[1] - 1)
        self.ok = ok

    def put(self, v, k):
        g = np.zeros(self.shape); s = self.ok & (self.face == k)
        np.maximum.at(g, (self.r[s], self.c[s]), v[s])
        return g

    def get(self, grids):
        out = np.zeros(self.r.shape)
        for k, g in enumerate(grids):
            s = self.face == k
            out[s] = g[self.r[s], self.c[s]]
        return out


def paint_under(G, c, lit, r):
    """The paint beneath the dirt: over ~r metres of each face, the mean of the cleaner (lighter) half of the colour."""
    L = c.mean(-1); out = c.copy(); r = r / MM
    for k in range(4):
        s = G.ok & (G.face == k) & (lit < 0.3)
        if not s.any():
            continue
        at = (G.r[s], G.c[s])
        def spread(v, w):
            g, n = np.zeros(G.shape), np.zeros(G.shape)
            np.add.at(g, at, v * w); np.add.at(n, at, w)
            return blur(g, r)[at] / np.maximum(blur(n, r)[at], 1e-6)
        one = np.ones(int(s.sum())); w = one
        for _ in range(2):
            w = np.where(L[s] >= spread(L[s], w) * 0.97, 1.0, 0.03)
        out[s] = np.stack([spread(c[s][:, j], w) for j in range(3)], -1)
    return out


def runs(g, length):
    """Each cell's value carried down its column, fading over `length` cells and wandering a little sideways."""
    out = np.zeros_like(g); cur = np.zeros(g.shape[1])
    keep = np.exp(-1.0 / (length * RNG.uniform(0.35, 1.5, g.shape[1])))
    for r in range(g.shape[0] - 1, -1, -1):
        cur = np.maximum(cur * keep, g[r])
        if r % 23 == 0:
            j = RNG.integers(-1, 2); cur = np.maximum(cur * 0.92, 0.75 * np.roll(cur, j))
        out[r] = cur
    return out


def scratches(shape, bands, count):
    """Straight scuff marks: mostly level, crowded in the height bands (m, m, weight)."""
    g = np.zeros(shape)
    tot = sum(b[2] for b in bands)
    for z0, z1, w in bands:
        for _ in range(int(count * w / tot)):
            r, c = RNG.uniform(z0, z1) / MM, RNG.uniform(0, shape[1])
            L = RNG.gamma(2.0, 14); a = RNG.normal(0, 0.35)
            t = np.arange(0, L, 0.7)
            rr, cc = (r + t * np.sin(a)).astype(int), (c + t * np.cos(a)).astype(int)
            s = (rr >= 0) & (rr < shape[0]) & (cc >= 0) & (cc < shape[1])
            v = RNG.uniform(0.35, 1.0)
            for dr in (0, 1):                 # two cells wide, so a texel cannot step over it
                q = (rr[s] + dr).clip(0, shape[0] - 1); g[q, cc[s]] = np.maximum(g[q, cc[s]], v)
    return g


CYAN, AMBER = np.array([0.20, 0.85, 0.80]), np.array([1.0, 0.58, 0.18])


def glow_maps(base, pos, nrm, z, ok):
    """The cases' lights by their colour (and, for B's pale lamps, their place) -> an emissive map per look."""
    r, g, b = base[..., 0], base[..., 1], base[..., 2]
    mx, mn = base.max(-1), base.min(-1); sat = (mx - mn) / np.maximum(mx, 1e-3)
    x, y = np.abs(pos[..., 0]), pos[..., 1]
    cyan = (b > r * 1.35) & (g > r * 1.35) & (mx > 0.30) & (sat > 0.30)
    amber = (r > b * 1.7) & (g > r * 0.55) & (g > b * 1.2) & (mx > 0.42) & (z > 1.9)          # (their amber is all in the hoods)
    if PLAIN[-1] == 'B':
        amber = (r > b * 1.18) & (g > r * 0.72) & (mx > 0.60) & (z > 1.75) & (z < 2.15) & (x > 0.40)
    out = {}
    for k, m in (('cyan', cyan), ('amber', amber)):
        out[k] = step(blur((m & ok).astype(float), 2), 0.42, 0.75)          # (specks of the colour elsewhere drop out)
    lum = np.zeros_like(mx)
    for k, col in (('cyan', CYAN), ('amber', AMBER)):
        s = out[k] > 0.5
        print('KEEP', NAME, k, 'texels', int(s.sum()), *(('x', np.round(np.percentile(pos[s][:, 0], (2, 50, 98)), 2), 'z', np.round(np.percentile(z[s], (2, 50, 98)), 2)) if s.any() else ()), flush=True)
        if s.any():
            lum = np.where(s, (mx / np.percentile(mx[s], 85)).clip(0, 1), lum)
    col = out['cyan'][..., None] * CYAN + out['amber'][..., None] * AMBER
    patch = step(fbm(pos, 0.06, 211), 0.38, 0.62)
    save((col * (0.15 + 0.85 * lum ** 1.5)[..., None]).astype(np.float32), 'emissive')
    for look, k in (('_Worn', (0.10 + 0.75 * patch) * (0.1 + 0.9 * lum ** 2)), ('_Clean', 0.80 + 0.20 * lum)):
        save((col * k[..., None]).astype(np.float32), 'emissive', look)


def mix(a, col, m):
    return a * (1 - m[..., None]) + np.asarray(col, float) * m[..., None]


def main():
    mm.reset_scene()
    src = F.import_src(); W.place(src)
    low = W.low_of()
    W.match_depth(src, low)
    if BAKE:
        F.bake_from(src, low, NAME, keep_uv=True)
        nrm_png = os.path.join(mm.BAKED, f'{NAME}_normal.png')      # (its normal map with it: the same UVs)
        assert os.path.exists(nrm_png)
    base, orm = load('basecolor').astype(float), load('orm').astype(float)
    bpy.context.view_layer.objects.active = src
    import bmesh
    bm = bmesh.new(); bm.from_mesh(src.data); bmesh.ops.remove_doubles(bm, verts=bm.verts[:], dist=1e-5); bm.to_mesh(src.data); bm.free()
    pos = emit_bake(low, None, 'position').astype(float)
    nrm = emit_bake(low, None, 'normal').astype(float)
    if GLOW:
        ok = np.abs(nrm).sum(-1) > 0.1
        glow_maps(base, pos, nrm, pos[..., 2], ok)
        print('RM_GLOW', NAME, flush=True)
        return
    cur = emit_bake(low, src, 'curve')[..., 0].astype(float)
    ok = (np.abs(nrm).sum(-1) > 0.1)
    hit = ok & (cur > 0)
    p5, p50, p95 = np.percentile(cur[hit], (5, 50, 95))
    edge = np.where(hit, ((cur - p50) / max(p95 - p50, 1e-4)).clip(0, 1.6), 0)      # 1: among the sharpest twentieth
    dent = np.where(hit, ((p50 - cur) / max(p50 - p5, 1e-4)).clip(0, 1.6), 0)
    G = Faces(pos, nrm, ok)
    H = G.hi[2] - G.lo[2]
    z = pos[..., 2] - G.lo[2]
    # lamps and lit strips (strong cyan or amber) keep their colour under a thin film
    mx, mn = base.max(-1), base.min(-1)
    lit = ((mx > 0.45) & ((mx - mn) / np.maximum(mx, 1e-3) > 0.55) & ((base[..., 2] > base[..., 0] * 1.4) | (base[..., 0] > 0.75))).astype(float)
    lit = step(blur(lit, 2), 0.3, 0.6)
    keep = np.zeros((N, N))
    if KIND == 'door':                                             # the handle's teal light: how the door is found
        keep = ((base[..., 2] > base[..., 0] * 1.2) & (base[..., 1] > base[..., 0] * 1.15) & (mx > 0.16)
                & (z > 0.95) & (z < 1.5) & (pos[..., 0] > 0.85)).astype(float)
    elif KIND == 'pedestal':                                       # the gold plate the engraved note lies on
        keep = ((base[..., 0] > base[..., 2] * 1.7) & (base[..., 1] > base[..., 2] * 1.4) & (mx > 0.14) & (nrm[..., 2] > 0.35)
                & (np.abs(pos[..., 0]) < 0.36)).astype(float)
    if KIND == 'door':                                             # the glass of it glows (not its metal rim): <name>_emissive.png
        glass = step(blur(keep, 1.5), 0.45, 0.8) * (z > 1.0) * (z < 1.45)
        lum = (base.mean(-1) / max(float(np.percentile(base.mean(-1)[glass > 0.5], 90)), 1e-3)).clip(0, 1)
        save((np.array([0.22, 0.85, 0.80]) * (glass * (0.35 + 0.65 * lum))[..., None]).astype(np.float32), 'emissive')
        print('KEEP glow', round(float(glass[ok].mean()), 4), flush=True)
    if keep.any():                                                 # (closed over its own dark details, a soft rim)
        keep = step(blur(step(blur(keep, 7), 0.10, 0.22), 2), 0.35, 0.65)
        print('KEEP', NAME, round(float(keep[ok].mean()), 4), 'x', np.round(np.percentile(pos[keep > 0.5][:, 0], (2, 98)), 2),
              'y', np.round(np.percentile(pos[keep > 0.5][:, 1], (2, 98)), 2), 'z', np.round(np.percentile(z[keep > 0.5], (2, 98)), 2), flush=True)
    coarse, mid, fine = fbm(pos, 0.35, 11), fbm(pos, 0.07, 23), fbm(pos, 0.03, 37, 4)

    if KEPT:
        # designed colour (the lit strips' cyan and amber, red paint) is not dirt: it neither changes nor bleeds
        sat = (mx - mn) / np.maximum(mx, 1e-3)
        r_, g_, b_ = base[..., 0], base[..., 1], base[..., 2]
        hue = ((sat > 0.25) & (b_ > r_ * 1.15)) | ((sat > 0.42) & (g_ < r_ * 0.47) & (mx > 0.16)) | ((sat > 0.42) & (mx > 0.55))
        own = np.maximum(lit, step(blur(hue.astype(float), 1.5), 0.25, 0.6))
        under = paint_under(G, base, np.maximum(own, step(blur(hue.astype(float), 4), 0.05, 0.2)), 0.05)
        rel = (base.mean(-1) + 0.02) / (under.mean(-1) + 0.02)              # below 1: dirt, or a real dark detail
        off = (0.66 - 0.36 * step(rel, 0.5, 0.22)) * step(rel, 1.0, 0.8)      # only what is darker goes, and the darkest marks
        rusty = step(r_ - b_ * 1.45, 0.0, 0.05) * (sat > 0.3)                 # (vents, gaps) go least; rust goes most
        off = np.maximum(off, 0.85 * rusty) * (1 - own)
        c = base + (under - base) * off[..., None]
        c = c * (0.98 + 0.14 * (coarse[..., None] - 0.5))
        c = mix(c, (0.10, 0.09, 0.08), 0.30 * step(dent, 0.45, 1.2) * (1 - lit))        # a little left in the recesses
        rub = step(0.55 * edge * (0.5 + 0.8 * mid) + 0.8 * (fine - 0.5), 0.60, 0.66) * (1 - lit)
        c = mix(c, (0.60, 0.61, 0.62), 0.75 * rub)
        rough = (orm[..., 1] * 0.55 + 0.12); met = orm[..., 2].copy()
        rough = rough * (1 - rub) + 0.32 * rub; met = met * (1 - rub) + 0.95 * rub
        bad = ~ok
        c[bad] = base[bad]; rough[bad] = orm[..., 1][bad]; met[bad] = orm[..., 2][bad]
        save(c.astype(np.float32), 'basecolor')
        save(np.stack([np.ones_like(rough), rough, met], -1).astype(np.float32), 'orm')
        print('RM_KEPT', NAME, {'edge wear': round(float(rub[ok].mean()), 3), 'lit': round(float(lit[ok].mean()), 4)}, flush=True)
        return
    # WHERE: hands and feet reach some heights more than others (a frame hangs out of reach: even wear)
    foot = step(z, 0.45, 0.05) if KIND != 'frame' else np.zeros_like(z)
    hand = np.exp(-((z - (0.95 if KIND == 'pedestal' else 1.15)) / 0.28) ** 2) if KIND != 'frame' else np.zeros_like(z)

    # chips: along the edges, and patches out in the open; crisp, ragged
    want = 0.55 * edge * (0.45 + 0.9 * mid) + 0.62 * step(mid, 0.48, 0.66) * step(coarse, 0.38, 0.56) + 0.20 * foot + 0.16 * hand
    ragged = want + 1.0 * (fine - 0.5)
    chip = step(ragged, 0.46, 0.50); rim = step(ragged, 0.30, 0.40)
    # rust that has spread under the paint: broad, mottled patches round the low, wet and handled places
    bloom = step(fbm(pos, 0.16, 97, 5) + 0.10 * foot + 0.05 * hand + 0.05 * edge.clip(0, 1), 0.58, 0.70) * (0.45 + 0.75 * fine).clip(0, 1)

    # rust: weeping from the bolts (small raised spots) and the larger chips, down each face
    down = []
    for k in range(4):
        e = blur(G.put(edge, k), 2)
        bolt = step(e - blur(e, 14), 0.12, 0.32)
        seed = np.maximum(bolt * (RNG.random(G.shape) > 0.45), 0.8 * G.put(chip, k) * (RNG.random(G.shape) > 0.975))
        s = runs(seed, 0.22 / MM)
        down.append(np.maximum(blur(s, 1), 0.7 * blur(runs(seed * (RNG.random(G.shape) > 0.6), 0.6 / MM), 1)))
    streak = G.get(down) * step(np.abs(nrm[..., 2]), 0.85, 0.5)
    streak = step(streak * (0.55 + 0.9 * fbm(pos, (0.012, 0.012, 0.2), 51, 3)), 0.20, 0.75)

    # grime: in the recesses, up from the floor, and lying in broad stains; soot under the top
    grime = (0.75 * step(dent, 0.15, 0.9) * (0.55 + 0.7 * mid) + 0.75 * step(z, 0.55, 0.0) * step(coarse * 0.6 + mid * 0.4, 0.3, 0.6) * (KIND != 'frame')
             + 0.6 * step(coarse, 0.45, 0.7) * (0.4 + 0.8 * mid) + 0.35 * step(nrm[..., 2], 0.5, 0.9)).clip(0, 1)
    drip = step(fbm(pos, (0.03, 0.03, 0.45), 131, 4) + 0.10 * step(z, H * 0.35, H) , 0.56, 0.70)      # soot run down the faces
    grime = np.maximum(grime, 0.75 * drip * (0.5 + 0.6 * mid)).clip(0, 1)
    wash = step(fbm(pos, (0.05, 0.05, 0.6), 71), 0.45, 0.75)       # water marks, long and upright

    bands = [(0.0, H, 1.0)] if KIND == 'frame' else [(0.02, 0.4, 1.3), (0.85, min(1.45, H), 1.0), (0.0, H, 0.6)]
    scuff = G.get([scratches(G.shape, bands, 260 * H / 2.4) for _ in range(4)])

    # THE PAINT: aged first (dulled, stained), then broken through
    c = base.copy()
    g = c.mean(-1, keepdims=True)
    c = (c * 0.82 + g * 0.18) * (0.72 + 0.4 * coarse[..., None])
    c = mix(c, (0.30, 0.25, 0.18), 0.30 * wash)
    c = mix(c, (0.27, 0.155, 0.095), 0.75 * bloom * (1 - lit))
    c = mix(c, (0.15, 0.095, 0.065), 0.90 * (rim * (1 - lit)))                       # rusted primer round a chip
    metal = np.stack([0.50 + 0.25 * (fine - 0.5)] * 3, -1) * np.array([0.98, 1.0, 1.02])
    bare = chip * (1 - lit)
    rusty = step(fbm(pos, 0.03, 83), 0.50, 0.66)                                     # some of the bare metal has gone over
    m_col = metal * (1 - 0.8 * rusty[..., None]) + np.array([0.28, 0.16, 0.10]) * 0.8 * rusty[..., None]
    c = c * (1 - bare[..., None]) + m_col * bare[..., None]
    c = mix(c, (0.33, 0.175, 0.095), 0.80 * streak * (1 - 0.6 * lit))
    c = mix(c, (0.62, 0.62, 0.61), 0.6 * scuff * (1 - lit))
    c = mix(c, (0.075, 0.062, 0.05), 0.80 * grime * (1 - 0.7 * lit) * (1 - 0.45 * bare))
    # and its surface: bare metal shines, rust and dirt do not
    rough, met = orm[..., 1], orm[..., 2]
    rough = rough * 0.6 + 0.3; met = met * 0.7
    for v_r, v_m, m in ((0.9, 0.05, 0.85 * bloom * (1 - lit)), (0.85, 0.1, rim * (1 - lit)), (0.36, 0.95, bare * (1 - rusty)), (0.85, 0.2, bare * rusty),
                        (0.88, 0.05, 0.85 * streak), (0.35, 0.9, 0.6 * scuff), (0.92, 0.0, 0.85 * grime)):
        rough = rough * (1 - m) + v_r * m; met = met * (1 - m) + v_m * m
    # what must stay readable: a thin film over the as-generated look, no more
    k = 0.92 * keep
    c = c * (1 - k[..., None]) + base * (0.92 + 0.12 * coarse[..., None]) * k[..., None]
    rough = rough * (1 - k) + orm[..., 1] * k; met = met * (1 - k) + orm[..., 2] * k
    bad = ~ok
    c[bad] = base[bad]; rough[bad] = orm[..., 1][bad]; met[bad] = orm[..., 2][bad]
    save(c.astype(np.float32), 'basecolor')
    save(np.stack([np.ones_like(rough), rough, met], -1).astype(np.float32), 'orm')
    cov = lambda m: round(float(m[ok].mean()), 3)
    print('RM_WORN', NAME, {'chips': cov(bare), 'bloom': cov(bloom), 'streaks': cov(streak), 'grime': cov(grime), 'scuffs': cov(scuff), 'lit': cov(lit)}, flush=True)


main()
