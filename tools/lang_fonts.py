"""The Japanese and Chinese letters that runtime/src/lang.cpp and options.cpp use, as pictures: assets/launcher/font_ja.png, font_zh.png with
"code x y w h left top advance" per letter in *.txt. The fonts are Noto Sans CJK (SIL Open Font License): toolchain/fonts/jp.otf, sc.otf."""
import re
from PIL import Image, ImageDraw, ImageFont
src = open("runtime/src/lang.cpp", encoding="utf8").read(); S = r'"((?:[^"\\]|\\.)*)"'
rows = re.findall(r"\{%s, %s, %s, %s\}" % (S, S, S, S), src); en = {r[0] for r in rows}; print(len(rows), "texts")
opt = open("runtime/src/options.cpp", encoding="utf8").read(); used = set()
for s in re.findall(S, opt): used |= set(s.split("|"))
print("not translated:", sorted(u for u in used - en if re.search("[A-Za-z]{3}", u) and u != u.lower() and not u.endswith(".h")))
top = [int(l.split()[2]) for l in open("assets/launcher/font.txt") if l.startswith("font")]
for col, name, font in ((2, "ja", "jp"), (3, "zh", "sc")):
    chars = sorted({c for r in rows for c in r[col] if ord(c) > 126} | {c for c in opt if ord(c) > 0x2E80}); f0 = ImageFont.truetype("toolchain/fonts/%s.otf" % font, 20)
    sheet = Image.new("L", (1024, 2048)); x = y = line = 0; txt = []
    for size, base in zip((30, 22, 18), top):
        f = ImageFont.truetype("toolchain/fonts/%s.otf" % font, size); up = f.getmetrics()[0]; txt.append("font %d %d" % (size, base))
        for c in chars:
            b = f.getbbox(c); w, h = b[2] - b[0], b[3] - b[1]
            if x + w + 2 > 1024: x = 0; y += line + 2; line = 0
            ImageDraw.Draw(sheet).text((x - b[0], y - b[1]), c, 255, font=f); txt.append("%d %d %d %d %d %d %d %d" % (ord(c), x, y, w, h, b[0], b[1] + base - up, round(f.getlength(c)))); x += w + 2; line = max(line, h)
    sheet.crop((0, 0, 1024, y + line + 2)).save("assets/launcher/font_%s.png" % name, optimize=True); open("assets/launcher/font_%s.txt" % name, "w", newline="\n").write("\n".join(txt) + "\n"); print(name, len(chars), "letters, height", y + line + 2)
