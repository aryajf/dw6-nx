"""List the game functions that take the most time, for emit.py (tools/recomp/hot.txt): the linker puts them side by side, which
saves instruction cache and address translation misses. usage: hotlist.py <percent> <prof/NN.txt from the Switch or write root of a PC run> ..."""
import collections, os, re, subprocess, sys
from concurrent.futures import ThreadPoolExecutor
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."); n = collections.Counter()
run = lambda src: (src, subprocess.run([sys.executable, os.path.join(root, "tools/prof.py"), src, "100000"], capture_output=True, text=True))
for src, r in ThreadPoolExecutor(6).map(run, sys.argv[2:]):
    if r.returncode: print("skipped", src, r.stderr.strip().splitlines()[-1][:100]); continue
    for m in re.finditer(r"^\s*([\d.]+)%\s+[fon]_([0-9a-f]+)$", r.stdout, re.M): n[int(m[2], 16)] += float(m[1]) + 0.01   # shares are rounded
total = sum(n.values()); got = 0; out = []
for a, c in n.most_common():
    if got > total * float(sys.argv[1]) / 100: break
    got += c; out.append(a)
open(os.path.join(root, "tools/recomp/hot.txt"), "w", newline="\n").write("\n".join("%x" % a for a in sorted(out)) + "\n"); print(len(out), "functions of", len(n))
