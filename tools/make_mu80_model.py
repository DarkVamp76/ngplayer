# Builds the 3D model of the third MIDI sound module (a Yamaha MU80 style single-height tone generator, 255 x 50 x 240 mm (the real unit measures 220 x 44 x 210 mm, scaled to the width of the picture), estimated from photographs):
# assets/models/midi-module-mu80.obj + .mtl. Geometry only: the front and the rear picture are made by tools/make_mu80_panel.py (assets/models/mu80-front.png,
# 2040 x 800: front in the upper half, rear in the lower half); the parts that stand out of it (knobs, jacks, keys, the MIDI sockets) sit on the seats drawn there.
# Units: mm, x to the right, y up, z to the front. The material order matters: the volume knob must be the first parts with the palette colours 5 (knob) and 6 (mark).
# usage: python3 tools/make_mu80_model.py          then   python3 tools/bake_module.py mu80 > src/module_mu80_data.h
import math, os
PW, PH = 2040.0, 400.0                      # one picture (front or rear) in pixels
W, H, D = 255.0, 50.0, 240.0
S = W / PW                                  # mm per pixel
def X(px): return (px - PW / 2) * S
def Y(py): return (PH - py) * S
here = os.path.dirname(os.path.abspath(__file__))
MD = os.path.join(here, '..', 'assets', 'models')
V = []; VT = []; groups = {}
def v(x, y, z):
    V.append((x, y, z)); return len(V)
def vt(u, w):
    VT.append((u, w)); return len(VT)
def face(mat, *idx): groups.setdefault(mat, []).append(idx)
def quad(mat, a, b, c, d_, uv=None):
    ia = [v(*p) for p in (a, b, c, d_)]
    if uv is None: uv = [(0, 0), (1, 0), (1, 1), (0, 1)]
    it = [vt(*t) for t in uv]
    face(mat, *[(ia[i], it[i]) for i in range(4)])
def box(mat, x0, y0, z0, x1, y1, z1):
    quad(mat, (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1)); quad(mat, (x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0))
    quad(mat, (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0)); quad(mat, (x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1))
    quad(mat, (x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0)); quad(mat, (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1))
def cyl(mat, cx, cy, z0, z1, r0, r1=None, n=24, back=False):      # along z; back=True: the cap faces -z (for the rear)
    r1 = r0 if r1 is None else r1
    sg = -1 if back else 1
    for i in range(n):
        a0, a1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        p = lambda a, r, z: (cx + r * math.cos(a), cy + r * math.sin(a), z)
        if back: quad(mat, p(a1, r0, z0), p(a0, r0, z0), p(a0, r1, z1), p(a1, r1, z1))
        else: quad(mat, p(a0, r0, z0), p(a1, r0, z0), p(a1, r1, z1), p(a0, r1, z1))
        if back: ia = [v(*p(a1, r1, z1)), v(*p(a0, r1, z1)), v(cx, cy, z1)]
        else: ia = [v(*p(a0, r1, z1)), v(*p(a1, r1, z1)), v(cx, cy, z1)]
        it = [vt(0, 0), vt(1, 0), vt(.5, 1)]
        face(mat, (ia[0], it[0]), (ia[1], it[1]), (ia[2], it[2]))

zf, zb = D / 2, -D / 2
# front (picture rows 0..399 = v 0.5 .. 1) and rear (rows 400..799 = v 0 .. 0.5)
quad('mu_front', (-W / 2, 0, zf), (W / 2, 0, zf), (W / 2, H, zf), (-W / 2, H, zf), [(0, 0.5), (1, 0.5), (1, 1), (0, 1)])
quad('mu_front', (W / 2, 0, zb), (-W / 2, 0, zb), (-W / 2, H, zb), (W / 2, H, zb), [(0, 0), (1, 0), (1, 0.5), (0, 0.5)])   # (the rear picture, as seen from behind)
quad('case_top', (-W / 2, H, zf), (W / 2, H, zf), (W / 2, H, zb), (-W / 2, H, zb))
quad('case_side', (-W / 2, 0, zb), (-W / 2, 0, zf), (-W / 2, H, zf), (-W / 2, H, zb))
quad('case_side', (W / 2, 0, zf), (W / 2, 0, zb), (W / 2, H, zb), (W / 2, H, zf))
quad('case_rear', (-W / 2, 0, zb), (W / 2, 0, zb), (W / 2, 0, zf), (-W / 2, 0, zf))                  # the bottom (the plain colour 1, which keeps the knob at the palette colours 5 and 6)
# the top: a set-back lid edge and ridges, like the ribbed cover of the real unit
box('case_top', -W / 2 - 0.6, H - 0.2, zf - 14, W / 2 + 0.6, H + 0.4, zb + 6)
for i in range(18):
    x0 = -W / 2 + 14 + i * 13.0
    quad('btn_black', (x0, H + 0.45, zb + 20), (x0 + 2.4, H + 0.45, zb + 20), (x0 + 2.4, H + 0.45, zf - 28), (x0, H + 0.45, zf - 28))
# ---- the rear: four MIDI sockets, the host switch, the mini DIN, the power inlet, two output jacks ---------------------------------------------------
for px in (190, 390, 590, 790):
    cyl('metal', X(px), Y(192), zb - 3.0, zb, 7.0, 7.0, 18, back=True)
    cyl('btn_black', X(px), Y(192), zb - 3.2, zb - 3.0, 5.2, 5.2, 18, back=True)
for a in range(5):                                           # the five pins of each DIN socket
    pass
box('btn_black', X(1118), Y(170), zb - 3.0, X(1222), Y(206), zb)                 # the host select switch: a slot with a slider
box('knob_dark', X(1118), Y(188), zb - 5.0, X(1146), Y(198), zb - 3.0)
cyl('metal', X(1430), Y(192), zb - 3.0, zb, 6.4, 6.4, 18, back=True); cyl('btn_black', X(1430), Y(192), zb - 3.2, zb - 3.0, 4.6, 4.6, 18, back=True)
box('btn_black', X(1578), Y(224), zb - 5.0, X(1642), Y(158), zb)                 # the DC inlet
for px in (1790, 1930):
    cyl('metal', X(px), Y(192), zb - 4.0, zb, 5.6, 5.6, 18, back=True); cyl('btn_black', X(px), Y(192), zb - 4.2, zb - 4.0, 3.8, 3.8, 18, back=True)
# ---- the parts on the front ------------------------------------------------------------------------------------------------------------------------------
kx, ky = X(314), Y(322)                                     # the power / volume knob: a dark skirt and a knurled black knob with a mark
cyl('knob_dark', kx, ky, zf, zf + 2.0, 6.8, 6.8, 28)
cyl('knob_black', kx, ky, zf + 2.0, zf + 9.0, 5.8, 5.2, 28)
quad('knob_mark', (kx - 0.5, ky + 1.5, zf + 9.02), (kx + 0.5, ky + 1.5, zf + 9.02), (kx + 0.5, ky + 4.9, zf + 9.02), (kx - 0.5, ky + 4.9, zf + 9.02))
for (px, py) in ((118, 198),):                               # the input jack: a gold ring, the dark socket in it
    cyl('gold', X(px), Y(py), zf, zf + 2.4, 5.2, 5.2, 24); cyl('btn_black', X(px), Y(py), zf + 2.4, zf + 2.45, 3.6, 3.6, 18)
ax, ay = X(316), Y(198)                                     # the input gain knob
cyl('ad_knob', ax, ay, zf, zf + 8.0, 5.8, 5.2, 28)
quad('ad_mark', (ax - 0.5, ay + 1.5, zf + 8.02), (ax + 0.5, ay + 1.5, zf + 8.02), (ax + 0.5, ay + 4.9, zf + 8.02), (ax - 0.5, ay + 4.9, zf + 8.02))
cyl('metal', X(126), Y(322), zf, zf + 1.2, 4.2, 4.2, 28); cyl('btn_black', X(126), Y(322), zf + 1.2, zf + 1.25, 2.6, 2.6, 24)     # the phones jack
for (t, px, py) in (('EDIT', 1600, 114), ('UTIL', 1512, 210), ('EFFECT', 1600, 210), ('MODE', 1512, 302), ('EQ', 1600, 302)):             # the round keys of the middle
    cyl('btn_black', X(px), Y(py), zf, zf + 1.5, 3.2, 2.9, 16)
cyl('btn_lit', X(1512), Y(114), zf, zf + 1.6, 3.2, 2.9, 16)                                                                           # PLAY, lit
for py in (114, 208, 300):                                  # the nine black keys at the right
    for px in (1744, 1837, 1930): cyl('btn_black', X(px), Y(py), zf, zf + 1.6, 4.0, 3.7, 18)
mats = [m for m in ('mu_front', 'case_top', 'case_rear', 'case_side', 'btn_black', 'knob_dark', 'knob_black', 'knob_mark', 'metal', 'btn_lit', 'gold', 'ad_knob', 'ad_mark') if m in groups]
with open(os.path.join(MD, 'midi-module-mu80.obj'), 'w') as f:
    f.write('# MIDI tone generator, single height (%g x %g x %g mm), geometry only; made by tools/make_mu80_model.py, the pictures by tools/make_mu80_panel.py\nmtllib midi-module-mu80.mtl\n' % (W, H, D))
    for p in V: f.write('v %.4f %.4f %.4f\n' % p)
    for p in VT: f.write('vt %.5f %.5f\n' % p)
    for m in mats:
        f.write('o %s\ng %s\nusemtl %s\n' % (m, m, m))
        for fc in groups[m]: f.write('f ' + ' '.join('%d/%d' % (a, b) for a, b in fc) + '\n')
mtl = """newmtl mu_front
Ka 1 1 1
Kd 1 1 1
Ks 0.10 0.10 0.10
Ns 30
map_Kd mu80-front.png
newmtl case_top
Kd 0.15 0.15 0.165
Ks 0.10 0.10 0.10
newmtl case_side
Kd 0.12 0.12 0.135
newmtl case_rear
Kd 0.11 0.11 0.125
newmtl btn_black
Kd 0.05 0.05 0.055
Ks 0.20 0.20 0.20
Ns 40
newmtl btn_lit
Kd 0.38 0.86 0.38
Ks 0.30 0.30 0.30
Ns 40
newmtl knob_black
Kd 0.04 0.04 0.045
Ks 0.30 0.30 0.30
Ns 60
newmtl knob_dark
Kd 0.08 0.08 0.09
Ks 0.15 0.15 0.15
newmtl knob_mark
Kd 0.85 0.85 0.88
newmtl metal
Kd 0.72 0.72 0.74
Ks 0.80 0.80 0.80
Ns 120
newmtl gold
Kd 0.80 0.63 0.20
Ks 0.90 0.80 0.40
Ns 150
newmtl ad_knob
Kd 0.045 0.045 0.05
Ks 0.30 0.30 0.30
Ns 60
newmtl ad_mark
Kd 0.80 0.80 0.83
"""
open(os.path.join(MD, 'midi-module-mu80.mtl'), 'w').write(mtl)
print('verts', len(V), 'faces', sum(len(g) for g in groups.values()), 'size', W, H, D)
