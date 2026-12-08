"""Print one lifted guest function in a compact form, to read what it does.

    python func_text.py <address hex> [--title BCES00484_106] [--max 400]

Finds `void func_<ADDR>(ppu_context* ctx)` in work/<title>/recomp/*.cpp and prints its body with the lifter's noise
removed: `ctx->gpr[n]` -> `rN`, callee-save copies, carry updates of plain additions, DRAIN_TRAMPOLINE, sign casts.
The condition-register lines are kept (shortened) because the branches read them.
"""
import argparse, glob, os, re

ap = argparse.ArgumentParser()
ap.add_argument('addr'); ap.add_argument('--title', default='BCES00484_106'); ap.add_argument('--max', type=int, default=400)
a = ap.parse_args()
here = os.path.dirname(os.path.abspath(__file__))
name = b'void func_%08X(ppu_context* ctx) {' % int(a.addr, 16)
for path in sorted(glob.glob(os.path.join(here, '..', 'work', a.title, 'recomp', 'ppu_recomp_*.cpp'))):
    data = open(path, 'rb').read()
    i = data.find(name)
    if i < 0: continue
    j = min(k for k in (data.find(b'\n}\n', i), data.find(b'\n}\r\n', i), len(data)) if k >= 0)
    body = data[i:j + 2].decode('latin-1').replace('\r', '').split('\n')
    out = []
    for l in body:
        l = l.strip()
        if not l or 'PPU_MM_SNAP' in l or '_cs_' in l or 'PORT_HOOK' in l: continue
        l = re.sub(r'ctx->gpr\[(\d+)\]', r'r\1', l)
        l = l.replace('DRAIN_TRAMPOLINE(ctx);', '').replace('(int64_t)(int32_t)', '').replace('(uint64_t)(int64_t)', '')
        m = re.match(r'\{ uint64_t _a = (r\d+); uint64_t _r = _a \+ \((-?\w+)\); (r\d+) = _r; .*\}$', l)
        if m: l = '%s = %s + %s;' % (m.group(3), m.group(1), m.group(2))
        m = re.match(r'\{ (u?int64_t) a = (.+?); u?int64_t b = (.+?); uint32_t cr_val = .*ctx->cr = \(ctx->cr & ~\(0xFu << (\d+)\)\).*$', l)
        if m: l = 'cmp%s cr%d: %s ? %s' % ('' if m.group(1) == 'int64_t' else 'l', 7 - int(m.group(4)) // 4, m.group(2), m.group(3))
        l = re.sub(r'if \(\(\(ctx->cr >> (\d+)\) & 1\)\)', lambda k: 'if (%s)' % ('lt gt eq so'.split()[3 - int(k.group(1)) % 4] + ' cr%d' % (7 - int(k.group(1)) // 4)), l)
        l = re.sub(r'if \(\(!\(\(ctx->cr >> (\d+)\) & 1\)\)\)', lambda k: 'if (!%s)' % ('lt gt eq so'.split()[3 - int(k.group(1)) % 4] + ' cr%d' % (7 - int(k.group(1)) // 4)), l)
        l = re.sub(r'ctx->lr = 0x([0-9A-F]+); (func_[0-9A-F]+)\(ctx\);', r'call \2  [ret \1]', l)
        l = re.sub(r'ctx->lr = 0x([0-9A-F]+); if \(1\) \{ ps3_indirect_call\(ctx\);\s*\}', r'call *ctr  [ret \1]', l)
        out.append(l[:200])
    print('%s (%s, %d lines)' % (name.decode()[5:18], os.path.basename(path), len(out)))
    for l in out[:a.max]: print(('' if l.startswith('loc_') else '    ') + l)
    break
else:
    print('not found')
