"""Pack compiled shaders for the Switch. usage: shaderpack.py <out.pak> <dir with *.dksh> [more dirs]"""
import glob, os, struct, sys


def schedule(b):
    """Two mistakes of uam in the scheduling words, both only visible on the console. Returns the new file and how often each was repaired.
    1. An instruction starts together with the one behind it, also when that is a texture read which overwrites a register the first one still
       needs. The first one then gives 0: with dynamic lighting the green of the whole picture was gone (run9). Here nothing starts together
       with an instruction of unknown length.
    2. A barrier counts from the second cycle on. uam keeps that distance (stall 2) except where an instruction waits for all barriers, as
       behind a division or a root: that one starts after 1 cycle, does not see the barrier, and the result is now and then read before it is
       there. It happens to a whole group of 4 x 8 pixels at a time. The light passes drew dark specks and white clouds that way (run14, run17)."""
    b = bytearray(b); magic, _, control, _, prog, count = struct.unpack_from("<6I", b, 0); assert magic == 0x48534B44 and count == 1; split = late = 0
    at, ins = control + struct.unpack_from("<I", b, prog + 4)[0] + 0x50, []   # behind the header of the stage: groups of one scheduling word and three instructions
    while at + 32 <= len(b):
        q = struct.unpack_from("<4Q", b, at)
        if q[0] >> 63 or not q[1]: break
        ins += [(at, j, q[j + 1]) for j in range(3)]; at += 32
        if 0xE2400FFFFF07000F in q: break      # the endless loop behind the last instruction
    field = lambda i: struct.unpack_from("<Q", b, ins[i][0])[0] >> 21 * ins[i][1] & 0x1FFFFF   # stall 4 bits, yield 1, write barrier 3, read barrier 3, wait for 6, reuse 4
    for i in range(len(ins) - 1):
        f, g = field(i), field(i + 1); sets = [k for k in (f >> 5 & 7, f >> 8 & 7) if k < 7]; stall = f & 31; op = ins[i + 1][2] >> 56
        if stall == 16 and (op in (0xC0, 0xC8, 0xD0, 0xD2, 0xD8, 0xDA, 0xDC, 0xDD, 0xDE, 0xDF) or g >> 5 & 63 != 63): stall = 1; split += 1
        if stall & 15 < 2 and any(g >> 11 + k & 1 for k in sets): stall = 2; late += 1
        if stall != f & 31: at, j, _ = ins[i]; struct.pack_into("<Q", b, at, struct.unpack_from("<Q", b, at)[0] ^ (stall ^ f & 31) << 21 * j)
    return bytes(b), split, late


if __name__ == "__main__":
    files = {os.path.basename(f)[:-5]: f for d in sys.argv[2:] for f in glob.glob(os.path.join(d, "*.dksh"))}
    head, body, off, pairs, waits = [], [], 4 + 16 * len(files), 0, 0
    for h, f in sorted(files.items()):
        b, n, m = schedule(open(f, "rb").read()); pairs += n; waits += m; b += bytes(-len(b) % 256); head.append(struct.pack("<QII", int(h, 16), off, len(b))); body.append(b); off += len(b)
    open(sys.argv[1], "wb").write(struct.pack("<I", len(files)) + b"".join(head) + b"".join(body)); print(len(files), "shaders,", off, "bytes,", pairs, "pairs split,", waits, "waits repaired")
