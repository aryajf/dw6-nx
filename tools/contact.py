"""Contact sheet of the PC test screenshots: <dir>/shots/*.bmp -> <dir>/shots.png (no image library needed).
usage: contact.py <dir> [columns] [scale] [first] [last]"""
import glob, os, struct, sys, zlib
R = sys.argv.pop(1); A = [int(x) for x in sys.argv[1:]] + [4, 3, 0, 10**6][len(sys.argv) - 1:]
cols, s, files = A[0], A[1], sorted(glob.glob(R + "/shots/*.bmp"))[A[2]:A[3] + 1]
tiles = []
for f in files:
    b = open(f, "rb").read(); w, h = struct.unpack_from("<ii", b, 18); h = abs(h); rows = []
    for y in range(0, h - s + 1, s):
        r = b[54 + y * w * 4:54 + (y + 1) * w * 4]; o = bytearray((w // s) * 3)
        for c in range(3): o[c::3] = r[2 - c::4 * s][:w // s]
        rows.append(bytes(o))
    tiles.append(rows)
W, H = len(tiles[0][0]), len(tiles[0]); out = b""
for i in range(0, len(tiles), cols):
    g = tiles[i:i + cols]
    for y in range(H): out += b"\0" + b"".join(t[y] for t in g) + bytes(W * (cols - len(g)))
n = (len(tiles) + cols - 1) // cols; ch = lambda t, d: struct.pack(">I", len(d)) + t + d + struct.pack(">I", zlib.crc32(t + d))
open(R + "/shots.png", "wb").write(b"\x89PNG\r\n\x1a\n" + ch(b"IHDR", struct.pack(">IIBBBBB", W * cols // 3, H * n, 8, 2, 0, 0, 0)) + ch(b"IDAT", zlib.compress(out, 6)) + ch(b"IEND", b""))
print("%d pictures, frame order left to right" % len(tiles))
