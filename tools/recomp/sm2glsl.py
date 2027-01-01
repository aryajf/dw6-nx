"""Translate D3D9 shader bytecode (SM1.x VS, SM2, SM3) to GLSL for uam.

usage: sm2glsl.py exe <DW6_WIN.exe> <outdir>     shaders embedded in the executable
       sm2glsl.py bin <dir with *.bin> <outdir>  token streams dumped by the PC test host
Writes <hash>.glsl and <hash>.dksh. The hash is FNV-1a 64 of the token stream; the runtime computes the same.
"""
import glob, os, re, struct, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
from shaders import OPS, parse

UAM = os.path.join(os.path.dirname(__file__), "../../toolchain/msys64/opt/devkitpro/tools/bin/uam.exe")
USAGE = ["position", "blendweight", "blendindices", "normal", "psize", "texcoord", "tangent", "binormal", "tessfactor", "positiont", "color", "fog", "depth", "sample"]
CMP = {1: ">", 2: "==", 3: ">=", 4: "<", 5: "!=", 6: "<="}

FLAT = set(open("build/mod/post_flat.txt").read().split()) if os.path.exists("build/mod/post_flat.txt") else set()   # passes over the whole picture: nothing to correct for depth


def fnv(data):
    h = 0xCBF29CE484222325
    for b in data: h = (h ^ b) * 0x100000001B3 & 0xFFFFFFFFFFFFFFFF
    return "%016x" % h


def varying(usage, index):
    """Locations shared by every vertex and pixel shader."""
    return {"color": index, "texcoord": 2 + index, "fog": 10, "normal": 11, "tangent": 12, "binormal": 13, "blendweight": 14, "position": 15}.get(usage)


class Shader:
    def __init__(self, tok):
        self.hash = fnv(struct.pack("<%dI" % len(tok), *tok))
        self.t, self.vs = tok, tok[0] >> 16 == 0xFFFE
        self.major = tok[0] >> 8 & 0xFF
        self.defb = set(); self.inputs, self.samplers, self.consts, self.outs, self.o3, self.varin = {}, {}, {}, {}, {}, {}
        self.body, self.temps, self.addr, self.ind = [], set(), False, 1
        self.ints, b = {}, struct.pack("<%dI" % len(tok), *tok); at = b.find(b"CTAB") + 4
        if at > 3:
            names = [{}, {}, {}, {}]
            for k in range(struct.unpack_from("<I", b, at + 12)[0]):
                nm, rs, ri = struct.unpack_from("<IHH", b, at + struct.unpack_from("<I", b, at + 16)[0] + 20 * k); names[rs][b[at + nm:b.index(b"\0", at + nm)]] = ri
            self.ints = {r: names[2][n] for n, r in names[1].items() if n in names[2]}

    def reg(self, t, rel=None):
        n, ty = t & 0x7FF, (t >> 28 & 7) | (t >> 8 & 0x18)
        if ty == 0: self.temps.add(n); return "r%d" % n
        if ty == 1: return "v%d" % n if self.vs else self.pin("color", n) if self.major < 3 else "v%d" % n
        if ty == 2: return "c[%s+%d]" % (rel, n) if rel else "k%d" % n if n in self.consts else "c[%d]" % n
        if ty == 3: 
            if self.vs: self.addr = True; return "a0"
            return self.pin("texcoord", n)
        if ty == 4: return ("oPos", "oFog", "oPts")[n]
        if ty == 5: return self.pout("color", n)
        if ty == 6: return self.pout("texcoord", n) if self.major < 3 else self.o3.get(n, "o%d" % n)
        if ty == 7: return "ivec4(c[%d])" % self.ints[n] if n in self.ints else "i%d" % n     # the game sets loop counts by name: the same constant also has a float register
        if ty == 8: self.outs[n] = 1; return "oC%d" % n
        if ty == 9: return "oDepth"
        if ty == 10: return "s%d" % n
        if ty == 14: return "b%d" % n if n in self.defb else "((bools>>%d&1u)!=0u)" % n
        if ty == 15: return "aL"
        if ty == 17: return ("vPos", "vFace")[n]
        if ty == 19: return "p0"
        raise ValueError("register type %d" % ty)

    def pin(self, u, i): self.varin[varying(u, i)] = 1; return "f%d" % varying(u, i)
    def pout(self, u, i): self.outs[varying(u, i)] = 1; return "f%d" % varying(u, i)

    def src(self, t, rel):
        r = self.reg(t, rel); sw = "".join("xyzw"[t >> 16 + 2 * k & 3] for k in range(4)); m = t >> 24 & 15
        if r in ("oDepth", "vFace", "aL"): r = "vec4(%s)" % r
        if r == "a0" or r == "vPos": pass
        v = r if sw == "xyzw" else r + "." + sw
        return {0: "%s", 1: "(-%s)", 2: "(%s-0.5)", 3: "(-(%s-0.5))", 4: "(%s*2.0-1.0)", 5: "(-(%s*2.0-1.0))", 6: "(1.0-%s)", 7: "(%s*2.0)", 8: "(-%s*2.0)", 11: "abs(%s)", 12: "(-abs(%s))", 13: "(!%s)"}[m] % v

    def translate(self):
        t, p = self.t, 1
        pre = 1                                       # definitions first, so that defs beat uniforms
        while t[pre] != 0xFFFF:
            op = t[pre] & 0xFFFF
            if op == 0xFFFE: pre += 1 + (t[pre] >> 16 & 0x7FFF); continue
            if op == 81: self.consts[t[pre + 1] & 0x7FF] = struct.unpack("<4f", struct.pack("<4I", *t[pre + 2:pre + 6]))
            pre += 1 + (t[pre] >> 24 & 15)
        while t[p] != 0xFFFF:
            w = t[p]; op = w & 0xFFFF
            if op == 0xFFFE: p += 1 + (w >> 16 & 0x7FFF); continue
            a = t[p + 1:p + 1 + (w >> 24 & 15)]; p += 1 + len(a); self.one(OPS[op], w, a)
        return self.text()

    def one(self, op, w, a):
        E = lambda s: self.body.append("  " * self.ind + s)
        ctl = w >> 16 & 0xFF
        if op in ("nop", "def", "defi", "defb"):
            if op == "defb": self.defb.add(a[0] & 0x7FF); E("const bool b%d=%s;" % (a[0] & 0x7FF, "true" if a[1] else "false"))
            if op == "defi": E("const ivec4 i%d=ivec4(%d,%d,%d,%d);" % ((a[0] & 0x7FF,) + struct.unpack("<4i", struct.pack("<4I", *a[1:5]))))
            return
        if op == "dcl":
            n, ty = a[1] & 0x7FF, (a[1] >> 28 & 7) | (a[1] >> 8 & 0x18)
            if ty == 10: self.samplers[n] = {2: "2D", 3: "Cube", 4: "3D"}[a[0] >> 27 & 15]
            else:
                u, i = USAGE[a[0] & 31], a[0] >> 16 & 15
                if self.vs and ty == 1: self.inputs[n] = (u, i)
                elif self.vs and ty == 6: self.o3[n] = "oPos" if u == "position" and i == 0 else "oPts" if u == "psize" else self.pout(u, i)
                elif not self.vs and self.major >= 3 and ty == 1: self.inputs[n] = self.pin(u, i)
            return
        # operands; SM2+ relative addressing carries an extra token
        ops, k = [], 0
        while k < len(a):
            rel = None; v = a[k]; k += 1
            if v >> 13 & 1:
                if self.major >= 2: r = a[k]; k += 1; rel = "%s.%s" % (self.reg(r), "xyzw"[r >> 16 & 3])
                else: self.addr = True; rel = "a0.x"
            ops.append((v, rel))
        nodst = op in ("if", "ifc", "else", "endif", "rep", "endrep", "loop", "endloop", "break", "breakc", "breakp", "call", "callnz", "ret", "label")
        s = [self.src(v, r) for v, r in (ops if nodst else ops[1:])]
        if nodst:
            if op in ("endif", "endrep", "endloop"): self.ind -= 1; return self.body.append("  " * self.ind + "}")
            if op == "else": return self.body.append("  " * (self.ind - 1) + "}else{")
            e = {"if": "if(%s){" % (s[0] if s else ""), "break": "break;", "ret": "return;"}.get(op)
            if op == "ifc": e = "if(%s.x%s%s.x){" % (s[0], CMP[ctl & 7], s[1])
            if op == "breakc": e = "if(%s.x%s%s.x)break;" % (s[0], CMP[ctl & 7], s[1])
            if op == "rep": e = "for(int n%d=0;n%d<%s.x;++n%d){" % (self.ind, self.ind, s[0], self.ind)
            if e is None: raise ValueError("flow " + op)
            E(e)
            if op in ("if", "ifc", "rep"): self.ind += 1
            return
        d, drel = ops[0]
        if op == "texkill" : E("if(any(lessThan(%s.xyz,vec3(0.0))))discard;" % self.reg(d)); return
        mask = "".join("xyzw"[k] for k in range(4) if d >> 16 + k & 1); dst = self.reg(d, drel)
        three = lambda x: "(%s).xyz" % x
        def mat(rows, cols):
            n = ops[2][0]; f = "xyz" if cols == 3 else "xyzw"
            c = [self.src(n + k, None) for k in range(rows)] + ["vec4(0.0)"] * (4 - rows)
            return "vec4(%s)" % ",".join("dot((%s).%s,(%s).%s)" % (s[0], f, c[k], f) for k in range(4))
        tex = lambda f, *x: "%s(s%d,(%s).%s%s)" % (f, ops[2][0] & 0x7FF, s[0], "xy" if self.samplers.get(ops[2][0] & 0x7FF, "2D") == "2D" else "xyz", "".join("," + y for y in x))
        ex = {"mov": lambda: s[0], "mova": lambda: "floor(%s+0.5)" % s[0], "add": lambda: "%s+%s" % (s[0], s[1]), "sub": lambda: "%s-%s" % (s[0], s[1]), "mad": lambda: "%s*%s+%s" % tuple(s), "mul": lambda: "%s*%s" % (s[0], s[1]),
              "rcp": lambda: "vec4(rcp_((%s).x))" % s[0], "rsq": lambda: "vec4(rsq_((%s).x))" % s[0], "dp3": lambda: "vec4(dot(%s,%s))" % (three(s[0]), three(s[1])), "dp4": lambda: "vec4(dot(%s,%s))" % (s[0], s[1]),
              "min": lambda: "min(%s,%s)" % (s[0], s[1]), "max": lambda: "max(%s,%s)" % (s[0], s[1]), "slt": lambda: "vec4(lessThan(%s,%s))" % (s[0], s[1]), "sge": lambda: "vec4(greaterThanEqual(%s,%s))" % (s[0], s[1]),
              "exp": lambda: "vec4(exp2((%s).x))" % s[0], "logp": lambda: "vec4(log_((%s).x))" % s[0], "cnd": lambda: "mix(%s,%s,greaterThan(%s,vec4(0.5)))" % (s[2], s[1], s[0]),
              "expp": lambda: "vec4(exp2((%s).x))" % s[0] if self.major >= 2 else "vec4(exp2(floor((%s).x)),fract((%s).x),exp2((%s).x),1.0)" % (s[0], s[0], s[0]), "log": lambda: "vec4(log_((%s).x))" % s[0], "lrp": lambda: "mix(%s,%s,%s)" % (s[2], s[1], s[0]), "frc": lambda: "fract(%s)" % s[0], "pow": lambda: "vec4(pow_((%s).x,(%s).x))" % (s[0], s[1]),
              "crs": lambda: "vec4(cross(%s,%s),0.0)" % (three(s[0]), three(s[1])), "abs": lambda: "abs(%s)" % s[0], "nrm": lambda: "(%s*rsq_(dot(%s,%s)))" % (s[0], three(s[0]), three(s[0])), "sgn": lambda: "sign(%s)" % s[0],
              "sincos": lambda: "vec4(cos((%s).x),sin((%s).x),0.0,0.0)" % (s[0], s[0]), "cmp": lambda: "mix(%s,%s,greaterThanEqual(%s,vec4(0.0)))" % (s[2], s[1], s[0]), "dp2add": lambda: "vec4(dot((%s).xy,(%s).xy)+(%s).x)" % tuple(s),
              "dsx": lambda: "dFdx(%s)" % s[0], "dsy": lambda: "dFdy(%s)" % s[0], "lit": lambda: "lit_(%s)" % s[0], "dst": lambda: "vec4(1.0,(%s).y*(%s).y,(%s).z,(%s).w)" % (s[0], s[1], s[0], s[1]),
              "m4x4": lambda: mat(4, 4), "m4x3": lambda: mat(3, 4), "m3x4": lambda: mat(4, 3), "m3x3": lambda: mat(3, 3), "m3x2": lambda: mat(2, 3),
              "texldl": lambda: tex("textureLod", "(%s).w" % s[0]), "texldd": lambda: tex("textureGrad", *("(%s).xy" % x for x in s[2:4]))}
        if op == "tex": v = "textureProj(s%d,%s)" % (ops[2][0] & 0x7FF, s[0]) if ctl == 1 else tex("texture", "(%s).w" % s[0]) if ctl == 2 else tex("texture")
        elif op in ex: v = ex[op]()
        else: raise ValueError("opcode " + op)
        if d >> 20 & 1: v = "clamp(%s,0.0,1.0)" % v
        if dst == "a0": return E("a0.%s=ivec4(%s).%s;" % (mask, v if op == "mova" else "floor(%s)" % v, mask))
        if dst in ("oDepth", "oFog", "oPts"): return E("%s=(%s).%s;" % (dst, v, mask[0]))
        E("%s=%s;" % (dst, v) if mask == "xyzw" else "%s.%s=(%s).%s;" % (dst, mask, v, mask))

    def text(self):
        fl = lambda x: "uintBitsToFloat(0x%08xu)" % struct.unpack("<I", struct.pack("<f", x))[0]
        h = ["#version 460"]; pre = []
        if self.vs:
            h += ["layout(location=%d) in vec4 v%d; // %s%d" % (n, n, *u) for n, u in sorted(self.inputs.items())]
            h += ["layout(location=%d) out vec4 f%d;" % (k, k) for k in sorted(self.outs)]
            h += ["layout(std140,binding=0) uniform VC{vec4 c[256];};", "layout(std140,binding=1) uniform VX{vec4 half_pixel;uint bools;};"]
            pre = ["vec4 oPos=vec4(0.0,0.0,0.0,1.0);float oFog=1.0,oPts=1.0;"] + ["f%d=vec4(0.0);" % k for k in sorted(self.outs)]
            if self.addr: pre.append("ivec4 a0=ivec4(0);")
            # Before SM3 the hardware limits the colour outputs to 0..1. Without that, strong highlights turn into white and blue noise.
            post = (["f%d=clamp(f%d,0.0,1.0);" % (k, k) for k in sorted(self.outs) if k < 2] if self.major < 3 else []) + ["oPos.xy+=half_pixel.xy*oPos.w;gl_Position=oPos;"]
        else:
            h += ["layout(location=%d) %sin vec4 f%d;" % (k, "noperspective " if self.hash in FLAT else "", k) for k in sorted(self.varin)]
            h += ["layout(location=%d) out vec4 oC%d;" % (k, k) for k in sorted(self.outs)]
            h += ["layout(binding=%d) uniform sampler%s s%d;" % (n, k, n) for n, k in sorted(self.samplers.items())]
            h += ["layout(std140,binding=0) uniform PC{vec4 c[224];};", "layout(std140,binding=1) uniform PX{int alpha_func;float alpha_ref;uint bools;};"]
            pre = ["oC%d=vec4(0.0);" % k for k in sorted(self.outs)] + ["vec4 v%d=%s;" % (n, f) for n, f in sorted(self.inputs.items())]
            body = "\n".join(self.body)
            if "oDepth" in body: pre.append("float oDepth=0.0;")
            if "vPos" in body: pre.append("vec4 vPos=vec4(gl_FragCoord.xy-0.5,0.0,0.0);")
            if "vFace" in body: pre.append("float vFace=gl_FrontFacing?1.0:-1.0;")
            post = (["gl_FragDepth=oDepth;"] if "oDepth" in body else [])
        h += ["const vec4 k%d=vec4(%s);" % (n, ",".join(fl(x) for x in v)) for n, v in sorted(self.consts.items())]
        h += ["float rcp_(float x){return x==0.0?3.4e38:1.0/x;}", "float rsq_(float x){return min(inversesqrt(abs(x)),3.4e38);}", "float log_(float x){return x==0.0?-3.4e38:log2(abs(x));}", "float pow_(float x,float y){return pow(abs(x),y);}",
              "vec4 lit_(vec4 v){return vec4(1.0,max(v.x,0.0),v.x>0.0&&v.y>0.0?pow(v.y,clamp(v.w,-127.9961,127.9961)):0.0,1.0);}"]
        pre += ["vec4 r%d=vec4(0.0);" % n for n in sorted(self.temps)]
        return rows(gather("\n".join(h + ["void main(){"] + ["  " + x for x in pre] + self.body + ["  " + x for x in post] + ["}"]) + "\n"))


# Bone matrices: c[a0.x+7] costs an addition and a shift for each of the 21 rows. As a second view of the same buffer that begins at register 7 it
# is c_7[a0.x]: the distance goes into the instruction that reads, and all rows of a bone share one address.
def rows(text):
    n = sorted({int(x) for x in re.findall(r"\bc\[a0\.\w\+(\d+)\]", text)} - {0}); head = "layout(std140,binding=0) uniform VC{vec4 c[256];};"
    if not n or head not in text: return text
    text = re.sub(r"\bc\[(a0\.\w)\+(\d+)\]", lambda m: m[0] if m[2] == "0" else "c_%s[%s]" % (m[2], m[1]), text)
    return text.replace(head, "\n".join([head] + ["layout(std140,binding=0) uniform VC%d{vec4 p_%d[%d];vec4 c_%d[%d];};" % (k, k, k, k, 256 - k) for k in n]))


# The shadow test of the game reads four points of the shadow picture and mixes the four answers. The GPU of the Switch reads the four of them
# at once (textureGather). The hardware rounds the place to 1/256 of a point before it picks the four: 1/512 more in the fraction changes over at
# the same place.
# The third byte of the distance counts as full: that is 1/65536 of the depth, always to the lit side, and saves one more read.
GATHER = re.compile(r"""  r1\.x=\(r0\.xxxx\*(c\[\d+\])\.zzzz\+r0\.wwww\)\.x;
  r1\.y=\(r0\.yyyy\*\1\.wwww\+r0\.wwww\)\.y;
  r1\.xy=\(fract\(r1\)\)\.xy;
  r0\.xy=\(r1\*\(-\1\)\+r0\)\.xy;
  r0\.z=\(clamp\(r0\.zzzz,0\.0,1\.0\)\)\.z;
  r2\.y=\(r0\.yyyy\)\.y;
  r3\.xy=\(r0\+\1\)\.xy;
  r2\.x=\(r3\.xxxx\)\.x;
  r4\.x=\(r0\.xxxx\)\.x;
  r4\.y=\(r3\.yyyy\)\.y;
  r2=texture\((s\d),\(r2\)\.xy\);
  r3=texture\(\2,\(r3\)\.xy\);
  r4=texture\(\2,\(r4\)\.xy\);
  r5=texture\(\2,\(r0\)\.xy\);
(  r6=texture\(s0,\(f2\)\.xy\);
)?  r2\.w=\(vec4\(dot\(\(r2\)\.xyz,\((k\d)\.wzyx\)\.xyz\)\)\)\.w;
  r2\.y=\(vec4\(dot\(\(r4\)\.xyz,\(\4\.wzyx\)\.xyz\)\)\)\.y;
  r2\.x=\(vec4\(dot\(\(r5\)\.xyz,\(\4\.wzyx\)\.xyz\)\)\)\.x;
  r2\.z=\(vec4\(dot\(\(r3\)\.xyz,\(\4\.wzyx\)\.xyz\)\)\)\.z;
""")
def gather(text):
    return GATHER.sub(lambda m: """  r1.xy=fract(r0.xy*%s.zw+(0.5+1.0/512.0));
  r0.z=clamp(r0.z,0.0,1.0);
%s  r2=(textureGather(%s,r0.xy,0)*%s.w+textureGather(%s,r0.xy,1)*%s.z+%s.y).wxyz;
""" % (m[1], m[3] or "", m[2], m[4], m[2], m[4], m[4]), text)


def build(item):
    data, out = item; h = fnv(data); tok = struct.unpack("<%dI" % (len(data) // 4), data)
    done = os.path.join(out, h + ".dksh")
    if os.path.exists(done) and os.path.getsize(done) and os.path.getmtime(done) > os.path.getmtime(__file__): return h, None
    try: sh = Shader(tok); text = sh.translate()
    except Exception as e: return h, "translate: %s %s" % (type(e).__name__, e)
    g = os.path.join(out, h + ".glsl"); open(g, "w").write(text)
    r = subprocess.run([UAM, "-s", "vert" if sh.vs else "frag", "-o", os.path.join(out, h + ".dksh"), g], capture_output=True, text=True)
    return h, None if r.returncode == 0 else "uam: " + (r.stderr or r.stdout).strip()[:300]


if __name__ == "__main__":
    mode, src, out = sys.argv[1:4]; os.makedirs(out, exist_ok=True); blobs = set()
    if mode == "exe":
        from analyze import Image
        img = Image(src)
        for o in range(0, len(img.mem) - 8, 4):
            v = struct.unpack_from("<I", img.mem, o)[0]
            if v >> 16 in (0xFFFE, 0xFFFF) and v >> 8 & 0xFF in (1, 2, 3) and v & 0xFF <= 4:
                r = parse(img.mem, o)
                if r and sum(r[1].values()) > 1: blobs.add(img.mem[o:o + 4 * r[0]])
    else: blobs = {open(f, "rb").read() for f in glob.glob(os.path.join(src, "*.bin"))}
    with ThreadPoolExecutor(3) as ex: res = list(ex.map(build, [(b, out) for b in sorted(blobs)]))
    bad = [r for r in res if r[1]]
    print("%d unique shaders, %d compiled, %d failed" % (len(res), len(res) - len(bad), len(bad)))
    for h, e in bad[:12]: print(" ", h, e)
