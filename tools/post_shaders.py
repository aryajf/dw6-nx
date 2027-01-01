"""Compiles runtime/shaders/post.hlsl with the compiler of Windows: build/mod/post_shaders.h for the runtime, build/shaders_seen/*.bin for
sm2glsl.py. Afterwards build/shaders_run and shaders.pak have to be made again (README.MD)."""
import os, struct, sys
sys.path[:0] = [os.path.join(os.path.dirname(os.path.abspath(__file__)), d) for d in ("mod", "recomp")]
from hlsl import compile
from sm2glsl import fnv
S = "third_party/DW6-Overhaul/src/gfx/shaders/smaa/"
src = open("runtime/shaders/post.hlsl", encoding="utf8").read(); a, b = src.split("//SMAA.hlsl\n"); smaa = open(S + "SMAA.hlsl", encoding="latin-1").read()
os.makedirs("build/shaders_seen", exist_ok=True); os.makedirs("build/mod", exist_ok=True); out = "// tools/post_shaders.py\n"; flat = []
for e in "QuadVS FxaaPS EdgePS WeightPS MixPS SharpPS GlowPS CrispGlowPS".split():
    vs = e.endswith("VS"); text = a.replace("RT_METRICS SIZE", "RT_METRICS " + ("v_size" if vs else "p_size")) + smaa + "\n" + b
    c = compile(text.encode(), e, "vs_3_0" if vs else "ps_2_0" if e == "GlowPS" else "ps_2_b" if e == "CrispGlowPS" else "ps_3_0"); w = list(struct.unpack("<%dI" % (len(c) // 4), c))
    for i in range(len(w) - 5):             # the searches of SMAA end after four steps; the compiler writes loops of 255, and uam unrolls them all
        if e == "WeightPS" and w[i] == 0x05000030 and w[i + 2] == 255: w[i + 2] = 6
    c = struct.pack("<%dI" % len(w), *w)
    out += "const u32 k%s[] = {%s};\n" % (e, ",".join(map(hex, w))); open("build/shaders_seen/%s.bin" % fnv(c), "wb").write(c); flat += [fnv(c)] * (not vs); print(e, fnv(c), len(w), "words")
for n, name in (("area", "AreaTex"), ("search", "SearchTex")):      # the two tables of SMAA: 160 x 560 pairs, 64 x 16 numbers
    t = open(S + name + ".h", encoding="utf8").read(); t = t[t.index("{", t.index("Bytes[]")) + 1:]; out += "const u8 k_%s[] = {%s};\n" % (n, "".join(t[:t.index("}")].split()))
p = "build/mod/post_shaders.h"
if not (os.path.exists(p) and open(p).read() == out): open(p, "w", newline="\n").write(out)
open("build/mod/post_flat.txt", "w").write("\n".join(flat))      # for sm2glsl.py
