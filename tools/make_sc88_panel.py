# Draws the front panel of the second MIDI sound module (own artwork, no brand names or logos): assets/models/sc88-front.png, 1860 x 360.
# A dark graphite single-height module: power, volume, phones and a MIDI input at the left, a wide amber display (part, instrument name, six parameters
# and a 16 part bar graph), four round buttons (all, mute and two map keys, the lower one lit), eight arrow buttons and two round part buttons at the right.
# The positions are shared with tools/make_sc88_model.py (the 3D parts sit on the seats drawn here) and with the bar graph of src/main.c
# (module_bars_update: SC88_BAR_* below, also printed at the end).
# usage: python3 tools/make_sc88_panel.py
import os, math, random
from PIL import Image, ImageDraw, ImageFont, ImageFilter
W, H = 1860, 360
FONT = '/usr/share/fonts/TTF/DejaVuSans.ttf'
BOLD = '/usr/share/fonts/TTF/DejaVuSans-Bold.ttf'
MONO = '/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf'
def font(p, s):
    try: return ImageFont.truetype(p, s)
    except OSError: return ImageFont.load_default()
img = Image.new('RGB', (W, H), (46, 47, 51))
d = ImageDraw.Draw(img)
for y in range(H):                                                  # the satin face: a soft gradient from the top, a little noise
    k = 1.0 - 0.16 * y / H
    d.line([(0, y), (W, y)], fill=(int(60 * k), int(61 * k), int(66 * k)))
random.seed(8)
px = img.load()
for _ in range(70000):
    x, y = random.randrange(W), random.randrange(H); r, g, b = px[x, y]; n = random.randint(-4, 4); px[x, y] = (r + n, g + n, b + n)
d = ImageDraw.Draw(img)
f_s, f_m, f_b = font(FONT, 19), font(BOLD, 21), font(BOLD, 24)
INK = (222, 222, 226)
def label(x, y, t, f=f_s, fill=INK, anchor='ma'):
    d.text((x, y), t, font=f, fill=fill, anchor=anchor)
def screw(x, y):
    d.ellipse((x - 9, y - 9, x + 9, y + 9), fill=(30, 30, 33)); d.line((x - 5, y - 3, x + 5, y + 3), fill=(96, 96, 102), width=2)

# ---- the left part: power, volume, phones, MIDI input -------------------------------------------------------------------------------------------
label(98, 24, 'POWER'); d.rounded_rectangle((52, 60, 150, 112), 6, fill=(20, 20, 22), outline=(10, 10, 12), width=3); d.rounded_rectangle((60, 66, 106, 106), 4, fill=(44, 44, 48))
label(290, 24, 'VOLUME')
d.ellipse((238, 56, 342, 160), fill=(30, 31, 34)); d.ellipse((246, 64, 334, 152), fill=(20, 20, 22))                   # the seat of the 3D knob (centre 290, 108)
d.ellipse((354, 138, 366, 150), fill=(190, 190, 196))                                                                # the dot at the knob
label(290, 166, 'PREVIEW (PUSH)', font(FONT, 16))
d.ellipse((62, 186, 222, 334), fill=(18, 18, 20)); d.ellipse((72, 196, 212, 324), fill=(34, 34, 38)); d.ellipse((82, 206, 202, 314), fill=(10, 10, 12))
for a in range(5):                                                                                                    # the five pins of the DIN socket
    ang = math.pi * (1 - a / 4.0); cx, cy = 142 + 38 * math.cos(ang), 268 - 38 * math.sin(ang)
    d.ellipse((cx - 6, cy - 6, cx + 6, cy + 6), fill=(160, 160, 166))
d.rectangle((136, 204, 148, 215), fill=(66, 66, 70))
label(142, 322, 'MIDI IN B', f_m)
d.ellipse((290 - 34, 226, 290 + 34, 294), fill=(18, 18, 20)); d.ellipse((290 - 26, 234, 290 + 26, 286), fill=(6, 6, 8)); label(290, 306, 'PHONES')

# ---- the display ----------------------------------------------------------------------------------------------------------------------------------
LX0, LY0, LX1, LY1 = 400, 40, 1128, 318
d.rounded_rectangle((LX0, LY0, LX1, LY1), 10, fill=(14, 14, 16)); d.rounded_rectangle((LX0 + 14, LY0 + 12, LX1 - 14, LY1 - 12), 4, fill=(255, 190, 40))
lcd = ImageDraw.Draw(img)
for y in range(LY0 + 12, LY1 - 12):
    k = 1.0 - 0.08 * (y - LY0 - 12) / (LY1 - LY0 - 24); lcd.line([(LX0 + 14, y), (LX1 - 14, y)], fill=(int(255 * k), int(196 * k), int(44 * k)))
ink = (66, 36, 4)
f_l, f_lb = font(MONO, 30), font(FONT, 14)
lcd.text((420, 54), 'A01', font=f_l, fill=ink); lcd.text((510, 54), '001', font=f_l, fill=ink); lcd.text((630, 54), 'Piano 1', font=f_l, fill=ink)
lcd.text((420, 94), 'PART', font=f_lb, fill=ink); lcd.text((510, 94), 'INSTRUMENT', font=f_lb, fill=ink)
names = ['LEVEL', 'PAN', 'REVERB', 'CHORUS', 'K SHIFT', 'MIDI CH']
for i, t in enumerate(names):
    y = 114 + (i // 2) * 58; x = 420 + (i % 2) * 112
    lcd.text((x, y), t, font=f_lb, fill=ink)
    for c in range(3): lcd.rectangle((x + c * 27, y + 30, x + c * 27 + 21, y + 36), fill=ink)
BX0, BX1, BY1 = 668, 1100, 280                                                                                       # the bar graph: 16 parts, 16 rows (the lowest always lit)
PITCH = 8.4
cw = (BX1 - BX0) / 16.0
heights = [3, 8, 2, 1, 1, 1, 6, 1, 6, 16, 2, 1, 1, 1, 1, 1]
for c in range(16):
    x = BX0 + c * cw
    for s in range(16):
        yy = BY1 - s * PITCH
        lcd.rectangle((x + 2, yy - 6.0, x + cw - 4, yy), fill=ink if s < heights[c] else (244, 184, 36))
    lcd.text((x + cw / 2, BY1 + 6), str(c + 1), font=font(FONT, 12), fill=ink, anchor='ma')
d.text((LX1, 4), 'Roland', font=font(BOLD, 34), fill=(236, 236, 240), anchor='ra')                                  # the lettering, above the right end of the display
label(LX0 + 30, LY1 + 2, 'DELAY', font(FONT, 15), anchor='la'); label((BX0 + BX1) / 2, LY1 + 2, 'PART', font(FONT, 15), anchor='ma')

# ---- the middle: four round buttons -----------------------------------------------------------------------------------------------------------------
MX0, MX1 = 1160, 1300
d.rectangle((MX0, 14, MX1, 346), fill=(24, 24, 27))
RB = [('ALL', False), ('MUTE', False), ('MAP', False), ('MAP', True)]                                                 # the last one is lit
RB_Y = [72, 148, 224, 300]
for (t, lit), cy in zip(RB, RB_Y):
    label(1230, cy - 48, t, f_m, anchor='ma')
    d.ellipse((1230 - 22, cy - 22, 1230 + 22, cy + 22), fill=(18, 18, 20)); d.ellipse((1230 - 17, cy - 17, 1230 + 17, cy + 17), fill=(72, 73, 78))
    if lit: d.ellipse((1230 - 13, cy - 13, 1230 + 13, cy + 13), fill=(255, 98, 46))
d.polygon([(1186, RB_Y[2] - 8), (1176, RB_Y[2] + 8), (1196, RB_Y[2] + 8)], fill=INK); d.polygon([(1186, RB_Y[3] + 8), (1176, RB_Y[3] - 8), (1196, RB_Y[3] - 8)], fill=INK)   # the map keys: up and down

# ---- the right part: two round part buttons, one instrument pair and six more arrow pairs -----------------------------------------------
d.rectangle((MX1 + 6, 14, W - 14, 346), fill=(52, 53, 58))
PAIRS = []                                                                                                           # (x0, y0) of the arrow buttons, the model puts them on the same spots
labels = ['LEVEL', 'PAN', 'REVERB', 'CHORUS', 'KEY SHIFT', 'MIDI CH']
RX = [1340, 1604]; PW, PH = 200, 44
label(1340 + 50, 20, 'PART', f_s, anchor='ma'); label(1604 + 100, 20, 'INSTRUMENT', f_s, anchor='ma')
for bx in (1362, 1430):                                                                                              # the two round part buttons
    d.ellipse((bx - 16, 52, bx + 16, 84), fill=(18, 18, 20)); d.ellipse((bx - 12, 56, bx + 12, 80), fill=(70, 71, 76))
d.polygon([(1362 - 5, 68), (1362 + 5, 62), (1362 + 5, 74)], fill=(200, 200, 205)); d.polygon([(1430 + 5, 68), (1430 - 5, 62), (1430 - 5, 74)], fill=(200, 200, 205))
PAIRS.append((1604, 46))                                                                                             # instrument
for i, t in enumerate(labels):
    col, row = i % 2, i // 2
    x0 = RX[col]; y0 = 122 + row * 78
    label(x0 + PW / 2, y0 - 28, t, f_s, anchor='ma'); PAIRS.append((x0, y0))
label(1340 + PW / 2, 346 - 20, 'DELAY', font(FONT, 15), anchor='ma')
for (x0, y0) in PAIRS:
    d.rounded_rectangle((x0, y0, x0 + PW, y0 + PH), 8, fill=(18, 18, 21), outline=(8, 8, 10), width=3)
    d.line((x0 + PW / 2, y0 + 4, x0 + PW / 2, y0 + PH - 4), fill=(42, 42, 46), width=2)
    cy = y0 + PH / 2
    d.polygon([(x0 + 64, cy), (x0 + 78, cy - 10), (x0 + 78, cy + 10)], fill=(150, 150, 156)); d.polygon([(x0 + PW - 64, cy), (x0 + PW - 78, cy - 10), (x0 + PW - 78, cy + 10)], fill=(150, 150, 156))
for sx in (22, W - 22):
    for sy in (22, H - 22): screw(sx, sy)
edge = Image.new('L', (W, H), 0); ed = ImageDraw.Draw(edge); ed.rectangle((0, 0, W - 1, H - 1), outline=255, width=8)
img = Image.composite(Image.new('RGB', (W, H), (16, 16, 18)), img, edge.filter(ImageFilter.GaussianBlur(7)).point(lambda v: int(v * 0.55)))

# ---- the lower strip (the second part of the front): the model name, the user instrument keys and four pairs of parameter keys ------------------------------
SH = 178; GAP = 2; TOTAL = H + GAP + SH
full = Image.new('RGB', (W, TOTAL), (10, 10, 12))
full.paste(img, (0, 0))
st = Image.new('RGB', (W, SH), (40, 41, 45)); sd = ImageDraw.Draw(st)
for y in range(SH):
    k = 1.0 - 0.14 * y / SH; sd.line([(0, y), (W, y)], fill=(int(52 * k), int(53 * k), int(58 * k)))
def slabel(x, y, t, f=f_s, fill=INK, anchor='ma'): sd.text((x, y), t, font=f, fill=fill, anchor=anchor)
slabel(110, 70, 'SOUND', font(FONT, 24), anchor='ls'); sd.text((204, 74), 'Canvas', font=font(BOLD, 48), fill=INK, anchor='ls'); sd.text((424, 74), 'SC-88', font=font(BOLD, 30), fill=(255, 150, 30), anchor='ls')
sd.ellipse((870, 80, 890, 100), fill=(26, 26, 28)); sd.ellipse((874, 84, 886, 96), fill=(8, 8, 10))                                   # a round key seat
def key_pair(x0, y0, w=190, h=40):
    sd.rounded_rectangle((x0, y0, x0 + w, y0 + h), 8, fill=(20, 20, 23), outline=(8, 8, 10), width=3)
    sd.line((x0 + w / 2, y0 + 4, x0 + w / 2, y0 + h - 4), fill=(44, 44, 48), width=2)
    return (x0, y0, w, h)
SW = 160                                                                                                                  # width of a key pair
GROUPS = [   # (x0, width, label lines above, effect label under)
    (960, 90, ['USER', 'INST'], 'EFX'), (1070, 90, ['', 'SELECT'], 'ON/OFF'),
    (1240, SW, ['VIB RATE', 'ATTACK'], 'EFX TYPE'), (1450, SW, ['VIB DEPTH', 'CUTOFF', 'DECAY'], 'EFX PARAM'), (1660, SW, ['VIB DELAY', 'RESONANCE', 'RELEASE'], 'EFX VALUE')]
keys = []
for (x0, w, lines, efx) in GROUPS:
    for j, t in enumerate(lines):
        if t: slabel(x0 + w / 2, 6 + (3 - len(lines)) * 11 + j * 21, t, font(FONT, 16))
    keys.append(key_pair(x0, 76, w))
    sd.line((x0, 124, x0 + w, 124), fill=(255, 150, 30), width=3); slabel(x0 + w / 2, 130, efx, font(BOLD, 15), fill=(255, 150, 30))
for (x0, y0, w, h) in keys:
    cy = y0 + h / 2
    sd.polygon([(x0 + w * 0.25 + 6, cy), (x0 + w * 0.25 + 18, cy - 9), (x0 + w * 0.25 + 18, cy + 9)], fill=(150, 150, 156)); sd.polygon([(x0 + w * 0.75 - 6, cy), (x0 + w * 0.75 - 18, cy - 9), (x0 + w * 0.75 - 18, cy + 9)], fill=(150, 150, 156))
for sx in (22, W - 22): sd.ellipse((sx - 9, SH - 31, sx + 9, SH - 13), fill=(30, 30, 33))
full.paste(st, (0, H + GAP))
img = full
here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, '..', 'assets', 'models', 'sc88-front.png')
img.save(out); print(out, img.size)
print('SC88_BAR x0 %g x1 %g bottom_row_y %g pitch %g (panel %d x %d)' % (BX0, BX1, BY1, PITCH, W, H))
print('knob centre (290, 108) r 44; round buttons x 1230 y', RB_Y, 'r 22; part buttons (1362, 68) (1430, 68) r 16; arrow pairs', PAIRS, 'size', PW, PH)
print('power slide box (60, 66)-(106, 106)')
