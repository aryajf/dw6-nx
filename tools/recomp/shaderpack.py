"""Pack compiled shaders for the Switch. usage: shaderpack.py <out.pak> <dir with *.dksh> [more dirs]"""
import glob, os, struct, sys


def single_issue(b):
    """uam lets an arithmetic instruction start together with the texture read behind it, also when that read overwrites a register the first
    one still needs. On the console the first instruction then gives 0: with dynamic lighting the green of the whole picture was gone (run9).
    Here each such pair starts one cycle apart. Returns the new file and the number of pairs."""
    b = bytearray(b); magic, _, control, _, prog, count = struct.unpack_from("<6I", b, 0); assert magic == 0x48534B44 and count == 1; n = 0
    at, ins = control + struct.unpack_from("<I", b, prog + 4)[0] + 0x50, []   # behind the header of the stage: groups of one scheduling word and three instructions
    while at + 32 <= len(b):
        q = struct.unpack_from("<4Q", b, at)
        if q[0] >> 63 or not q[1]: break
        ins += [(at, j, q[j + 1]) for j in range(3)]; at += 32
        if 0xE2400FFFFF07000F in q: break      # the endless loop behind the last instruction
    for (at, j, _), (_, _, op) in zip(ins, ins[1:]):
        w = struct.unpack_from("<Q", b, at)[0]
        if w >> 21 * j & 31 == 16 and op >> 56 in (0xC0, 0xC8, 0xD0, 0xD2, 0xD8, 0xDA, 0xDC, 0xDD, 0xDE, 0xDF): struct.pack_into("<Q", b, at, w ^ 17 << 21 * j); n += 1
    return bytes(b), n


if __name__ == "__main__":
    files = {os.path.basename(f)[:-5]: f for d in sys.argv[2:] for f in glob.glob(os.path.join(d, "*.dksh"))}
    head, body, off, pairs = [], [], 4 + 16 * len(files), 0
    for h, f in sorted(files.items()):
        b, n = single_issue(open(f, "rb").read()); pairs += n; b += bytes(-len(b) % 256); head.append(struct.pack("<QII", int(h, 16), off, len(b))); body.append(b); off += len(b)
    open(sys.argv[1], "wb").write(struct.pack("<I", len(files)) + b"".join(head) + b"".join(body)); print(len(files), "shaders,", off, "bytes,", pairs, "pairs split")
