"""Draws the buttons of the Nintendo Switch, PlayStation and Xbox controllers that take the place of the keyboard caps in the game's menus (runtime/src/buttons.cpp paints them into
the interface texture). usage: button_icons.py [font.ttf]   needs Pillow; the font is M PLUS Rounded 1c ExtraBold (SIL Open Font License)
Output: assets/launcher/buttons.png, one cell of 64x32 for each icon, in the order of `enum Icon`; one column for each controller. A button is
shown by its place: what is A on the Switch (right) is the circle of a PlayStation and the B of an Xbox controller."""
import sys
from PIL import Image, ImageDraw, ImageFont
S = 16; FONT = sys.argv[1] if len(sys.argv) > 1 else "build/font/mplus/MPLUSRounded1c-ExtraBold.ttf"   # drawn 16 times larger, then reduced
LIGHT, DARK, EDGE = (244, 244, 244, 255), (40, 40, 44, 255), (24, 24, 28, 255)

def cell(paint):
    im = Image.new("RGBA", (64 * S, 32 * S), (0, 0, 0, 0)); d = ImageDraw.Draw(im)
    shadow = Image.new("RGBA", im.size, (0, 0, 0, 0)); paint(d); shadow.paste((0, 0, 0, 120), (S, int(1.6 * S)), im.getchannel("A")); shadow.alpha_composite(im)
    # reduce with premultiplied colours, so that no dark or light seam appears at the edges
    a = shadow.getchannel("A"); black = Image.new("RGB", im.size); pre = Image.composite(shadow.convert("RGB"), black, a).resize((64, 32), Image.BOX); a = a.resize((64, 32), Image.BOX)
    out = Image.new("RGBA", (64, 32)); p, q, o = pre.load(), a.load(), out.load()
    for y in range(32):
        for x in range(64):
            if q[x, y]: o[x, y] = tuple(min(255, round(c * 255 / q[x, y])) for c in p[x, y]) + (q[x, y],)
    return out
def text(d, x, y, s, size, colour):
    f = ImageFont.truetype(FONT, round(size * S)); b = d.textbbox((0, 0), s, font=f); d.text((x * S - (b[0] + b[2]) / 2, y * S - (b[1] + b[3]) / 2), s, font=f, fill=colour)
def disc(d, x, y, r, fill): d.ellipse([(x - r) * S, (y - r) * S, (x + r) * S, (y + r) * S], fill=fill)
def poly(d, pts, fill): d.polygon([(x * S, y * S) for x, y in pts], fill=fill)
def letter(s, x):
    def paint(d): disc(d, x, 14.5, 13.2, EDGE); disc(d, x, 14.5, 12.4, LIGHT); text(d, x, 14.5, s, 18, DARK)
    return paint
def trigger(s):
    def paint(d):
        for g, c in ((0.8, EDGE), (0, LIGHT)):
            d.rounded_rectangle([(11 - g) * S, (3 - g) * S, (49 + g) * S, (26 + g) * S], 4 * S, fill=c); d.rounded_rectangle([(11 - g) * S, (3 - g) * S, (49 + g) * S, (20 + g) * S], 9 * S, fill=c)
            if s == "ZL": d.rectangle([(40) * S, (3 - g) * S, (45) * S, (12) * S], fill=c)
        text(d, 30, 14.8, s, 17, DARK)
    return paint
def dpad(x, up, side):
    def paint(d):
        y = 14.5
        for r, w, c in ((13.2, 5.6, EDGE), (12.4, 4.8, LIGHT)):
            d.rounded_rectangle([(x - w) * S, (y - r) * S, (x + w) * S, (y + r) * S], 2 * S, fill=c); d.rounded_rectangle([(x - r) * S, (y - w) * S, (x + r) * S, (y + w) * S], 2 * S, fill=c)
        d.rectangle([(x - 5.2) * S, (y - 4.8) * S, (x + 5.2) * S, (y + 4.8) * S], fill=LIGHT)
        for on, dx, dy in ((up, 0, -1), (up, 0, 1), (side, -1, 0), (side, 1, 0)):
            c = DARK if on else (176, 176, 180, 255); a, b, t = 10.6, 5.6, 3.6
            poly(d, [(x + dx * a, y + dy * a), (x + dx * b + dy * t, y + dy * b + dx * t), (x + dx * b - dy * t, y + dy * b - dx * t)], c)
    return paint
def stick(dx, dy):                                          # the right stick, pushed to one side
    def paint(d):
        x, y, r = 30, 14.5, 8.6 if dy else 11
        if dy: y -= dy * 3.2
        disc(d, x, y, r + .8, EDGE); disc(d, x, y, r, LIGHT); text(d, x, y, "R", 12.5 if dy else 15, DARK)
        if dy: a, b, t = 14.6, 10.4, 4.6
        else: a, b, t = 20.5, 14.5, 5.4
        ox, oy = x + dx * b, y + dy * b
        for g, c in ((1.0, EDGE), (0, LIGHT)):
            poly(d, [(x + dx * (a + 1.6 * g), y + dy * (a + 1.4 * g)), (ox - dx * g + dy * (t + 1.6 * g), oy - dy * g + dx * (t + 1.6 * g)), (ox - dx * g - dy * (t + 1.6 * g), oy - dy * g - dx * (t + 1.6 * g))], c)
    return paint
def face(x, ring, paint_on):                                # a dark button with a coloured sign
    def paint(d): disc(d, x, 14.5, 13.2, EDGE); disc(d, x, 14.5, 12.4, (150, 150, 156, 255)); disc(d, x, 14.5, 11.4, BLACK); paint_on(d, x, 14.5, ring)
    return paint
BLACK = (34, 34, 38, 255); RED, GREEN, BLUE, YELLOW = (255, 92, 84, 255), (124, 220, 90, 255), (92, 160, 255, 255), (255, 206, 60, 255)
def circle(d, x, y, c): disc(d, x, y, 7.2, c); disc(d, x, y, 4.9, BLACK)
def cross(d, x, y, c):
    for a in (-1, 1): d.line([((x - 5.6) * S, (y - 5.6 * a) * S), ((x + 5.6) * S, (y + 5.6 * a) * S)], fill=c, width=int(2.5 * S))
def square(d, x, y, c): d.rectangle([(x - 6) * S, (y - 6) * S, (x + 6) * S, (y + 6) * S], fill=c); d.rectangle([(x - 3.8) * S, (y - 3.8) * S, (x + 3.8) * S, (y + 3.8) * S], fill=BLACK)
def triangle(d, x, y, c): poly(d, [(x, y - 8), (x + 7.8, y + 5.4), (x - 7.8, y + 5.4)], c); poly(d, [(x, y - 3.6), (x + 4, y + 3.2), (x - 4, y + 3.2)], BLACK)
def sign(t): return lambda d, x, y, c: text(d, x, y, t, 18, c)
def arrows(x, up, side):                                    # the four separate direction buttons of a PlayStation controller
    def paint(d):
        y = 14.5
        for on, dx, dy in ((up, 0, -1), (up, 0, 1), (side, -1, 0), (side, 1, 0)):
            for g, c in ((.9, EDGE), (0, LIGHT if on else (120, 120, 126, 255))):
                w, a, b, t = 4.2 + g, 13 + g, 5.2, 1.6 - g; poly(d, [(x + dx * p + dy * q, y + dy * p + dx * q) for p, q in ((a, -w), (a, w), (b, w), (t, 0), (b, -w))], c)
    return paint
def shoulder(s):
    def paint(d):
        for g, c in ((0.8, EDGE), (0, LIGHT)): d.rounded_rectangle([(11 - g) * S, (3 - g) * S, (49 + g) * S, (26 + g) * S], 6 * S, fill=c)
        text(d, 30, 14.8, s, 17, DARK)
    return paint
STICKS = [stick(0, -1), stick(0, 1), stick(-1, 0), stick(1, 0)]
SETS = [[letter("A", 15), letter("B", 15), letter("X", 15), letter("Y", 30), dpad(15, 1, 0), dpad(15, 0, 1), dpad(15, 1, 1), trigger("ZL"), trigger("ZR")] + STICKS,
        [face(15, RED, circle), face(15, BLUE, cross), face(15, GREEN, triangle), face(30, (240, 140, 210, 255), square), arrows(15, 1, 0), arrows(15, 0, 1), arrows(15, 1, 1), shoulder("L2"), shoulder("R2")] + STICKS,
        [face(15, RED, sign("B")), face(15, GREEN, sign("A")), face(15, YELLOW, sign("Y")), face(30, BLUE, sign("X")), dpad(15, 1, 0), dpad(15, 0, 1), dpad(15, 1, 1), shoulder("LT"), shoulder("RT")] + STICKS]
sheet = Image.new("RGBA", (64 * len(SETS), 32 * len(SETS[0])))
for k, icons in enumerate(SETS):
    for i, p in enumerate(icons): sheet.paste(cell(p), (64 * k, 32 * i))
sheet.save("assets/launcher/buttons.png"); print("%d icons for %d controllers" % (len(SETS[0]), len(SETS)))
