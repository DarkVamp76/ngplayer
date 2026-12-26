# Draws the front and the rear panel of the third MIDI sound module (a Yamaha MU80 style tone generator, drawn after photographs): assets/models/mu80-front.png,
# 2040 x 800 (the front in rows 0..399, the rear in rows 400..799). Own artwork: the lettering is plain text, there are no logos.
# A dark charcoal front with the A/D input jack and knob, phones and the power / volume knob at the left, a champagne coloured middle part with a large green
# display (a 16 part bar graph, the instrument name, bank and program, the part parameters) and six round keys, and at the right nine round black keys.
# The positions are shared with tools/make_mu80_model.py (the 3D parts sit on the seats drawn here) and with the bar graph of src/main.c (module_bars_update).
# usage: python3 tools/make_mu80_panel.py
import os, math, random
from PIL import Image, ImageDraw, ImageFont
W, H = 2040, 400
FONT = '/usr/share/fonts/TTF/DejaVuSans.ttf'
BOLD = '/usr/share/fonts/TTF/DejaVuSans-Bold.ttf'
MONO = '/usr/share/fonts/TTF/DejaVuSansMono-Bold.ttf'
def font(p, s):
    try: return ImageFont.truetype(p, s)
    except OSError: return ImageFont.load_default()
img = Image.new('RGB', (W, 2 * H), (40, 40, 44))
d = ImageDraw.Draw(img)
for y in range(H):                                                  # the satin front: a soft gradient, a little noise
    k = 1.0 - 0.14 * y / H
    d.line([(0, y), (W, y)], fill=(int(48 * k), int(48 * k), int(53 * k)))
random.seed(80)
px = img.load()
for _ in range(60000):
    x, y = random.randrange(W), random.randrange(H); r, g, b = px[x, y]; n = random.randint(-4, 4); px[x, y] = (r + n, g + n, b + n)
d = ImageDraw.Draw(img)
INK = (226, 226, 230)
def label(x, y, t, f, fill=INK, anchor='ma'): d.text((x, y), t, font=f, fill=fill, anchor=anchor)
f_s, f_m, f_b = font(FONT, 20), font(BOLD, 22), font(BOLD, 28)

# ---- the left part ----------------------------------------------------------------------------------------------------------------------------------
d.text((36, 18), 'YAMAHA', font=font(BOLD, 52), fill=(236, 236, 240))
label(188, 84, 'A/D', f_m); label(188, 106, 'INPUT', f_m)
for i in range(7): d.ellipse((151 + i * 7 - 1.5, 136 - 1.5, 151 + i * 7 + 1.5, 136 + 1.5), fill=(170, 170, 176))      # the dotted scale of the input gain
AD_JACK = (118, 198); AD_KNOB = (316, 198)                                                                           # the gold-ringed input jack and its gain knob
d.ellipse((AD_JACK[0] - 52, AD_JACK[1] - 52, AD_JACK[0] + 52, AD_JACK[1] + 52), fill=(26, 26, 28))
d.ellipse((AD_KNOB[0] - 52, AD_KNOB[1] - 52, AD_KNOB[0] + 52, AD_KNOB[1] + 52), fill=(26, 26, 28))
PH = (126, 322); PV = (314, 322)                                                                                     # phones, power / volume knob
label(PH[0], 258, 'PHONES', f_m); label(PV[0] + 6, 246, 'POWER/VOL', f_m); label(PV[0] + 6, 380, 'PUSH ON/OFF', font(FONT, 16))
d.ellipse((PH[0] - 34, PH[1] - 34, PH[0] + 34, PH[1] + 34), fill=(20, 20, 22)); d.ellipse((PH[0] - 22, PH[1] - 22, PH[0] + 22, PH[1] + 22), fill=(6, 6, 8))
d.ellipse((PV[0] - 52, PV[1] - 52, PV[0] + 52, PV[1] + 52), fill=(26, 26, 28))

# ---- the middle: the champagne panel and the green display ----------------------------------------------------------------------------------------
MX0, MY0, MX1, MY1 = 438, 18, 1672, 382
d.rounded_rectangle((MX0, MY0, MX1, MY1), 8, fill=(30, 30, 32))
for y in range(MY0 + 3, MY1 - 3):                                    # the champagne plate
    k = 1.0 - 0.10 * (y - MY0) / (MY1 - MY0); d.line([(MX0 + 3, y), (MX1 - 3, y)], fill=(int(184 * k), int(172 * k), int(146 * k)))
BR = (60, 52, 40)
d.text((516, 28), 'TONE GENERATOR', font=font(FONT, 21), fill=BR)
d.text((792, 18), 'MU80', font=font(BOLD, 54), fill=BR)
LX0, LY0, LX1, LY1 = 507, 78, 1337, 330                              # the display window
d.rounded_rectangle((LX0 - 4, LY0 - 4, LX1 + 4, LY1 + 4), 6, fill=(54, 48, 38))
for y in range(LY0, LY1):                                            # the backlit green, brighter in the middle
    k = 1.0 - 0.18 * abs((y - LY0) / (LY1 - LY0) - 0.45)
    d.line([(LX0, y), (LX1, y)], fill=(int(116 * k), int(206 * k), int(34 * k)))
INKG = (20, 54, 12); OFFG = (96, 176, 30)                           # the dark ink and the segments that are off (a faint grid)
BX0, BX1, BY1 = 531, 931, 206                                        # the bar graph: 16 parts, 12 rows, the lowest always lit (module_bars_update)
PITCH = 10.0; RH = 7.0
cwid = (BX1 - BX0) / 16.0
heights = [3, 8, 2, 1, 1, 1, 6, 1, 6, 12, 2, 1, 1, 1, 1, 1]
for c in range(16):
    x = BX0 + c * cwid
    for s in range(12):
        yy = BY1 - s * PITCH
        d.rectangle((x + 2, yy - RH, x + cwid - 4, yy), fill=INKG if s < heights[c] else OFFG)
    d.text((x + cwid / 2, BY1 + 8), str(c + 1), font=font(FONT, 13), fill=INKG, anchor='ma')
d.text((BX0 - 8, BY1 - 6), 'A1', font=font(FONT, 11), fill=INKG, anchor='ra')
d.rectangle((768, 262, 878, 318), outline=INKG, width=3)
for i in range(7): d.rectangle((772 + i * 15, 264, 782 + i * 15, 300), fill=INKG)                                       # a keyboard icon
d.text((1316, 292), '+0', font=font(MONO, 36), fill=INKG, anchor='rm')
# the instrument name, bank/program, part, level bars, pan and send fans are drawn live (module_bars_update)
for x, t in ((568, 'PART'), (668, 'MIDI'), (822, 'BANK/PGM#'), (938, 'VOL'), (1000, 'EXP'), (1059, 'PAN'), (1130, 'REV'), (1190, 'CHO'), (1250, 'VAR'), (1316, 'KEY')):
    d.text((x, 352), t, font=font(FONT, 17), fill=BR, anchor='ma')
d.text((1352, 90), 'GM', font=font(BOLD, 34), fill=(30, 30, 32)); d.text((1352, 138), 'XG', font=font(BOLD, 44), fill=(30, 30, 32))    # plain text where the logos are
for i, t in enumerate(('XG', 'TG300B', 'C/M', 'PERFORM')): d.text((1352, 252 + i * 20), t, font=font(FONT, 14), fill=BR)

# ---- the six round keys of the middle (the lit one, PLAY, is made of the picture) --------------------------------------------------------------------
KEYS = [('PLAY', 1512, 114), ('EDIT', 1600, 114), ('UTIL', 1512, 210), ('EFFECT', 1600, 210), ('MODE', 1512, 302), ('EQ', 1600, 302)]
for t, x, y in KEYS:
    d.ellipse((x - 26, y - 26, x + 26, y + 26), fill=(80, 76, 66))
    d.text((x, y - 58), t, font=font(FONT, 20), fill=BR, anchor='ma')
d.ellipse((1512 - 20, 114 - 20, 1512 + 20, 114 + 20), fill=(96, 220, 96))                                                  # the lit PLAY key

# ---- the right part: nine round black keys --------------------------------------------------------------------------------------------------------------
RX = [1744, 1837, 1930]; RY = [114, 208, 300]
for y in RY:
    for x in RX: d.ellipse((x - 33, y - 33, x + 33, y + 33), fill=(20, 20, 22))
label(1744, 46, 'MUTE/', f_m); label(1744, 68, 'SOLO', f_m)
d.text((1884, 44), '\u2212 PART +', font=f_m, fill=INK, anchor='ma'); d.line((1810, 76, 1960, 76), fill=INK, width=2); label(1884, 80, 'ALL', font(FONT, 17), anchor='ma')
label(1744, 156, 'ENTER', f_m)
d.text((1884, 156), '\u25c0 SELECT \u25b6', font=f_m, fill=INK, anchor='ma')
label(1744, 250, 'EXIT', f_m)
d.text((1884, 250), '\u2212 VALUE +', font=f_m, fill=INK, anchor='ma')

# ---- the rear (rows 400..799) ----------------------------------------------------------------------------------------------------------------------------
RO = H
for y in range(H):
    k = 1.0 - 0.10 * y / H; d.line([(0, RO + y), (W, RO + y)], fill=(int(46 * k), int(46 * k), int(50 * k)))
d.line((60, RO + 60, 1010, RO + 60), fill=INK, width=2)
d.text((540, RO + 34), 'MIDI', font=f_m, fill=INK, anchor='ma')
for x, t in ((190, 'THRU'), (390, 'OUT'), (590, 'IN-A'), (790, 'IN-B')): label(x, RO + 296, t, f_m)
for x in (190, 390, 590, 790):                                       # the four DIN sockets (the ring and the pins are 3D parts on these seats)
    d.ellipse((x - 62, RO + 130, x + 62, RO + 254), fill=(24, 24, 26))
label(1170, RO + 40, 'HOST SELECT', f_m)
d.line((1118, RO + 118, 1118, RO + 150), fill=INK, width=2); d.line((1170, RO + 118, 1170, RO + 150), fill=INK, width=2); d.line((1222, RO + 118, 1222, RO + 150), fill=INK, width=2)
label(1118, RO + 240, 'MIDI', font(FONT, 18)); label(1170, RO + 262, 'PC-2', font(FONT, 18)); label(1222, RO + 240, 'Mac', font(FONT, 18)); label(1196, RO + 284, 'PC-1', font(FONT, 18))
label(1430, RO + 296, 'TO HOST', f_m); label(1610, RO + 296, 'DC IN', f_m)
d.text((1880, RO + 60), 'OUTPUT', font=f_m, fill=INK, anchor='ma')
label(1790, RO + 296, 'R', f_m); label(1930, RO + 296, 'L/MONO', f_m)
d.rectangle((1500, RO + 350, 1660, RO + 380), fill=(214, 168, 70)); d.text((1506, RO + 352), 'LX01015', font=font(MONO, 22), fill=(60, 40, 10))
d.text((1380, RO + 356), 'SER NO.', font=f_m, fill=INK)
img.save(os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'assets', 'models', 'mu80-front.png'))
print('mu80-front.png written: bars x %d .. %d, bottom %d, pitch %.1f, row %.1f' % (BX0, BX1, BY1, PITCH, RH))
