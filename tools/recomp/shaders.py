"""List the D3D9 shader bytecode blobs embedded in the user's executable (addresses, sizes, opcode use only).

usage: shaders.py <DW6_WIN.exe> [out.json]
"""
import collections, json, struct, sys
from analyze import Image

OPS = {0: "nop", 1: "mov", 2: "add", 3: "sub", 4: "mad", 5: "mul", 6: "rcp", 7: "rsq", 8: "dp3", 9: "dp4", 10: "min", 11: "max", 12: "slt", 13: "sge", 14: "exp", 15: "log",
       16: "lit", 17: "dst", 18: "lrp", 19: "frc", 20: "m4x4", 21: "m4x3", 22: "m3x4", 23: "m3x3", 24: "m3x2", 25: "call", 26: "callnz", 27: "loop", 28: "ret", 29: "endloop",
       30: "label", 31: "dcl", 32: "pow", 33: "crs", 34: "sgn", 35: "abs", 36: "nrm", 37: "sincos", 38: "rep", 39: "endrep", 40: "if", 41: "ifc", 42: "else", 43: "endif",
       44: "break", 45: "breakc", 46: "mova", 47: "defb", 48: "defi", 78: "expp", 79: "logp", 80: "cnd", 65: "texkill", 66: "tex", 81: "def", 88: "cmp", 89: "bem", 90: "dp2add", 91: "dsx", 92: "dsy",
       93: "texldd", 94: "setp", 95: "texldl", 96: "breakp"}


def parse(mem, o):
    """Walk one token stream; returns (dword count, opcode counter) or None when it is not a shader."""
    n, ops, limit = 1, collections.Counter(), 1 << 14
    while n < limit:
        t = struct.unpack_from("<I", mem, o + 4 * n)[0]; op = t & 0xFFFF
        if t == 0x0000FFFF: return n + 1, ops
        if op == 0xFFFE: n += 1 + ((t >> 16) & 0x7FFF); continue
        if op not in OPS or t >> 31: return None
        ops[OPS[op]] += 1; n += 1 + ((t >> 24) & 15)
    return None


if __name__ == "__main__":
    img = Image(sys.argv[1]); found, kinds, ops = [], collections.Counter(), collections.Counter()
    for o in range(0, len(img.mem) - 8, 4):
        v = struct.unpack_from("<I", img.mem, o)[0]
        if v >> 16 in (0xFFFE, 0xFFFF) and (v >> 8 & 0xFF) in (1, 2, 3) and (v & 0xFF) <= 4:
            r = parse(img.mem, o)
            if r and sum(r[1].values()) > 1:
                k = "%s_%d_%d" % ("vs" if v >> 16 == 0xFFFE else "ps", v >> 8 & 0xFF, v & 0xFF)
                found.append([img.base + o, k, r[0] * 4]); kinds[k] += 1; ops.update(r[1])
    print(len(found), "shaders", dict(kinds), "bytes", sum(f[2] for f in found)); print(dict(ops.most_common()))
    if len(sys.argv) > 2: json.dump(found, open(sys.argv[2], "w"))
