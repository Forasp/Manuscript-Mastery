"""Photo vs model, aligned by a similarity transform (scale, rotation, shift) that maps the model's wrist-crease
midpoint and middle fingertip onto the photo's. Writes a sheet (photo | model | the PHOTO's outline in red over the
model) and prints edge offsets per height and the silhouette IoU above the wrist crease.
python compare.py <dir> <tag> <out.jpg>"""
import json, sys, math
import numpy as np
from PIL import Image, ImageDraw
S, tag, out = sys.argv[1], sys.argv[2], sys.argv[3]
P = json.loads(open(f'{S}/{tag}.json').read().split('JSON:')[1].splitlines()[0])['pts']
ph = Image.open(S + '/photo_r.png').convert('RGB'); pa = np.array(ph).astype(int)
pm = np.abs(pa - pa[5, 5]).sum(2) > 40
ppm = 800 / 0.26
sil0 = np.array(Image.open(f'{S}/{tag}_sil.png').convert('L')) > 128
clay0 = Image.open(f'{S}/{tag}_clay.png').convert('RGB')
def first_run_mid(m, y):
    r = np.nonzero(m[int(y)])[0]; g = np.nonzero(np.diff(r) > 1)[0]; e = r[g[0]] if len(g) else r[-1]; return (r[0] + e) / 2
def tip(m):
    ys, xs = np.nonzero(m); y = ys.min(); return np.array([xs[ys == y].mean(), y], float)
pw = 720                                                     # the photo's wrist crease row (this crop)
p_w = np.array([first_run_mid(pm, pw), pw], float); p_t = tip(pm[:pw - 200])
mw_y = P['wrist'][1] - 0.010 * ppm                           # the model's wrist crease: 1 cm above the wrist joint
m_w = np.array([first_run_mid(sil0, mw_y), mw_y], float); m_t = tip(sil0)
# anchor on the palm's centre at 40% of the hand's height (both edges are palm there, independent of the wrist's
# width) and the middle fingertip; the scale still comes from the wrist-crease-to-tip length
Lp0, Lm0 = np.linalg.norm(p_t - p_w), np.linalg.norm(m_t - m_w)
yp = pw - 0.40 * Lp0; ym = mw_y - 0.40 * Lm0
p_c = np.array([first_run_mid(pm, yp), yp]); m_c = np.array([first_run_mid(sil0, ym), ym])
vp, vm = p_t - p_c, m_t - m_c
k = Lp0 / Lm0; ang = math.atan2(vp[1], vp[0]) - math.atan2(vm[1], vm[0])
p_w, m_w = p_c, m_c                                          # the transform pivots on the palm centre
vp = p_t - (np.array([p_c[0], pw]))                          # (hand length for the % figures, below)
c, s_ = math.cos(ang), math.sin(ang)
# inverse map photo-space q -> model-space m = R^-1 (q - p_w) / k + m_w
a_, b_ = c / k, s_ / k; d_, e_ = -s_ / k, c / k
cx = m_w[0] - (a_ * p_w[0] + b_ * p_w[1]); cy = m_w[1] - (d_ * p_w[0] + e_ * p_w[1])
coef = (a_, b_, cx, d_, e_, cy)
clay = clay0.transform(ph.size, Image.AFFINE, coef, resample=Image.BILINEAR, fillcolor=(246, 246, 246))
mm = np.array(Image.fromarray((sil0 * 255).astype(np.uint8)).transform(ph.size, Image.AFFINE, coef, resample=Image.NEAREST)) > 128
edge = pm ^ np.roll(pm, 1, 0) | pm ^ np.roll(pm, 1, 1); edge = edge | np.roll(edge, 1, 0) | np.roll(edge, 1, 1)
ov = np.array(clay); ov[edge] = (220, 0, 0)
W = ph.size[0]
sheet = Image.new('RGB', (W * 3, ph.size[1] + 24), (240, 240, 240))
sheet.paste(ph, (0, 0)); sheet.paste(clay, (W, 0)); sheet.paste(Image.fromarray(ov), (2 * W, 0))
g = ImageDraw.Draw(sheet); H = ph.size[1]
g.text((6, H + 6), 'photo', fill=(0, 0, 0)); g.text((W + 6, H + 6), 'model ' + tag + ' (aligned: palm centre + middle fingertip; scale: wrist crease to tip)', fill=(0, 0, 0)); g.text((2 * W + 6, H + 6), 'photo outline (red) over the model', fill=(0, 0, 0))
sheet.save(out, quality=90)
L = np.linalg.norm(vp)
def runs(row):
    r = []; on = False
    for x, v in enumerate(row):
        if v and not on: s0 = x; on = True
        if not v and on: r.append((s0, x)); on = False
    return r
f = lambda x: round(x / L * 100, 1)
print('rotation applied', round(math.degrees(ang), 1), 'deg; edges in % of hand length (+ = model sticks out past the photo)')
for frac in np.arange(0.0, 0.58, 0.02):
    y = int(pw - L * frac); rp, rm = runs(pm[y]), runs(mm[y])
    if rp and rm: print(f'{frac:4.2f}  pinky {f(rp[0][0] - rm[0][0]):+5}   thumb-side {f(rm[0][1] - rp[0][1]):+5}')
# the pinky finger's outer edge (its leftmost x) from where it leaves the palm to its tip
print('pinky finger outer edge (+ = model further out):')
for frac in np.arange(0.58, 0.82, 0.02):
    y = int(pw - L * frac); rp, rm = runs(pm[y]), runs(mm[y])
    if rp and rm: print(f'{frac:4.2f}  {f(rp[0][0] - rm[0][0]):+5}')
def tipof(m):                                                  # the thumb tip: the rightmost point above the palm's base
    ys, xs = np.nonzero(m[:int(pw - L * 0.25)]); i = xs.argmax(); return np.array([xs[i], ys[i]], float)
tp, tm = tipof(pm), tipof(mm)
print('thumb tip: model minus photo (x, y) in % of hand length:', f(tm[0] - tp[0]), f(tm[1] - tp[1]), ' distance', f(np.linalg.norm(tm - tp)))
reg = np.zeros_like(pm); reg[:pw] = True
i = (pm & mm & reg).sum(); u = ((pm | mm) & reg).sum()
print('IoU above the wrist crease:', round(i / u * 100, 1), '%')
