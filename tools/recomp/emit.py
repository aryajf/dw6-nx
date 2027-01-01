"""Stage 2 of the DW6 static recompiler: x86 to C++.

usage: emit.py <DW6_WIN.exe> <analysis.json> <outdir> [--only va,va,...] [--span BYTES]

One C++ function per guest function. Guest registers are locals, written back to Cpu around calls, so the
host compiler can drop dead flag and register work. The output derives from the user's executable: keep it local.
"""
import argparse, collections, json, os, re, struct, sys
from iced_x86 import Decoder, FlowControl, RflagsBits, Mnemonic as M, OpKind, Register as R, RegisterExt, MemorySizeExt
from analyze import ALT_RET, MOD, MODULE, Image
from liveness import Liveness

GPR = ["eax", "ecx", "edx", "ebx", "esp", "ebp", "esi", "edi"]
MN = {v: k for k, v in vars(M).items() if isinstance(v, int)}
CC = {"O": "of", "NO": "!of", "B": "cf", "AE": "!cf", "E": "zf", "NE": "!zf", "BE": "(cf|zf)", "A": "!(cf|zf)", "S": "sf", "NS": "!sf",
      "P": "pf", "NP": "!pf", "L": "(sf!=of)", "GE": "(sf==of)", "LE": "(zf|(sf!=of))", "G": "!(zf|(sf!=of))"}
FL_OUT, FL_IN = "c->fl=cf|pf<<2|zf<<6|sf<<7|of<<11;", "cf=c->fl&1;pf=(c->fl>>2)&1;zf=(c->fl>>6)&1;sf=(c->fl>>7)&1;of=(c->fl>>11)&1;"
ALU = RflagsBits.OF | RflagsBits.SF | RflagsBits.ZF | RflagsBits.PF | RflagsBits.CF
REGS = {getattr(R, n.upper()): (n, 32, 0) for n in GPR}
for i, n in enumerate(("ax", "cx", "dx", "bx", "sp", "bp", "si", "di")): REGS[getattr(R, n.upper())] = (GPR[i], 16, 0)
for i, n in enumerate(("al", "cl", "dl", "bl")): REGS[getattr(R, n.upper())] = (GPR[i], 8, 0)
for i, n in enumerate(("ah", "ch", "dh", "bh")): REGS[getattr(R, n.upper())] = (GPR[i], 8, 8)
IMM = {OpKind.IMMEDIATE8, OpKind.IMMEDIATE16, OpKind.IMMEDIATE32, OpKind.IMMEDIATE8TO16, OpKind.IMMEDIATE8TO32, OpKind.IMMEDIATE8_2ND}


class Unsupported(Exception):
    pass


class Fn:
    def __init__(self, em, va):
        self.em, self.va, self.out, self.used, self.xused = em, va, [], set(), set()
        self.fs, self.fpops, self.fcount = [], 0, 0

    # ---- operands
    def ea(self, i):
        t = []
        for r, s in ((i.memory_base, 1), (i.memory_index, i.memory_index_scale)):
            if r != R.NONE:
                n = REGS[r][0]; self.used.add(n); t.append(n if s == 1 else "%s*%d" % (n, s))
        if i.ip in LIVE_AT: return "rd<u32>(0x%xu)" % (i.ip + LIVE_AT[i.ip])
        d = i.memory_displacement & 0xFFFFFFFF; sd = d - (d >> 31 << 32)
        # A small offset cannot carry a valid pointer across 4 GB, so it may be added in 64 bits, where AArch64 has it for free.
        if t and i.segment_prefix not in (R.FS, R.GS) and -0x10000 < sd < 0x10000: return ("A(%s,%d)" if len(t) == 1 else "A((u32)(%s),%d)") % ("+".join(t), sd)   # esp is a 64-bit local: a sum with it must wrap
        if d or not t: t.append("0x%xu" % d)
        if i.segment_prefix == R.FS: t.append("c->fs_base")
        elif i.segment_prefix == R.GS: raise Unsupported("gs")
        return "(u32)(%s)" % "+".join(t)

    def bits(self, i, k):
        return RegisterExt.size(i.op_register(k)) * 8 if i.op_kind(k) == OpKind.REGISTER else MemorySizeExt.size(i.memory_size) * 8

    def rd(self, i, k, bits=None):
        kind = i.op_kind(k)
        if kind == OpKind.REGISTER:
            r = i.op_register(k)
            if r not in REGS: raise Unsupported("reg")
            n, b, sh = REGS[r]; self.used.add(n)
            return n if b == 32 else "(u32)(u%d)(%s>>%d)" % (b, n, sh) if sh else "(u32)(u%d)%s" % (b, n)
        if kind == OpKind.MEMORY:
            b = bits or self.bits(i, k)
            return "(u32)rd<u%d>(%s)" % (b, self.ea(i))
        if kind in IMM:
            b = bits or 32
            if i.ip in LIVE_32: return "rd<u32>(0x%xu)" % (i.ip + LIVE_32[i.ip])
            if i.ip in LIVE: return "((u32)(i32)(i8)rd<u8>(0x%xu)&0x%xu)" % (i.ip + LIVE[i.ip], (1 << b) - 1)
            return "0x%xu" % (i.immediate(k) & ((1 << b) - 1))
        raise Unsupported("op")

    def setreg(self, n, b, sh, v):
        self.used.add(n)
        if b == 32: return "%s=%s;" % (n, v)
        m = ((1 << b) - 1) << sh
        return "%s=(%s&0x%xu)|((u32)(u%d)(%s)<<%d);" % (n, n, 0xFFFFFFFF ^ m, b, v, sh)

    def wr(self, i, k, v, bits=None):
        if i.op_kind(k) == OpKind.REGISTER:
            r = i.op_register(k)
            if r not in REGS: raise Unsupported("reg")
            return self.setreg(*REGS[r], v)
        return "wr<u%d>(%s,(u%d)(%s));" % (bits or self.bits(i, k), self.ea(i), bits or self.bits(i, k), v)

    def isx(self, i, k): return i.op_kind(k) == OpKind.REGISTER and R.XMM0 <= i.op_register(k) <= R.XMM7
    def x(self, i, k):
        n = i.op_register(k) - R.XMM0; self.xused.add(n); return "x%d" % n

    def xs(self, i, k, f, t):  # low scalar: field name, type
        return "%s.%s[0]" % (self.x(i, k), f) if self.isx(i, k) else "rd<%s>(%s)" % (t, self.ea(i))

    def xv(self, i, k): return self.x(i, k) if self.isx(i, k) else "rd<Xmm>(%s)" % self.ea(i)

    # ---- flags
    def szp(self, b): return "zf=(u%d)r==0;sf=(r>>%d)&1;pf=parity(r);" % (b, b - 1)

    # SSE registers move through Cpu only where liveness.py says somebody reads them: @S<mask>@ stores, @L<mask>@ loads.
    def leave(self, t):                                     # jump to another function
        L = self.em.live; return "%sSAVE @S%d@ f_%x(CPU_); return;" % (FL_OUT if t in self.em.flagged else "", L.entry[t] | L.exit[self.va], t)

    def around(self, ip, t):                                # a call: what to store before it, what to load behind it
        L = self.em.live; after = L.after.get((self.va, ip), 0); return "@S%d@" % (after | L.entry.get(t, 0)), "@L%d@" % after

    # ---- one instruction
    def ins(self, i):
        m, n = i.mnemonic, MN[i.mnemonic]
        nops = i.op_count
        P = lambda s: self.out.append("  " + s)
        rep = 1 if i.has_rep_prefix else 2 if i.has_repne_prefix else 0
        if m in (M.NOP, M.WAIT, M.FNCLEX, M.PAUSE): return
        # string forms share names with SSE
        if nops and i.op_kind(0) in (OpKind.MEMORY_ESEDI, OpKind.MEMORY_SEG_ESI) or n in ("SCASB", "SCASW", "SCASD", "LODSB", "LODSW", "LODSD"):
            b = {"B": 8, "W": 16, "D": 32}[n[-1]]; op = n[:-1]; self.used |= {"edi", "esi", "ecx", "eax"}
            if op == "MOVS": return P("s_movs<u%d>(c,edi,esi,ecx,%d);" % (b, bool(rep)))
            if op == "STOS": return P("s_stos<u%d>(c,edi,eax,ecx,%d);" % (b, bool(rep)))
            if op == "LODS" and not rep: return P(self.setreg("eax", b, 0, "s_lods<u%d>(c,esi)" % b))
            sub = "u32 r=(u%d)(a-b);cf=a<b;of=(((a^b)&(a^r))>>%d)&1;" % (b, b - 1) + self.szp(b)
            if op == "CMPS": return P("{u%d a,b;if(s_cmps<u%d>(c,edi,esi,ecx,%d,a,b)){%s}}" % (b, b, rep, sub))
            if op == "SCAS": return P("{u%d a=(u%d)eax,b;if(s_scas<u%d>(c,edi,a,ecx,%d,b)){%s}}" % (b, b, b, rep, sub))
            raise Unsupported(n)
        if n[0] == "F": return self.fpu(i, n, P)
        if m == M.MOV:
            if i.op_kind(0) == OpKind.REGISTER and i.op_register(0) not in REGS: raise Unsupported("segment")
            if i.op_kind(1) == OpKind.REGISTER and i.op_register(1) not in REGS: return P(self.wr(i, 0, "0u", 16))  # selectors, crash report only
            b = self.bits(i, 0); return P(self.wr(i, 0, self.rd(i, 1, b), b))
        if m == M.LEA:
            return P(self.wr(i, 0, self.ea(i) if i.op_register(0) == R.ESP and i.memory_base == R.ESP and i.memory_index == R.NONE else "(u32)" + self.ea(i)))
        if m in (M.MOVZX, M.MOVSX):
            b = self.bits(i, 1); v = self.rd(i, 1)
            return P(self.wr(i, 0, v if m == M.MOVZX else "(u32)(i32)(i%d)%s" % (b, v)))
        if m == M.PUSH:
            self.used.add("esp")
            if i.op_kind(0) == OpKind.REGISTER and i.op_register(0) not in REGS: raise Unsupported("segment")
            return P("{u32 t=%s;esp-=4;wr<u32>(esp,t);}" % self.rd(i, 0, 32))
        if m == M.POP:
            self.used.add("esp"); return P("{u32 t=rd<u32>(esp);esp+=4;%s}" % self.wr(i, 0, "t", 32))
        if m == M.PUSHFD:
            self.used.add("esp"); return P("esp-=4;wr<u32>(esp,0x202u|cf|pf<<2|zf<<6|sf<<7|c->df<<10|of<<11);")
        if m == M.POPFD:
            self.used.add("esp"); return P("{u32 t=rd<u32>(esp);esp+=4;cf=t&1;pf=(t>>2)&1;zf=(t>>6)&1;sf=(t>>7)&1;c->df=(t>>10)&1;of=(t>>11)&1;}")
        if m == M.LEAVE:
            self.used |= {"esp", "ebp"}; return P("esp=ebp;ebp=rd<u32>(esp);esp+=4;")
        if m == M.LAHF: return P(self.setreg("eax", 8, 8, "2|cf|pf<<2|zf<<6|sf<<7"))
        if m == M.SAHF:
            self.used.add("eax"); return P("{u32 t=eax>>8;cf=t&1;pf=(t>>2)&1;zf=(t>>6)&1;sf=(t>>7)&1;}")
        if m == M.CLD: return P("c->df=0;")
        if m == M.STD: return P("c->df=1;")
        if m == M.CLC: return P("cf=0;")
        if m == M.STC: return P("cf=1;")
        if m == M.CDQ: self.used |= {"eax", "edx"}; return P("edx=(u32)((i32)eax>>31);")
        if m == M.CWDE: self.used.add("eax"); return P("eax=(u32)(i32)(i16)eax;")
        if m == M.CWD: self.used |= {"eax", "edx"}; return P(self.setreg("edx", 16, 0, "(u32)((i32)(i16)eax>>31)"))
        if m == M.CBW: self.used.add("eax"); return P(self.setreg("eax", 16, 0, "(u32)(i32)(i8)eax"))
        if n.startswith("SET") and n[3:] in CC: return P(self.wr(i, 0, "(u32)(%s)" % CC[n[3:]]))
        if n.startswith("CMOV") and n[4:] in CC:
            return P("{u32 t=%s;if(%s){%s}}" % (self.rd(i, 1), CC[n[4:]], self.wr(i, 0, "t")))
        at = "(u%d*)(MEM+ea)"
        if m == M.PUSHAD:
            self.used |= set(GPR); return P("{u32 t=(u32)esp;esp-=32;" + "".join("wr<u32>(A(esp,%d),%s);" % (4 * k, "t" if g == "esp" else g) for k, g in enumerate(reversed(GPR))) + "}")
        if m == M.POPAD:
            self.used |= set(GPR); return P("".join("%s=rd<u32>(A(esp,%d));" % (g, 4 * k) for k, g in enumerate(reversed(GPR)) if g != "esp") + "esp+=32;")
        if m == M.XADD and i.op_kind(0) == OpKind.MEMORY:
            b = self.bits(i, 0); v = self.rd(i, 1); return P("{u64 ea=%s;u%d b=(u%d)%s,a=__atomic_fetch_add(%s,b,__ATOMIC_SEQ_CST);u32 r=(u%d)(a+b);cf=r<a;of=((~(a^b)&(a^r))>>%d)&1;%s%s}" % (self.ea(i), b, b, v, at % b, b, b - 1, self.szp(b), self.wr(i, 1, "(u32)a")))
        if m == M.CMPXCHG and i.op_kind(0) == OpKind.MEMORY and self.bits(i, 0) == 32:
            self.used.add("eax"); return P("{u64 ea=%s;u32 a=eax;zf=__atomic_compare_exchange_n(%s,&a,%s,0,__ATOMIC_SEQ_CST,__ATOMIC_SEQ_CST);if(!zf)eax=a;u32 r=0;(void)r;cf=sf=of=pf=0;}" % (self.ea(i), at % 32, self.rd(i, 1)))
        if m == M.BSR: return P("{u32 t=%s;zf=!t;if(t){%s}}" % (self.rd(i, 1), self.wr(i, 0, "(u32)(31-__builtin_clz(t))")))
        if i.has_lock_prefix and m in (M.AND, M.OR) and i.op_kind(0) == OpKind.MEMORY:
            b = self.bits(i, 0); o = "and" if m == M.AND else "or"; return P("{u64 ea=%s;u32 r=__atomic_%s_fetch(%s,(u%d)%s,__ATOMIC_SEQ_CST);cf=of=0;%s}" % (self.ea(i), o, at % b, b, self.rd(i, 1, b), self.szp(b)))
        if m == M.XCHG:
            return P("{u32 a=%s,b=%s;%s%s}" % (self.rd(i, 0), self.rd(i, 1), self.wr(i, 0, "b"), self.wr(i, 1, "a")) if i.op_kind(0) == OpKind.REGISTER
                     else "{u64 ea=%s;u32 a=rd<u%d>(ea),b=%s;wr<u%d>(ea,(u%d)b);%s}" % (self.ea(i), self.bits(i, 0), self.rd(i, 1), self.bits(i, 0), self.bits(i, 0), self.wr(i, 1, "a")))
        if m == M.BSWAP: return P(self.wr(i, 0, "__builtin_bswap32(%s)" % self.rd(i, 0)))
        if m in (M.ADD, M.SUB, M.CMP, M.ADC, M.SBB, M.AND, M.OR, M.XOR, M.TEST, M.INC, M.DEC, M.NEG, M.NOT):
            b = self.bits(i, 0); msb = b - 1; T = "u%d" % b
            if m == M.XOR and i.op_kind(1) == OpKind.REGISTER and i.op_kind(0) == OpKind.REGISTER and i.op_register(0) == i.op_register(1):
                return P(self.wr(i, 0, "0u") + "cf=of=sf=0;zf=pf=1;")
            mem = i.op_kind(0) == OpKind.MEMORY
            a = "rd<%s>(ea)" % T if mem else self.rd(i, 0)
            pre = "u64 ea=%s;" % self.ea(i) if mem else ""
            put = "wr<%s>(ea,(%s)r);" % (T, T) if mem else self.wr(i, 0, "r")
            two = self.rd(i, 1, b) if nops > 1 else "0u"
            addf = "of=((~(a^b)&(a^r))>>%d)&1;" % msb; subf = "of=(((a^b)&(a^r))>>%d)&1;" % msb
            body = {
                M.ADD: "u32 a=%s,b=%s,r=(%s)(a+b);cf=r<a;" % (a, two, T) + addf + self.szp(b) + put,
                M.SUB: "u32 a=%s,b=%s,r=(%s)(a-b);cf=a<b;" % (a, two, T) + subf + self.szp(b) + put,
                M.CMP: "u32 a=%s,b=%s,r=(%s)(a-b);cf=a<b;" % (a, two, T) + subf + self.szp(b),
                M.ADC: "u32 a=%s,b=%s,r=(%s)(a+b+cf);cf=(u32)(((u64)a+b+cf)>>%d)&1;" % (a, two, T, b) + addf + self.szp(b) + put,
                M.SBB: "u32 a=%s,b=%s,r=(%s)(a-b-cf);cf=(u64)a<(u64)b+cf;" % (a, two, T) + subf + self.szp(b) + put,
                M.AND: "u32 r=%s&%s;cf=of=0;" % (a, two) + self.szp(b) + put,
                M.OR: "u32 r=%s|%s;cf=of=0;" % (a, two) + self.szp(b) + put,
                M.XOR: "u32 r=%s^%s;cf=of=0;" % (a, two) + self.szp(b) + put,
                M.TEST: "u32 r=%s&%s;cf=of=0;" % (a, two) + self.szp(b),
                M.INC: "u32 r=(%s)(%s+1);of=r==0x%xu;" % (T, a, 1 << msb) + self.szp(b) + put,
                M.DEC: "u32 r=(%s)(%s-1);of=r==0x%xu;" % (T, a, (1 << msb) - 1) + self.szp(b) + put,
                M.NEG: "u32 a=%s,r=(%s)(0-a);cf=a!=0;of=a==0x%xu;" % (a, T, 1 << msb) + self.szp(b) + put,
                M.NOT: "u32 r=(%s)~%s;" % (T, a) + put}[m]
            if m in (M.ADD, M.SUB) and i.op_register(0) == R.ESP and i.op_kind(0) == OpKind.REGISTER and i.op_kind(1) in IMM:   # esp is 64 bits wide and never wraps
                v = i.immediate(1) & 0xFFFFFFFF; body = body[:-len(put)] + "esp%s=(i64)%d;" % ("+" if m == M.ADD else "-", v - (v >> 31 << 32))
            return P("{%s%s}" % (pre, body))
        if m in (M.SHL, M.SAL, M.SHR, M.SAR, M.ROL, M.ROR, M.RCR, M.RCL):
            b = self.bits(i, 0); T = "u%d" % b
            mem = i.op_kind(0) == OpKind.MEMORY
            a = "rd<%s>(ea)" % T if mem else self.rd(i, 0)
            pre = "u64 ea=%s;" % self.ea(i) if mem else ""
            put = "wr<%s>(ea,(%s)r);" % (T, T) if mem else self.wr(i, 0, "r")
            cnt = "(%s&31)" % self.rd(i, 1)
            f = {M.SHL: "r=(%s)((u64)a<<n);cf=(u32)(((u64)a<<n)>>%d)&1;of=((r>>%d)&1)^cf;" % (T, b, b - 1),
                 M.SHR: "r=(u32)((u64)a>>n);cf=(u32)((u64)a>>(n-1))&1;of=(a>>%d)&1;" % (b - 1),
                 M.SAR: "i64 s=(i%d)a;r=(%s)(s>>n);cf=(u32)(s>>(n-1))&1;of=0;" % (b, T)}
            f[M.SAL] = f[M.SHL]
            if m in f: return P("{%su32 a=%s,n=%s;if(n){u32 r;%s%s%s}}" % (pre, a, cnt, f[m], self.szp(b), put))
            if m in (M.ROL, M.ROR):
                e = "(a<<k)|(a>>(%d-k))" % b if m == M.ROL else "(a>>k)|(a<<(%d-k))" % b
                fl = "cf=r&1;of=((r>>%d)&1)^cf;" % (b - 1) if m == M.ROL else "cf=(r>>%d)&1;of=((r>>%d)^(r>>%d))&1;" % (b - 1, b - 1, b - 2)
                return P("{%su32 a=%s,n=%s;if(n){u32 k=n%%%d,r=k?(%s)(%s):a;%s%s}}" % (pre, a, cnt, b, T, e, fl, put))
            if b != 32: raise Unsupported("rcx size")
            step = "u32 o=r&1;r=(r>>1)|(cf<<31);cf=o;" if m == M.RCR else "u32 o=r>>31;r=(r<<1)|cf;cf=o;"
            of = "of=((r>>31)^(r>>30))&1;" if m == M.RCR else "of=(r>>31)^cf;"
            return P("{%su32 r=%s,n=%s;if(n){for(u32 k=n;k;--k){%s}%s%s}}" % (pre, a, cnt, step, of, put))
        if m in (M.SHLD, M.SHRD):
            if self.bits(i, 0) != 32: raise Unsupported("shxd size")
            mem = i.op_kind(0) == OpKind.MEMORY
            a = "rd<u32>(ea)" if mem else self.rd(i, 0)
            pre = "u64 ea=%s;" % self.ea(i) if mem else ""
            put = "wr<u32>(ea,r);" if mem else self.wr(i, 0, "r")
            e = ("r=(a<<n)|(b>>(32-n));cf=(a>>(32-n))&1;" if m == M.SHLD else "r=(a>>n)|(b<<(32-n));cf=(a>>(n-1))&1;")
            return P("{%su32 a=%s,b=%s,n=%s&31;if(n){u32 r;%sof=((r^a)>>31)&1;%s%s}}" % (pre, a, self.rd(i, 1), self.rd(i, 2), e, self.szp(32), put))
        if m == M.IMUL and nops > 1:
            b = self.bits(i, 0); k = 1 if nops == 3 else 0
            return P("{i64 p=(i64)(i%d)%s*(i%d)%s;%scf=of=p!=(i%d)p;}" % (b, self.rd(i, k), b, self.rd(i, k + 1, b), self.wr(i, 0, "(u32)p"), b))
        if m in (M.MUL, M.IMUL):
            b = self.bits(i, 0); s = "i" if m == M.IMUL else "u"
            if b == 32:
                self.used |= {"eax", "edx"}
                return P("{%s64 p=(%s64)(%s32)eax*(%s32)%s;eax=(u32)p;edx=(u32)((u64)p>>32);cf=of=%s;}" % (s, s, s, s, self.rd(i, 0), "p!=(i32)p" if s == "i" else "edx!=0"))
            if b == 8:
                self.used.add("eax")
                return P("{i32 p=(%s8)eax*(%s8)%s;%scf=of=%s;}" % (s, s, self.rd(i, 0), self.setreg("eax", 16, 0, "(u32)p"), "p!=(i8)p" if s == "i" else "(p>>8)!=0"))
            raise Unsupported("mul16")
        if m in (M.DIV, M.IDIV):
            b = self.bits(i, 0)
            if b != 32: raise Unsupported("div size")
            self.used |= {"eax", "edx"}
            if m == M.DIV: return P("{u32 d=%s;if(!d)guest_trap(c,0x%xu,\"div0\");u64 a=((u64)edx<<32)|eax;eax=(u32)(a/d);edx=(u32)(a%%d);}" % (self.rd(i, 0), i.ip))
            return P("{i32 d=(i32)%s;i64 a=(i64)(((u64)edx<<32)|eax);if(!d||(d==-1&&a==INT64_MIN))guest_trap(c,0x%xu,\"div0\");eax=(u32)(a/d);edx=(u32)(a%%d);}" % (self.rd(i, 0), i.ip))
        if m in (M.BT, M.BTS, M.BTR, M.BTC):
            if self.bits(i, 0) != 32: raise Unsupported("bt size")
            mem = i.op_kind(0) == OpKind.MEMORY; reg = i.op_kind(1) == OpKind.REGISTER
            e = {M.BTS: "|", M.BTR: "&~", M.BTC: "^"}.get(m)
            if mem:                                     # a register index reaches beyond the operand
                put = "wr<u32>(ea,v%s(1u<<(n&31)));" % e if e else ""
                return P("{u32 n=%s;u32 ea=(u32)%s+%s;u32 v=rd<u32>(ea);cf=(v>>(n&31))&1;%s}" % (self.rd(i, 1, 32), self.ea(i), "(u32)(((i32)n>>5)*4)" if reg else "0u", put))
            return P("{u32 n=%s&31,v=%s;cf=(v>>n)&1;%s}" % (self.rd(i, 1, 32), self.rd(i, 0), self.wr(i, 0, "v%s(1u<<n)" % e) if e else ""))
        if m == M.STMXCSR: return P("wr<u32>(%s,c->mxcsr);" % self.ea(i))
        if m == M.LDMXCSR: return P("c->mxcsr=rd<u32>(%s);" % self.ea(i))
        if m == M.CPUID: self.used |= {"eax", "ebx", "ecx", "edx"}; return P("SAVE guest_cpuid(c); LOAD")
        if m == M.XLATB: self.used |= {"eax", "ebx"}; return P(self.setreg("eax", 8, 0, "rd<u8>(ebx+(u8)eax)"))
        return self.sse(i, m, n, P)

    def sse(self, i, m, n, P):
        for r in range(i.op_count):
            if i.op_kind(r) == OpKind.REGISTER and R.MM0 <= i.op_register(r) <= R.MM7: raise Unsupported("mmx")
        F = {"SS": ("f", "float", 4), "SD": ("e", "double", 2), "PS": ("f", "float", 4), "PD": ("e", "double", 2)}
        if m in (M.MOVSS, M.MOVSD):
            f, t, _ = F[n[-2:]]; raw, u = ("d", "u32") if m == M.MOVSS else ("q", "u64")
            if not self.isx(i, 0): return P("wr<%s>(%s,%s.%s[0]);" % (u, self.ea(i), self.x(i, 1), raw))
            if self.isx(i, 1): return P("%s.%s[0]=%s.%s[0];" % (self.x(i, 0), raw, self.x(i, 1), raw))
            d = self.x(i, 0); return P("{%s t=rd<%s>(%s);%s.q[0]=t;%s.q[1]=0;}" % (u, u, self.ea(i), d, d))
        if m in (M.MOVAPS, M.MOVUPS, M.MOVAPD, M.MOVUPD, M.MOVDQA, M.MOVDQU):
            return P("%s=%s;" % (self.x(i, 0), self.xv(i, 1)) if self.isx(i, 0) else "wr<Xmm>(%s,%s);" % (self.ea(i), self.x(i, 1)))
        if m == M.MOVQ:
            if not self.isx(i, 0): return P("wr<u64>(%s,%s.q[0]);" % (self.ea(i), self.x(i, 1)))
            d = self.x(i, 0); return P("{u64 t=%s;%s.q[0]=t;%s.q[1]=0;}" % (self.xs(i, 1, "q", "u64"), d, d))
        if m == M.MOVD:
            if not self.isx(i, 0): return P(self.wr(i, 0, "%s.d[0]" % self.x(i, 1), 32))
            d = self.x(i, 0); return P("{u32 t=%s;%s.q[0]=t;%s.q[1]=0;}" % (self.rd(i, 1, 32), d, d))
        half = {M.MOVLPD: 0, M.MOVLPS: 0, M.MOVHPD: 1, M.MOVHPS: 1}
        if m in half:
            h = half[m]
            return P("%s.q[%d]=rd<u64>(%s);" % (self.x(i, 0), h, self.ea(i)) if self.isx(i, 0) else "wr<u64>(%s,%s.q[%d]);" % (self.ea(i), self.x(i, 1), h))
        if m == M.MOVHLPS: return P("%s.q[0]=%s.q[1];" % (self.x(i, 0), self.x(i, 1)))
        if m == M.MOVLHPS: return P("%s.q[1]=%s.q[0];" % (self.x(i, 0), self.x(i, 1)))
        op, ty = n[:-2], n[-2:]
        if ty in F and op in ("ADD", "SUB", "MUL", "DIV", "MIN", "MAX", "SQRT"):
            f, t, lanes = F[ty]; d = self.x(i, 0)
            e = {"ADD": "%s+%s", "SUB": "%s-%s", "MUL": "%s*%s", "DIV": "%s/%s", "MIN": "sse_min<" + t + ">(%s,%s)", "MAX": "sse_max<" + t + ">(%s,%s)"}
            g = lambda a, b: "std::sqrt(%s)" % b if op == "SQRT" else e[op] % (a, b)
            if ty[0] == "S": return P("%s.%s[0]=%s;" % (d, f, g("%s.%s[0]" % (d, f), self.xs(i, 1, f, t))))
            return P("{Xmm s=%s;%s}" % (self.xv(i, 1), "".join("%s.%s[%d]=%s;" % (d, f, k, g("%s.%s[%d]" % (d, f, k), "s.%s[%d]" % (f, k))) for k in range(lanes))))
        if m in (M.COMISS, M.UCOMISS, M.COMISD, M.UCOMISD):
            f, t, _ = F[ty]
            return P("{%s a=%s,b=%s;bool un=a!=a||b!=b;zf=un||a==b;pf=un;cf=un||a<b;of=sf=0;}" % (t, self.xs(i, 0, f, t), self.xs(i, 1, f, t)))
        logic = {M.XORPS: "^", M.XORPD: "^", M.PXOR: "^", M.ANDPS: "&", M.ANDPD: "&", M.PAND: "&", M.ORPS: "|", M.ORPD: "|", M.POR: "|"}
        if m in logic or m in (M.ANDNPS, M.ANDNPD, M.PANDN):
            d = self.x(i, 0)
            if m in logic and logic[m] == "^" and self.isx(i, 1) and i.op_register(0) == i.op_register(1): return P("%s.q[0]=%s.q[1]=0;" % (d, d))
            e = "%s.q[{0}]%s=s.q[{0}];" % (d, logic[m]) if m in logic else "%s.q[{0}]=~%s.q[{0}]&s.q[{0}];" % (d, d)
            return P("{Xmm s=%s;%s%s}" % (self.xv(i, 1), e.format(0), e.format(1)))
        cv = {M.CVTSS2SD: ("e", "(double)", "f", "float"), M.CVTSD2SS: ("f", "(float)", "e", "double")}
        if m in cv: f, c, sf, st = cv[m]; return P("%s.%s[0]=%s%s;" % (self.x(i, 0), f, c, self.xs(i, 1, sf, st)))
        if m == M.CVTPS2PD: d = self.x(i, 0); return P("{u64 t=%s;float f[2];memcpy(f,&t,8);%s.e[0]=f[0];%s.e[1]=f[1];}" % (self.xs(i, 1, "q", "u64"), d, d))
        if m == M.CVTPD2PS: d = self.x(i, 0); return P("{Xmm s=%s;%s.f[0]=(float)s.e[0];%s.f[1]=(float)s.e[1];%s.q[1]=0;}" % (self.xv(i, 1), d, d, d))
        if m == M.CVTDQ2PD: d = self.x(i, 0); return P("{u64 t=%s;%s.e[0]=(i32)t;%s.e[1]=(i32)(t>>32);}" % (self.xs(i, 1, "q", "u64"), d, d))
        if m == M.CVTDQ2PS: d = self.x(i, 0); return P("{Xmm s=%s;for(int k=0;k<4;++k)%s.f[k]=(float)s.i[k];}" % (self.xv(i, 1), d))
        if m == M.CVTTPS2DQ: d = self.x(i, 0); return P("{Xmm s=%s;for(int k=0;k<4;++k)%s.i[k]=cvt_i32(s.f[k]);}" % (self.xv(i, 1), d))
        if m in (M.CVTSI2SS, M.CVTSI2SD): f, t, _ = F[ty]; return P("%s.%s[0]=(%s)(i32)%s;" % (self.x(i, 0), f, t, self.rd(i, 1, 32)))
        if m in (M.CVTTSS2SI, M.CVTTSD2SI): f, t = ("f", "float") if m == M.CVTTSS2SI else ("e", "double"); return P(self.wr(i, 0, "cvt_i32(%s)" % self.xs(i, 1, f, t)))
        if m in (M.CVTSS2SI, M.CVTSD2SI): f, t = ("f", "float") if m == M.CVTSS2SI else ("e", "double"); return P(self.wr(i, 0, "round_i32(%s,c->mxcsr>>13)" % self.xs(i, 1, f, t)))
        if m in (M.UNPCKLPS, M.UNPCKHPS, M.PUNPCKLDQ):
            o = 2 if m == M.UNPCKHPS else 0; d = self.x(i, 0)
            return P("{Xmm a=%s,s=%s;%s}" % (d, self.xv(i, 1), "".join("%s.d[%d]=%s.d[%d];" % (d, k, "as"[k & 1], o + k // 2) for k in range(4))))
        if m in (M.UNPCKLPD, M.UNPCKHPD):
            o = int(m == M.UNPCKHPD); d = self.x(i, 0); return P("{Xmm s=%s;%s.q[0]=%s.q[%d];%s.q[1]=s.q[%d];}" % (self.xv(i, 1), d, d, o, d, o))
        if m in (M.SHUFPS, M.PSHUFD):
            v = i.immediate(2); d = self.x(i, 0); a = "a" if m == M.SHUFPS else "s"
            return P("{Xmm a=%s,s=%s;(void)a;%s}" % (d, self.xv(i, 1), "".join("%s.d[%d]=%s.d[%d];" % (d, k, a if k < 2 else "s", (v >> 2 * k) & 3) for k in range(4))))
        if m == M.SHUFPD: v = i.immediate(2); d = self.x(i, 0); return P("{Xmm a=%s,s=%s;%s.q[0]=a.q[%d];%s.q[1]=s.q[%d];}" % (d, self.xv(i, 1), d, v & 1, d, (v >> 1) & 1))
        if m in (M.CMPPD, M.CMPPS, M.CMPSD, M.CMPSS):
            f, t, lanes = F[ty]; w, on = ("d", "~0u") if t == "float" else ("q", "~0ull"); d = self.x(i, 0); v = i.immediate(2)
            if ty[0] == "S": return P("%s.%s[0]=sse_cmp<%s>(%s.%s[0],%s,%d)?%s:0;" % (d, w, t, d, f, self.xs(i, 1, f, t), v, on))
            return P("{Xmm s=%s;%s}" % (self.xv(i, 1), "".join("%s.%s[%d]=sse_cmp<%s>(%s.%s[%d],s.%s[%d],%d)?%s:0;" % (d, w, k, t, d, f, k, f, k, v, on) for k in range(lanes))))
        if m in (M.PSRLQ, M.PSLLQ) and i.op_kind(1) in IMM:
            v = i.immediate(1); d = self.x(i, 0); o = ">>" if m == M.PSRLQ else "<<"
            return P("%s.q[0]%s=%d;%s.q[1]%s=%d;" % (d, o, v, d, o, v) if v < 64 else "%s.q[0]=%s.q[1]=0;" % (d, d))
        if m in (M.PSRLQ, M.PSLLQ):
            d = self.x(i, 0); o = ">>" if m == M.PSRLQ else "<<"
            return P("{u64 n=%s;%s.q[0]=n<64?%s.q[0]%sn:0;%s.q[1]=n<64?%s.q[1]%sn:0;}" % (self.xs(i, 1, "q", "u64"), d, d, o, d, d, o))
        lane = {M.PADDD: ("d", 4, "%s+%s"), M.PSUBD: ("d", 4, "%s-%s"), M.PADDQ: ("q", 2, "%s+%s"), M.PSUBQ: ("q", 2, "%s-%s"),
                M.PCMPEQD: ("d", 4, "%s==%s?~0u:0u")}
        if m in lane:
            w, c, e = lane[m]; d = self.x(i, 0)
            return P("{Xmm s=%s;%s}" % (self.xv(i, 1), "".join("%s.%s[%d]=%s;" % (d, w, k, e % ("%s.%s[%d]" % (d, w, k), "s.%s[%d]" % (w, k))) for k in range(c))))
        if m == M.PMAXSW: d = self.x(i, 0); return P("{Xmm s=%s;for(int k=0;k<8;++k)if((i16)s.w[k]>(i16)%s.w[k])%s.w[k]=s.w[k];}" % (self.xv(i, 1), d, d))
        if m == M.PEXTRW: return P(self.wr(i, 0, "(u32)%s.w[%d]" % (self.x(i, 1), i.immediate(2) & 7)))
        if m == M.PINSRW: return P("%s.w[%d]=(u16)%s;" % (self.x(i, 0), i.immediate(2) & 7, self.rd(i, 1)))
        if m == M.PMOVMSKB: return P("{u32 r=0;for(int k=0;k<16;++k)r|=(u32)(%s.b[k]>>7)<<k;%s}" % (self.x(i, 1), self.wr(i, 0, "r")))
        if m in (M.MOVMSKPD, M.MOVMSKPS): return P(self.wr(i, 0, "(u32)(%s)" % ("(%s.q[0]>>63)|((%s.q[1]>>63)<<1)" % ((self.x(i, 1),) * 2) if m == M.MOVMSKPD else "|".join("(%s.d[%d]>>31)<<%d" % (self.x(i, 1), k, k) for k in range(4)))))
        raise Unsupported(n)

    # x87 stack: values pushed inside a block stay in locals (self.fs, top first); self.fpops counts how many of the
    # entries that were there at the start of the block are gone. fflush() brings Cpu up to date before the block is left.
    FTOK = re.compile(r"ST\(c,(\d+)\)|fpop\(c\);|fstsw\(c\)|c->top=0;|fpush\(c,")

    def fslot(self, k): return self.fs[k] if k < len(self.fs) else "c->st[(c->top+%d)&7]" % ((self.fpops + k - len(self.fs)) & 7)

    def ftext(self, s):
        o, p = "", 0
        while True:
            t = self.FTOK.search(s, p)
            if not t: return o + s[p:]
            o += s[p:t.start()]; p = t.end(); w = t.group(0)
            if w[0] == "S": o += self.fslot(int(t.group(1)))
            elif w == "fpop(c);":
                if self.fs: self.fs.pop(0)
                else: self.fpops += 1
            elif w == "fstsw(c)": o += "((c->fsw&0x4700)|(((c->top+%d)&7)<<11))" % ((self.fpops - len(self.fs)) & 7)
            elif w == "c->top=0;": self.fs, self.fpops = [], 0; o += w
            else:                                           # fpush(c,<expression>);
                d, q = 1, p
                while d: d += {"(": 1, ")": -1}.get(s[q], 0); q += 1
                v = self.ftext(s[p:q - 1]); assert s[q] == ";"; p = q + 1
                name = "f%d" % self.fcount; self.fcount += 1; self.fs.insert(0, name); o += "%s=%s;" % (name, v)

    def fflush(self):
        d = self.fpops - len(self.fs)
        s = "".join("c->st[(c->top+%d)&7]=%s;" % ((d + k) & 7, v) for k, v in enumerate(self.fs)) + ("c->top=(c->top+%d)&7;" % (d & 7) if d & 7 else "")
        if s: self.out.append("  " + s)
        self.fs, self.fpops = [], 0

    def fpu(self, i, n, P0):
        P = lambda s: P0(self.ftext(s))
        mem = i.op_count and i.op_kind(i.op_count - 1) == OpKind.MEMORY or i.op_count and i.op_kind(0) == OpKind.MEMORY
        sti = lambda k: i.op_register(k) - R.ST0
        def src():
            b = MemorySizeExt.size(i.memory_size)
            if n.startswith("FI"): return "(double)rd<i%d>(%s)" % (b * 8, self.ea(i))
            if b == 10: return "rd_m80(%s)" % self.ea(i)
            return "(double)rd<%s>(%s)" % ("float" if b == 4 else "double", self.ea(i))
        if n == "FLD": return P("fpush(c,%s);" % (src() if mem else "ST(c,%d)" % sti(i.op_count - 1)))
        if n == "FILD": return P("fpush(c,%s);" % src())
        const = {"FLDZ": "0.0", "FLD1": "1.0", "FLDPI": "3.14159265358979323846", "FLDLG2": "0.30102999566398119521", "FLDLN2": "0.69314718055994530942", "FLDL2E": "1.44269504088896340736", "FLDL2T": "3.32192809488736234787"}
        if n in const: return P("fpush(c,%s);" % const[n])
        if n in ("FST", "FSTP"):
            pop = "fpop(c);" if n == "FSTP" else ""
            if mem:
                b = MemorySizeExt.size(i.memory_size)
                if b == 10: return P("wr_m80(%s,ST(c,0));%s" % (self.ea(i), pop))
                t = "float" if b == 4 else "double"; return P("wr<%s>(%s,(%s)ST(c,0));%s" % (t, self.ea(i), t, pop))
            return P("ST(c,%d)=ST(c,0);%s" % (sti(0), pop))
        if n in ("FIST", "FISTP", "FISTTP"):
            b = MemorySizeExt.size(i.memory_size); v = "round_mode(ST(c,0),%s)" % ("3" if n == "FISTTP" else "c->fcw>>10")
            e = "wr<i64>(%s,cvt_i64(%s));" if b == 8 else "wr<u32>(%s,cvt_i32(%s));" if b == 4 else "{double t=%s;wr<u16>(%s,t>=-32768.0&&t<32768.0?(u16)(i32)t:0x8000);}"
            s = e % (v, self.ea(i)) if b == 2 else e % (self.ea(i), v)
            return P(s + ("" if n == "FIST" else "fpop(c);"))
        ar = {"FADD": "a+b", "FSUB": "a-b", "FSUBR": "b-a", "FMUL": "a*b", "FDIV": "a/b", "FDIVR": "b/a"}
        k = n.replace("FI", "F", 1) if n.startswith("FI") and n[2:] in ("ADD", "SUB", "SUBR", "MUL", "DIV", "DIVR") else n
        if k in ar and mem: return P("{double a=ST(c,0),b=%s;ST(c,0)=%s;}" % (src(), ar[k]))
        base = n[:-1] if n.endswith("P") and n[:-1] in ar else n
        if base in ar:
            d, s = (sti(0), sti(1)) if i.op_count == 2 else (1, 0)
            return P("{double a=ST(c,%d),b=ST(c,%d);ST(c,%d)=%s;%s}" % (d, s, d, ar[base], "fpop(c);" if base != n else ""))
        if n in ("FCOM", "FCOMP", "FUCOM", "FUCOMP", "FICOM", "FICOMP"):
            return P("fcom(c,ST(c,0),%s);%s" % (src() if mem else "ST(c,%d)" % (sti(i.op_count - 1) if i.op_count else 1), "fpop(c);" if n.endswith("P") else ""))
        if n in ("FCOMPP", "FUCOMPP"): return P("fcom(c,ST(c,0),ST(c,1));fpop(c);fpop(c);")
        if n in ("FCOMI", "FCOMIP", "FUCOMI", "FUCOMIP"):
            return P("{double a=ST(c,0),b=ST(c,%d);bool un=a!=a||b!=b;zf=un||a==b;pf=un;cf=un||a<b;of=sf=0;%s}" % (sti(1), "fpop(c);" if n.endswith("P") else ""))
        if n == "FTST": return P("fcom(c,ST(c,0),0.0);")
        if n == "FXCH": return P("{double t=ST(c,0);ST(c,0)=ST(c,%d);ST(c,%d)=t;}" % ((sti(i.op_count - 1),) * 2))
        if n == "FNSTSW": return P(self.wr(i, 0, "fstsw(c)", 16))
        if n == "FNSTCW": return P("wr<u16>(%s,(u16)c->fcw);" % self.ea(i))
        if n == "FLDCW": return P("c->fcw=rd<u16>(%s);" % self.ea(i))
        un = {"FCHS": "-a", "FABS": "fabs(a)", "FSQRT": "sqrt(a)", "FSIN": "sin(a)", "FCOS": "cos(a)", "FRNDINT": "round_mode(a,c->fcw>>10)", "F2XM1": "exp2(a)-1.0",
              "FSCALE": "ldexp(a,(int)trunc(ST(c,1)))"}
        if n in un: return P("{double a=ST(c,0);ST(c,0)=%s;%s}" % (un[n], "c->fsw&=~0x400u;" if n in ("FSIN", "FCOS") else ""))
        if n == "FPTAN": return P("ST(c,0)=tan(ST(c,0));fpush(c,1.0);c->fsw&=~0x400u;")
        if n == "FSINCOS": return P("{double a=ST(c,0);ST(c,0)=sin(a);fpush(c,cos(a));c->fsw&=~0x400u;}")
        if n == "FPATAN": return P("{double a=ST(c,0),b=ST(c,1);fpop(c);ST(c,0)=atan2(b,a);}")
        if n == "FYL2X": return P("{double a=ST(c,0),b=ST(c,1);fpop(c);ST(c,0)=b*log2(a);}")
        if n in ("FPREM", "FPREM1"): return P("{double a=ST(c,0),b=ST(c,1);ST(c,0)=%s(a,b);c->fsw&=~0x400u;}" % ("fmod" if n == "FPREM" else "fprem1_"))
        if n == "FXAM": return P("{double a=ST(c,0);c->fsw=(a!=a?0x100u:std::isinf(a)?0x500u:a==0?0x4000u:std::fpclassify(a)==FP_SUBNORMAL?0x4400u:0x400u)|(std::signbit(a)?0x200u:0u);}")
        if n == "FNINIT": return P("c->top=0;c->fsw=0;c->fcw=0x37f;")
        if n in ("FFREE",): return
        raise Unsupported(n)

    # ---- control flow
    def goto(self, t):
        if t == self.va or t not in self.em.funcs and t in self.blocks: return "goto L_%x;" % t
        if t in self.em.funcs: self.em.refs.add(t); return self.leave(t)
        return 'SAVE guest_trap(c,0x%xu,"no target");' % t

    def body(self):
        em = self.em; self.blocks = em.blocks(self.va)
        self.sync = self.va not in NOSYNC and any(i.memory_base == R.NONE and i.memory_displacement in em.sync for b in self.blocks.values() for i in b or ())
        order = [self.va] + sorted(b for b in self.blocks if b != self.va)
        for n, a in enumerate(order):
            self.out.append("L_%x:;" % a)
            if a in HINT and self.em.native: self.out.append("  " + HINT[a])
            blk = self.blocks[a]
            if not blk: self.out.append('  SAVE guest_trap(c,0x%xu,"undecodable");' % a); continue
            for i in blk: self.one(i)
            self.fflush()
            last = blk[-1]; nxt = last.ip + last.len; fc = last.flow_control
            if fc in (FlowControl.NEXT, FlowControl.CALL, FlowControl.INDIRECT_CALL, FlowControl.CONDITIONAL_BRANCH) and last.mnemonic != M.INT3:
                if not (n + 1 < len(order) and order[n + 1] == nxt): self.out.append("  " + self.goto(nxt))
        return self

    def one(self, i):
        fc, P, em = i.flow_control, lambda s: self.out.append("  " + s), self.em
        if fc != FlowControl.NEXT: self.fflush()
        if self.sync:                                       # x86 keeps loads and stores in order, ARM does not: see SYNC
            if fc in (FlowControl.CONDITIONAL_BRANCH, FlowControl.RETURN): P("ACQUIRE")
            elif fc == FlowControl.NEXT:
                n = len(self.out); self.order(i)
                self.out[n:] = ["  RELEASE" + l if "wr<" in l and i.memory_base != R.ESP and (i.memory_base != R.NONE or i.memory_displacement) else l for l in self.out[n:]]
                return
        self.order(i)

    def order(self, i):
        fc, P, em = i.flow_control, lambda s: self.out.append("  " + s), self.em
        try:
            if i.mnemonic == M.INT3: return P('SAVE guest_trap(c,0x%xu,"int3");' % i.ip)
            if fc == FlowControl.CONDITIONAL_BRANCH:
                n = MN[i.mnemonic]
                if n[1:] in CC: return P("if(%s%s){%s}" % (CC[n[1:]], "||rd<u8>(0x%xu)==0xEB" % i.ip if i.ip in LIVE_JMP else "", self.goto(i.near_branch_target)))
                self.used.add("ecx")
                if n == "JECXZ": return P("if(!ecx){%s}" % self.goto(i.near_branch_target))
                c = {"LOOP": "", "LOOPE": "&&zf", "LOOPNE": "&&!zf"}[n]
                return P("if(--ecx%s){%s}" % (c, self.goto(i.near_branch_target)))
            if fc == FlowControl.UNCONDITIONAL_BRANCH: return P(self.goto(i.near_branch_target))
            if fc == FlowControl.RETURN:
                self.used.add("esp"); k = i.immediate(0) if i.op_count else 0
                return P("%sEIP esp+=%d;SAVE @S%d@ return;" % (FL_OUT if self.va in em.flagged else "", 4 + k, em.live.exit[self.va]))
            if fc in (FlowControl.CALL, FlowControl.INDIRECT_CALL):
                self.used.add("esp"); r = i.ip + i.len
                if fc == FlowControl.CALL:
                    t = i.near_branch_target; fo, fi = (FL_OUT, FL_IN) if t in em.flagged else ("", "")
                    if i.ip in em.alt: em.refs.add(t); a = self.around(i.ip, t); return P("esp-=4;wr<u32>(esp,0x%xu);SAVE %s f_%x(CPU_);LOAD %s if(rd<u32>((u32)(esp-4))==0x%xu){%s}" % (r, a[0], t, a[1], em.alt[i.ip], self.goto(em.alt[i.ip])))
                    if t not in em.funcs: raise Unsupported("call target")
                    if t in em.skips and i.ip < MODULE:
                        em.refs.add(t); a = self.around(i.ip, t)
                        return P("{u32 e=esp;esp-=4;wr<u32>(esp,0x%xu);%sSAVE %s f_%x(CPU_);LOAD %s if((u32)esp!=e){SAVE @S%d@ return;}}%s" % (r, fo, a[0], t, a[1], em.live.exit[self.va], fi))
                    em.refs.add(t); call = "esp-=4;wr<u32>(esp,0x%xu);%sSAVE %s f_%x(CPU_);RET(0x%xu) LOAD %s%s" % (r, fo, self.around(i.ip, t)[0], t, r, self.around(i.ip, t)[1], fi)
                    if em.native and t in GETTERS: self.used.add("eax"); return P("if(u32 v=rd<u32>(0x%xu)){eax=v;}else{%s}" % (GETTERS[t], call))
                    return P(call)
                sse = ("@S%d@ " % (0o77777777 if self.va >= MODULE else 0), "@L%d@" % em.live.after.get((self.va, i.ip), 0))
                return P("{u32 t=%s;esp-=4;wr<u32>(esp,0x%xu);SAVE %sguest_dispatch(c,t);}RET(0x%xu) LOAD %s" % (self.rd(i, 0, 32), r, sse[0], r, sse[1]))
            if fc == FlowControl.INDIRECT_BRANCH:
                ts = em.tables.get(i.ip)
                if ts:
                    P("switch(%s){" % self.rd(i, 0, 32))
                    for t in sorted(set(ts)): P("case 0x%xu: %s" % (t, self.goto(t)))
                    return P('} SAVE guest_trap(c,0x%xu,"switch");' % i.ip)
                return P("{u32 t=%s;SAVE guest_dispatch(c,t);return;}" % self.rd(i, 0, 32))
            if fc != FlowControl.NEXT: raise Unsupported(MN[i.mnemonic])
            self.ins(i)
        except Unsupported as e:
            em.unsupported[(MN[i.mnemonic], str(e))].append(i.ip)
            P('SAVE guest_trap(c,0x%xu,"unsupported %s");' % (i.ip, MN[i.mnemonic]))

    WRITES = re.compile(r"(?<![\w.>])(?:(e[a-ds][xpi])|x(\d)(?:\.\w+\[\w+\])?)(?:=(?!=)|[-+|&^]=|>>=|<<=)|--(ecx)")

    def text(self):
        g = [r for r in GPR if r in self.used]; xs = sorted(self.xused); wrote = set()
        for l in self.out:                              # a register that is never written still has its value in Cpu
            for a, b, e in self.WRITES.findall(l): wrote.add(a or e or int(b))
            if "s_" in l and re.search(r"\bs_(movs|stos|lods|cmps|scas)<", l): wrote |= {"esi", "edi", "ecx"}
        sv = "".join("SG(%s) " % r for r in g if r in wrote) 
        ld = "".join("LG(%s) " % r for r in g) 
        h = ["#undef SAVE", "#undef LOAD", "#define SAVE " + sv, "#define LOAD " + ld, "%s%s_%x(CPU){" % ("HOT " if self.va in HOT and self.em.native else "", "static void o" if self.va in HOOKS or self.em.native and self.va in NATIVE else "void f", self.va)]
        if [r for r in g if r != "esp"]: h.append("  u32 " + ",".join(r for r in g if r != "esp") + ";")
        if "esp" in g: h.append("  u64 esp;")
        if xs: h.append("  Xmm " + ",".join("x%d" % k for k in xs) + ";")
        if self.fcount: h.append("  double " + ",".join("f%d" % k for k in range(self.fcount)) + ";")
        h.append("  u32 cf=0,zf=0,sf=0,of=0,pf=0;(void)cf;(void)zf;(void)sf;(void)of;(void)pf;"); h.append("  LOAD @L%d@%s" % (self.em.live.entry[self.va], FL_IN if self.va in self.em.flagged else ""))
        def part(t):
            m = int(t.group(2)); store = t.group(1) == "S"
            return "".join("%sX(%d,%s) " % (t.group(1), k, "d[0]" if p == 1 else "q[0]" if p < 4 else "v") for k in xs if not store or k in wrote for p in (m >> 3 * k & 7,) if p)
        self.out = [re.sub(r"@([SL])(\d+)@", part, l) if "@" in l else l for l in self.out]; h[-1] = re.sub(r"@([SL])(\d+)@", part, h[-1])
        return "\n".join(h + self.out + ["}"] + (["HOOKED(%x)" % self.va] if self.va in HOOKS else ["%svoid f_%x(CPU) { %sn_%x(CPU_); }" % ("HOT " if self.va in HOT else "", self.va, "if (!(NATIVE_IF_%x)) return o_%x(CPU_); " % (self.va, self.va) if self.va in NATIVE_IF else "", self.va)] if self.em.native and self.va in NATIVE else [])) + "\n"


# Guest functions the runtime wraps: f_X calls hook_X(cpu, original) in runtime/src/patches.cpp.
HOOKS = {0x41D230, 0x42BB50, 0x42BED0, 0x487A70, 0x489500, 0x48F5E0, 0x4948F0, 0x495AF0, 0x4DB6F0, 0x4E9C10, 0x508970, 0x5BE890, 0x60D350, 0x612290, 0x616A50, 0x662E40, 0x66E260, 0x66E870}
# Compares whose number the mod changes at the start or not, by the weapon sets that are on (weapon_kinds.cpp, kFan): where the byte is.
# It is read when the code runs. The runtime knows the same two places (ModPatch in overhaul.cpp).
LIVE = {0x51F9E3: 1, 0x51E2A7: 2, 0x4AEB8E: 2, 0x508457: 2, 0x50846E: 2, 0x508473: 2}
# The same for the picture options (runtime/src/detail.cpp writes into the game's code): numbers of 32 bits (shadow map, room for the matrices
# of a stage, reach of the ground), addresses of constants (detail of the soldiers), and a jump that is always taken when its byte is EB.
LIVE_32 = {0x40F008: 1, 0x40F00D: 1, 0x40F039: 1, 0x40F03E: 1, 0x48FB34: 3, 0x492A4F: 1, 0x492A7F: 1, 0x492A60: 1, 0x492A90: 1}
LIVE_AT = {0x5087A8: 4, 0x5087B5: 4, 0x50869E: 4, 0x5086A8: 4, 0x5086D9: 4, 0x5086B0: 4, 0x4E9C41: 3, 0x4D6D57: 3}
LIVE_JMP = {0x508776}
# At the start of a block: fetches what the next round of a list walk reads. The objects of a stage lie all over the memory, so each one is a wait.
HINT = {0x489DD0: "{ u32 n=rd<u32>(eax+0x214u); __builtin_prefetch(MEM+n+0x80); __builtin_prefetch(MEM+n+0x160); __builtin_prefetch(MEM+n+0x200); __builtin_prefetch(MEM+n+0x270); }",
        0x58414E: "{ u32 l=rd<u32>(rd<u32>((u32)(esp+0x10u)))+4*(u32)ebx; __builtin_prefetch(MEM+rd<u32>(l+8)+8); __builtin_prefetch(MEM+rd<u32>(l+12)+8); }"}   # 583E10: the materials of a list, two and three ahead
# Guest functions with a hand-written version n_X in runtime/include/native.h.
HOT = {int(x, 16) for x in open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "hot.txt"))}   # placed side by side (tools/hotlist.py)
NATIVE = {0x408BA0, 0x410ED0, 0x411040, 0x48E910, 0x48E9F0, 0x4ECB00, 0x520E80, 0x5662A0, 0x6272A0, 0x627500, 0x666270, 0x667190, 0x6674B0, 0x667820, 0x667C20, 0x669A90, 0x669B40}; NATIVE_IF = {0x408BA0, 0x5662A0, 0x6272A0, 0x627500, 0x667190}   # NATIVE_IF_X says when the native one can run
# Accessors of objects that are created on first use, and the variable that holds the pointer: calls test it in place.
GETTERS = {0x403120: 0x75C3F0, 0x4033A0: 0x75C3F8, 0x407820: 0x75C408, 0x60E550: 0x75C600}


# Threads of the game hand results over through plain flags ("done = 1" behind the data, "while (!done) Sleep(0)" on the other side).
# Functions that use one of these imports get the memory order of x86: RELEASE before each store, ACQUIRE before each branch and return.
SYNC = {"Sleep", "SetEvent", "ResetEvent", "WaitForSingleObject", "WaitForMultipleObjects", "MsgWaitForMultipleObjects", "InterlockedIncrement", "InterlockedDecrement",
        "InterlockedExchange", "InterlockedExchangeAdd", "InterlockedCompareExchange", "ReleaseSemaphore", "PostThreadMessageA", "EnterCriticalSection", "LeaveCriticalSection", "ExitThread"}
# The two passes over the battle effects only use locks and events, which are full barriers themselves, and read the lists in between without polling.
NOSYNC = {0x583E10, 0x584010}


def imports(img):
    """Address of each import slot -> name."""
    u = lambda a: struct.unpack_from("<I", img.mem, a)[0]; pe = u(0x3C); d = u(pe + 24 + 104); out = {}
    while u(d + 12):
        t, k = u(d) or u(d + 16), 0
        while u(t + k):
            if not u(t + k) >> 31: n = u(t + k) + 2; out[img.base + u(d + 16) + k] = bytes(img.mem[n:n + 64]).split(b"\0")[0].decode()
            k += 4
        d += 20
    return out


class Emitter:
    def __init__(self, exe, analysis):
        self.img = Image(exe); a = json.load(open(analysis))
        self.funcs = {f[0] for f in a["functions"]}; self.leaders = set(a["leaders"])
        self.tables = {int(k, 16): v["targets"] for k, v in a["tables"].items() if v["targets"]}
        self.sync = {a for a, n in imports(self.img).items() if n in SYNC}
        self.alt = ALT_RET if self.img.steps else {}; self.skips = self.img.skips if self.img.steps else {}
        self.native = True; self.refs, self.unsupported, self.cache, self.walked = set(), collections.defaultdict(list), {}, {}

    def blocks(self, va):
        """The basic blocks a function owns, by address."""
        if va in self.walked: return self.walked[va]
        em, work, blocks = self, [va], {}
        while work:                                     # blocks this function owns; shared tails are duplicated
            a = work.pop()
            if a in blocks: continue
            blk = blocks[a] = []; b = a; term = False
            while True:
                i = em.decode(b)
                if i is None: break
                blk.append(i); fc = i.flow_control
                succ = []
                if fc == FlowControl.CONDITIONAL_BRANCH: succ = [i.near_branch_target, b + i.len]; term = True
                elif fc == FlowControl.UNCONDITIONAL_BRANCH: succ = [i.near_branch_target]; term = True
                elif fc == FlowControl.INDIRECT_BRANCH: succ = em.tables.get(b, []); term = True
                elif fc in (FlowControl.RETURN, FlowControl.INTERRUPT, FlowControl.EXCEPTION) or i.mnemonic == M.INT3: term = True
                elif b in em.alt: succ = [em.alt[b], b + i.len]; term = True
                work += [s for s in succ if (s == va or s not in em.funcs) and em.img.code(s)]
                b += i.len
                if term: break
                if b in em.leaders:
                    if b == va or b not in em.funcs: work.append(b)
                    break
        self.walked[va] = blocks; return blocks

    def flags(self):
        """Functions of the module that hand flags to their caller: somebody reads flags right behind a call. With what they jump to."""
        def reads(a):
            seen = set()
            while a not in seen:
                seen.add(a); i = self.decode(a)
                if i is None or i.flow_control not in (FlowControl.NEXT, FlowControl.UNCONDITIONAL_BRANCH, FlowControl.CONDITIONAL_BRANCH): return False
                if i.rflags_read & ALU: return True
                if i.rflags_modified & ALU: return False
                a = i.near_branch_target if i.flow_control == FlowControl.UNCONDITIONAL_BRANCH else a + i.len
        if not self.img.steps: return set()
        out = {i.near_branch_target for f in self.funcs for b in self.blocks(f).values() for i in b if i.flow_control == FlowControl.CALL and i.near_branch_target >= MODULE and reads(i.ip + i.len)}
        work = list(out)
        while work:
            for b in self.blocks(work.pop()).values():
                if b and b[-1].flow_control in (FlowControl.UNCONDITIONAL_BRANCH, FlowControl.CONDITIONAL_BRANCH):
                    t = b[-1].near_branch_target
                    if t in self.funcs and t not in out: out.add(t); work.append(t)
        return out

    def decode(self, va):
        if va in self.cache: return self.cache[va]
        if not self.img.code(va): return None
        i = self.img.decode(va)
        self.cache[va] = r = None if i.is_invalid else i
        return r


HEAD = '#include "guest_code.h"\n'

if __name__ == "__main__":
    ap = argparse.ArgumentParser(); ap.add_argument("exe"); ap.add_argument("analysis"); ap.add_argument("out")
    ap.add_argument("--only"); ap.add_argument("--plain", action="store_true", help="only translated code, without NATIVE"); ap.add_argument("--span", type=lambda x: int(x, 0), default=0x6000, help="bytes of guest code per file"); o = ap.parse_args()
    em = Emitter(o.exe, o.analysis); em.native = not o.plain; os.makedirs(o.out, exist_ok=True)
    em.live = Liveness(em, em.blocks); em.flagged = em.flags()
    todo = sorted(int(x, 16) for x in o.only.split(",")) if o.only else sorted(em.funcs)
    # Files cover fixed address ranges and declare only what they call, so a small change rebuilds few files.
    shards, total, keep = collections.defaultdict(list), 0, set()
    def put(name, text):
        p = os.path.join(o.out, name); keep.add(name)
        if not (os.path.exists(p) and open(p).read() == text): open(p, "w").write(text); return 1
        return 0
    for va in todo: shards[va // o.span].append(va)
    changed = k = 0
    for n, vas in sorted(shards.items()):
        em.refs = set(vas); texts = [Fn(em, va).body().text() for va in vas]
        text = HEAD + ('#include "native.h"\n' if em.native and NATIVE & set(vas) else "") + "".join("void f_%x(CPU);\n" % v for v in sorted(em.refs)) + "\n" + "\n".join(texts)
        total += len(text); k += 1; changed += put("code_%06x.cpp" % (n * o.span), text)
    changed += put("table.cpp", '#include "guest_code.h"\n' + "".join("void f_%x(CPU);\n" % v for v in todo) + "extern const GuestEntry g_functions[] = {\n" + "".join("{0x%xu,(GuestFn)f_%x},\n" % (v, v) for v in todo) + "};\nextern const u32 g_function_count = %d;\n" % len(todo))
    img = em.img; dll = MOD.replace("\\", "/") + "/ovl.dll"; slots = [s for s in json.load(open(o.analysis)).get("slots", [])]
    if not o.only: changed += put("module.cpp", '#include "guest.h"\nstruct ModSlot { u32 at, value; };\nextern const u32 g_module_size = %du, g_patch_hash = 0x%xu, g_module_slot_count = %du;\nextern const ModSlot g_module_slots[] = {%s};\n' % (os.path.getsize(dll) if img.module else 0, img.hash, len(slots), "".join("{0x%xu,0x%xu}," % tuple(s) for s in slots) or "{0,0}") +
        'asm(".section .rodata\\n.globl g_module\\n.balign 16\\ng_module:\\n%s\\n.text");\n// %s\n' % ('.incbin \\"build/mod/ovl.dll\\"' if img.module else ".long 0", __import__("hashlib").sha1(open(dll, "rb").read()).hexdigest() if img.module else ""))
    for f in os.listdir(o.out):
        if (f.startswith("code_") or f == "functions.h") and f not in keep: os.remove(os.path.join(o.out, f))
    print("files changed: %d" % changed)
    bad = sum(len(v) for v in em.unsupported.values())
    print("functions %d, shards %d, %.1f MB C++, unsupported sites %d" % (len(todo), k, total / 1e6, bad))
    for (n, w), v in sorted(em.unsupported.items(), key=lambda x: -len(x[1])): print("  %-10s %-10s %5d  e.g. %s" % (n, w, len(v), ", ".join(hex(a) for a in v[:4])))
