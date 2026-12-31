"""Look for stubs of the module that emit.py has to know about. Run after a change of the mod: every line it prints needs an entry in
SKIPS (the stub drops its return address and leaves the calling function) or ALT_RET (it changes the return address) of analyze.py."""
import os, sys; ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."); os.chdir(ROOT); sys.path.insert(0, "tools/recomp")
from analyze import ALT_RET, MODULE
from emit import Emitter
from iced_x86 import FlowControl as F, Mnemonic as M, OpKind, Register as R
em = Emitter("GAME/Dynasty Warriors 6/DW6_WIN.exe", "build/analysis.json"); sym = {int(l.split()[0], 16): l.split()[2] for l in open("build/mod/ovl.sym")}

def callee(a):                                              # bytes that a function takes off the stack
    for _ in range(4000):
        i = em.decode(a)
        if i is None: return 0
        if i.flow_control == F.RETURN: return i.immediate(0) if i.op_count else 0
        a = i.near_branch_target if i.flow_control == F.UNCONDITIONAL_BRANCH else a + i.len
    return 0

def walk(t):
    work, seen, out = [(t, 0)], set(), set()
    while work:
        a, d = work.pop()                                   # d: bytes above the return address
        while a not in seen:
            seen.add(a); i = em.decode(a)
            if i is None: break
            m, fc = i.mnemonic, i.flow_control; own = i.op_count and i.op_kind(0) == OpKind.MEMORY and i.memory_base == R.ESP and i.memory_index == R.NONE and i.memory_displacement == d
            if own and m not in (M.PUSH, M.CMP, M.TEST) and fc == F.NEXT: out.add("changes its return address")
            if m == M.PUSH: d += 4
            elif m == M.POP: d -= 4
            elif m == M.PUSHAD: d += 32
            elif m == M.POPAD: d -= 32
            elif m == M.PUSHFD: d += 4
            elif m == M.POPFD: d -= 4
            elif m in (M.ADD, M.SUB) and i.op_kind(0) == OpKind.REGISTER and i.op0_register == R.ESP and i.op_kind(1) != OpKind.REGISTER:
                v = i.immediate(1) & 0xFFFFFFFF; v -= (v >> 31) << 32; d += v if m == M.SUB else -v
            if d < 0: out.add("drops its return address"); break
            if fc == F.CONDITIONAL_BRANCH: work.append((i.near_branch_target, d))
            elif fc == F.UNCONDITIONAL_BRANCH:
                if i.near_branch_target < MODULE: break
                a = i.near_branch_target; continue
            elif fc == F.CALL: d -= callee(i.near_branch_target)
            elif fc not in (F.NEXT, F.INDIRECT_CALL) or m == M.INT3: break
            a += i.len
    return out

n = bad = 0
for f in sorted(em.funcs):
    if f >= MODULE: break
    for b in em.blocks(f).values():
        for i in b:
            if i.flow_control != F.CALL or i.near_branch_target < MODULE: continue
            t = i.near_branch_target; n += 1; w = {x for x in walk(t) if not (x.startswith("drops") and t in em.skips or x.startswith("changes") and i.ip in ALT_RET)}
            if w: bad += 1; print("%x calls %s (%x), which %s" % (i.ip, sym.get(t, "?"), t, " and ".join(sorted(w))))
print("%d calls into the module, %d to look at" % (n, bad))
