"""Differential test: run guest functions in Unicorn (reference x86) and in the translated code, compare results.

usage: difftest.py pick <exe> <analysis.json> <count> <seed>      -> prints the function list to emit
       difftest.py run  <exe> <analysis.json> <library> <functions.txt> <rounds>
"""
import ctypes, json, os, random, struct, subprocess, sys
from iced_x86 import FlowControl, OpKind, Register as R
from emit import Emitter

BASE, STACK, SCRATCH, SIZE, STOP = 0x400000, 0x1000000, 0x1100000, 0x1200000, 0x00F00000
STACK_SIZE, SCRATCH_SIZE = 0x10000, 0x20000


def closure(em, va, limit=25):
    """Direct-call closure of va, or None when it leaves the image, uses FS or dispatches indirectly."""
    seen, work = set(), [va]
    while work:
        f = work.pop()
        if f in seen: continue
        seen.add(f)
        if len(seen) > limit: return None
        done, w = set(), [f]
        while w:
            a = w.pop()
            while a not in done:
                i = em.decode(a)
                if i is None or i.segment_prefix != R.NONE: return None
                done.add(a); fc = i.flow_control
                if fc in (FlowControl.CONDITIONAL_BRANCH, FlowControl.UNCONDITIONAL_BRANCH):
                    t = i.near_branch_target
                    work.append(t) if t in em.funcs and t != f else w.append(t)
                    if fc == FlowControl.UNCONDITIONAL_BRANCH: break
                elif fc == FlowControl.CALL: work.append(i.near_branch_target)
                elif fc == FlowControl.INDIRECT_BRANCH and em.tables.get(a): w += em.tables[a]; break
                elif fc == FlowControl.RETURN: break
                elif fc != FlowControl.NEXT: return None
                a += i.len
    return seen


# Arguments for the functions in NATIVE (emit.py): p pointer, i small index, n small count, t time; the first letter is ecx.
LAYOUT = {0x408BA0: "-pp", 0x410ED0: "-ppp", 0x666270: "ppct", 0x6674B0: "pp", 0x667C20: "pipt", 0x667190: "pp", 0x667820: "p", 0x411040: "-ppp", 0x48E910: "-pp", 0x48E9F0: "-pp", 0x4ECB00: "-pppp", 0x669A90: "-pnpt", 0x669B40: "pit",
          0x520E80: "p", 0x627500: "-ppzcccc", 0x6272A0: "-pcz", 0x5662A0: "-pcz"}
NATIVE_TEST = "NATIVE_TEST" in os.environ
LEFTOVER = {0x408BA0: ("eax", "ecx", "edx"), 0x666270: ("eax", "ecx", "edx"), 0x6674B0: ("eax", "ecx", "edx"), 0x667C20: ("eax", "ecx", "edx"), 0x667190: ("eax", "ecx", "edx"), 0x667820: ("eax", "ecx", "edx"), 0x669A90: ("eax",), 0x669B40: ("edx",), 0x520E80: ("edx",)}     # registers with a meaningless rest of the original's work


def native_setup(va, rnd, stack, scratch, init):
    """Sensible arguments and data instead of random words. Returns stack, scratch and the settings pointer for 0x75C600."""
    f = lambda: struct.pack("<f", rnd.choice((0, 1, -1, .5)) if rnd.random() < .2 else rnd.uniform(-2, 2))
    scratch = bytearray(b"".join(f() for _ in range(4096)) * (len(scratch) // 16384)); stack = bytearray(stack); spots = rnd.sample(range(0x4000, 0xC000, 0x800), 6); P = lambda: SCRATCH + spots.pop() + rnd.randrange(0, 0x100, 16); n = rnd.randrange(1, 12); at = lambda p: p - SCRATCH
    args = [P() if k == "p" else n if k == "n" else rnd.randrange(3) if k == "i" else struct.unpack("<I", struct.pack("<f", rnd.uniform(-.5, 6)))[0] if k == "t" else rnd.getrandbits(32) if k == "c" else struct.unpack("<I", f())[0] if k == "z" else init[1] for k in LAYOUT[va]]
    if va in (0x411040, 0x48E9F0, 0x48E910) and rnd.random() < .4: args[1] = args[2]            # in place
    keys = struct.pack("<16f", *sorted(rnd.uniform(0, 6) for _ in range(16)))
    if va == 0x669A90: args[1] = SCRATCH + 0x3000; scratch[at(args[3]):at(args[3]) + 64] = keys
    if va == 0x669B40: a = at(args[0]) + 8 * args[1]; first = rnd.randrange(4, 20); scratch[a + 4:a + 12] = struct.pack("<II", n, first); k = at(args[0]) + (first + n << 4); scratch[k:k + 64] = keys
    if va == 0x410ED0 and rnd.random() < .4: args[1] = args[3]
    put = lambda p, fmt, *v: scratch.__setitem__(slice(at(p), at(p) + struct.calcsize(fmt)), struct.pack(fmt, *v))
    def track(p, kind):                                                                        # a header, one word pair per channel, coefficients, then the times
        m, own = (0, 3, 4, 6, 7, 9, 10)[kind] if kind < 7 else 0, rnd.random() < .5; ks = sorted(rnd.uniform(0, 6) for _ in range(n)); first = 6; put(p, "<I", kind)
        for ch in range(m):
            if own: ks = sorted(rnd.uniform(0, 6) for _ in range(n))
            put(p + 8 * ch + 4, "<II", n, first); put(p + (first + n << 4), "<%df" % n, *ks); first += n + (n + 4) // 4
        return first + 1 << 4
    if va == 0x666270: n = rnd.randrange(1, 8); track(args[1], rnd.randrange(8)); args[2] = rnd.randrange(4); put(args[0] + 48, "<I", SCRATCH + 0x1000); put(SCRATCH + 0x1004, "<I", SCRATCH + 0x1100)
    if va == 0x6674B0:                                                                         # bones: the parent of each comes before it
        put(args[1], "<II", SCRATCH + 0x1000, SCRATCH + 0x1100); put(SCRATCH + 0x100A, "<H", n); put(args[0] + 16, "<I", SCRATCH + 0x2000)
        for k in range(1, n): put(SCRATCH + 0x1100 + 48 * k + 12, "<I", rnd.randrange(k))
    if va in (0x667190, 0x667820):                                                             # owner, its skeletons, one of them, its map
        me = args[0] = SCRATCH + 0x1540; own, tab, sk, mp = (SCRATCH + 0x1000 + 0x100 * k for k in range(4)); put(me + 4, "<IIII", 1, 0, own, SCRATCH + 0x4000); put(own + 48, "<I", tab); put(tab + 12, "<I", tab + 16); put(tab + 20, "<I", sk); put(sk, "<I", mp)
        if va == 0x667190: args[1] = SCRATCH + 0x1800; put(args[1] + 4, "<I", SCRATCH + 0x8000); put(mp, "<I", 1); put(mp + 10, "<H", n)
        else:
            other = SCRATCH + 0x1400; o2 = other + 64; put(me + 20, "<I", rnd.choice((0, other))); two = scratch[at(me) + 20:at(me) + 24] != bytes(4); put(other + 8, "<II", o2, SCRATCH + 0x5000); put(o2 + 64, "<I", SCRATCH + 0x6000); put(me + 40, "<I", SCRATCH + 0x8000)
            parts = rnd.randrange(4); put(sk + 8, "<II", parts // 2, parts - parts // 2); meshes, bones = SCRATCH + 0x1600, SCRATCH + 0x1700; put(own + 64, "<I", SCRATCH + 0x7000); put(own + 68, "<I", bones); put(own + 84, "<I", meshes)
            for k in range(4): put(meshes + 4 * k + 4, "<I", meshes + 0x40 + 16 * k); put(meshes + 0x48 + 16 * k, "<I", rnd.randrange(3))
            pick = lambda: rnd.randrange(8) | (rnd.getrandbits(1) << 31 if two else 0)
            for k in range(3):
                g = SCRATCH + 0x2000 + 0x100 * k; m = rnd.randrange(6); put(bones + 4 * k + 4, "<I", g); put(g, "<I", m)
                for j in range(m): b = pick(); put(g + 4 + 12 * j, "<III", pick(), b if rnd.random() < .4 else pick(), b)
            for k in range(parts): g = SCRATCH + 0x2400 + 0x40 * k; m = rnd.randrange(4); put(sk + 36 + 4 * k, "<I", g); put(g + 16, "<%dI" % (m + 1), m, *(rnd.randrange(4) for _ in range(m)))
    if va == 0x667C20:
        A = SCRATCH + 0x4000; n = 3; cnt = rnd.randrange(8); spots[:] = []; args[0], args[2] = SCRATCH + 0x1000, SCRATCH + 0x1040; own, node, tab, sk, mp, rest, pose = (SCRATCH + 0x1080 + 64 * k for k in (0, 1, 2, 3, 4, 8, 24))
        put(args[0], "<II", own, pose); put(args[2] + 12, "<I", A); put(own, "<III", 1, 0, node); put(node + 48, "<I", tab); put(tab + 12, "<I", tab + 16); put(tab + 20, "<I", sk); put(sk, "<II", mp, rest)
        put(mp + 6, "<h", 6); put(mp + 12, "<6h", *(rnd.choice((-1, 0, 1, 2, 3, 4)) for _ in range(6))); put(A + 16, "<f", rnd.uniform(1, 6)); put(A + 32 + 4 * args[1], "<I", 4); T = A + 96; put(T, "<H", cnt); w = 128
        for k in range(cnt): put(T + 8 * k + 4, "<II", rnd.randrange(8), w >> 4); w += track(T + w, rnd.randrange(7)) + 15 & ~15
    if va == 0x408BA0:
        lst = at(args[2]); arr = 0x2000; scratch[lst + 8:lst + 12] = struct.pack("<I", n); scratch[lst + 16:lst + 20] = struct.pack("<I", SCRATCH + arr); scratch[0x1000 + 0xE4:0x1000 + 0xE8] = struct.pack("<I", rnd.randrange(5))
        for k in range(n): e = 0xD000 + 64 * k; scratch[arr + 4 * k:arr + 4 * k + 4] = struct.pack("<I", SCRATCH + e); scratch[e + 10:e + 12] = struct.pack("<H", rnd.getrandbits(16))
        scratch[at(args[1]) + 0x150:at(args[1]) + 0x154] = struct.pack("<I", rnd.getrandbits(32))
    if va in (0x627500, 0x6272A0, 0x5662A0):                                                   # a batch with some boxes in it, sometimes full
        b = SCRATCH + 0x1800; a = at(b); vb, ib = SCRATCH + 0xE000, SCRATCH + 0xF000; have = 4 * rnd.randrange(0, 8); init[6] = b
        for o, v in ((0x9C, have // 2), (0xA0, 4 * rnd.randrange(0, 200)), (0xA4, have), (0xAC, have // 4 * 6), (0xB0, 4), (0xC0, vb + 28 * have), (0xC4, ib + 3 * have)): scratch[a + o:a + o + 4] = struct.pack("<I", v)
        if va == 0x5662A0: args[1] = b; init[7] = P()
        if va != 0x627500: init[0] = P()
        scratch[0x1000 + 0xD0:0x1000 + 0xD4] = struct.pack("<I", rnd.randrange(12))
    if va == 0x520E80:
        init[0] = P(); z = bytearray(rnd.randbytes(16)); size = 0
        for _ in range(rnd.randrange(1, 30)):
            k = rnd.randrange(3) if size > 40 else 0; m = rnd.randrange(1, 64)
            if k == 0: z += bytes([m]) + rnd.randbytes(m); size += m
            elif k == 1: z += bytes([0x40, rnd.randrange(40), rnd.randrange(256)]); size += z[-2] + 4
            else: back = rnd.randrange(min(size, 2048)); q = rnd.randrange(16); z += bytes([0x80 | q << 3 | back >> 8, back & 255]); size += q + 3
        scratch[at(init[0]):at(init[0]) + len(z) + 1] = z + b"\0"; args[0] = SCRATCH + 0xD000
    init[1] = args[0]; stack[0x8004:0x8004 + 4 * len(args) - 4] = struct.pack("<%dI" % (len(args) - 1), *args[1:])
    return bytes(stack), bytes(scratch), SCRATCH + 0x1000


def close(a, b):
    """Equal, or equal as floats up to x87's extra precision."""
    if a == b: return True
    x, y = struct.unpack("<ff", struct.pack("<II", a, b))
    return x != x and y != y or abs(x - y) <= 2e-5 * max(abs(x), abs(y), 4 if NATIVE_TEST else 1e-3)


class Native:
    """The translated code as a DLL on this PC."""
    def __init__(self, lib):
        self.dll = ctypes.CDLL(lib); self.mem = (ctypes.c_ubyte * SIZE)(); self.state = (ctypes.c_uint32 * 256)()
        ctypes.c_void_p.in_dll(self.dll, "g_mem").value = ctypes.addressof(self.mem)
    def write(self, at, data): ctypes.memmove(ctypes.addressof(self.mem) + at, data, len(data))
    def read(self, at, n): return ctypes.string_at(ctypes.addressof(self.mem) + at, n)
    def call(self, va, regs):
        for k in range(8): self.state[k] = regs[k]
        return None if self.dll.test_call(va, self.state) else list(self.state[:8])


class Arm:
    """The translated code built for the Switch's CPU, run in Unicorn."""
    GUEST, STACK, STATE, STOP = 0x100000000, 0x200000000, 0x210000000, 0x220000000
    def __init__(self, lib):
        import unicorn as U, unicorn.arm64_const as A
        self.U, self.A, self.mu = U, A, U.Uc(U.UC_ARCH_ARM64, U.UC_MODE_ARM); d = open(lib, "rb").read(); mu = self.mu
        phoff, shoff = struct.unpack_from("<QQ", d, 32); phn, shn = struct.unpack_from("<H", d, 56)[0], struct.unpack_from("<H", d, 60)[0]
        seg = [struct.unpack_from("<IIQQQQQQ", d, phoff + 56 * k) for k in range(phn)]; seg = [s for s in seg if s[0] == 1]
        lo = min(s[3] for s in seg) & ~0xFFFF; hi = max(s[3] + s[6] for s in seg) + 0xFFFF & ~0xFFFF; mu.mem_map(lo, hi - lo)
        for s in seg: mu.mem_write(s[3], d[s[2]:s[2] + s[5]])
        for at, n in ((self.GUEST, SIZE), (self.STACK, 0x800000), (self.STATE, 0x1000), (self.STOP, 0x1000)): mu.mem_map(at, n)
        mu.reg_write(A.UC_ARM64_REG_CPACR_EL1, 3 << 20); self.count = 0; mu.hook_add(U.UC_HOOK_BLOCK, lambda m, a, n, u: self.tick(a, n)); sec = [struct.unpack_from("<IIQQQQIIQQ", d, shoff + 64 * k) for k in range(shn)]; sym = {}
        for s in sec:
            if s[1] == 2:
                names = sec[s[6]][4]
                for o in range(s[4], s[4] + s[5], 24):
                    nm, _, _, _, val, _ = struct.unpack_from("<IBBHQQ", d, o); e = d.index(b"\0", names + nm); sym[d[names + nm:e].decode()] = val
        self.entry = sym["test_call"]; self.known = {}; self.order = sorted((v, k) for k, v in sym.items() if v and not k.startswith("$")); mu.mem_write(sym["g_mem"], struct.pack("<Q", self.GUEST))
    def tick(self, a, n):                               # only the translated functions, not the test harness
        k = self.known.get(a)
        if k is None: import bisect; v = self.order[bisect.bisect_right(self.order, (a, "~")) - 1][1]; k = self.known[a] = v.startswith("_Z") and "f_" in v[:6]
        if k: self.count += n // 4
    def write(self, at, data): self.mu.mem_write(self.GUEST + at, bytes(data))
    def read(self, at, n): return bytes(self.mu.mem_read(self.GUEST + at, n))
    def call(self, va, regs):
        mu, A = self.mu, self.A; mu.mem_write(self.STATE, struct.pack("<8I", *regs))
        mu.reg_write(A.UC_ARM64_REG_SP, self.STACK + 0x7F0000); mu.reg_write(A.UC_ARM64_REG_X0, va); mu.reg_write(A.UC_ARM64_REG_X1, self.STATE); mu.reg_write(A.UC_ARM64_REG_LR, self.STOP)
        try: mu.emu_start(self.entry, self.STOP, count=5000000)
        except self.U.UcError: return None
        if mu.reg_read(A.UC_ARM64_REG_PC) != self.STOP or mu.reg_read(A.UC_ARM64_REG_W0): return None
        return struct.unpack("<8I", mu.mem_read(self.STATE, 32))


def worker(exe, analysis, lib, funcs, rounds, seed):
    import unicorn as U, unicorn.x86_const as X
    img = Emitter(exe, analysis).img; dut = Arm(lib) if lib.endswith(".elf") else Native(lib)
    mu = U.Uc(U.UC_ARCH_X86, U.UC_MODE_32)
    isz = (len(img.mem) + 0xFFF) & ~0xFFF
    mu.mem_map(BASE, isz); mu.mem_map(STACK, STACK_SIZE); mu.mem_map(SCRATCH, SCRATCH_SIZE); mu.mem_map(STOP, 0x1000)
    regs = [X.UC_X86_REG_EAX, X.UC_X86_REG_ECX, X.UC_X86_REG_EDX, X.UC_X86_REG_EBX, X.UC_X86_REG_ESP, X.UC_X86_REG_EBP, X.UC_X86_REG_ESI, X.UC_X86_REG_EDI]
    for va in funcs:
        rnd = random.Random(seed ^ va); ran = 0; dut.count = 0
        for _ in range(rounds):
            def word():
                k = rnd.random()
                if k < .45: return struct.unpack("<I", struct.pack("<f", rnd.choice((0, 1, -1, .5, rnd.uniform(-100, 100)))))[0]
                if k < .75: return SCRATCH + rnd.randrange(0x4000, 0x10000, 16)
                return rnd.choice((0, 1, 2, 3, 5, 16, 255, 0xFFFFFFFF, rnd.getrandbits(8), rnd.getrandbits(32)))
            pool = struct.pack("<1024I", *(word() for _ in range(1024)))
            scratch = b"".join(pool[r:] + pool[:r] for r in (rnd.randrange(0, 4096, 4) for _ in range(SCRATCH_SIZE // 4096)))
            stack = pool * (STACK_SIZE // 4096)
            init = [word() for _ in range(8)]; init[4] = STACK + 0x8000; init[5] = STACK + 0x9000
            for r in (1, 6, 7): init[r] = SCRATCH + rnd.randrange(0x4000, 0x10000, 16)
            stack = stack[:0x8000] + struct.pack("<I", STOP) + stack[0x8004:]
            image = bytearray(img.mem)
            if NATIVE_TEST: stack, scratch, st = native_setup(va, rnd, stack, scratch, init); image[0x75C600 - BASE:0x75C604 - BASE] = struct.pack("<I", st); image[0x60E550 - BASE:0x60E556 - BASE] = bytes.fromhex("a100c67500c3")   # the getter without its FS frame
            image = bytes(image); mu.mem_write(BASE, image); mu.mem_write(STACK, stack); mu.mem_write(SCRATCH, scratch)
            for r, v in zip(regs, init): mu.reg_write(r, v)
            for k in range(8): mu.reg_write(X.UC_X86_REG_XMM0 + k, 0)
            mu.reg_write(X.UC_X86_REG_EFLAGS, 0x202); mu.reg_write(X.UC_X86_REG_MXCSR, 0x1F80)
            mu.reg_write(X.UC_X86_REG_FPCW, 0x27F); mu.reg_write(X.UC_X86_REG_FPSW, 0); mu.reg_write(X.UC_X86_REG_FPTAG, 0xFFFF)
            try: mu.emu_start(va, STOP, count=200000)
            except U.UcError as e:
                if NATIVE_TEST: print("N %x %s at %x" % (va, e, mu.reg_read(X.UC_X86_REG_EIP)), file=sys.stderr)
                continue
            if mu.reg_read(X.UC_X86_REG_EIP) != STOP: continue
            print("T %x" % va, flush=True)               # names the culprit if the native side dies
            dut.write(BASE, image); dut.write(STACK, stack); dut.write(SCRATCH, scratch); state = dut.call(va, init)
            if state is None: print("F %x trap" % va, flush=True); break
            bad = ["%s %08x!=%08x" % (n, state[k], mu.reg_read(r)) for k, (n, r) in enumerate(zip(("eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"), regs))
                   if not close(state[k], mu.reg_read(r)) and not (NATIVE_TEST and n in LEFTOVER.get(va, ()))]
            own = {0x669A90: 16, 0x669B40: 8, 0x410ED0: 12, 0x666270: 12, 0x667C20: 12}.get(va, 0) if NATIVE_TEST else 0      # argument slots it frees itself: the original uses them as scratch
            for lo, n in ((STACK + 0x8004 + own, STACK_SIZE - 0x8004 - own), (SCRATCH, SCRATCH_SIZE), (0x73B000, 0xAD000)):
                ref, got = bytes(mu.mem_read(lo, n)), dut.read(lo, n)
                if ref != got:
                    a, b = struct.unpack("<%dI" % (n // 4), got), struct.unpack("<%dI" % (n // 4), ref)
                    bad += ["[%x] %08x!=%08x" % (lo + 4 * k, a[k], b[k]) for k in range(n // 4) if a[k] != b[k] and not close(a[k], b[k])]
            if bad: print("F %x %s" % (va, "; ".join(bad[:4])), flush=True); break
            ran += 1
        else:
            print("%s %x %d %d" % ("P" if ran else "S", va, ran, getattr(dut, "count", 0)), flush=True)


if __name__ == "__main__":
    mode, exe, analysis = sys.argv[1:4]
    if mode == "pick":
        em = Emitter(exe, analysis); order = sorted(em.funcs); random.Random(int(sys.argv[5])).shuffle(order)
        if sys.argv[4] == "native":
            print(json.dumps({"tests": sorted(LAYOUT), "emit": sorted(LAYOUT)})); sys.exit()
        tests, need = [], set()
        for va in order:
            c = closure(em, va)
            if c and not (len(c) == 1 and em.decode(va).flow_control == FlowControl.RETURN): tests.append(va); need |= c
            if len(tests) >= int(sys.argv[4]): break
        print(json.dumps({"tests": tests, "emit": sorted(need)}))
    elif mode == "run":
        lib = os.path.abspath(sys.argv[4]); Arm(lib) if lib.endswith(".elf") else ctypes.CDLL(lib)   # fail here, not once per function
        funcs = json.load(open(sys.argv[5]))["tests"]; rounds = int(sys.argv[6]); jobs = 6
        res, detail = {}, {}
        todo = [funcs[k::jobs] for k in range(jobs)]
        while any(todo):                                # a crash costs one function, not the batch
            ps = [(k, subprocess.Popen([sys.executable, __file__, "worker", exe, analysis, lib, str(rounds), ",".join("%x" % f for f in t)], stdout=subprocess.PIPE, text=True))
                  for k, t in enumerate(todo) if t]
            for k, p in ps:
                last = None
                for line in p.communicate()[0].splitlines():
                    t, va, *rest = line.split(" ", 2); va = int(va, 16)
                    if t == "T": last = va
                    else: res[va] = t; detail[va] = rest[0] if rest else ""
                left = [f for f in todo[k] if f not in res]
                if left and p.returncode: v = last if last in left else left[0]; res[v] = "F"; detail[v] = "host crash"; left.remove(v)
                todo[k] = left if p.returncode else []
        n = {t: sum(r == t for r in res.values()) for t in "PFS"}
        print("pass %d  fail %d  skipped (reference faulted on random input) %d" % (n["P"], n["F"], n["S"]))
        counts = {va: int(detail[va].split()[1]) for va, t in res.items() if t == "P"}
        if any(counts.values()): print("AArch64 instructions executed: %d" % sum(counts.values())); json.dump(counts, open(sys.argv[5] + ".count", "w"))
        for va, t in sorted(res.items()):
            if t == "F": print("  %x %s" % (va, detail[va]))
    else:
        worker(exe, analysis, sys.argv[4], [int(x, 16) for x in sys.argv[6].split(",")], int(sys.argv[5]), 1)
