"""Main page art from J's picture (vst/art/src/jungle_machine_J.png): background, knob, pads, lamps, tile.
usage: make_main.py <vst folder>   (Pillow, numpy)"""
import os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
V = sys.argv[1] + "/art/"
FT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "BarlowCondensed-Bold.ttf")
F = lambda s: ImageFont.truetype(FT, s)
S = Image.open(V + "src/jungle_machine_J.png").convert("RGB")
YEL, PINK, GREEN = (255, 236, 0), (255, 10, 155), (11, 196, 106)
K, X0, Y0 = 0.65, 16, 44                       # picture -> page: scale, first pixel kept
rng = np.random.default_rng(3)
def black(box):
    w, h = box[2] - box[0], box[3] - box[1]
    n = rng.integers(3, 11, (h, w, 1), dtype=np.uint8)
    im.paste(Image.fromarray(np.repeat(n, 3, 2)), box[:2])
def label(d, x, y, t, s=30, c=YEL, **k): d.text((x, y), t, font=F(s), fill=c, anchor="mm", **k)

# ---- moving parts ----
C, R = (153.5, 467.5), 64
k0 = S.crop((int(C[0] - R), int(C[1] - R), int(C[0] + R), int(C[1] + R))).resize((384, 384), Image.LANCZOS)
patch = k0.rotate(-38, Image.BICUBIC)          # the face beside the pointer covers the pointer
m = Image.new("L", k0.size, 0); ImageDraw.Draw(m).rectangle((172, 0, 214, 205), fill=255)
k1 = Image.composite(patch, k0, m.filter(ImageFilter.GaussianBlur(2)))
m = Image.new("L", k0.size, 0); ImageDraw.Draw(m).rectangle((168, 110, 218, 208), fill=255)   # and the grain below it, the middle
k2 = k1.copy(); k2.paste(k1.crop((160, 212, 226, 316)), (160, 104)); body = Image.composite(k2, k1, m.filter(ImageFilter.GaussianBlur(3)))
a = Image.new("L", k0.size, 0); ImageDraw.Draw(a).ellipse((10, 10, 374, 374), fill=255)
body.putalpha(a.filter(ImageFilter.GaussianBlur(3))); body.save(V + "knob_base.png")
p = Image.new("RGBA", k0.size, (0, 0, 0, 0)); ImageDraw.Draw(p).rounded_rectangle((179, 14, 205, 186), 5, fill=YEL + (255,)); p.save(V + "knob_line.png")
def cell(cx, cy, w, h): return S.crop((int(cx - w / 2), int(cy - h / 2), int(cx + w / 2), int(cy + h / 2)))
def pad(cx):
    c = cell(cx, 717, 177, 145)
    c.paste(c.crop((30, 22, 147, 56)), (30, 58)); c.paste(c.crop((30, 22, 147, 56)).transpose(Image.FLIP_TOP_BOTTOM), (30, 80))
    return c
off, on = pad(680), pad(139)
off.resize((230, 188), Image.LANCZOS).save(V + "pad_off.png"); on.resize((230, 188), Image.LANCZOS).save(V + "pad_on.png")
def nine(src, w, h, c, t):                     # stretch the middle, keep the corners (c pixels, drawn t wide)
    o = Image.new("RGB", (w, h)); W, H = src.size
    xs, ys, xd, yd = (0, c, W - c, W), (0, c, H - c, H), (0, t, w - t, w), (0, t, h - t, h)
    for i in range(3):
        for j in range(3): o.paste(src.crop((xs[i], ys[j], xs[i + 1], ys[j + 1])).resize((xd[i + 1] - xd[i], yd[j + 1] - yd[j]), Image.LANCZOS), (xd[i], yd[j]))
    return o
for n, w, h in (("half", 264, 136),):
    for s, i in (("off", off), ("on", on)): nine(i, w, h, 34, 44).save(V + "btn_%s_%s.png" % (n, s))
for s in ("off", "on"):                        # a lit switch has no text of its own
    b = Image.open(V + "btn_half_%s.png" % s); label(ImageDraw.Draw(b), 132, 68, "GRABAR", 50, (10, 10, 8)); b.save(V + "btn_rec_%s.png" % s)
for s, y in (("on", 873), ("off", 916)):
    l = cell(89, y, 52, 42)
    for n, w, h in (("mode", 260, 52), ("style", 516, 68)):
        o = Image.new("RGBA", (w, h), (0, 0, 0, 0)); g = l.resize((round(52 * h / 42), h), Image.LANCZOS); o.paste(g, (0, 0)); o.save(V + "led_%s_%s.png" % (n, s))
for s, x in (("on", 1040), ("off", 1095)): cell(x, 910, 50, 66).resize((100, 132), Image.LANCZOS).save(V + "play_%s.png" % s)

# ---- background ----
im = S.copy()
KN = ((153, "CHOP"), (407, "SWING"), (651, "TONO"), (892, "LARGO"), (1133, "FILTRO"), (1382, "DRIVE"))
SM = ((384, "GROOVE"), (1215, "VOLUMEN"))
d = ImageDraw.Draw(im)
for x, t in KN:
    d.ellipse((x - 60, 467 - 60, x + 61, 467 + 62), fill=(5, 5, 5)); black((x - 46, 540, x + 48, 571)); black((x - 58, 571, x + 62, 628))
    d.rounded_rectangle((x - 54, 577, x + 54, 625), 5, fill=(16, 6, 20), outline=(66, 58, 72), width=2); label(d, x, 556, t)
black((40, 636, 1492, 802))
for x, t in SM: d.ellipse((x - 46, 875, x + 47, 970), fill=(5, 5, 5)); black((x - 58, 829, x + 60, 858)); label(d, x, 843, t)
black((62, 828, 272, 982)); label(d, 168, 841, "CUANDO SUENA")
black((1000, 830, 1136, 942)); label(d, 1067, 845, "PLAY")
d.rectangle((520, 938, 965, 969), fill=(10, 5, 12))
W, H = round((1522 - X0) * K), 628
page = Image.new("RGB", (1280, 628), (6, 6, 6))
page.paste(im.crop((X0, Y0, 1522, Y0 + round(H / K))).resize((W, H), Image.LANCZOS), (0, 0))
d = ImageDraw.Draw(page)
# right column: leaves behind, a frame like the picture's
leaf = S.crop((20, 330, 620, 640)).rotate(90, expand=True).resize((290, 562), Image.LANCZOS)
page.paste(Image.eval(leaf.resize((290, 628)), lambda v: v // 4).filter(ImageFilter.GaussianBlur(0.6)), (988, 0))
def neon(b, c, w=2):
    g = Image.new("RGB", page.size); ImageDraw.Draw(g).rounded_rectangle(b, 10, outline=c, width=4); g = g.filter(ImageFilter.GaussianBlur(5))
    page.paste(Image.fromarray(np.maximum(np.asarray(page), np.asarray(g)))); ImageDraw.Draw(page).rounded_rectangle(b, 10, outline=c, width=w)
for b, t, c in (((992, 6, 1272, 178), "BREAK", YEL), ((992, 188, 1272, 432), "ESTILO", PINK), ((992, 442, 1272, 622), "PATRON", YEL)):
    ImageDraw.Draw(page).rounded_rectangle(b, 10, fill=(7, 8, 7)); neon(b, c); ImageDraw.Draw(page).text((1132, b[1] + 17), t, font=F(20), fill=c, anchor="mm")
import math
d = ImageDraw.Draw(page)
for i in range(21):
    th = math.radians(-135 + 13.5 * i); s, c = math.sin(th), -math.cos(th); d.line((1132 + 40 * s, 126 + 40 * c, 1132 + 49 * s, 126 + 49 * c), fill=PINK, width=2)
page.save(V + "bg_main.png")

# ---- browser tile ----
t = Image.new("RGB", (270, 110), (4, 4, 4))
g = S.crop((920, 22, 1370, 382)); g = g.resize((round(110 * g.width / g.height), 110), Image.LANCZOS)
l = S.crop((46, 78, 896, 356)); l = l.resize((176, round(176 * l.height / l.width)), Image.LANCZOS)
c = Image.new("RGB", t.size); c.paste(g, (270 - g.width, 0)); t = Image.fromarray(np.maximum(np.asarray(t), np.asarray(c)))
c = Image.new("RGB", t.size); c.paste(l, (4, 26)); t = Image.fromarray(np.maximum(np.asarray(t), np.asarray(c))); t.save(V + "tile.png")
