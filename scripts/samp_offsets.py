"""Where inside a function the PS3_SAMPLE samples land (offset histogram), to find the instruction that holds the time.

    python scripts/samp_offsets.py <rvas file> <linker map> <symbol> [<symbol> ...]

Skid puts the samples on the instruction AFTER the slow one: disassemble the exe around the hot offsets with
llvm-objdump -d --start-address=<VA> (VA = map address of the symbol + offset). 2026-11-29: found the watch-list walk
and the two MFENCEs in spu_coh_notify_write / ppu_resv_break_line (toolkit patch #80).
"""
import sys, bisect, re
from collections import Counter
rvas, mp, fns = sys.argv[1], sys.argv[2], sys.argv[3:]
base = 0x140000000; syms = []; pub = False
for line in open(mp, "r", encoding="latin-1"):
    if "Preferred load address is" in line: base = int(line.split()[-1], 16)
    if "Publics by Value" in line: pub = True; continue
    if not pub: continue
    p = line.split()
    if len(p) < 3 or ":" not in p[0]: continue
    try: va = int(p[2], 16)
    except ValueError: continue
    if va >= base: syms.append((va - base, p[1]))
syms.sort(); rv = [s[0] for s in syms]; nm = [s[1] for s in syms]
c = Counter()
for line in open(rvas):
    line = line.strip()
    if not line or line.startswith("#"): continue
    r = int(line.split()[0], 16)
    if r == 0 or (r & 0xFFFFFF00) == 0xFFFFFF00: continue
    i = bisect.bisect_right(rv, r) - 1
    if i >= 0 and nm[i] in fns: c[(nm[i], r - rv[i])] += 1
for k, v in sorted(c.items(), key=lambda x: (x[0][0], x[0][1])): print("%-28s +0x%04X %5d" % (k[0], k[1], v))
