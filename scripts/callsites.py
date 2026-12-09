"""callsites.py <phase_prof --by-rva output> <exe> <ms of the symbol>: which samples of a function sit right after an indirect
call through a COM vtable (the return address = time spent inside the callee), by vtable offset."""
import re
import subprocess
import sys
from collections import defaultdict

OBJ = 'C:/Program Files/LLVM/bin/llvm-objdump.exe'
rows = []
for line in open(sys.argv[1]):
    m = re.match(r'\s+([0-9A-F]{8})\s+(\d+)\s', line)
    if m:
        rows.append((int(m.group(1), 16), int(m.group(2))))
total = sum(n for _, n in rows)
ms = float(sys.argv[3])
by = defaultdict(int)
other = 0
for rva, n in rows:
    a = 0x140000000 + rva
    out = subprocess.run([OBJ, '-d', '--no-show-raw-insn', '--start-address=0x%x' % (a - 7), '--stop-address=0x%x' % a, sys.argv[2]],
                         capture_output=True, text=True).stdout
    hit = None
    for back in (2, 3, 6, 7, 5):
        o = subprocess.run([OBJ, '-d', '--no-show-raw-insn', '--start-address=0x%x' % (a - back), '--stop-address=0x%x' % a, sys.argv[2]],
                           capture_output=True, text=True).stdout
        mm = re.search(r'callq\s+(\S+)\s*$', o.strip().splitlines()[-1]) if o.strip() else None
        if mm and o.strip().splitlines()[-1].strip().startswith('%x:' % (a - back)):
            hit = mm.group(1)
            break
    if hit:
        by[hit] += n
    else:
        other += n
print('%d samples, %.2f ms' % (total, ms))
for k, n in sorted(by.items(), key=lambda kv: -kv[1]):
    print('  %-28s %5d  %5.1f %%  %5.2f ms' % (k, n, 100.0 * n / total, ms * n / total))
print('  %-28s %5d  %5.1f %%  %5.2f ms' % ('(not after a call)', other, 100.0 * other / total, ms * other / total))
