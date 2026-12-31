"""Turn assets/main-menu.png and assets/splashscreen.png into what the launcher draws (assets/launcher/, goes into the NRO).
The two pictures show one state: "Start Game" selected, the bar at 60%. This takes them apart: the menu without a selection, every
button selected, the splash screen with an empty bar, and the filling. usage: launcher_assets.py [font.ttf]   needs Pillow and numpy"""
import sys
import numpy as np
from PIL import Image, ImageDraw, ImageFilter, ImageFont
OUT, W, H = "assets/launcher/", 1280, 720
load = lambda p: np.asarray(Image.open(p).convert("RGB")).astype(np.float32)
clip = lambda a: np.clip(a, 0, 255).astype(np.uint8)
blur = lambda a, r: np.asarray(Image.fromarray(clip(a)).filter(ImageFilter.GaussianBlur(r))).astype(np.float32)
small = lambda a: Image.fromarray(clip(a)).resize((W, H), Image.LANCZOS)

m = load("assets/main-menu.png"); h, w, _ = m.shape
def mask_poly(pts, soft=0.8):
    i = Image.new("L", (w * 2, h * 2)); ImageDraw.Draw(i).polygon([(x * 2, y * 2) for x, y in pts], fill=255)
    return np.asarray(i.resize((w, h), Image.LANCZOS).filter(ImageFilter.GaussianBlur(soft))).astype(np.float32)[..., None] / 255
def lines(segs, width):
    i = Image.new("L", (w * 2, h * 2)); d = ImageDraw.Draw(i)
    for s in segs: d.line([(x * 2, y * 2) for x, y in s], fill=255, width=width * 2, joint="curve")
    return np.asarray(i.resize((w, h), Image.LANCZOS)).astype(np.float32)[..., None] / 255
ramp = lambda x0, x1: np.clip((np.arange(w, dtype=np.float32) - x0) / (x1 - x0), 0, 1)[None, :, None]   # 0 at x0, 1 at x1
def text_mask(box, lo, hi):                          # the letters are the only thing in a button with much blue
    x0, y0, x1, y1 = box; a = np.zeros((h, w, 1), np.float32); a[y0:y1, x0:x1, 0] = np.clip((m[y0:y1, x0:x1, 2] - lo) / (hi - lo), 0, 1); return a
ROW = [391, 491, 590, 688]                           # middle of each button
TEXT = [text_mask((185, 360, 497, 420), 95, 185), text_mask((200, 464, 402, 520), 75, 150), text_mask((200, 562, 520, 618), 75, 150), text_mask((200, 660, 464, 716), 75, 150)]

# "Start Game" without its selection: the picture behind the glow is filled in from above and below, then a dark plate as on the others
base = m.copy(); y0, y1, x1 = 338, 449, 790; t = np.linspace(0, 1, y1 - y0)[:, None, None]; top, bot = m[y0 - 7:y0, :x1].mean(0), m[y1:y1 + 4, :x1].mean(0)
fill = top[None] * (1 - t) + bot[None] * t; rng = np.random.default_rng(6); fill = blur(fill, 9); grain = rng.normal(128, 50, fill.shape); grain[...] = grain[..., :1]; fill += blur(grain, 1.6) - 128
side = 1 - ramp(700, 790)[:, :x1]; base[y0:y1, :x1] = m[y0:y1, :x1] * (1 - side) + fill * side
cy = ROW[0]; plate = [(108, cy - 35), (640, cy - 35), (640, cy + 36), (80, cy + 36)]
pm = mask_poly(plate) * (1 - ramp(400, 640)); base = base * (1 - 0.8 * pm) + np.array([10, 8, 5], np.float32) * 0.8 * pm
edge = lines([[(600, cy - 35), (108, cy - 35), (80, cy + 36), (600, cy + 36)]], 2) * (1 - ramp(380, 600)); base += (np.array([176, 140, 88], np.float32) - base) * edge * 0.85
ys = np.arange(h, dtype=np.float32)[:, None, None]; silver = np.array([232, 232, 236], np.float32) - np.clip((ys - cy) / 26, -1, 1) * 24
blank = base.copy()                                  # the same without any letters, for the other languages: the plates go on behind them
for (x0, x1), cy in zip(((176, 414), (176, 534), (176, 478)), ROW[1:]):
    y0, y1 = cy - 30, cy + 32; l, r = blank[y0:y1, x0 - 14:x0].mean(1, keepdims=True), blank[y0:y1, x1:x1 + 14].mean(1, keepdims=True); f = np.linspace(0, 1, x1 - x0)[None, :, None]
    blank[y0:y1, x0:x1] = l * (1 - f) + r * f + np.repeat(rng.normal(0, 2.5, (y1 - y0, x1 - x0, 1)), 3, 2)
small(blank).save(OUT + "menu_blank.jpg", quality=92, subsampling=0)
base = base * (1 - blur(np.repeat(TEXT[0] * 255, 3, 2), 3) / 255 * 0.6); base = base * (1 - TEXT[0]) + silver * TEXT[0]
small(base).save(OUT + "menu.jpg", quality=94, subsampling=0)

# the selected button: the glowing box of the original without its letters, moved to each row, then that row's letters
box = m[330:452, :800].copy(); a = mask_poly([(172, 330), (512, 330), (512, 452), (172, 452)], 5)[330:452, :800]; a[:28] = a[-25:] = 0
l, r = box[:, 150:176].mean(1, keepdims=True), box[:, 508:530].mean(1, keepdims=True); f = np.clip((np.arange(800, dtype=np.float32) - 166) / 350, 0, 1)[None, :, None]
box = box * (1 - a) + (l * (1 - f) + r * f) * a
back = base[330:452, :800]                           # how much of the box covers what is behind it
hexa = mask_poly([(80, 391), (128, 353), (505, 353), (585, 391), (560, 430), (120, 430)])[330:452, :800]
glow0 = np.clip(box - np.where(base[330:452, :800] > 0, fill[:1].mean() * 0 + np.minimum(box, back), 0), 0, 255)
glow = glow0
for i, cy in enumerate(ROW):
    pic = blank.copy(); y = cy - 391 + 330; under = pic[y:y + 122, :800]; out = under * (1 - hexa) + box * hexa + glow * (1 - hexa) * (1 - ramp(560, 800)[:, :800]); fade = np.clip(np.minimum(np.arange(122), np.arange(121, -1, -1)) / 12, 0, 1)[:, None, None]
    pic[y:y + 122, :800] = under * (1 - fade) + out * fade; small(pic).crop((0, round(y * H / h) - 1, 640, round((y + 122) * H / h) + 1)).save(OUT + "blank%d.png" % i)
    pic = base.copy(); y = cy - 391 + 330; under = pic[y:y + 122, :800]
    if i == 0: pic[y:y + 122, :800] = m[330:452, :800]
    else:
        out = under * (1 - hexa) + box * hexa + glow * (1 - hexa) * (1 - ramp(560, 800)[:, :800]); fade = np.clip(np.minimum(np.arange(122), np.arange(121, -1, -1)) / 12, 0, 1)[:, None, None]
        pic[y:y + 122, :800] = under * (1 - fade) + out * fade; tm = TEXT[i]; sh = np.clip(blur(np.repeat(tm * 255, 3, 2), 3) / 255 * 0.7, 0, 1)
        dark = pic * (1 - sh) + np.array([92, 46, 0], np.float32) * sh; pic = np.where(mask_poly([(0, y), (800, y), (800, y + 122), (0, y + 122)], 0.1) > 0.5, dark * (1 - tm) + np.array([255, 250, 236], np.float32) * tm, pic)
    small(pic).crop((0, round(y * H / h) - 1, 640, round((y + 122) * H / h) + 1)).save(OUT + "select%d.png" % i); print("select%d at y %d" % (i, round(y * H / h) - 1))

# the loading bar: the empty end shows its shading, the filled part ends in a bright spot that has to follow the end
s = load("assets/splashscreen.png"); bx0, bx1, by0, by1, end = 219, 1447, 846, 886, 986
empty = s.copy(); prof = s[by0:by1, 1090:1300].mean(1, keepdims=True); k = np.zeros((h, w, 1), np.float32); k[by0:by1, bx0:bx1 - 20] = 1; k *= mask_poly([(bx0 + 3, by0), (bx1, by0), (bx1, by1), (bx0 + 3, by1), (bx0 - 6, 866)], 0.6)
flat = np.zeros_like(s); flat[by0:by1] = prof; empty = empty * (1 - k) + flat * k
small(empty).save(OUT + "splash.jpg", quality=95, subsampling=0)
sc = W / w; full = Image.fromarray(clip(s)).resize((W, H), Image.LANCZOS); fy0, fy1 = round(by0 * sc), round(by1 * sc)
full.crop((round(bx0 * sc), fy0, round(end * sc) + 1, fy1)).save(OUT + "bar.png"); print("bar: x %d..%d y %d..%d" % (round(bx0 * sc), round(1449 * sc), fy0, fy1))

# letters: rows of one PNG, "size ascent" and per character "x y w h left top advance"
if len(sys.argv) > 1:
    sheet = Image.new("L", (1024, 512)); x = y = 0; line = 0; txt = []
    for size in (34, 24, 19):
        f = ImageFont.truetype(sys.argv[1], size); txt.append("font %d %d" % (size, f.getmetrics()[0]))
        for c in map(chr, range(32, 127)):
            b = f.getbbox(c); cw, ch = b[2] - b[0], b[3] - b[1]
            if x + cw + 2 > 1024: x = 0; y += line + 2; line = 0
            ImageDraw.Draw(sheet).text((x - b[0], y - b[1]), c, 255, font=f); txt.append("%d %d %d %d %d %d %d" % (x, y, cw, ch, b[0], b[1], round(f.getlength(c)))); x += cw + 2; line = max(line, ch)
    sheet.crop((0, 0, 1024, y + line + 2)).save(OUT + "font.png"); open(OUT + "font.txt", "w", newline="\n").write("\n".join(txt) + "\n")
Image.open("assets/cover-art.png").convert("RGB").resize((256, 256), Image.LANCZOS).save("assets/launcher/icon.jpg", quality=92)
