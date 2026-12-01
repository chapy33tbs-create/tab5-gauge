#!/usr/bin/env python3
"""Tab5 gauge, MODERN flat theme (1280x720). Same layout/calibration as the
silver design (draw_silver_tab5.py v26) but restyled: flat dark background,
flat matte silver dial (no brush/sheen/emboss), dark flat cards for the
indicator strip and lap panel, Noto Sans for all digital readouts, single
orange accent. Dial numerals keep the ST200-style Liberation Sans Bold."""
import math
import random
from PIL import Image, ImageDraw, ImageFont, ImageFilter

OUT = "/home/hatch/workspace/toughc5_gauge/gauge_tab5_modern_1280x720.png"
W, H = 1280, 720
BG = (15, 16, 19)
CARD = (23, 24, 28)
BORDER = (46, 49, 56)
WHITE = (238, 239, 242)
DIM = (148, 152, 160)
RED = (232, 52, 44)
INK = (26, 27, 30)
SUB = (96, 99, 105)
ACCENT = (255, 124, 28)
F_NUM = "/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf"
F_STACK = "/usr/share/fonts/truetype/liberation/LiberationSans-Bold.ttf"
F_TXT = "/usr/share/fonts/truetype/noto/NotoSans-Bold.ttf"
F_REG = "/usr/share/fonts/truetype/noto/NotoSans-Regular.ttf"

CAL = {0: 134.4, 3: 156.0, 4: 182.4, 5: 208.6, 6: 234.1, 7: 258.8,
       8: 283.2, 9: 307.9, 10: 333.6, 11: 359.8, 12: 385.0}


def phi_deg(rpm):
    pts = sorted(CAL.items())
    r = rpm / 1000.0
    if r <= pts[0][0]:
        return pts[0][1]
    for (k0, p0), (k1, p1) in zip(pts, pts[1:]):
        if k0 <= r <= k1:
            return p0 + (p1 - p0) * (r - k0) / (k1 - k0)
    return pts[-1][1]


def polar(cx, cy, r, phi):
    a = math.radians(phi)
    return (cx + r * math.sin(a), cy - r * math.cos(a))


def perp(phi):
    a = math.radians(phi)
    return (math.cos(a), math.sin(a))


def F(path, px):
    return ImageFont.truetype(path, int(px))


# ---------- background: dark glossy hairline metal ----------
def silver_band(w, h, seed):
    random.seed(seed)
    band = Image.new("RGB", (w, h))
    bd = ImageDraw.Draw(band)
    for yy in range(h):
        t = yy / h
        v = int(164 + 15 * math.sin(t * math.pi) - 6 * t)
        bd.line([(0, yy), (w, yy)], fill=(v, v, v + 3))
    for _ in range(w * h // 90):
        yy = random.randrange(h)
        xx = random.randrange(max(1, w - 60))
        ln = random.randrange(20, 120)
        dv = random.choice([-18, -12, 10, 16])
        bp = band.getpixel((xx, yy))
        bd.line([(xx, yy), (xx + ln, yy)],
                fill=tuple(max(0, min(255, bp[i] + dv)) for i in range(3)))
    return band


def paste_rounded(base, band, x, y, radius=14):
    m = Image.new("L", band.size, 0)
    ImageDraw.Draw(m).rounded_rectangle([0, 0, band.size[0], band.size[1]],
                                        radius=radius, fill=255)
    base.paste(band, (x, y), m)


img = Image.new("RGB", (W, H), (17, 18, 21))
_bd = ImageDraw.Draw(img)
for yy in range(H):  # gentle top light
    v = int(10 * (1 - yy / H))
    _bd.line([(0, yy), (W, yy)], fill=(17 + v, 18 + v, 21 + v))
random.seed(11)
for _ in range(9000):  # fine horizontal hairlines
    yy = random.randrange(H)
    xx = random.randrange(W - 80)
    ln = random.randrange(30, 260)
    dv = random.choice([-7, -5, -3, 3, 5, 8])
    bp = img.getpixel((xx, yy))
    _bd.line([(xx, yy), (xx + ln, yy)],
             fill=tuple(max(0, min(255, bp[i] + dv)) for i in range(3)))
for _ in range(260):  # sparse brighter streaks (polished scratches)
    yy = random.randrange(H)
    xx = random.randrange(W - 120)
    ln = random.randrange(60, 340)
    bp = img.getpixel((xx, yy))
    _bd.line([(xx, yy), (xx + ln, yy)],
             fill=tuple(min(255, bp[i] + 16) for i in range(3)))
_sheen = Image.new("L", (W, H), 0)
_shd = ImageDraw.Draw(_sheen)
_shd.polygon([(-100, 720), (420, 0), (760, 0), (240, 720)], fill=13)
_shd.polygon([(500, 720), (940, 0), (1060, 0), (620, 720)], fill=7)
_sheen = _sheen.filter(ImageFilter.GaussianBlur(70))
img = Image.composite(Image.new("RGB", (W, H), (235, 240, 248)), img, _sheen)

# ---------- dial (2x layer), flat matte silver ----------
DS = 1400
DC = DS // 2
FR = 672
dial = Image.new("RGB", (DS, DS), (0, 0, 0))
dd = ImageDraw.Draw(dial, "RGBA")
dd.ellipse([DC - FR, DC - FR, DC + FR, DC + FR], fill=(209, 211, 214))
shade = Image.new("L", (DS, DS), 0)
sd = ImageDraw.Draw(shade)
for r in range(FR, 0, -4):
    v = int(22 * (r / FR) ** 2)
    sd.ellipse([DC - r, DC - r, DC + r, DC + r], fill=v)
dial = Image.composite(Image.new("RGB", (DS, DS), (0, 0, 0)), dial, shade)
ish = Image.new("RGBA", (DS, DS), (0, 0, 0, 0))
isd = ImageDraw.Draw(ish)
isd.ellipse([DC - FR + 4, DC - FR + 4, DC + FR - 4, DC + FR - 4],
            outline=(0, 0, 0, 64), width=26)
ish = ish.filter(ImageFilter.GaussianBlur(16))
dial = Image.alpha_composite(dial.convert("RGBA"), ish).convert("RGB")
dd = ImageDraw.Draw(dial, "RGBA")

# ticks + numerals, flat
for rpm in range(0, 12001, 200):
    p = phi_deg(rpm)
    if rpm % 1000 == 0:
        r0, r1, wdt = 566, 652, 11
    else:
        r0, r1, wdt = 606, 652, 5
    x0, y0 = polar(DC, DC, r0, p)
    x1, y1 = polar(DC, DC, r1, p)
    dd.line([(x0, y0), (x1, y1)], fill=(26, 27, 30, 255), width=wdt)
for k in (0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12):
    p = phi_deg(k * 1000)
    x, y = polar(DC, DC, 452, p)
    dd.text((x, y), str(k), font=F(F_STACK, 122), fill=(26, 27, 30, 255),
            anchor="mm")
dd.text((DC, DC - 158), "kRPM", font=F(F_TXT, 40), fill=(96, 99, 105, 255),
        anchor="mm")

# gear position
dd.text((DC - 268, DC - 96), "POS", font=F(F_REG, 38),
        fill=(96, 99, 105, 255), anchor="ma")
dd.text((DC - 268 + 28, DC + 6), "4", font=F(F_STACK, 118),
        fill=RED + (255,), anchor="mm")

# needle: flat, subtle shadow
p = phi_deg(6800)
px_, py_ = perp(p)
tip = polar(DC, DC, 520, p)
base = polar(DC, DC, 34, p)
tail = polar(DC, DC, 108, p + 180)
wb, wt = 19, 12
poly = [(base[0] - px_ * wb, base[1] - py_ * wb),
        (base[0] + px_ * wb, base[1] + py_ * wb),
        (tip[0] + px_ * 3, tip[1] + py_ * 3),
        (tip[0] - px_ * 3, tip[1] - py_ * 3)]
tail_poly = [(base[0] - px_ * wt, base[1] - py_ * wt),
             (base[0] + px_ * wt, base[1] + py_ * wt),
             (tail[0] + px_ * wt * 0.7, tail[1] + py_ * wt * 0.7),
             (tail[0] - px_ * wt * 0.7, tail[1] - py_ * wt * 0.7)]
nsh = Image.new("RGBA", (DS, DS), (0, 0, 0, 0))
nsd = ImageDraw.Draw(nsh)
nsd.polygon([(x + 8, y + 12) for x, y in poly], fill=(0, 0, 0, 90))
nsd.polygon([(x + 8, y + 12) for x, y in tail_poly], fill=(0, 0, 0, 90))
nsh = nsh.filter(ImageFilter.GaussianBlur(7))
dial = Image.alpha_composite(dial.convert("RGBA"), nsh).convert("RGB")
dd = ImageDraw.Draw(dial, "RGBA")
dd.polygon(poly, fill=RED + (255,))
dd.polygon(tail_poly, fill=RED + (255,))
# hub: flat dark disc
dd.ellipse([DC - 62, DC - 62, DC + 62, DC + 62], fill=(34, 35, 39, 255))
dd.ellipse([DC - 62, DC - 62, DC + 62, DC + 62],
           outline=(96, 99, 105, 255), width=3)
dd.ellipse([DC - 10, DC - 10, DC + 10, DC + 10], fill=(150, 153, 158, 255))

# paste + flat bezel ring
HCX, HCY, DIA = 368, 360, 700
dial_small = dial.resize((DIA, DIA), Image.LANCZOS)
mask = Image.new("L", (DIA, DIA), 0)
ImageDraw.Draw(mask).ellipse([0, 0, DIA, DIA], fill=255)
img.paste(dial_small, (HCX - DIA // 2, HCY - DIA // 2), mask)
d = ImageDraw.Draw(img, "RGBA")
d.ellipse([HCX - 356, HCY - 356, HCX + 356, HCY + 356],
          outline=(30, 31, 35, 255), width=12)
d.ellipse([HCX - 363, HCY - 363, HCX + 363, HCY + 363],
          outline=(72, 75, 82, 255), width=2)
d = ImageDraw.Draw(img)


def tracked(xy, text, font, fill, tracking):
    x, y = xy
    for ch in text:
        d.text((x, y), ch, font=font, fill=fill, anchor="la")
        x += d.textlength(ch, font=font) + tracking


def tracked_r(x_right, y, text, font, fill, tracking):
    total = sum(d.textlength(c, font=font) + tracking for c in text) - tracking
    x = x_right - total
    for ch in text:
        d.text((x, y), ch, font=font, fill=fill, anchor="la")
        x += d.textlength(ch, font=font) + tracking


# ---------- in-dial readouts (uniform, modern type) ----------
def readout(x, y, label, value, unit):
    tracked((x, y), label, F(F_REG, 16), SUB, 1.0)
    d.text((x, y + 24), value, font=F(F_TXT, 34), fill=INK, anchor="la")
    vw = d.textlength(value, font=F(F_TXT, 34))
    d.text((x + vw + 7, y + 37), unit, font=F(F_TXT, 18), fill=SUB,
           anchor="la")


RX = 486
readout(RX, 200, "EGT", "685", "°C")
ox, oy, IS = 442, 300, 2.0
can = [(4, 6), (16, 6), (17, 8), (17, 12), (16, 13), (4, 13), (3, 12), (3, 8)]
spout = [(4, 7), (0, 2), (1.5, 1.8), (5, 5.5)]
cap = [(8.5, 3.2), (11.5, 3.2), (11.5, 6), (8.5, 6)]


def sc(pts):
    return [(ox + px * IS, oy + py * IS) for px, py in pts]


OINK = (40, 40, 44)
d.polygon(sc(spout), fill=OINK)
d.polygon(sc(can), fill=OINK)
d.polygon(sc(cap), fill=OINK)
d.ellipse([ox - 0.5 * IS, oy - 1.5 * IS, ox + 1.8 * IS, oy + 1.2 * IS],
          fill=OINK)
readout(RX, 292, "OIL PRESS", "4.2", "bar")
d.text((368, 418), "AFR", font=F(F_REG, 19), fill=SUB, anchor="ma")
d.text((368, 444), "12.8", font=F(F_TXT, 56), fill=INK, anchor="ma")
readout(RX, 384, "WATER", "91", "°C")
readout(RX + 120, 384, "OIL TEMP", "108", "°C")

# ---------- GPS speed ----------
tracked_r(1256, 14, "GPS SPEED", F(F_REG, 18), DIM, 2.0)
_sp = "87"
_sw = d.textlength(_sp, font=F(F_TXT, 100))
d.text((1256 - 78 - _sw, 36), _sp, font=F(F_TXT, 100), fill=WHITE, anchor="la")
d.text((1256 - 70, 108), "km/h", font=F(F_TXT, 24), fill=DIM, anchor="la")

# ---------- indicator strip (flat dark card) ----------
layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
ld2 = ImageDraw.Draw(layer)
ix0, iy0, ix1, iy1 = 770, 148, 1256, 252
ld2.rounded_rectangle([ix0, iy0, ix1, iy1], radius=14, fill=CARD + (255,),
                      outline=BORDER + (255,), width=2)
# GPS satellite (demo: fix OK = coloured)
gx, gy = ix0 + 30, iy0 + 52
ld2.ellipse([gx - 19, gy - 19, gx + 19, gy + 19], fill=(38, 148, 74, 46))
_ang = math.radians(-35)
_ca, _sa = math.cos(_ang), math.sin(_ang)


def _rot(u, v):
    return (gx + u * _ca - v * _sa, gy + u * _sa + v * _ca)


SAT = (168, 232, 186, 255)
SATD = (52, 120, 76, 255)
for sgn in (1, -1):
    p = [_rot(-2, sgn * 8), _rot(4, sgn * 8), _rot(4, sgn * 16),
         _rot(-2, sgn * 16)]
    ld2.polygon(p, fill=SAT, outline=SATD)
    for t in (10.7, 13.3):
        ld2.line([_rot(-2, sgn * t), _rot(4, sgn * t)], fill=SATD, width=1)
    ld2.line([_rot(1, sgn * 4), _rot(1, sgn * 8)], fill=SAT, width=2)
ld2.polygon([_rot(-5, -4), _rot(6, -4), _rot(6, 4), _rot(-5, 4)], fill=SAT,
            outline=SATD)
ld2.polygon([_rot(6, -3), _rot(11, 0), _rot(6, 3)], fill=SAT)
ld2.ellipse([gx + 6, gy + 8, gx + 10, gy + 12], fill=SAT)
for r in (7, 11):
    ld2.arc([gx + 2 - r, gy + 6 - r, gx + 2 + r, gy + 6 + r], start=300,
            end=30, fill=(120, 230, 155, 255), width=2)
# LOG: SD card (demo: logging = coloured)
rx, ry = ix0 + 91, iy0 + 52
_body = [(rx - 13, ry - 16), (rx + 5, ry - 16), (rx + 13, ry - 8),
         (rx + 13, ry + 16), (rx - 13, ry + 16)]
ld2.polygon(_body, fill=(203, 208, 213, 255), outline=(120, 126, 132, 255))
for _cx in (-9, -4, 1):
    ld2.line([rx + _cx, ry - 15, rx + _cx, ry - 10], fill=(90, 96, 102, 255),
             width=2)
ld2.rectangle([rx - 13, ry - 5, rx + 13, ry + 5], fill=(228, 44, 38, 255))
ld2.line([rx - 9, ry + 10, rx + 9, ry + 10], fill=(90, 96, 102, 255), width=2)
ld2.line([rx - 9, ry + 13, rx + 5, ry + 13], fill=(90, 96, 102, 255), width=2)
# CAN link (demo: linked = coloured)
cx, cy = ix0 + 152, iy0 + 52
LINK = (110, 195, 235, 255)
LINKD = (50, 110, 150, 255)
ld2.line([cx - 15, cy + 7, cx + 15, cy + 7], fill=LINK, width=3)
for nx in (cx - 13, cx + 13):
    ld2.line([nx, cy - 2, nx, cy + 7], fill=LINK, width=3)
    ld2.rounded_rectangle([nx - 6, cy - 14, nx + 6, cy - 2], radius=2,
                          fill=LINK, outline=LINKD)
ld2.ellipse([cx - 3, cy + 4, cx + 3, cy + 10], fill=LINK)
# battery (demo: normal = coloured)
bx, by = ix0 + 213, iy0 + 52
ld2.rounded_rectangle([bx - 15, by - 10, bx + 11, by + 10], radius=3,
                      outline=(215, 219, 224, 255), width=3)
ld2.rectangle([bx + 12, by - 4, bx + 16, by + 4], fill=(215, 219, 224, 255))
ld2.polygon([(bx + 2, by - 7), (bx - 5, by + 1), (bx - 1, by + 1),
             (bx - 3, by + 7), (bx + 5, by - 1), (bx + 1, by - 1)],
            fill=(245, 180, 60, 255))
# lap timing: stopwatch (demo: timing = coloured)
wx, wy2 = ix0 + 274, iy0 + 52
ld2.rectangle([wx - 3, wy2 - 20, wx + 3, wy2 - 14], fill=(225, 228, 232, 255))
ld2.ellipse([wx - 14, wy2 - 14, wx + 14, wy2 + 14],
            outline=(225, 228, 232, 255), width=3)
ld2.line([wx, wy2, wx + 7, wy2 - 7], fill=ACCENT + (255,), width=3)
ld2.ellipse([wx - 2, wy2 - 2, wx + 3, wy2 + 3], fill=ACCENT + (255,))
# warning lamps (off): OIL / WATER / EGT
for i in range(3):
    cx = ix0 + 335 + i * 61
    cy = iy0 + 52
    ld2.ellipse([cx - 13, cy - 13, cx + 13, cy + 13], fill=(40, 41, 46, 255),
                outline=(80, 84, 92, 255), width=2)
img = Image.alpha_composite(img.convert("RGBA"), layer).convert("RGB")
d = ImageDraw.Draw(img)

# ---------- lap panel (flat dark card) ----------
px0, py0, px1, py1 = 770, 270, 1256, 710
paste_rounded(img, silver_band(px1 - px0, py1 - py0, 7), px0, py0)
d = ImageDraw.Draw(img)
d.rounded_rectangle([px0, py0, px1, py1], radius=14,
                    outline=(105, 107, 113), width=2)
d.rounded_rectangle([px0 + 6, py0 + 6, px1 - 6, py1 - 6], radius=10,
                    outline=(242, 243, 245), width=1)
lx = px0 + 30
tracked((lx, py0 + 24), "CURRENT LAP", F(F_REG, 26), SUB, 2.2)
d.text((lx, py0 + 58), "0:47.382", font=F(F_TXT, 100), fill=INK, anchor="la")
d.line([lx, py0 + 182, px1 - 30, py0 + 182], fill=(150, 152, 158), width=2)
tracked((lx, py0 + 206), "BEST", F(F_REG, 26), (198, 92, 0), 2.0)
d.text((lx + 110, py0 + 198), "1:21.087", font=F(F_TXT, 72), fill=(198, 92, 0),
       anchor="la")
d.text((lx, py0 + 292), "2ND", font=F(F_TXT, 26), fill=SUB, anchor="la")
d.text((lx + 110, py0 + 288), "1:21.542", font=F(F_TXT, 60), fill=INK,
       anchor="la")
d.text((lx, py0 + 362), "3RD", font=F(F_TXT, 26), fill=SUB, anchor="la")
d.text((lx + 110, py0 + 358), "1:22.010", font=F(F_TXT, 60), fill=INK,
       anchor="la")

img.save(OUT)
print("saved", OUT, img.size)
