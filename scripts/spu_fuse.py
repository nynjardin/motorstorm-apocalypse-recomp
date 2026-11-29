"""Fuse a region of lifted SPU fragments into ONE C function with the registers in locals (PORT_SPU_NATIVE kernel by construction).

    python scripts/spu_fuse.py <spu_recomp.c> <entry address e.g. 0000A4C0> [--out fused.inc] [--name nk_fused_X] [--list]

A lifted SPU function is cut at every basic-block boundary into fragments (`void ..._spu_func_0000A5A0(spu_context* ctx)`) that jump to
each other through SPU_DIRECT (a tail call after ~15 host instructions of checks), and whose registers all live in `ctx->gpr[]`, an
array clang cannot keep in host registers (the LS stores may alias it). This script follows the SPU_DIRECT targets from the entry
(the region = the fragments reachable by SPU_DIRECT only; a region that calls out through spu_drain_call is refused), and emits

    static void <name>(spu_context* ctx)   with   u128 R[128]  loaded from ctx->gpr[] for every register the region mentions,
                                                   every SPU_DIRECT(..., 0xADDR, ...) = goto L_ADDR,
                                                   every SPU_RET = write back EVERY register the region assigns, then the same return.

Same operations in the same order with the same helpers (spu_fm, spu_ls_read128 ...): the result is the lifted function's, bit for bit,
for the registers (all written ones are stored back, none assumed dead) and the LS. What differs: no interrupt check between fragments
(the wrapper runs the lifted function when an event is pending at entry) and no `ctx->steps` / stack-reset-hint test of SPU_DIRECT.
"""
import re
import sys


def parse(path):
    return parse_text(open(path, 'r', encoding='latin-1', newline='').read())


FORBIDDEN = re.compile(r'spu_wrch\(|spu_rdch\(|spu_stop\(|spu_drain_call|spu_indirect_branch|spu_link\(|spu_img_restore|host_depth|image_id|stop_code|ctx->status')


def parse_text(text):
    funcs = {}
    for m in re.finditer(r'^(?:static )?void (\w+)_spu_func_([0-9A-F]{8})(_lifted)?\(spu_context\* ctx\) \{\n', text, re.M):
        end = text.find('\n}\n', m.end()) + 3
        funcs[m.group(2)] = (m.group(1), text[m.end():end - 3])
    return funcs


def region(funcs, entry):
    todo, seen = [entry], []
    while todo:
        a = todo.pop()
        if a in seen:
            continue
        if a not in funcs:
            raise SystemExit('function %s not found' % a)
        seen.append(a)
        body = funcs[a][1]
        bad = FORBIDDEN.search(body)
        if bad:
            raise SystemExit('fragment %s uses %r: not a pure compute region' % (a, bad.group(0)))
        for t in re.findall(r'SPU_DIRECT\(ctx, 0x([0-9A-Fa-f]+), \w+\)', body):
            todo.append('%08X' % int(t, 16))
    return seen


def fuse(funcs, entry, name):
    order = region(funcs, entry)
    order.remove(entry)
    order.insert(0, entry)
    out, written, mentioned = [], set(), set()
    for a in order:
        body = funcs[a][1]
        lines = []
        for ln in body.split('\n'):
            s = ln.strip()
            if s.startswith('if (ctx->int_enable && (ctx->event_status') or s.startswith('/* branch hint') or s.startswith('/* nop'):
                continue                      # per-label interrupt check of the lifter / comments
            ln = re.sub(r'SPU_DIRECT\(ctx, 0x([0-9A-Fa-f]+), \w+\);', lambda m: 'goto L_%08X;' % int(m.group(1), 16), ln)
            ln = re.sub(r'\bSPU_RET\(ctx\);', 'goto L_RET;', ln)
            for m in re.finditer(r'ctx->gpr\[(\d+)\]', ln):
                mentioned.add(int(m.group(1)))
            for m in re.finditer(r'ctx->gpr\[(\d+)\] = ', ln):
                written.add(int(m.group(1)))
            ln = re.sub(r'ctx->gpr\[(\d+)\]', r'R[\1]', ln)
            if re.search(r'ctx->(?!ls\b)\w+|g_spu_trampoline_fn', ln):
                raise SystemExit('fragment %s: unhandled context use in: %s' % (a, ln.strip()))
            lines.append(ln)
        out.append('L_%s:;\n' % a + '\n'.join(lines))
    head = 'static void %s(spu_context* ctx) {\n    u128 R[128];\n' % name
    head += ''.join('    R[%d] = ctx->gpr[%d];\n' % (n, n) for n in sorted(mentioned))
    tail = 'L_RET:;\n' + ''.join('    ctx->gpr[%d] = R[%d];\n' % (n, n) for n in sorted(written))
    tail += '    ctx->pc = ctx->gpr[0]._u32[0];\n    if (ctx->host_depth == 0) g_spu_trampoline_fn = spu_indirect_branch;\n    return;\n}\n'
    return head + '\n'.join(out) + '\n' + tail, order, written, mentioned


def main():
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument('src')
    ap.add_argument('entry')
    ap.add_argument('--out')
    ap.add_argument('--name')
    ap.add_argument('--list', action='store_true')
    ap.add_argument('--lifted-out', help='also write the region as the lifted fragments (static, with prototypes and stubs): for the test bench')
    a = ap.parse_args()
    entry = a.entry.upper().rjust(8, '0')
    funcs = parse(a.src)
    name = a.name or 'nk_fused_%s' % entry
    code, order, written, mentioned = fuse(funcs, entry, name)
    print('region of %s: %d fragments %s; registers read or written %d, written %d' % (entry, len(order), ' '.join(o[4:] for o in order), len(mentioned), len(written)))
    if a.list:
        return
    out = a.out or 'fused_%s.inc' % entry
    open(out, 'w', encoding='latin-1', newline='').write(code)
    print('wrote', out, '(%d lines)' % code.count('\n'))
    if a.lifted_out:
        names = {o: '%s_spu_func_%s' % (funcs[o][0], o) for o in order}
        txt = ''.join('static void %s(spu_context* ctx);\n' % n for n in names.values())
        refs = set()
        for o in order:
            refs |= set(re.findall(r'\b\w+_spu_func_[0-9A-F]{8}\b', funcs[o][1]))
        for r in sorted(refs - set(names.values())):
            txt += 'static void %s(spu_context* ctx) { (void)ctx; }\n' % r
        for o in order:
            txt += 'static void %s(spu_context* ctx) {\n%s\n}\n' % (names[o], funcs[o][1])
        open(a.lifted_out, 'w', encoding='latin-1', newline='').write(txt)
        print('wrote', a.lifted_out, 'entry', names[entry])


if __name__ == '__main__':
    main()
