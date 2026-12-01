#!/usr/bin/env python3
"""Silver gauge face for Tab5 (1280x720, 16:9) — dial drawn fully in code,
with 3D depth rendering: recessed face with inner shadow, bezel with
metallic gradient, embossed numerals/ticks (shadow + highlight), needle
with soft cast shadow and bevel, domed hub, inset AFR window, glass sheen.
Calibration: measured Stack ST200 geometry (phi_deg); numerals in
Liberation Sans Bold (closest match to the ST200 digit shapes).
Layout: dial left (oil + water inside the dial, right), lap panel right,
fine carbon-Kevlar surround. Demo values, needle at 6,800 rpm."""
import math
import random
from PIL import Image, ImageDraw, ImageFont, ImageFilter

OUT = "/home/hatch/workspace/toughc5_gauge/gauge_silver_tab5_v26_1280x720.png"
W, H = 1280, 720
WHITE = (240, 240, 236)
DIM = (170, 170, 166)
RED = (208, 30, 38)
DARK = (28, 28, 30)
INK = (22, 22, 25)
SUB = (88, 88, 94)
DORANGE = (198, 92, 0)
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


# ---------- background: fine carbon-Kevlar over the whole frame ----------
cell = 18
tex = Image.new("RGB", (W + cell, H + cell), (12, 12, 10))
td = ImageDraw.Draw(tex, "RGBA")


def draw_cell(x, y, base_col, hi_col):
    td.rounded_rectangle([x + 1, y + 1, x + cell - 1, y + cell - 1],
                         radius=cell * 0.28, fill=base_col + (255,))
    for r in range(int(cell * 0.42), 0, -2):
        a = int(120 * (1 - r / (cell * 0.42)))
        td.ellipse([x + cell * 0.30 - r, y + cell * 0.30 - r,
                    x + cell * 0.30 + r, y + cell * 0.30 + r],
                   fill=hi_col + (a,))


for j in range((H + cell) // cell + 1):
    for i in range((W + cell) // cell + 1):
        if (i + j) % 2 == 0:
            draw_cell(i * cell, j * cell, (16, 16, 16), (88, 88, 88))
        else:
            draw_cell(i * cell, j * cell, (126, 134, 8), (198, 204, 56))
img = tex.crop((0, 0, W, H)).point(lambda v: int(v * 0.85)).convert("RGB")

# ---------- the dial (2x layer), with depth ----------
DS = 1400
DC = DS // 2
FR = 672
dial = Image.new("RGB", (DS, DS), (0, 0, 0))
dd = ImageDraw.Draw(dial, "RGBA")

# face: brushed silver
dd.ellipse([DC - FR, DC - FR, DC + FR, DC + FR], fill=(204, 206, 208))
random.seed(5)
for _ in range(5200):
    yy = random.randrange(DS)
    xx = random.randrange(DS - 120)
    ln = random.randrange(20, 110)
    dv = random.choice([-9, -6, 6, 9])
    bp = dial.getpixel((xx, yy))
    if (xx - DC) ** 2 + (yy - DC) ** 2 < FR * FR:
        dd.line([(xx, yy), (xx + ln, yy)],
                fill=tuple(max(0, min(255, bp[i] + dv)) for i in range(3)))
# bowl shading: darker toward the rim (face sits in a recess)
shade = Image.new("L", (DS, DS), 0)
sd = ImageDraw.Draw(shade)
for r in range(FR, 0, -4):
    v = int(40 * (r / FR) ** 2)
    sd.ellipse([DC - r, DC - r, DC + r, DC + r], fill=v)
dial = Image.composite(Image.new("RGB", (DS, DS), (0, 0, 0)), dial, shade)
# soft top-left light
light = Image.new("L", (DS, DS), 0)
ld = ImageDraw.Draw(light)
ld.ellipse([DC - 560, DC - 640, DC + 240, DC + 160], fill=26)
light = light.filter(ImageFilter.GaussianBlur(120))
dial = Image.composite(Image.new("RGB", (DS, DS), (255, 255, 255)), dial,
                       light)
dd = ImageDraw.Draw(dial, "RGBA")

# inner shadow at the top of the recess + highlight at the bottom
ish = Image.new("RGBA", (DS, DS), (0, 0, 0, 0))
isd = ImageDraw.Draw(ish)
isd.ellipse([DC - FR + 6, DC - FR + 6, DC + FR - 6, DC + FR - 6],
            outline=(0, 0, 0, 150), width=44)
ish = ish.filter(ImageFilter.GaussianBlur(26))
dial = Image.alpha_composite(dial.convert("RGBA"), ish).convert("RGB")
ihl = Image.new("RGBA", (DS, DS), (0, 0, 0, 0))
ihd = ImageDraw.Draw(ihl)
ihd.arc([DC - FR + 8, DC - FR + 8, DC + FR - 8, DC + FR - 8],
        start=20, end=160, fill=(255, 255, 255, 120), width=26)
ihl = ihl.filter(ImageFilter.GaussianBlur(20))
dial = Image.alpha_composite(dial.convert("RGBA"), ihl).convert("RGB")
dd = ImageDraw.Draw(dial, "RGBA")

# ticks: shadow pass then face pass (embossed print)
for shadow in (True, False):
    for rpm in range(0, 12001, 200):
        p = phi_deg(rpm)
        if rpm % 1000 == 0:
            r0, r1, wdt = 566, 652, 11
        else:
            r0, r1, wdt = 606, 652, 5
        o = 3 if shadow else 0
        x0, y0 = polar(DC, DC + o, r0, p)
        x1, y1 = polar(DC, DC + o, r1, p)
        col = (0, 0, 0, 100) if shadow else (22, 22, 25, 255)
        dd.line([(x0, y0), (x1, y1)], fill=col, width=wdt)

# numerals: highlight + shadow + face (stamped depth)
for k in (0, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12):
    p = phi_deg(k * 1000)
    x, y = polar(DC, DC, 452, p)
    col = (22, 22, 25)
    fnt = F(F_STACK, 122)
    dd.text((x - 2, y - 2), str(k), font=fnt, fill=(255, 255, 255, 130),
            anchor="mm")
    dd.text((x + 3, y + 4), str(k), font=fnt, fill=(0, 0, 0, 110),
            anchor="mm")
    dd.text((x, y), str(k), font=fnt, fill=col + (255,), anchor="mm")

# kRPM label above hub
dd.text((DC + 2, DC - 158 + 3), "kRPM", font=F(F_TXT, 40),
        fill=(0, 0, 0, 90), anchor="mm")
dd.text((DC, DC - 158), "kRPM", font=F(F_TXT, 40), fill=(70, 70, 74, 255),
        anchor="mm")

# gear position: POS label + red digit, left of hub
dd.text((DC - 268, DC - 96), "POS", font=F(F_REG, 38),
        fill=(80, 80, 82, 255), anchor="ma")
dd.text((DC - 268 + 28 + 3, DC + 6 + 4), "4", font=F(F_STACK, 118),
        fill=(0, 0, 0, 100), anchor="mm")
dd.text((DC - 268 + 28, DC + 6), "4", font=F(F_STACK, 118),
        fill=RED + (255,), anchor="mm")

# needle: soft cast shadow, then the needle with a bevel highlight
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
nsd.polygon([(x + 14, y + 20) for x, y in poly], fill=(0, 0, 0, 130))
nsd.polygon([(x + 14, y + 20) for x, y in tail_poly], fill=(0, 0, 0, 130))
nsh = nsh.filter(ImageFilter.GaussianBlur(9))
dial = Image.alpha_composite(dial.convert("RGBA"), nsh).convert("RGB")
dd = ImageDraw.Draw(dial, "RGBA")
dd.polygon(poly, fill=RED + (255,))
dd.polygon(tail_poly, fill=RED + (255,))
bev = [(base[0] - px_ * wb, base[1] - py_ * wb),
       (tip[0] - px_ * 3, tip[1] - py_ * 3),
       (tip[0] - px_ * 1, tip[1] - py_ * 1 + 6),
       (base[0] - px_ * wb * 0.2, base[1] - py_ * wb * 0.2 + 6)]
dd.polygon(bev, fill=(238, 110, 112, 200))

# hub: domed cap — concentric shading + specular spot
for r in range(64, 0, -4):
    t = r / 64
    v = int(118 - 78 * t)
    dd.ellipse([DC - r + int(6 * t), DC - r + int(8 * t),
                DC + r + int(6 * t), DC + r + int(8 * t)],
               fill=(v, v, v + 4, 255))
dd.ellipse([DC - 64, DC - 64, DC + 64, DC + 64],
           outline=(52, 52, 56, 255), width=3)
dd.ellipse([DC - 36, DC - 36, DC + 36, DC + 36], fill=(22, 22, 24, 255),
           outline=(90, 90, 94, 255), width=3)
dd.ellipse([DC - 20, DC - 26, DC + 2, DC - 8], fill=(255, 255, 255, 120))
dd.ellipse([DC - 9, DC - 9, DC + 9, DC + 9], fill=(165, 165, 170, 255))

# glass sheen: soft diagonal reflection across the face
sheen = Image.new("L", (DS, DS), 0)
shd = ImageDraw.Draw(sheen)
shd.polygon([(DC - 700, DC - 180), (DC - 60, DC - 700),
             (DC + 260, DC - 700), (DC - 380, DC - 180)], fill=30)
sheen = sheen.filter(ImageFilter.GaussianBlur(60))
dial = Image.composite(Image.new("RGB", (DS, DS), (255, 255, 255)), dial,
                       sheen)

# paste the dial, then draw the bezel (metallic ring) on the canvas
HCX, HCY, DIA = 368, 360, 700
dial_small = dial.resize((DIA, DIA), Image.LANCZOS)
mask = Image.new("L", (DIA, DIA), 0)
ImageDraw.Draw(mask).ellipse([0, 0, DIA, DIA], fill=255)
img.paste(dial_small, (HCX - DIA // 2, HCY - DIA // 2), mask)
d = ImageDraw.Draw(img, "RGBA")
for i, v in enumerate((18, 42, 78, 120, 88, 52, 30)):  # bezel gradient rings
    r = DIA // 2 + 7 - i
    d.ellipse([HCX - r, HCY - r, HCX + r, HCY + r],
              outline=(v, v, v + 3, 255), width=2)
d.arc([HCX - DIA // 2 - 6, HCY - DIA // 2 - 6, HCX + DIA // 2 + 6,
       HCY + DIA // 2 + 6], start=180, end=330,
      fill=(210, 210, 214, 200), width=3)  # bezel top highlight
d = ImageDraw.Draw(img)


def tracked(xy, text, font, fill, tracking):
    x, y = xy
    for ch in text:
        d.text((x, y), ch, font=font, fill=fill, anchor="la")
        x += d.textlength(ch, font=font) + tracking


# ---------- in-dial readouts, right side (uniform sizes, balanced) ----------
def readout(x, y, label, value, unit):
    tracked((x, y), label, F(F_REG, 16), SUB, 1.0)
    d.text((x, y + 24), value, font=F(F_STACK, 34), fill=INK, anchor="la")
    vw = d.textlength(value, font=F(F_STACK, 34))
    d.text((x + vw + 7, y + 37), unit, font=F(F_TXT, 18), fill=SUB,
           anchor="la")


RX = 486
readout(RX, 200, "EGT", "685", "\u00b0C")

# oil-can icon beside OIL PRESS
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

# AFR: plain label + value like the other readouts (below the hub)
d.text((368, 418), "AFR", font=F(F_REG, 19), fill=SUB, anchor="ma")
d.text((368, 444), "12.8", font=F(F_STACK, 56), fill=INK, anchor="ma")

readout(RX, 384, "WATER", "91", "\u00b0C")
readout(RX + 120, 384, "OIL TEMP", "108", "\u00b0C")

# ---------- lap panel: hairline brushed silver, wide version ----------
random.seed(7)
px0, py0, px1, py1 = 770, 270, 1256, 710
band = Image.new("RGB", (px1 - px0, py1 - py0))
bd = ImageDraw.Draw(band)
bh = band.size[1]
for yy in range(bh):
    t = yy / bh
    v = int(208 + 22 * math.sin(t * math.pi) - 8 * t)
    bd.line([(0, yy), (band.size[0], yy)], fill=(v, v, v + 3))
for _ in range(5200):
    yy = random.randrange(bh)
    xx = random.randrange(band.size[0] - 60)
    ln = random.randrange(20, 120)
    dv = random.choice([-26, -18, 16, 24])
    base_px = band.getpixel((xx, yy))
    col = tuple(max(0, min(255, base_px[i] + dv)) for i in range(3))
    bd.line([(xx, yy), (xx + ln, yy)], fill=col)
img.paste(band, (px0, py0))
d = ImageDraw.Draw(img)
d.rounded_rectangle([px0, py0, px1, py1], radius=14, outline=(88, 88, 94),
                    width=3)
d.rounded_rectangle([px0 + 7, py0 + 7, px1 - 7, py1 - 7], radius=10,
                    outline=(245, 245, 248), width=2)

lx = px0 + 30
tracked((lx, py0 + 24), "CURRENT LAP", F(F_REG, 26), SUB, 2.2)
d.text((lx, py0 + 58), "0:47.382", font=F(F_NUM, 86), fill=INK, anchor="la")
d.line([lx, py0 + 178, px1 - 30, py0 + 178], fill=(120, 120, 126), width=2)
tracked((lx, py0 + 202), "BEST", F(F_REG, 26), DORANGE, 2.0)
d.text((lx + 110, py0 + 196), "1:21.087", font=F(F_NUM, 64), fill=DORANGE,
       anchor="la")
d.text((lx, py0 + 284), "2ND", font=F(F_TXT, 26), fill=SUB, anchor="la")
d.text((lx + 110, py0 + 280), "1:21.542", font=F(F_NUM, 54), fill=INK,
       anchor="la")
d.text((lx, py0 + 350), "3RD", font=F(F_TXT, 26), fill=SUB, anchor="la")
d.text((lx + 110, py0 + 346), "1:22.010", font=F(F_NUM, 54), fill=INK,
       anchor="la")

# ---------- GPS speed above the indicator strip ----------
def tracked_r(x_right, y, text, font, fill, tracking):
    total = sum(d.textlength(c, font=font) + tracking for c in text) - tracking
    x = x_right - total
    for ch in text:
        d.text((x, y), ch, font=font, fill=fill, anchor="la")
        x += d.textlength(ch, font=font) + tracking


tracked_r(1256, 26, "GPS SPEED", F(F_REG, 18), DIM, 2.0)
_sp = "87"
_sw = d.textlength(_sp, font=F(F_NUM, 92))
d.text((1256 - 74 - _sw, 52), _sp, font=F(F_NUM, 92), fill=WHITE, anchor="la")
d.text((1256 - 66, 116), "km/h", font=F(F_TXT, 24), fill=DIM, anchor="la")

# ---------- indicator area above the lap panel ----------
layer = Image.new("RGBA", (W, H), (0, 0, 0, 0))
ld2 = ImageDraw.Draw(layer)
ix0, iy0, ix1, iy1 = 770, 148, 1256, 252
ld2.rounded_rectangle([ix0, iy0, ix1, iy1], radius=14, fill=(22, 22, 25, 255),
                      outline=(64, 64, 68, 255), width=2)
ld2.line([ix0 + 12, iy0 + 3, ix1 - 12, iy0 + 3], fill=(120, 120, 126, 160),
         width=2)
# GPS status icon (small satellite pictogram): coloured = fix OK,
# grey = no fix (demo: OK)
gx, gy = ix0 + 30, iy0 + 52
ld2.ellipse([gx - 19, gy - 19, gx + 19, gy + 19], fill=(38, 148, 74, 46))
_ang = math.radians(-35)
_ca, _sa = math.cos(_ang), math.sin(_ang)


def _rot(u, v):
    return (gx + u * _ca - v * _sa, gy + u * _sa + v * _ca)


SAT = (168, 232, 186, 255)
SATD = (52, 120, 76, 255)
# solar panels (with grid lines) + struts
for sgn in (1, -1):
    p = [_rot(-2, sgn * 8), _rot(4, sgn * 8), _rot(4, sgn * 16),
         _rot(-2, sgn * 16)]
    ld2.polygon(p, fill=SAT, outline=SATD)
    for t in (10.7, 13.3):
        ld2.line([_rot(-2, sgn * t), _rot(4, sgn * t)], fill=SATD, width=1)
    ld2.line([_rot(1, sgn * 4), _rot(1, sgn * 8)], fill=SAT, width=2)
# body + dish
ld2.polygon([_rot(-5, -4), _rot(6, -4), _rot(6, 4), _rot(-5, 4)], fill=SAT,
            outline=SATD)
ld2.polygon([_rot(6, -3), _rot(11, 0), _rot(6, 3)], fill=SAT)
ld2.ellipse([gx + 6, gy + 8, gx + 10, gy + 12], fill=SAT)
# signal arcs
for r in (7, 11):
    ld2.arc([gx + 2 - r, gy + 6 - r, gx + 2 + r, gy + 6 + r], start=300,
            end=30, fill=(120, 230, 155, 255), width=2)
# LOG icon: SD-card pictogram (demo: logging = coloured, stopped = grey)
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
# CAN link icon: two nodes on a bus (demo: linked = coloured)
cx, cy = ix0 + 152, iy0 + 52
LINK = (110, 195, 235, 255)
LINKD = (50, 110, 150, 255)
ld2.line([cx - 15, cy + 7, cx + 15, cy + 7], fill=LINK, width=3)
for nx in (cx - 13, cx + 13):
    ld2.line([nx, cy - 2, nx, cy + 7], fill=LINK, width=3)
    ld2.rounded_rectangle([nx - 6, ny] if False else [nx - 6, cy - 14, nx + 6,
                              cy - 2], radius=2, fill=LINK, outline=LINKD)
ld2.ellipse([cx - 3, cy + 4, cx + 3, cy + 10], fill=LINK)

# battery icon: outline + amber bolt (demo: voltage normal = coloured)
bx, by = ix0 + 213, iy0 + 52
ld2.rounded_rectangle([bx - 15, by - 10, bx + 11, by + 10], radius=3,
                      outline=(215, 219, 224, 255), width=3)
ld2.rectangle([bx + 12, by - 4, bx + 16, by + 4], fill=(215, 219, 224, 255))
ld2.polygon([(bx + 2, by - 7), (bx - 5, by + 1), (bx - 1, by + 1),
             (bx - 3, by + 7), (bx + 5, by - 1), (bx + 1, by - 1)],
            fill=(245, 180, 60, 255))

# lap-timing icon: stopwatch (demo: timing = coloured)
wx, wy2 = ix0 + 274, iy0 + 52
ld2.rectangle([wx - 3, wy2 - 20, wx + 3, wy2 - 14], fill=(225, 228, 232, 255))
ld2.ellipse([wx - 14, wy2 - 14, wx + 14, wy2 + 14],
            outline=(225, 228, 232, 255), width=3)
ld2.line([wx, wy2, wx + 7, wy2 - 7], fill=(240, 140, 40, 255), width=3)
ld2.ellipse([wx - 2, wy2 - 2, wx + 3, wy2 + 3], fill=(240, 140, 40, 255))

# warning lamps (off state): OIL / WATER / EGT
for i, lab in enumerate(("OIL", "WATER", "EGT")):
    cx = ix0 + 335 + i * 61
    cy = iy0 + 52
    ld2.ellipse([cx - 13, cy - 13, cx + 13, cy + 13], fill=(46, 46, 50, 255),
                outline=(86, 86, 92, 255), width=2)
img = Image.alpha_composite(img.convert("RGBA"), layer).convert("RGB")
d = ImageDraw.Draw(img)

img.save(OUT)
print("saved", OUT, img.size)
