"""Stage 1 of the DW6 static recompiler: find functions, basic blocks and jump tables.

usage: analyze.py <DW6_WIN.exe> <out.json>

Reads only the user's own executable. The output holds addresses and sizes, never game bytes.
"""
import bisect, collections, hashlib, json, os, re, struct, sys, time
import pefile
from iced_x86 import BlockEncoder, Code, Decoder, FlowControl, Instruction, Mnemonic, OpKind, Register

EXPECTED_TIMESTAMP = 0x48B40000


RARE = {getattr(Mnemonic, n) for n in ('INSB', 'INSD', 'OUTSB', 'OUTSD', 'IN', 'OUT', 'HLT', 'ARPL', 'BOUND', 'LES', 'LDS', 'AAM', 'AAD', 'DAS',
        'DAA', 'AAA', 'AAS', 'SALC', 'INTO', 'IRETD', 'RETF', 'CLI', 'STI', 'ENTER')}


# The mod's features (tools/mod/build.sh) are a module of x86 code that is translated with the game. The PC build runs its start once
# (DW6_SNAP, runtime/src/overhaul.cpp) and writes down which bytes of the game it changes and what its own memory looks like then.
MOD = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "build", "mod")
MODULE, TEXT_END = 0xC00000, 0x6E3000
# A stub that returns somewhere else than behind the call: address of the call -> where it may return to.
ALT_RET = {0x59F18C: 0x59F258, 0x51C718: 0x51C849, 0x51D4D0: 0x51D605, 0x51D605: 0x51D655, 0x51C849: 0x51C8BE}

# Stubs of the module that a patched call enters and that may leave the calling function altogether (they drop their own return
# address). By name, with the places in the game that they jump back to through a register.
SKIPS = {"Hook_ClipEv": [], "SpawnRowGuardEv": [], "Hook_LINE3Ev": [], "MusouCheckEv": [], "Hook_LOADBANKEv": [0x59C9C5]}


# Mistakes of the game that are corrected before the translation (address, original bytes, new bytes) when the module is left out.
# Found by SM5MOD and the DW6 Overhaul mod (engine_fixes.cpp there explains each one); the module brings them itself.
PATCHES = [
    (0x429DDD, "83f81472f0", "83f81872f0"),                 # area files: all 24 entries of the last table, not 20
    (0x495C6E, "0f84f1000000", "0f84ab000000"),             # one object without a model no longer ends the shadow pass
    (0x582B7B, "be7068bf00", "be20008001"), (0x582BC4, "685068bf00", "6800008001"),   # effects and battle objects: 24 MB instead of 12
    (0x59F386, "af0f0000", "4c130000"), (0x59F2DA, "af0f0000", "4c130000"), (0x59F35B, "b00f0000", "4d130000"), (0x59ECA9, "b00f0000", "4d130000"),   # voices: the mod's bank has 4941 clips, the game never asks for more than its own 4016
    (0x50EBB0, "8b4c2404834104ff75078b018b5004ffd2c20400cccccccc", "8b4c240485c9740d834104ff75078b018b5004ffd2c20400"),   # releasing a file that was empty
]


class Image:
    def __init__(self, path):
        pe = pefile.PE(path, fast_load=True)
        if pe.FILE_HEADER.TimeDateStamp != EXPECTED_TIMESTAMP:
            raise SystemExit("unsupported DW6_WIN.exe build: %#x" % pe.FILE_HEADER.TimeDateStamp)
        self.base = pe.OPTIONAL_HEADER.ImageBase
        self.entry = self.base + pe.OPTIONAL_HEADER.AddressOfEntryPoint
        mem = bytearray(pe.get_memory_mapped_image())
        self.module, self.symbols, self.slots, self.steps, self.hash, self.cache = False, set(), {}, [], 0, {}
        if os.path.exists(MOD + "/ovl.dll") and not os.environ.get("DW6_NOMODULE"): self.load_module(mem)
        for at, old, new in PATCHES if not self.module else ():
            o, old, new = at - self.base, bytes.fromhex(old), bytes.fromhex(new)
            if len(old) != len(new) or mem[o:o + len(old)] != old: raise SystemExit("patch at %x does not fit" % at)
            mem[o:o + len(new)] = new
        self.mem = bytes(mem); self.t0 = 0x401000; self.t1 = TEXT_END
        if self.steps: self.apply(mem); self.mem = bytes(mem); self.cache = {}
        self.sections = {s.Name.rstrip(b"\0").decode(): (self.base + s.VirtualAddress, s.Misc_VirtualSize, s.SizeOfRawData)
                         for s in pe.sections}
        self.t0, vs, _ = self.sections[".text"]
        self.t1 = self.t0 + vs
        self.data = [(rd, rd + n) for rd, n, _ in [self.sections[".rdata"]]] + [(dv, dv + n) for dv, _, n in [self.sections[".data"]]]
        if self.module: self.data += self.module_data

    def load_module(self, mem):
        raw = open(MOD + "/ovl.dll", "rb").read(); pe = pefile.PE(data=raw, fast_load=True); img = pe.get_memory_mapped_image(); digest = hashlib.sha1(raw).hexdigest()
        self.module = True; o = MODULE - self.base; size = pe.OPTIONAL_HEADER.SizeOfImage; mem.extend(bytes(o + size - len(mem))); mem[o:o + len(img)] = img
        self.m0, self.m1 = [(MODULE + s.VirtualAddress, MODULE + s.VirtualAddress + s.Misc_VirtualSize) for s in pe.sections if s.Name.startswith(b".text")][0]
        self.module_data = [(MODULE + s.VirtualAddress, MODULE + s.VirtualAddress + s.Misc_VirtualSize) for s in pe.sections if s.Name.rstrip(b"\0") in (b".rdata", b".data")]
        self.symbols = {int(l.split()[0], 16) for l in open(MOD + "/ovl.sym") if l.split()[1] in "tT"}
        self.symbols = {a for a in self.symbols if self.m0 <= a < self.m1}; self.skips = {}
        for l in open(MOD + "/ovl.sym"):
            for n in SKIPS:
                if re.search(r"\d" + n + "$", l.strip()): self.skips[int(l.split()[0], 16)] = n
        if len(self.skips) != len(SKIPS): raise SystemExit("SKIPS: a stub is missing in ovl.sym")
        snap = MOD + "/snapshot.txt"
        if os.path.exists(snap) and open(snap + ".for").read().strip() == digest:
            for l in open(snap):
                kind, a, b, c, *rest = l.rstrip("\n").split(" "); self.steps.append((kind, int(a, 16), int(b, 16), int(c, 16), bytes.fromhex(rest[0]) if rest and rest[0] else b""))

    def apply(self, mem):
        """Repeats what the module's start did to the code, with the trampolines that a hooking library would make."""
        self.jumps = set()                                  # stubs entered by a jump: part of the function that jumps there
        for kind, a, b, c, data in self.steps:
            if kind == "module": mem[a - self.base:a - self.base + len(data)] = data
        tramps = {}
        for kind, a, b, c, data in self.steps:
            o = a - self.base
            if kind == "hash": self.hash = a
            if kind == "patch":
                mem[o:o + len(data)] = data
                if data[0] == 0xE9 and len(data) >= 5: self.jumps.add((a + 5 + struct.unpack_from("<i", data, 1)[0]) & 0xFFFFFFFF)
            if kind == "detour":
                n, ins = 0, []
                while n < 5: i = Decoder(32, bytes(mem[o + n:o + n + 16]), ip=a + n).decode(); ins.append(i); n += i.len
                j = Instruction.create_branch(Code.JMP_REL32_32, a + n); e = BlockEncoder(32, True); e.add_many(ins + [j]); tramps[c] = e.encode(c)
                mem[o:o + n] = b"\xE9" + struct.pack("<I", b - a - 5 & 0xFFFFFFFF) + b"\xCC" * (n - 5); self.symbols.add(b)
        for c, code in tramps.items():
            if len(code) > 32: raise SystemExit("trampoline at %x too long" % c)
            mem[c - self.base:c - self.base + len(code)] = code; self.symbols.add(c)
        self.symbols -= self.jumps - {b for k, a, b, c, d in self.steps if k == "detour"}
        if self.steps: self.symbols |= {a for n in self.skips.values() for a in SKIPS[n]}

    def decode(self, va):
        """One instruction. "push address; ret" and jumps through the module's pointers, which never change, read as direct jumps."""
        i = self.cache.get(va)
        if i is not None: return i
        o = va - self.base; i = Decoder(32, self.mem[o:o + 16], ip=va).decode(); to = n = None
        if self.steps and not i.is_invalid:
            if i.mnemonic == Mnemonic.PUSH and i.len == 5 and self.mem[o + 5] == 0xC3 and self.code(i.immediate(0) & 0xFFFFFFFF): to, n, code = i.immediate(0) & 0xFFFFFFFF, 6, Code.JMP_REL32_32
            elif i.mnemonic == Mnemonic.PUSH and i.len == 6 and self.mem[o + 6] == 0xC3 and i.op_kind(0) == OpKind.MEMORY and i.memory_base == Register.NONE and i.memory_index == Register.NONE and i.memory_displacement >= MODULE:
                v = self.u32(i.memory_displacement)
                if self.code(v): self.slots[i.memory_displacement] = v; to, n, code = v, 7, Code.JMP_REL32_32
            elif i.flow_control in (FlowControl.INDIRECT_BRANCH, FlowControl.INDIRECT_CALL) and i.op_kind(0) == OpKind.MEMORY and i.memory_base == Register.NONE and i.memory_index == Register.NONE and i.memory_displacement >= MODULE:
                v = self.u32(i.memory_displacement)
                if self.code(v): self.slots[i.memory_displacement] = v; to, n, code = v, i.len, Code.JMP_REL32_32 if i.flow_control == FlowControl.INDIRECT_BRANCH else Code.CALL_REL32_32
        if to: i = Instruction.create_branch(code, to); i.len = n; i.ip = va      # len first: iced keeps the end address, not the start
        self.cache[va] = i; return i

    def u32(self, va):
        o = va - self.base
        return struct.unpack_from("<I", self.mem, o)[0] if 0 <= o <= len(self.mem) - 4 else 0

    def u8(self, va):
        return self.mem[va - self.base]

    def code(self, va):
        return self.t0 <= va < self.t1 or self.module and self.m0 <= va < self.m1


class Analyzer:
    def __init__(self, img):
        self.img, self.insn, self.funcs, self.leaders = img, {}, {}, set()
        self.tables, self.data, self.unresolved, self.bad = {}, set(), [], []
        self.icalls = 0
        self.ends = {}          # end address -> instruction, for looking back across block edges
        self.rejected, self.weak = {}, {}
        self.inside = set()     # addresses in the middle of a decoded instruction

    def add_func(self, va, why, work):
        if self.img.code(va) and va not in self.funcs:
            self.funcs[va] = why
            work.append(va)

    @staticmethod
    def texty(va):
        """The dword reads as ASCII or UTF-16 text, so it is a string, not a pointer."""
        b = struct.pack("<I", va)
        return b[1] == 0 and b[3] == 0 and 32 <= b[0] < 127 or all(32 <= x < 127 for x in b[:3]) and va % 16 != 0

    def prologue(self, va):
        """Preceded by padding, a return or a jump. The C runtime packs functions without alignment,
        so an unaligned address needs a real terminator in front of it; plausible() then decides."""
        m, o = self.img.mem, va - self.img.base
        if va % 16 == 0 and m[o - 1] in (0xCC, 0x90, 0xC3, 0x00): return True
        if va % 16 and self.texty(va): return False
        return m[o - 1] in (0xC3, 0xCC, 0x90) or m[o - 3] == 0xC2 or m[o - 5] == 0xE9 or m[o - 5] == 0xE8 or m[o - 2] == 0xEB

    def before(self, ins, count=14):
        """Instructions laid out just before `ins`, nearest first; crosses the ja that guards a switch."""
        out, a = [], ins.ip
        while len(out) < count and a in self.ends:
            p = self.ends[a]
            if p.flow_control in (FlowControl.UNCONDITIONAL_BRANCH, FlowControl.RETURN, FlowControl.INDIRECT_BRANCH):
                break
            out.append(p); a = p.ip
        return out

    def table(self, ins):
        """MSVC switch: [byte index table +] dword table in .text. Size comes from the guarding cmp."""
        img, base = self.img, ins.memory_displacement
        bytemap, limit, ja = None, None, False
        for p in self.before(ins):
            if p.mnemonic == Mnemonic.MOVZX and p.op_count == 2 and p.op_kind(1) == OpKind.MEMORY \
                    and img.code(p.memory_displacement) and bytemap is None:
                bytemap = p.memory_displacement
            elif p.mnemonic in (Mnemonic.JA, Mnemonic.JAE):
                ja = p.mnemonic
            elif ja and p.mnemonic == Mnemonic.CMP:   # this cmp belongs to the ja; a limit in a register leaves the size open
                if p.op_kind(1) in (OpKind.IMMEDIATE8, OpKind.IMMEDIATE32, OpKind.IMMEDIATE8TO32): limit = (p.immediate(1) & 0xFFFFFFFF) + (ja == Mnemonic.JA)
                break
        if limit is not None and limit > 4096:
            limit = None
        n = limit
        if bytemap is not None and limit is not None:
            n = max(img.u8(bytemap + i) for i in range(limit)) + 1
            self.data.update(range(bytemap, bytemap + limit))
        out, p = [], base
        while (n is None or len(out) < n) and img.code(img.u32(p)) and abs(img.u32(p) - ins.ip) < 0x20000:
            if n is None and p in self.leaders:
                break
            out.append(img.u32(p)); p += 4
        if limit is None:                           # memcpy style: index starts at 1, or runs negative from the end
            near = lambda q: img.code(img.u32(q)) and abs(img.u32(q) - ins.ip) < 0x600
            if not out:
                p = base + 4
                while near(p) and len(out) < 16: out.append(img.u32(p)); p += 4
            q = base - 4
            while near(q) and base - q <= 64: out.append(img.u32(q)); self.data.update(range(q, q + 4)); q -= 4
        self.data.update(range(base, p))
        self.tables[ins.ip] = {"table": base, "targets": out, "guarded": limit is not None}
        return out

    def walk(self, work):
        img = self.img
        while work:
            a = work.pop()
            self.leaders.add(a)
            while img.code(a) and a not in self.insn:
                ins = img.decode(a)
                if ins.is_invalid:
                    self.bad.append(a); break
                self.insn[a] = ins; self.ends[a + ins.len] = ins
                self.inside.update(range(a + 1, a + ins.len))
                for k in range(ins.op_count):       # code addresses used as values
                    if ins.op_kind(k) == OpKind.IMMEDIATE32:
                        v = ins.immediate(k) & 0xFFFFFFFF
                        if img.code(v) and (v in img.symbols if v >= MODULE else self.prologue(v) and (a < MODULE or v % 16 == 0 or v >= 0x6AA000)):
                            self.weak.setdefault(v, "imm")
                fc, nxt = ins.flow_control, a + ins.len
                if fc == FlowControl.CONDITIONAL_BRANCH:
                    work += [ins.near_branch_target, nxt]; break
                if fc == FlowControl.UNCONDITIONAL_BRANCH:
                    work.append(ins.near_branch_target); break
                if fc == FlowControl.CALL:
                    self.add_func(ins.near_branch_target, "call", work)
                    if a in ALT_RET and img.steps: work += [ALT_RET[a], nxt]; break
                elif fc == FlowControl.INDIRECT_CALL:
                    self.icalls += 1
                elif fc == FlowControl.INDIRECT_BRANCH:
                    if ins.op_kind(0) == OpKind.MEMORY and ins.memory_index != Register.NONE and ins.memory_index_scale == 4:
                        work += self.table(ins)
                    elif not (ins.op_kind(0) == OpKind.MEMORY and ins.memory_base == Register.NONE):
                        self.unresolved.append(a)
                    break
                elif fc in (FlowControl.RETURN, FlowControl.EXCEPTION) or ins.mnemonic == Mnemonic.INT3:
                    break
                a = nxt

    def plausible(self, va):
        """Trial decode of a weak seed: it must not hit invalid code, data or the middle of a known instruction."""
        seen, work, img = set(), [va], self.img
        while work and len(seen) < 4000:
            a = work.pop()
            while a not in seen and a not in self.insn:
                if not img.code(a) or a in self.data or a in self.inside: return False
                o = a - img.base
                ins = img.decode(a)
                if ins.is_invalid or img.mem[o:o + 2] == b"\0\0" or ins.mnemonic in RARE: return False
                seen.add(a); fc = ins.flow_control
                if fc == FlowControl.CONDITIONAL_BRANCH: work.append(ins.near_branch_target)
                elif fc == FlowControl.UNCONDITIONAL_BRANCH: work.append(ins.near_branch_target); break
                elif fc == FlowControl.CALL and not img.code(ins.near_branch_target): return False
                elif fc in (FlowControl.RETURN, FlowControl.INDIRECT_BRANCH) or ins.mnemonic == Mnemonic.INT3: break
                a += ins.len
        return True

    def drain(self):
        while self.weak:
            batch, self.weak = sorted(self.weak.items()), {}
            for va, why in batch:
                if va in self.funcs or va in self.rejected: continue
                if va in self.insn or self.plausible(va):
                    work = []
                    self.add_func(va, why, work); self.walk(work)
                else:
                    self.rejected[va] = why

    def run(self):
        img, work = self.img, []
        self.add_func(img.entry, "entry", work)
        for a in sorted(img.symbols): self.add_func(a, "module", work)
        ranges = img.data; rd, dv = img.sections[".rdata"], img.sections[".data"]
        for lo, hi in ranges:
            for p in range(lo, hi - 3, 4):          # vtables and callback tables
                v = img.u32(p)
                if p >= MODULE or v >= MODULE: continue
                if img.code(v) and self.prologue(v):
                    self.weak.setdefault(v, "data")
        self.walk(work)
        for lo, hi in ((rd[0], rd[0] + rd[1]), (dv[0], dv[0] + dv[2])):
            for p in range(lo, hi - 15):            # the C runtime's packed tables, e.g. for exp(): four code pointers off the dword grid
                v = [img.u32(p + 4 * k) for k in range(4)] if p & 3 else [0]
                if min(v) >= 0x6AA000 and max(v) < MODULE and max(v) - min(v) < 0x4000 and all(map(img.code, v)):   # the runtime is linked last; elsewhere this matches text
                    for x in v: self.weak.setdefault(x, "packed")
        self.drain()
        def loose():                                # pointers that look like text or lack padding, but sit next to a code pointer or after a terminator
            for lo, hi in ((rd[0], rd[0] + rd[1]), (dv[0], dv[0] + dv[2])):
                for p in range(lo, hi - 3, 4):
                    v = img.u32(p)
                    if p >= MODULE: break
                    if not img.code(v) or v >= MODULE or v in self.funcs or v in self.rejected or img.u8(v) in (0xCC, 0x90): continue
                    if self.texty(v) and v in self.insn: continue
                    o = v - img.base
                    if img.mem[o - 1] == 0xC3 or img.mem[o - 5] == 0xE9 or img.mem[o - 2] == 0xFF and img.mem[o - 1] >> 3 == 0x1C or \
                       any(img.code(img.u32(q)) and img.u32(q) in self.funcs for q in (p - 4, p + 4)):
                        self.weak.setdefault(v, "loose")
            self.drain()
        for _ in range(8):                          # unreached aligned code between known functions
            starts, prev = sorted(self.insn), None
            before = len(self.funcs)
            for a in starts:
                if prev is not None and a > prev:
                    g = (prev + 15) & ~15
                    while g < a and a < MODULE:
                        if g not in self.data and g not in self.insn and self.prologue(g) and img.u8(g) not in (0xCC, 0x00, 0x90):
                            self.weak.setdefault(g, "gap"); break
                        g += 16
                prev = a + self.insn[a].len
            self.drain()
            loose()
            if len(self.funcs) == before:
                break

    def overlaps(self):
        prev, n = 0, []
        for a in sorted(self.insn):
            if a < prev: n.append(a)
            prev = max(prev, a + self.insn[a].len)
        return n

    def result(self):
        order = sorted(self.funcs)
        covered = sum(i.len for i in self.insn.values())
        pad = sum(1 for a in range(self.img.t0, self.img.t1)
                  if self.img.u8(a) in (0xCC, 0x90) and a not in self.insn and a not in self.data)
        total = self.img.t1 - self.img.t0
        cross = 0
        for a, i in self.insn.items():
            if i.flow_control in (FlowControl.CONDITIONAL_BRANCH, FlowControl.UNCONDITIONAL_BRANCH):
                t = i.near_branch_target
                cross += bisect.bisect_right(order, a) != bisect.bisect_right(order, t)
        stats = dict(functions=len(order), why=dict(collections.Counter(self.funcs.values())), instructions=len(self.insn),
                     blocks=len(self.leaders), text_bytes=total, code_bytes=covered, table_bytes=len(self.data), pad_bytes=pad,
                     unexplained_bytes=total - covered - len(self.data) - pad, jump_tables=len(self.tables),
                     unguarded_tables=sum(not t["guarded"] for t in self.tables.values()),
                     empty_tables=sum(not t["targets"] for t in self.tables.values()), indirect_calls=self.icalls,
                     unresolved_jumps=len(self.unresolved), cross_function_branches=cross, bad=len(self.bad), rejected_seeds=len(self.rejected), overlaps=len(self.overlaps()))
        return {"stats": stats, "functions": [[a, self.funcs[a]] for a in order], "leaders": sorted(self.leaders),
                "tables": {hex(k): v for k, v in sorted(self.tables.items())}, "unresolved": self.unresolved,
                "bad": self.bad, "overlap_at": self.overlaps()}


if __name__ == "__main__":
    t = time.time()
    az = Analyzer(Image(sys.argv[1])); az.run(); r = az.result()
    r["slots"] = sorted(az.img.slots.items()); r["module"] = bool(az.img.steps); json.dump(r, open(sys.argv[2], "w"))
    for k, v in r["stats"].items(): print("%-24s %s" % (k, v))
    print("bad", [hex(x) for x in r["bad"][:20]], "overlap", [hex(x) for x in r["overlap_at"][:20]])
    print("unresolved", [hex(x) for x in r["unresolved"][:20]])
    print("%.1f s" % (time.time() - t))
