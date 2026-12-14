"""Which colliders a book's body overlaps as authored (3D separating axes), from a .bscene (PROBE-TEMP).
usage: python overlap.py scene.bscene item_id [item_id ...]"""
import sys
import xml.etree.ElementTree as ET

def qmul(a, b):
    ax, ay, az, aw = a; bx, by, bz, bw = b
    return (aw*bx + ax*bw + ay*bz - az*by, aw*by - ax*bz + ay*bw + az*bx, aw*bz + ax*by - ay*bx + az*bw, aw*bw - ax*bx - ay*by - az*bz)
def qrot(q, v):
    x, y, z, w = q
    vx, vy, vz = v
    tx = 2*(y*vz - z*vy); ty = 2*(z*vx - x*vz); tz = 2*(x*vy - y*vx)
    return (vx + w*tx + (y*tz - z*ty), vy + w*ty + (z*tx - x*tz), vz + w*tz + (x*ty - y*tx))
def dot(a, b): return a[0]*b[0] + a[1]*b[1] + a[2]*b[2]
def cross(a, b): return (a[1]*b[2]-a[2]*b[1], a[2]*b[0]-a[0]*b[2], a[0]*b[1]-a[1]*b[0])

boxes = []   # (centre, axes[3], half[3], name, item_id, dynamic)
def walk(el, pos, rot, scale, path, item, dyn):
    for o in el.findall('o'):
        p = [float(v)/1000 for v in o.get('pos', '0 0 0').split()]
        r = [float(v)/1000 for v in o.get('rot', '0 0 0 1000').split()]
        n = (sum(c*c for c in r) ** 0.5) or 1
        r = [c/n for c in r]
        s = float(o.get('scale', '1000'))/1000
        lp = qrot(rot, (p[0]*scale, p[1]*scale, p[2]*scale))
        wp = (pos[0]+lp[0], pos[1]+lp[1], pos[2]+lp[2])
        wr = qmul(rot, r)
        ws = scale*s
        name = path + '/' + o.get('name', '?')
        it = o.find("c[@n='MMItem']")
        my_item = it.get('item_id') if it is not None else item
        my_dyn = dyn or o.find("c[@n='RigidBody']") is not None
        for c in o.findall("c[@n='Collider']"):
            h = tuple(float(c.get(k, '0'))/1000*ws for k in ('half_x', 'half_y', 'half_z'))
            if c.get('shape') not in (None, '1000') or min(h) <= 0:
                continue
            ax = tuple(qrot(wr, a) for a in ((1, 0, 0), (0, 1, 0), (0, 0, 1)))
            boxes.append((wp, ax, h, name, my_item, my_dyn, o.find("c[@n='ConvexHull']") is not None))
        walk(o, wp, wr, ws, name, my_item, my_dyn)

def depth(A, B):
    """smallest overlap along the 15 axes (negative: apart)"""
    d = tuple(B[0][k] - A[0][k] for k in range(3))
    axes = list(A[1]) + list(B[1]) + [cross(a, b) for a in A[1] for b in B[1]]
    best = 1e9
    for L in axes:
        n = dot(L, L) ** 0.5
        if n < 1e-6: continue
        L = (L[0]/n, L[1]/n, L[2]/n)
        ra = sum(A[2][i]*abs(dot(A[1][i], L)) for i in range(3))
        rb = sum(B[2][i]*abs(dot(B[1][i], L)) for i in range(3))
        best = min(best, ra + rb - abs(dot(d, L)))
    return best

root = ET.parse(sys.argv[1]).getroot()
walk(root, (0, 0, 0), (0, 0, 0, 1), 1.0, '', None, False)
for want in sys.argv[2:]:
    mine = [b for b in boxes if b[4] == want and b[5]]
    print('==', want, 'body centre y %.4f' % mine[0][0][1] if mine else 'not found')
    for A in mine:
        for B in boxes:
            if B is A or B[4] == want: continue
            if sum((A[0][k]-B[0][k])**2 for k in range(3)) > (sum(A[2]) + sum(B[2]))**2: continue
            dp = depth(A, B)
            if dp > 0.001:
                print('  overlaps %s %s by %.1f mm (its centre y %.3f)%s' % ('book' if B[5] else 'STATIC', (B[4] or B[3])[-70:], dp*1000, B[0][1], ' hull' if B[6] else ''))
