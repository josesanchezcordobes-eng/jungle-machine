"""Page backgrounds, 1280x628 (page y 86..714). usage: make_bg.py <vst folder> <Titillium bold ttf>"""
import sys
from PIL import Image, ImageDraw, ImageFont
D, FB = sys.argv[1], sys.argv[2]
Y = lambda v: v - 86
F = lambda s: ImageFont.truetype(FB, s)
BG, PANEL = (9, 11, 9), (17, 21, 17)
GREEN, YEL, PINK, CYAN, PURP, INK = (11, 196, 106), (255, 236, 0), (255, 10, 155), (0, 200, 255), (184, 77, 255), (235, 240, 232)
# the leaves of J's picture, dark
S = Image.open(D + "/art/src/jungle_machine_J.png").convert("RGB")
LEAF = Image.new("RGB", (1280, 628), BG)
for i, b in enumerate(((20, 330, 460, 640), (460, 350, 900, 640))): LEAF.paste(Image.eval(S.crop(b).resize((640, 628), Image.LANCZOS), lambda v: v // 3), (i * 640, 0))
def page():
    im = Image.new("RGB", (1280, 628), BG)
    im.paste(LEAF); return im, ImageDraw.Draw(im)
def box(d, x0, y0, x1, y1, title=None, col=GREEN):
    d.rounded_rectangle((x0, Y(y0), x1, Y(y1)), 8, fill=PANEL, outline=col, width=2)
    if title:
        w = d.textlength(title, font=F(18)) + 24
        d.rounded_rectangle((x0, Y(y0), x0 + w, Y(y0) + 28), 8, fill=col); d.rectangle((x0 + w - 8, Y(y0) + 20, x0 + w, Y(y0) + 28), fill=col)
        d.text((x0 + 12, Y(y0) + 14), title, font=F(18), fill=(8, 10, 8), anchor="lm")
def head(d):
    box(d, 8, 90, 1272, 176)
    # a break wave made of slices
    import math
    cols = [PINK, CYAN, YEL, CYAN, PURP, PINK, YEL, PURP]
    for i in range(58):
        e = math.exp(-(i % 7.25) / 2.6); h = 5 + 30 * e
        d.rounded_rectangle((24 + i * 5, Y(133) - h, 27 + i * 5, Y(133) + h), 1, fill=cols[int(i / 7.25)])
def save(im, n): im.save(D + "/art/" + n)
im, d = page(); head(d)
box(d, 8, 184, 1272, 296, None, YEL)
box(d, 8, 304, 1272, 500, "PATRON", GREEN); box(d, 8, 508, 1272, 708, "VARIACION EN VIVO", PINK); save(im, "bg_break.png")
im, d = page(); box(d, 8, 90, 1272, 482, None, GREEN); box(d, 8, 490, 1272, 708, None, YEL)
for i, (n, c) in enumerate((("BOMBO", PINK), ("CAJA", YEL), ("HAT", CYAN), ("GHOST", PURP), ("PERC", GREEN))):
    d.rounded_rectangle((30 + i * 118, Y(684), 46 + i * 118, Y(700)), 3, fill=c); d.text((52 + i * 118, Y(692)), n, font=F(16), fill=INK, anchor="lm")
save(im, "bg_pat.png")
im, d = page(); box(d, 8, 90, 1272, 300, "SONIDO", YEL); box(d, 8, 308, 1272, 440, "EFECTOS EN DIRECTO", PINK); box(d, 8, 448, 1272, 708, "REPRODUCCION", GREEN); save(im, "bg_snd.png")
im, d = page(); box(d, 8, 90, 1272, 708, None, PINK); save(im, "bg_sli.png")
im, d = page(); box(d, 8, 90, 1272, 708, None, GREEN); save(im, "bg_lib.png")
