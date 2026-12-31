"""Which SSE registers matter where: whole-program liveness, so that emit.py moves only those through struct Cpu.

Every register has three parts that live separately: 1 = bits 0-31, 2 = bits 32-63, 4 = bits 64-127 (masks are part << 3*n).
A use that is missed breaks the game, a definition that is missed only costs speed: unknown instructions use everything.
"""
import struct
from iced_x86 import FlowControl, Mnemonic as M, OpKind, Register as R

CRT, END, MODULE = 0x6AB000, 0x6E3000, 0xC00000        # the C library was linked behind the game's own code
MN = {v: k for k, v in vars(M).items() if isinstance(v, int)}
LOAD_ALL = {M.MOVAPS, M.MOVUPS, M.MOVAPD, M.MOVUPD, M.MOVDQA, M.MOVDQU}
XOR = {M.XORPS, M.XORPD, M.PXOR}
LOGIC = {M.ANDPS, M.ANDPD, M.PAND, M.ORPS, M.ORPD, M.POR, M.ANDNPS, M.ANDNPD, M.PANDN} | XOR


def xmm(i, k): return i.op_register(k) - R.XMM0 if i.op_kind(k) == OpKind.REGISTER and R.XMM0 <= i.op_register(k) <= R.XMM7 else -1


def flow(i):
    """(parts used in any case, ((parts written, parts they are made from), ...)) of one instruction."""
    n = i.op_count
    if not n: return 0, ()
    d, s = xmm(i, 0), xmm(i, 1) if n > 1 else -1
    if d < 0 and s < 0: return 0, ()
    D = lambda p: p << 3 * d if d >= 0 else 0
    S = lambda p: p << 3 * s if s >= 0 else 0
    each = lambda ps, own=True: (0, tuple((D(p), S(p) | (D(p) if own else 0)) for p in ps))
    m, nm = i.mnemonic, MN[i.mnemonic]; low = {"SS": 1, "SD": 3}.get(nm[-2:]); lanes = (1, 2, 4) if nm.endswith("PS") else (3, 4)
    if d < 0:                                               # stores, moves to general registers
        if m in (M.MOVSS, M.MOVSD): return S(low), ()
        if m in (M.MOVQ, M.MOVLPD, M.MOVLPS, M.CVTTSD2SI, M.CVTSD2SI): return S(3), ()
        if m in (M.MOVD, M.CVTTSS2SI, M.CVTSS2SI): return S(1), ()
        if m in (M.MOVHPD, M.MOVHPS): return S(4), ()
        return S(7), ()
    if m in (M.COMISS, M.UCOMISS): return D(1) | S(1), ()
    if m in (M.COMISD, M.UCOMISD): return D(3) | S(3), ()
    if m in (M.MOVSS, M.MOVSD): return (0, ((D(low), S(low)),)) if s >= 0 else (0, ((D(7), 0),))
    if m in LOAD_ALL: return each((1, 2, 4), False)
    if m == M.MOVQ: return 0, ((D(1), S(1)), (D(2), S(2)), (D(4), 0))
    if m == M.MOVD: return 0, ((D(7), 0),)
    if m in (M.MOVLPD, M.MOVLPS): return 0, ((D(3), 0),)
    if m in (M.MOVHPD, M.MOVHPS): return 0, ((D(4), 0),)
    if m == M.MOVHLPS: return 0, ((D(3), S(4)),)
    if m == M.MOVLHPS: return 0, ((D(4), S(3)),)
    if m in XOR and d == s: return 0, ((D(7), 0),)
    if m in LOGIC: return each((1, 2, 4))
    if m == M.CVTSS2SD: return 0, ((D(3), S(1)),)
    if m == M.CVTSD2SS: return 0, ((D(1), S(3)),)
    if m == M.CVTPS2PD or m == M.CVTDQ2PD: return 0, ((D(3), S(1)), (D(4), S(2)))
    if m == M.CVTPD2PS: return 0, ((D(1), S(3)), (D(2), S(4)), (D(4), 0))
    if m == M.CVTDQ2PS: return each((1, 2, 4), False)
    if m == M.CVTSI2SS: return 0, ((D(1), 0),)
    if m == M.CVTSI2SD: return 0, ((D(3), 0),)
    if m == M.UNPCKLPS: return 0, ((D(1), D(1)), (D(2), S(1)), (D(4), D(2) | S(2)))
    if m == M.UNPCKLPD: return 0, ((D(1), D(1)), (D(2), D(2)), (D(4), S(3)))
    if m in (M.UNPCKHPS, M.UNPCKHPD): return 0, ((D(7), D(4) | S(4)),)
    if m == M.PSHUFD: return 0, ((D(7), S(7)),)
    op = nm[:-2]
    if op in ("ADD", "SUB", "MUL", "DIV", "MIN", "MAX", "CMP"): return each((low,)) if low else each(lanes)
    if op == "SQRT": return each((low,), False) if low else each(lanes, False)
    return 0, ((D(7), D(7) | S(7)),)                        # anything else: the whole result needs the whole input


def whole(m): return m & (m & 0o11111111) * 7            # a register whose lowest part is not wanted carries no argument or result


class Liveness:
    """entry[f]: parts f may read before writing; exit[f]: parts somebody may read after f returns; after[f, ip]: parts live behind a call."""
    def __init__(self, em, walk):
        funcs = sorted(em.funcs); self.after = {}; img = em.img; words = struct.unpack("<%dI" % (len(img.mem) // 4), img.mem[:len(img.mem) & ~3])
        direct = set(); code = {}
        # Only the game's own pointers make a function follow the standard convention: the module knows addresses of functions that
        # do not, and calls them from assembler (emit.py stores every register the caller wrote).
        a0, a1 = END - img.base >> 2, MODULE - img.base >> 2; taken = em.funcs & (set(words[a0:a1]) | {v for v in words if v >= MODULE}); named = em.funcs & set(words[a1:])
        for f in funcs:
            bl = {}
            for a, blk in walk(f).items():
                ev = []                                     # backwards: ("ud", use, def, transfers) or ("call", ip, target or 0 or None) or ("ret",)
                if blk:
                    last = blk[-1]; nxt = last.ip + last.len; fc = last.flow_control; out = []
                    def leave(t): out.append(t) if t in bl0 else tails.append(t)
                    bl0, tails = walk(f), []
                    if last.ip in em.alt: leave(em.alt[last.ip])
                    if fc == FlowControl.CONDITIONAL_BRANCH: leave(last.near_branch_target); leave(nxt)
                    elif fc == FlowControl.UNCONDITIONAL_BRANCH: leave(last.near_branch_target)
                    elif fc == FlowControl.INDIRECT_BRANCH:
                        ts = em.tables.get(last.ip)
                        if ts: [leave(t) for t in set(ts)]
                        else: tails.append(0)
                    elif fc == FlowControl.RETURN: ev.append(("ret",))
                    elif fc in (FlowControl.NEXT, FlowControl.CALL, FlowControl.INDIRECT_CALL) and last.mnemonic != M.INT3: leave(nxt)
                    for i in reversed(blk):
                        c = i.flow_control
                        if c == FlowControl.CALL: ev.append(("call", i.ip, i.near_branch_target)); direct.add(i.near_branch_target)
                        elif c == FlowControl.INDIRECT_CALL: ev.append(("call", i.ip, 0))
                        else:
                            u, tr = flow(i); d = 0
                            for w, _ in tr: d |= w
                            if u or d: ev.append(("ud", u, d, tr))
                            for k in range(i.op_count):
                                if i.op_kind(k) in (OpKind.IMMEDIATE32, OpKind.IMMEDIATE8TO32):
                                    v = i.immediate(k) & 0xFFFFFFFF
                                    if v in em.funcs: (taken if f < MODULE or v >= MODULE else named).add(v)
                    direct.update(tails); bl[a] = (tuple(ev), tuple(out), tuple(tails))
                else: bl[a] = ((), (), ())
            code[f] = bl
        taken |= em.funcs - direct; self.entry = entry = dict.fromkeys(funcs, 0); self.exit = ext = dict.fromkeys(funcs, 0);
        live = {f: dict.fromkeys(code[f], 0) for f in funcs}; callers = {}
        for f in funcs:
            for ev, _, tails in code[f].values():
                for e in ev:
                    if e[0] == "call": callers.setdefault(e[2], set()).add(f)
                for t in tails: callers.setdefault(t, set()).add(f)
        todo, queued = list(funcs), set(funcs)
        def grow(g, m):                                     # parts live behind some call of g
            m = m & ~mod[g] if g in taken else m & ~mod.get(g, 0) | whole(m & mod.get(g, 0))
            if g in ext and m & ~ext[g]:
                ext[g] |= m
                if g not in queued: queued.add(g); todo.append(g)
        # mod[f]: parts f or anything it calls may write. Calls through pointers do not count: the linker's
        # register allocation keeps values across functions whose error paths alone reach one. Such a value waits in Cpu, where nobody else writes it.
        mod = {f: 0 for f in funcs}; work = list(funcs)
        for f in funcs:
            for ev, _, tails in code[f].values():
                for e in ev: mod[f] |= e[2] if e[0] == "ud" else 0
        for _ in range(1):                                  # results in xmm1-7 come from the callee itself or from what it calls directly
            up = {}
            for g in funcs:
                for f in callers.get(g, ()): up[f] = up.get(f, 0) | mod[g]
            for f, m in up.items(): mod[f] |= m
        while work:
            g = work.pop()
            for f in callers.get(g, ()):
                if mod[g] & 7 & ~mod[f]: mod[f] |= mod[g] & 7; work.append(f)
        self.mod = mod; self.rounds = self.odd = 0
        while todo:
            f = todo.pop(); queued.discard(f); self.rounds += 1; lv, bl = live[f], code[f]; again = True; order = sorted(bl, reverse=True)
            while again:
                again = False
                for a in order:
                    ev, out, tails = bl[a]; m = 0
                    for t in out: m |= lv[t]
                    for t in tails:
                        if t: m |= entry.get(t, 0) | ext[f] & mod[f] & ~mod.get(t, 0); grow(t, ext[f])
                    for e in ev:
                        if e[0] == "ud":
                            o = m & ~e[2] | e[1]
                            for w, u in e[3]:
                                if m & w: o |= u
                            m = o
                        elif e[0] == "ret": m |= ext[f] & mod[f]
                        elif f < CRT <= e[2] < END: self.after[f, e[1]] = m; m |= entry[e[2]]   # the C library returns nothing in SSE registers; some calls preserve them
                        elif e[2] in em.skips and f < MODULE: m |= ext[f]; self.after[f, e[1]] = m; grow(e[2], m); m = entry[e[2]] | m & ~mod[e[2]]   # may return for f
                        elif e[2]: self.after[f, e[1]] = m; grow(e[2], m); m = entry[e[2]] | m & ~mod[e[2]]
                        elif f >= MODULE and m:         # assembler of the module that reads a result of a function it calls by address
                            self.after[f, e[1]] = m; self.odd += 1; [grow(g, m) for g in named]; m = 0
                        else: self.odd += m != 0; m = 0     # through a pointer: the standard convention has no SSE arguments, results or preserved registers
                    if m != lv[a]: lv[a] = m; again = True
            if f in taken: lv[f] = 0                        # its address is used somewhere, so it follows the standard convention too
            up = whole(lv.get(f, 0))
            if up & ~entry[f]:
                entry[f] = up
                for h in callers.get(f, ()):
                    if h not in queued: queued.add(h); todo.append(h)
        self.taken = taken
