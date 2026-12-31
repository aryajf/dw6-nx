"""Name the samples of the profiler. usage: prof.py <write root of a PC run | prof/NN.txt from the Switch> [lines]"""
import bisect, collections, os, re, subprocess, sys
root = os.path.join(os.path.dirname(os.path.abspath(__file__)), ".."); src = sys.argv[1]; nx = src.endswith(".txt"); text = open(src if nx else os.path.join(src, "prof.txt")).read().splitlines()
if nx: print(text[0]); exe = os.path.join(root, "build/a64/elf/%s.elf" % re.search(r"build (\S+),", text[0])[1]); tool = "toolchain/msys64/opt/devkitpro/devkitA64/bin/aarch64-none-elf-nm.exe"; text = text[1:]
else: exe = os.path.join(root, "build/host/dw6host.exe"); tool = "toolchain/msys64/ucrt64/bin/nm.exe"
out = subprocess.run([os.path.join(root, tool), "-C", "--defined-only", exe], capture_output=True, text=True).stdout
syms = sorted((int(p[0], 16), p[2].replace("(anonymous namespace)::", "").split("(")[0]) for p in (l.split(None, 2) for l in out.splitlines()) if len(p) == 3 and p[1] in "tTwW"); keys = [s[0] for s in syms]
base = next(a for a, s in syms if s == "guest_dispatch") if nx else 0x140000000
OUT = "(outside the program: system, driver, waiting)"; n = collections.Counter()
work = [l.split()[1:] for l in text if l.startswith("work ")]; count = next((l.split()[1:] for l in text if l.startswith("workers ")), None); text = [l for l in text if not l.startswith("work")]
waits = [l.split()[1:] for l in text if l.startswith("wait ")]; text = [l for l in text if not l.startswith("wait ")]
for l in text:
    a, c = l.split(); a = int(a) if nx else int(a, 16); at = base + a + 15
    n[OUT if a == 0 and not nx or at < keys[0] or at > keys[-1] + 65536 else syms[bisect.bisect_right(keys, at) - 1][1]] += int(c)
t = sum(n.values()); inside = t - n[OUT]; game = sum(c for k, c in n.items() if re.match(r"f_[0-9a-f]+$", k)); print(t, "samples,", inside, "inside the program, %.1f%% of them translated game code" % (100 * game / max(1, inside)))
for k, c in n.most_common(int(sys.argv[2]) if len(sys.argv) > 2 else 45): print("%5.1f%%  %s" % (100 * c / max(1, inside), k))
near = lambda v: syms[max(0, bisect.bisect_right(keys, base + v) - 1)][1]
if waits: print("waiting inside the system, with callers:")
for w in sorted(waits, key=lambda w: -int(w[0]))[:25]: print("%5.1f%%  %s" % (100 * int(w[0]) / max(1, inside), " < ".join(near(int(v)) for v in w[1:])))
if count:                                  # the other threads take turns: a share of the samples is a share of (threads x time)
    w = collections.Counter()
    for a, c in work: w[near(int(a) + 15)] += int(c)
    busy = sum(w.values()); print("other threads: %s of them, together busy for %.0f%% of one core" % (count[1], 100 * busy * int(count[1]) / max(1, int(count[0]))))
    for k, c in w.most_common(30): print("%5.1f%%  %s" % (100 * c / max(1, busy), k))
