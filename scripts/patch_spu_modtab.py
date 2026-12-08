"""Lifted WWS job modules: computed branches into the module's own code go through the module's own address table.

    python scripts/patch_spu_modtab.py [--undo] [--dry-run] [module glob, default jobmod_*]

A job module is position-independent code: many of its calls are "bisl $rN" on an address read from a table (virtual
calls, the stage functions of pvsjob), and every switch is a "bi $rN". The lifter resolves both at run time:
        ... ctx->host_depth++; spu_indirect_branch(ctx); spu_drain_call(ctx, 0xRET); ...           (bisl)
        ctx->pc = ctx->gpr[N]._u32[0]; g_spu_trampoline_fn = spu_indirect_branch; return;         (bi)
i.e. a thread-local cache lookup keyed by eight fields for each, and for a jump a return to the caller's drain loop
(spu_drain_call, a setjmp function) first: spu_lifted_lookup + spu_drain_call + spu_indirect_branch were 9.3 ms of lane
time a frame in renderablejob on the heavy shot of Interstate (2026-12-09).
This script adds to each module source a table  <module>_mt[(addr - LO) >> 2] = lifted function starting at addr  (from
the module's own spu_function_table), and
  - replaces the bisl's  spu_indirect_branch(ctx)  with  SPU_MT_CALL(ctx, <module>_mt, LO, N),
  - puts  SPU_MT_JUMP(ctx, ctx->gpr[N]._u32[0], <module>_mt, LO, N);  in front of each jump line
(toolkit patch #143, runtime/spu/spu_context.h: what the macros refuse, and the switch SPU_MODTAB=0). The interrupt
toggles (scripts/patch_spu_inttoggle.py) are other lines and stay as they are.
Idempotent; --undo puts the source back. The module sources are LIFTED code: REDO THIS SCRIPT after any job module
regeneration, after patch_spu_native.py (docs/spu.md).
"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'port', 'spu')
MARK = '/* spu modtab (scripts/patch_spu_modtab.py) */'
BEGIN = '/* spu modtab BEGIN (scripts/patch_spu_modtab.py) */'
END = '/* spu modtab END */'
RE_ENT = re.compile(r'^\s*\{ 0x([0-9A-Fa-f]{8})u, (\w+_spu_func_[0-9A-Fa-f]{8}), "\w+" \},$')
RE_JUMP = re.compile(r'^(\s*)ctx->pc = ctx->gpr\[(\d+)\]\._u32\[0\]; g_spu_trampoline_fn = spu_indirect_branch; return;$')
CALL_OLD = 'ctx->host_depth++; spu_indirect_branch(ctx); spu_drain_call('
RE_CALL_NEW = re.compile(r'ctx->host_depth\+\+; SPU_MT_CALL\(ctx, \w+_mt, 0x[0-9A-F]+u, \d+u\); spu_drain_call\(')


def undo(lines):
    out, skip, n = [], False, 0
    for l in lines:
        if l == BEGIN:
            skip = True
            continue
        if skip:
            if l == END:
                skip = False
            continue
        if MARK in l:
            n += 1
            continue
        l2, k = RE_CALL_NEW.subn(CALL_OLD, l)
        n += k
        out.append(l2)
    return out, n


def patch(text, do_undo):
    nl = '\r\n' if '\r\n' in text else '\n'
    lines, _ = undo(text.split(nl))                 # always start from the unpatched text
    if do_undo:
        return nl.join(lines), 0, 0
    ents = []
    for l in lines:
        m = RE_ENT.match(l)
        if m:
            ents.append((int(m.group(1), 16), m.group(2)))
    ents = [(a, f) for a, f in ents if not (a & 3)]
    if not ents:
        return nl.join(lines), 0, 0
    lo = min(a for a, _ in ents)
    n = ((max(a for a, _ in ents) - lo) >> 2) + 1
    tab = ents[0][1].rsplit('_spu_func_', 1)[0] + '_mt'
    args = '%s, 0x%Xu, %du' % (tab, lo, n)
    block = [BEGIN, 'static const spu_mt_fn %s[%d] = {' % (tab, n)]
    block += ['    [0x%X] = %s,' % ((a - lo) >> 2, f) for a, f in sorted(set(ents))]
    block += ['};', END]
    out, calls, jumps, placed = [], 0, 0, False
    last_inc = max(i for i, l in enumerate(lines) if l.startswith('#include'))
    for i, l in enumerate(lines):
        m = RE_JUMP.match(l)
        if m:
            out.append('%sSPU_MT_JUMP(ctx, ctx->gpr[%s]._u32[0], %s); %s' % (m.group(1), m.group(2), args, MARK))
            jumps += 1
        k = l.count(CALL_OLD)
        if k:
            l = l.replace(CALL_OLD, 'ctx->host_depth++; SPU_MT_CALL(ctx, %s); spu_drain_call(' % args)
            calls += k
        out.append(l)
        if i == last_inc and not placed:
            out += block
            placed = True
    return nl.join(out), calls, jumps


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    do_undo, dry = '--undo' in sys.argv, '--dry-run' in sys.argv
    pat = args[0] if args else 'jobmod_*'
    tc = tj = changed = 0
    for path in sorted(glob.glob(os.path.join(ROOT, pat, 'spu_recomp.c'))):
        with open(path, 'r', encoding='latin-1', newline='') as f:
            text = f.read()
        new, calls, jumps = patch(text, do_undo)
        name = os.path.basename(os.path.dirname(path))
        if not do_undo:
            print('%s: %d calls, %d jumps' % (name, calls, jumps))
        tc += calls
        tj += jumps
        if new != text:
            changed += 1
            if not dry:
                with open(path, 'w', encoding='latin-1', newline='') as f:
                    f.write(new)
    print('%d files %s%s: %d calls, %d jumps' % (changed, 'restored' if do_undo else 'patched', ' (dry run)' if dry else '', tc, tj))


if __name__ == '__main__':
    main()
