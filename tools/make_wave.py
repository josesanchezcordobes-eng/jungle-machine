"""Pictures of the main page in 2.0: background, waveform columns, playhead, buttons. Needs what make_main.py wrote (knob, pads).
usage: make_wave.py <vst folder>   (Pillow, numpy)"""
import os, sys
import numpy as np
from PIL import Image, ImageDraw, ImageFont, ImageFilter
V = sys.argv[1] + "/art/"
FT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "BarlowCondensed-Bold.ttf")
F = lambda s: ImageFont.truetype(FT, s)
S = Image.open(V + "src/jungle_machine_J.png").convert("RGB")
YEL, PINK, GREEN, WHITE = (255, 236, 0), (255, 10, 155), (11, 196, 106), (255, 255, 255)
Y = lambda v: v - 86

# ---- waveform: 124 columns of 10 px, an upper and a lower half that mirror each other ----
# frame = colour (kick, snare, the rest, playing) x 32 + slice start x 16 + level 0..15
CW, CH = 10, 92
up = Image.new("RGB", (CW, CH * 128)); d = ImageDraw.Draw(up)
for f in range(128):
    c, st, lv = (PINK, YEL, GREEN, WHITE)[f // 32], f >> 4 & 1, f & 15
    y, bot = f * CH, f * CH + CH - 1
    d.rectangle((0, y, CW - 1, bot), fill=(58, 14, 42) if f >= 96 else (8, 10, 8))
    if st: d.rectangle((0, y, 1, bot), fill=(150, 156, 146))
    h = max(1, round(lv / 15 * 86))
    d.rectangle((3 if st else 1, bot - h, CW - 2, bot), fill=c)
up.save(V + "wave_up.png")
lo = Image.new("RGB", up.size)
for f in range(128): lo.paste(up.crop((0, f * CH, CW, f * CH + CH)).transpose(Image.FLIP_TOP_BOTTOM), (0, f * CH))
lo.save(V + "wave_lo.png")
# ---- playhead: 20 pieces of 62 px; frame 0 is empty, then the line every 2 px ----
PW, PH = 62, 184
hd = Image.new("RGBA", (PW, PH * 32), (0, 0, 0, 0)); d = ImageDraw.Draw(hd)
for f in range(1, 32):
    x, y = (f - 1) * 2, f * PH
    for k, a in ((5, 40), (3, 80)): d.rectangle((max(0, x - k), y, min(PW - 1, x + 1 + k), y + PH - 1), fill=(0, 230, 255, a))
    d.rectangle((x, y, x + 1, y + PH - 1), fill=(0, 240, 255, 255))
hd.save(V + "head.png")

# ---- backgrounds ----
rng = np.random.default_rng(3)
def neon(im, b, c, w=2):
    g = Image.new("RGB", im.size); ImageDraw.Draw(g).rounded_rectangle(b, 10, outline=c, width=4); g = g.filter(ImageFilter.GaussianBlur(5))
    im.paste(Image.fromarray(np.maximum(np.asarray(im), np.asarray(g)))); ImageDraw.Draw(im).rounded_rectangle(b, 10, outline=c, width=w)
def panel(im, b, c, fill=(7, 8, 7)): ImageDraw.Draw(im).rounded_rectangle(b, 10, fill=fill); neon(im, b, c)
LEAF = Image.new("RGB", (1280, 628))
for i, b in enumerate(((20, 330, 460, 640), (460, 350, 900, 640))): LEAF.paste(Image.eval(S.crop(b).resize((640, 628), Image.LANCZOS), lambda v: v // 3), (i * 640, 0))
def ring(im, cx, cy, r, c):
    import math
    d = ImageDraw.Draw(im)
    for i in range(21):
        th = math.radians(-135 + 13.5 * i); s, k = math.sin(th), -math.cos(th); d.line((cx + (r + 5) * s, cy + (r + 5) * k, cx + (r + 12) * s, cy + (r + 12) * k), fill=c, width=2)
def text(im, x, y, t, s, c, a="mm"): ImageDraw.Draw(im).text((x, y), t, font=F(s), fill=c, anchor=a)

# AMEN page
im = LEAF.copy()
top = S.crop((20, 60, 1370, 366)); W = 480
logo = S.crop((46, 78, 896, 356)); logo = logo.resize((round(108 * logo.width / logo.height), 108), Image.LANCZOS)
gor = S.crop((920, 22, 1370, 330)); gor = gor.resize((round(118 * gor.width / gor.height), 118), Image.LANCZOS)
head = Image.new("RGB", (1280, 118), (4, 5, 4)); head.paste(gor, (330, 0)); a = Image.new("RGB", head.size); a.paste(logo, (8, 5))
im.paste(Image.fromarray(np.maximum(np.asarray(head), np.asarray(a))), (0, 0))
panel(im, (520, 6, 1272, 112), YEL)
panel(im, (8, 120, 1272, 320), PINK, (4, 5, 4))
panel(im, (8, 328, 1272, 508), YEL)
panel(im, (8, 516, 1272, 622), GREEN)
text(im, 28, 352, "PATRON", 28, YEL, "lm")
for i, (n, c) in enumerate((("BOMBO", PINK), ("CAJA", YEL), ("HAT Y GHOST", GREEN))):
    x = (740, 840, 930)[i]; ImageDraw.Draw(im).rectangle((x, 90, x + 14, 104), fill=c); text(im, x + 20, 97, n, 17, c, "lm")
KN = ((90, "VARIAR"), (250, "TONO"), (410, "FILTRO"), (570, "DRIVE"), (730, "REVERB"), (890, "VOLUMEN"))
for x, t in KN: ring(im, x, 562, 28, PINK); text(im, x + 50, 543, t, 21, YEL, "lm")
im.save(V + "bg_amen.png")

# SECUENCIA page: rows of 58 px from y 184, 32 columns of 36 px from x 108; the notes are filmstrips over it (seqview in mpc_engine.cpp)
PURPLE, CYAN = (184, 77, 255), (0, 200, 255)
KIND = (("BOMBO", PINK), ("CAJA", YEL), ("HAT", GREEN), ("GHOST", PURPLE), ("PERC", CYAN))
im = LEAF.copy()
panel(im, (8, 6, 1272, 66), YEL); panel(im, (8, 74, 1272, 466), PINK, (4, 5, 4)); panel(im, (8, 474, 1272, 622), GREEN)
text(im, 936, 36, "COMPASES", 21, YEL, "rm")
d = ImageDraw.Draw(im)
for r, (n, c) in enumerate(KIND):
    y = 98 + 58 * r
    d.rectangle((108, y, 1259, y + 57), fill=(17, 20, 17) if r % 2 else (12, 14, 12)); d.rectangle((16, y + 3, 100, y + 54), fill=tuple(v // 5 for v in c)); d.rectangle((16, y + 3, 21, y + 54), fill=c); text(im, 62, y + 29, n, 21, c)
d = ImageDraw.Draw(im)
for q in range(33):
    x = 108 + 36 * q
    d.line((x, 92 if q % 4 == 0 else 98, x, 432), fill=(190, 196, 186) if q % 16 == 0 else (92, 104, 90) if q % 4 == 0 else (36, 42, 36), width=2 if q % 16 == 0 else 1)
    if q % 4 == 0 and q < 32: text(im, x + 8, 86, str(q // 4 % 4 + 1), 17, (150, 160, 146), "lm")
text(im, 58, 412, "VOLUMEN", 17, (150, 160, 146)); text(im, 58, 448, "SLICE", 17, (150, 160, 146))
text(im, 700, 516, "SLICE", 21, YEL, "rm"); text(im, 1010, 516, "TONO", 21, YEL, "rm")
im.save(V + "bg_seq.png")
gw, gh = 36, 290
g = Image.new("RGBA", (gw, gh * 42), (0, 0, 0, 0)); d = ImageDraw.Draw(g)
def ringing(f, r, c): d.rectangle((0, f * gh + 58 * r + 24, gw - 1, f * gh + 58 * r + 33), fill=tuple(v * 45 // 100 for v in c) + (255,))
def note(f, r, c, mute, sel=False, now=False):
    y = f * gh + 58 * r
    if not mute: d.rectangle((gw - 4, y + 24, gw - 1, y + 33), fill=tuple(v * 45 // 100 for v in c) + (255,))
    d.rounded_rectangle((2, y + 5, gw - 4, y + 52), 5, fill=((24, 26, 24) if mute else (255, 255, 255) if now else c) + (255,), outline=(255, 255, 255, 255) if sel or (now and mute) else tuple(v * 6 // 10 for v in c) + (255,) if mute else c + (255,), width=4 if sel else 2)
    if mute: d.line((9, y + 17, gw - 11, y + 40), fill=tuple(v * 6 // 10 for v in c) + (255,), width=3); d.line((9, y + 40, gw - 11, y + 17), fill=tuple(v * 6 // 10 for v in c) + (255,), width=3)
    elif sel: d.rounded_rectangle((7, y + 10, gw - 9, y + 47), 3, outline=(10, 10, 8, 255), width=2)
for f in range(26, 42): d.rectangle((0, f * gh, gw - 1, f * gh + gh - 1), fill=(0, 230, 255, 60)); d.rectangle((0, f * gh, 1, f * gh + gh - 1), fill=(0, 240, 255, 255))
for r, (n, c) in enumerate(KIND):
    ringing(1 + r, r, c); ringing(27 + r, r, c)
    for m in range(2):
        for k in range(2): note(6 + r * 4 + m * 2 + k, r, c, m, k)
        note(32 + r * 2 + m, r, c, m, False, True)
g.save(V + "seq_grid.png")
lh = 40
g = Image.new("RGBA", (gw, lh * 66), (0, 0, 0, 0)); d = ImageDraw.Draw(g)
for f in range(1, 66):
    y, k = f * lh, f - 2
    if f == 1 or (k >= 0 and k & 1): d.rectangle((0, y, gw - 1, y + lh - 1), fill=(0, 230, 255, 70))
    if k < 0: continue
    v, r, b = k >> 4, k >> 2 & 3, k >> 1 & 1
    d.rectangle((3, y + 37, gw - 5, y + 38), fill=(90, 100, 88, 255))
    if v: d.rectangle((3, y + 38 - 12 * v, gw - 5, y + 38), fill=(11, 196, 106, 255))
    if r: d.text((gw // 2 - 1, y + (12 if b else 20)), "x%d" % (r + 1), font=F(19), fill=(255, 255, 255, 255), anchor="mm", stroke_width=2, stroke_fill=(0, 0, 0, 255))
    if b: d.polygon([(gw // 2 - 9, y + (30 if r else 20)), (gw // 2 + 5, y + (22 if r else 11)), (gw // 2 + 5, y + (38 if r else 29))], fill=(255, 236, 0, 255), outline=(0, 0, 0, 255))
g.save(V + "seq_lane.png")

# EFECTOS page: a button and a knob for each effect, in the order of Q-Links 9 to 16
im = LEAF.copy()
panel(im, (8, 6, 1272, 326), PINK); panel(im, (8, 336, 1272, 480), YEL); panel(im, (8, 490, 1272, 622), GREEN)
text(im, 28, 32, "EFECTOS", 28, PINK, "lm"); text(im, 136, 33, "TOCA UN Q-LINK DEL 9 AL 16: SUENA MIENTRAS LO TOCAS, Y AL GIRARLO CAMBIAS LA INTENSIDAD", 21, YEL, "lm")
for i in range(8): x = 97 + 155 * i; ring(im, x, 236, 36, PINK); text(im, x, 176, "Q-LINK %d" % (i + 9), 19, YEL)
text(im, 28, 360, "AJUSTES", 28, YEL, "lm"); text(im, 28, 514, "GUARDAR EN LA TARJETA", 28, GREEN, "lm")
for x, t in zip(range(240, 1280, 200), ("LARGO", "SWING", "GROOVE", "ANCHURA", "GRANO ms")): ring(im, x, 414, 30, PINK); text(im, x - 46, 370, t, 21, YEL, "rm")
im.save(V + "bg_fx.png")
# SAMPLE page
im = LEAF.copy()
panel(im, (8, 6, 1272, 622), GREEN); im.save(V + "bg_smp.png")

# ---- buttons: the pads of the picture, cut in nine ----
def nine(src, w, h, c, t):
    o = Image.new("RGB", (w, h)); W, H = src.size
    xs, ys, xd, yd = (0, c, W - c, W), (0, c, H - c, H), (0, t, w - t, w), (0, t, h - t, h)
    for i in range(3):
        for j in range(3): o.paste(src.crop((xs[i], ys[j], xs[i + 1], ys[j + 1])).resize((xd[i + 1] - xd[i], yd[j + 1] - yd[j]), Image.LANCZOS), (xd[i], yd[j]))
    return o
def words(b, t, s): b = b.copy(); text(b, b.width // 2, b.height // 2, t, s, (10, 10, 8)); return b
for s in ("off", "on"):
    p = Image.open(V + "pad_%s.png" % s).convert("RGB")
    big = nine(p, 384, 192, 40, 46); words(big, "PLAY", 88).save(V + "btn_play_%s.png" % s)
    nine(p, 320, 160, 40, 42).save(V + "btn_wide_%s.png" % s)
    for i, t in enumerate(("ROLL", "STUTTER", "REVERSA", "FRENO", "MITAD", "GATE", "STRETCH", "ECO")): words(nine(p, 294, 200, 40, 40), t, 60).save(V + "btn_fx%d_%s.png" % (i + 1, s))
    nine(p, 140, 100, 40, 30).save(V + "btn_arrow_%s.png" % s)
