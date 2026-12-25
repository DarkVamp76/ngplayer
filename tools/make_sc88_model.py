# Builds the 3D model of the second MIDI sound module (a single-height desktop module, 310 x 60 x 225 mm, estimated from photographs):
# assets/models/midi-module-sc88.obj + .mtl. Geometry only: the front picture is made by tools/make_sc88_panel.py (assets/models/sc88-front.png);
# the parts that stand out of it (volume knob, round buttons, power slide) sit on the seats drawn there. Units: mm, x to the right, y up, z to the front.
# usage: python3 tools/make_sc88_model.py          then   python3 tools/bake_module.py sc88 > src/module_sc88_data.h
import math, os
PW, PH = 1860.0, 540.0                      # the front picture in pixels: the upper panel (rows 0..359) and the lower strip (rows 362..539)
UP, LO0 = 360.0, 362.0
W, D = 310.0, 225.0
H = PH * W / PW                             # 90 mm
ZSTEP = 2.5                                 # the lower strip stands this far in front of the upper panel
S = W / PW                                  # mm per pixel
def X(px): return (px - PW / 2) * S
def Y(py): return (PH - py) * S
here = os.path.dirname(os.path.abspath(__file__))
MD = os.path.join(here, '..', 'assets', 'models')

V = []; VT = []; groups = {}                # groups: material -> list of faces [(v, vt), ...]
def v(x, y, z):
    V.append((x, y, z)); return len(V)
def vt(u, w):
    VT.append((u, w)); return len(VT)
def face(mat, *idx):
    groups.setdefault(mat, []).append(idx)
def quad(mat, a, b, c, d_, uv=None):        # counter-clockwise seen from outside; uv: four (u, v) or None (a dummy uv)
    ia = [v(*p) for p in (a, b, c, d_)]
    if uv is None: uv = [(0, 0), (1, 0), (1, 1), (0, 1)]
    it = [vt(*t) for t in uv]
    face(mat, *[(ia[i], it[i]) for i in range(4)])
def box(mat, x0, y0, z0, x1, y1, z1):
    quad(mat, (x0, y0, z1), (x1, y0, z1), (x1, y1, z1), (x0, y1, z1))      # front
    quad(mat, (x1, y0, z0), (x0, y0, z0), (x0, y1, z0), (x1, y1, z0))      # back
    quad(mat, (x0, y0, z0), (x0, y0, z1), (x0, y1, z1), (x0, y1, z0))      # left
    quad(mat, (x1, y0, z1), (x1, y0, z0), (x1, y1, z0), (x1, y1, z1))      # right
    quad(mat, (x0, y1, z1), (x1, y1, z1), (x1, y1, z0), (x0, y1, z0))      # top
    quad(mat, (x0, y0, z0), (x1, y0, z0), (x1, y0, z1), (x0, y0, z1))      # bottom
def cyl(mat, cx, cy, z0, z1, r0, r1=None, n=36):          # a cylinder (or cone) along z, front radius r1
    r1 = r0 if r1 is None else r1
    for i in range(n):
        a0, a1 = 2 * math.pi * i / n, 2 * math.pi * (i + 1) / n
        p = lambda a, r, z: (cx + r * math.cos(a), cy + r * math.sin(a), z)
        quad(mat, p(a0, r0, z0), p(a1, r0, z0), p(a1, r1, z1), p(a0, r1, z1))          # the side
        ia = [v(*p(a0, r1, z1)), v(*p(a1, r1, z1)), v(cx, cy, z1)]; it = [vt(0, 0), vt(1, 0), vt(.5, 1)]
        face(mat, (ia[0], it[0]), (ia[1], it[1]), (ia[2], it[2]))                      # the front cap, a fan

# ---- the case --------------------------------------------------------------------------------------------------------------------------------------
zf, zb = D / 2, -D / 2
# front: the picture (u 0..1 over the width, v 0..1 from the bottom)
yl, yu = Y(LO0), Y(UP)                                       # top of the lower strip, bottom of the upper panel (a seam of 0.3 mm between them)
quad('sc_front', (-W / 2, yu, zf), (W / 2, yu, zf), (W / 2, H, zf), (-W / 2, H, zf), [(0, 1 - UP / PH), (1, 1 - UP / PH), (1, 1), (0, 1)])           # the upper panel
quad('sc_front', (-W / 2, 0, zf + ZSTEP), (W / 2, 0, zf + ZSTEP), (W / 2, yl, zf + ZSTEP), (-W / 2, yl, zf + ZSTEP), [(0, 0), (1, 0), (1, 1 - LO0 / PH), (0, 1 - LO0 / PH)])   # the lower strip, a little in front
quad('case_side', (-W / 2, yl, zf + ZSTEP), (W / 2, yl, zf + ZSTEP), (W / 2, yu, zf), (-W / 2, yu, zf))                                           # the seam between them
quad('case_side', (-W / 2, 0, zf), (-W / 2, 0, zf + ZSTEP), (-W / 2, yl, zf + ZSTEP), (-W / 2, yl, zf))                                            # the sides of the step
quad('case_side', (W / 2, 0, zf + ZSTEP), (W / 2, 0, zf), (W / 2, yl, zf), (W / 2, yl, zf + ZSTEP))
quad('case_top', (-W / 2, H, zf), (W / 2, H, zf), (W / 2, H, zb), (-W / 2, H, zb))
quad('case_rear', (W / 2, 0, zb), (-W / 2, 0, zb), (-W / 2, H, zb), (W / 2, H, zb))
quad('case_side', (-W / 2, 0, zb), (-W / 2, 0, zf), (-W / 2, H, zf), (-W / 2, H, zb))
quad('case_side', (W / 2, 0, zf), (W / 2, 0, zb), (W / 2, H, zb), (W / 2, H, zf))
quad('case_side', (-W / 2, 0, zb), (W / 2, 0, zb), (W / 2, 0, zf), (-W / 2, 0, zf))
# a thin bezel strip along the top edge of the front, and the vent slots in the top (as flat dark strips)
for i in range(11):
    x0 = -W / 2 + 22 + i * 7.0
    quad('btn_black', (x0, H + 0.05, zb + 24), (x0 + 3.0, H + 0.05, zb + 24), (x0 + 3.0, H + 0.05, zb + 24 + 78), (x0, H + 0.05, zb + 24 + 78))
# the rear: the sockets and the power inlet as dark blocks and metal rings
for i, px in enumerate((-100, -62, -24)):
    cyl('metal', px, 30, zb - 2.5, zb, 9.5, 9.5, 24)
    cyl('btn_black', px, 30, zb - 3.2, zb - 2.5, 7.0, 7.0, 24)
box('btn_black', 62, 14, zb - 6, 104, 46, zb)               # the AC inlet
# ---- the parts on the front ----------------------------------------------------------------------------------------------------------------------------
kx, ky = X(290), Y(108)                                     # the volume knob: a dark skirt and a knurled black knob with a mark
cyl('knob_dark', kx, ky, zf, zf + 2.0, 7.4, 7.4, 40)
cyl('knob_black', kx, ky, zf + 2.0, zf + 11.0, 6.4, 5.6, 40)
quad('knob_mark', (kx - 0.5, ky + 1.5, zf + 11.02), (kx + 0.5, ky + 1.5, zf + 11.02), (kx + 0.5, ky + 5.4, zf + 11.02), (kx - 0.5, ky + 5.4, zf + 11.02))
for i, py in enumerate((72, 148, 224)):                      # the round buttons (the lit one is made of the picture: its LED shows)
    cyl('btn_black', X(1230), Y(py), zf, zf + 1.6, 3.2, 2.9, 24)
cyl('btn_lit', X(1230), Y(300), zf, zf + 1.6, 3.2, 2.9, 24)
for bx in (1362, 1430):                                      # the two part buttons
    cyl('btn_black', X(bx), Y(68), zf, zf + 1.4, 2.5, 2.3, 20)
box('knob_black', X(62), Y(106), zf, X(104), Y(68), zf + 3.0)   # the power slide: a ridged cap on its seat
for i in range(6):
    gx = X(66) + i * 1.0
    quad('btn_black', (gx, Y(104), zf + 3.01), (gx + 0.5, Y(104), zf + 3.01), (gx + 0.5, Y(70), zf + 3.01), (gx, Y(70), zf + 3.01))
# the arrow buttons: low pads in front of the picture (their arrows are in the picture, a pad would cover them, so the pads are thin frames)
PAIRS = [(1604, 46), (1340, 122), (1604, 122), (1340, 200), (1604, 200), (1340, 278), (1604, 278)]
t = 0.9
for (px, py) in PAIRS:
    x0, x1, y0, y1 = X(px), X(px + 200), Y(py + 44), Y(py)
    box('btn_black', x0, y0, zf, x1, y0 + 0.9, zf + t); box('btn_black', x0, y1 - 0.9, zf, x1, y1, zf + t)
    box('btn_black', x0, y0, zf, x0 + 0.9, y1, zf + t); box('btn_black', x1 - 0.9, y0, zf, x1, y1, zf + t)

# the keys of the lower strip: low frames like the arrow pairs above (the arrows stay visible in the picture)
for (px, w) in ((960, 90), (1070, 90), (1240, 160), (1450, 160), (1660, 160)):
    x0, x1, y0, y1 = X(px), X(px + w), Y(LO0 + 76 + 40), Y(LO0 + 76); zl = zf + ZSTEP
    box('btn_black', x0, y0, zl, x1, y0 + 0.9, zl + t); box('btn_black', x0, y1 - 0.9, zl, x1, y1, zl + t)
    box('btn_black', x0, y0, zl, x0 + 0.9, y1, zl + t); box('btn_black', x1 - 0.9, y0, zl, x1, y1, zl + t)
mats = [m for m in ('sc_front', 'case_top', 'case_rear', 'case_side', 'btn_black', 'knob_dark', 'knob_black', 'knob_mark', 'metal', 'btn_lit') if m in groups]
with open(os.path.join(MD, 'midi-module-sc88.obj'), 'w') as f:
    f.write('# MIDI sound module, single height (%g x %g x %g mm), geometry only; made by tools/make_sc88_model.py, the front picture by tools/make_sc88_panel.py\nmtllib midi-module-sc88.mtl\n' % (W, H, D))
    for p in V: f.write('v %.4f %.4f %.4f\n' % p)
    for p in VT: f.write('vt %.5f %.5f\n' % p)
    for m in mats:
        f.write('o %s\ng %s\nusemtl %s\n' % (m, m, m))
        for fc in groups[m]: f.write('f ' + ' '.join('%d/%d' % (a, b) for a, b in fc) + '\n')
mtl = """newmtl sc_front
Ka 1 1 1
Kd 1 1 1
Ks 0.10 0.10 0.10
Ns 30
map_Kd sc88-front.png
newmtl case_top
Kd 0.13 0.13 0.145
Ks 0.08 0.08 0.08
newmtl case_side
Kd 0.12 0.12 0.135
newmtl case_rear
Kd 0.11 0.11 0.125
newmtl btn_black
Kd 0.05 0.05 0.055
Ks 0.20 0.20 0.20
Ns 40
newmtl btn_lit
Kd 0.95 0.36 0.17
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
"""
open(os.path.join(MD, 'midi-module-sc88.mtl'), 'w').write(mtl)
print('verts', len(V), 'faces', sum(len(g) for g in groups.values()), 'size', W, H, D)
