"""Name the host addresses in a PC host log. usage: symbolize.py [log]"""
import bisect, os, re, subprocess, sys
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."); exe = os.path.join(root, "build/host/dw6host.exe"); cache = exe + ".sym"
if not os.path.exists(cache) or os.path.getmtime(cache) < os.path.getmtime(exe):
    out = subprocess.run([os.path.join(root, "toolchain/msys64/ucrt64/bin/nm.exe"), "-C", "--defined-only", exe], capture_output=True, text=True).stdout
    open(cache, "w").write("\n".join(l for l in out.splitlines() if len(l.split(None, 2)) == 3 and l.split()[1] in "tT"))
syms = sorted((int(l.split()[0], 16), l.split(None, 2)[2].split("(")[0]) for l in open(cache)); base = 0x140000000; keys = [s[0] for s in syms]
log = open(sys.argv[1] if len(sys.argv) > 1 else os.path.join(root, "build/run/dw6-nx.log")).read()
for line in re.findall(r"(?:host rva|host backtrace:) ?([0-9a-f ]+)", log):
    names = []
    for a in line.split():
        k = bisect.bisect_right(keys, base + int(a, 16)) - 1; names.append(syms[k][1] if k >= 0 else "?")
    print(" < ".join(names))
