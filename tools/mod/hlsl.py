"""Compiles the shaders of the mod's energy flames to Direct3D 9 bytecode with the compiler of Windows (d3dcompiler_47.dll). They go into the
module as arrays, and as *.bin into build/shaders_seen, from where they are translated to GLSL like the shaders of the game."""
import ctypes, os, struct, sys
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "recomp"))
def compile(src, entry, target):
    d = ctypes.WinDLL("d3dcompiler_47.dll"); code, err = ctypes.c_void_p(), ctypes.c_void_p()
    hr = d.D3DCompile(src, ctypes.c_size_t(len(src)), None, None, None, entry.encode(), target.encode(), 1 << 15, 0, ctypes.byref(code), ctypes.byref(err))
    def blob(b):
        vt = ctypes.cast(ctypes.cast(b, ctypes.POINTER(ctypes.c_void_p))[0], ctypes.POINTER(ctypes.c_void_p))
        p = ctypes.WINFUNCTYPE(ctypes.c_void_p, ctypes.c_void_p)(vt[3])(b); n = ctypes.WINFUNCTYPE(ctypes.c_size_t, ctypes.c_void_p)(vt[4])(b); return ctypes.string_at(p, n)
    if hr < 0: raise SystemExit("%s: %s" % (entry, blob(err).decode() if err else hex(hr & 0xFFFFFFFF)))
    return blob(code)
def build(path, out):
    from sm2glsl import fnv
    src = open(path, "rb").read(); os.makedirs("build/shaders_seen", exist_ok=True)
    for entry, name, var in [("VSMain", "vs", "kGlowVS")] + [(p + "PS", p + "_ps", "kGlow%sPS" % p) for p in "White Seed Blur Smoke Look Scene Body".split()]:
        b = compile(src, entry, "vs_3_0" if name == "vs" else "ps_3_0"); w = struct.unpack("<%dI" % (len(b) // 4), b)
        out("aura_glow_%s.h" % name, "#include <windows.h>\nalignas(4) const BYTE %s[] = {%s};\n" % (var, ",".join(map(str, b))))
        open("build/shaders_seen/%s.bin" % fnv(b), "wb").write(b)
