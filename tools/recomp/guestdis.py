"""Disassemble guest code from the user's executable. usage: guestdis.py <exe> <analysis.json> <va> [count]"""
import sys
from iced_x86 import Formatter, FormatterSyntax
from emit import Emitter
em = Emitter(sys.argv[1], sys.argv[2]); f = Formatter(FormatterSyntax.INTEL); a = int(sys.argv[3], 16)
for _ in range(int(sys.argv[4]) if len(sys.argv) > 4 else 40):
    i = em.decode(a)
    if i is None: print("%x ??" % a); break
    print("%s%x  %s" % ("*" if a in em.funcs else "L" if a in em.leaders else " ", a, f.format(i))); a += i.len
