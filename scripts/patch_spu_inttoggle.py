"""Lifted WWS job modules: the "enable / disable interrupts" jumps go straight to the next instruction.

    python scripts/patch_spu_inttoggle.py [--undo] [--dry-run] [module glob, default jobmod_*]

The SPU has no instruction to turn interrupts on or off: the compiler emits
        brsl $rN, .+4 ;  ai $rN, $rN, 8 ;  bie $rN (or bid $rN)
i.e. an indirect branch to the very next instruction, with the enable bit in the branch. The lifter emits the branch as a
jump through the resolver:
        ctx->int_enable = 1; ctx->pc = ctx->gpr[N]._u32[0]; g_spu_trampoline_fn = spu_indirect_branch; return;
so every critical section of a job (the atomic updates of renderablejob: a chunk of the command pool, a job's end...)
costs two returns to the caller's drain loop, each with a lookup of the target (spu_drain_call, spu_indirect_branch,
spu_lifted_lookup: 9 ms of lane time a frame on the heavy shot of Interstate, 2026-12-08). This script puts in front of
that line a test of the register against the address of the next instruction T and, when it is T, the same transfer every
other fall-through of the lifted code uses:
        if (ctx->gpr[N]._u32[0] == 0xT && !ctx->irq_saved) { ctx->int_enable = 1; SPU_DIRECT(ctx, 0xT, <module>_spu_func_T); }
(SPU_DIRECT publishes pc, lets a pending event be taken first, and tail-calls). Any other register value takes the old
line, and so does a branch taken while an interrupt handler is running (irq_saved: the resolver is what recognises the
handler's return and puts the registers back). T comes from the label / function header right before the branch; a site whose T has no lifted function is left
alone. Idempotent (a marker comment per site); --undo removes the inserted lines.
The module sources are LIFTED code: REDO THIS SCRIPT after any job module regeneration (docs/spu.md).
"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'port', 'spu')
MARK = '/* spu inttoggle (scripts/patch_spu_inttoggle.py) */'
RE_HEAD = re.compile(r'^(?:static )?void (\w+_spu_func_)([0-9A-Fa-f]{8})(?:_lifted|_fused)?\(spu_context\* ctx\) \{$')
RE_LOC = re.compile(r'^loc_([0-9A-Fa-f]{8}):$')
RE_EVT = re.compile(r'^\s*if \(ctx->int_enable && \(ctx->event_status & ctx->event_mask\)\) \{ ctx->pc = 0x([0-9A-Fa-f]+);')
RE_TOG = re.compile(r'^(\s*)ctx->int_enable = ([01]); ctx->pc = ctx->gpr\[(\d+)\]\._u32\[0\]; g_spu_trampoline_fn = spu_indirect_branch; return;$')
RE_AI8 = re.compile(r'^\s*ctx->gpr\[(\d+)\] = spu_ai\(ctx->gpr\[(\d+)\], 8\);$')


def patch(text, undo):
    nl = '\r\n' if '\r\n' in text else '\n'
    lines = text.split(nl)
    if undo:
        out = [l for l in lines if MARK not in l]
        return nl.join(out), len(lines) - len(out), 0
    defined = set()
    prefix = None
    for l in lines:
        m = RE_HEAD.match(l)
        if m:
            prefix = m.group(1)
            defined.add(int(m.group(2), 16))
    out, done, skipped = [], 0, 0
    for i, l in enumerate(lines):
        m = RE_TOG.match(l)
        if m and not (out and MARK in out[-1]):
            reg = m.group(3)
            p1 = lines[i - 1] if i >= 1 else ''
            p2 = lines[i - 2] if i >= 2 else ''
            at = None                                   # the address of the branch instruction
            h1, h2 = RE_HEAD.match(p1), RE_HEAD.match(p2)
            if h1:
                at = int(h1.group(2), 16)
            elif RE_LOC.match(p1):
                at = int(RE_LOC.match(p1).group(1), 16)
            elif RE_EVT.match(p1) and RE_LOC.match(p2):
                at = int(RE_LOC.match(p2).group(1), 16)
            elif RE_AI8.match(p1) and h2 and RE_AI8.match(p1).group(1) == reg == RE_AI8.match(p1).group(2):
                at = int(h2.group(2), 16) + 4
            if at is not None and (at + 4) in defined and prefix:
                t = at + 4
                out.append('%sif (ctx->gpr[%s]._u32[0] == 0x%X && !ctx->irq_saved) { ctx->int_enable = %s; SPU_DIRECT(ctx, 0x%X, %s%08X); } %s'
                           % (m.group(1), reg, t, m.group(2), t, prefix, t, MARK))
                done += 1
            else:
                skipped += 1
        out.append(l)
    return nl.join(out), done, skipped


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    undo, dry = '--undo' in sys.argv, '--dry-run' in sys.argv
    pat = args[0] if args else 'jobmod_*'
    tot = 0
    for path in sorted(glob.glob(os.path.join(ROOT, pat, 'spu_recomp.c'))):
        with open(path, 'r', encoding='latin-1', newline='') as f:
            text = f.read()
        new, done, skipped = patch(text, undo)
        name = os.path.basename(os.path.dirname(path))
        if done or skipped:
            print('%s: %s %d%s' % (name, 'removed' if undo else 'patched', done, (', left alone %d' % skipped) if skipped else ''))
        tot += done
        if new != text and not dry:
            with open(path, 'w', encoding='latin-1', newline='') as f:
                f.write(new)
    print('%d sites %s%s' % (tot, 'removed' if undo else 'patched', ' (dry run)' if dry else ''))


if __name__ == '__main__':
    main()
