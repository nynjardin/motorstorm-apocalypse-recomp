"""Extract lifted SPU functions WITH everything they reach from a module source into a standalone include for the kernel tests.

    python extract_region.py <spu_recomp.c> <out.inc> <entry address> [<entry address> ...]      (addresses like 000091C0)

Followed from each entry: the fragments it jumps to (SPU_DIRECT) and the functions it calls (`X(ctx); spu_drain_call(...)`).
Each function keeps the module's name and becomes static; where scripts/patch_spu_native.py has put a kernel wrapper, the
`_lifted` body is taken (so the include is the lifted code alone, on a patched module or not). Every other lifted function the
bodies mention (interrupt trampolines) gets an empty stub.
The test must provide what the call sequence uses: spu_img_restore, g_spu_drain_fast = 1, g_spu_depth_guard_limit, a
spu_drain_call function (never reached), g_spu_direct = 1, g_spu_stack_reset_hint, spu_indirect_branch.
"""
import re
import sys


def main():
    src, out = sys.argv[1:3]
    entries = [a.upper().rjust(8, '0') for a in sys.argv[3:]]
    text = open(src, 'r', encoding='latin-1', newline='').read()
    funcs = {}                                      # address -> (name, body, is the _lifted copy)
    for m in re.finditer(r'^(?:static )?void (\w+_spu_func_([0-9A-F]{8}))(_lifted)?\(spu_context\* ctx\) \{\n', text, re.M):
        end = text.find('\n}\n', m.end()) + 3
        if m.group(2) in funcs and funcs[m.group(2)][2]:
            continue                                # the wrapper that follows a _lifted copy
        funcs[m.group(2)] = (m.group(1), text[m.end():end], bool(m.group(3)))
    todo, order = list(reversed(entries)), []
    while todo:
        a = todo.pop()
        if a in order:
            continue
        if a not in funcs:
            sys.exit('function %s not found' % a)
        order.append(a)
        body = funcs[a][1]
        for t in re.findall(r'SPU_DIRECT\(ctx, 0x[0-9A-Fa-f]+, \w+_spu_func_([0-9A-F]{8})\)', body):
            todo.append(t)
        for t in re.findall(r'\b\w+_spu_func_([0-9A-F]{8})\(ctx\); spu_drain_call', body):
            todo.append(t)
    names = [funcs[a][0] for a in order]
    refs = set()
    for a in order:
        refs |= set(re.findall(r'\b\w+_spu_func_[0-9A-F]{8}\b', funcs[a][1]))
    with open(out, 'w', encoding='latin-1', newline='') as f:
        for n in names:
            f.write('static void %s(spu_context* ctx);\n' % n)
        for r in sorted(refs - set(names)):
            f.write('static void %s(spu_context* ctx) { (void)ctx; }\n' % r)
        for a in order:
            f.write('static void %s(spu_context* ctx) {\n%s' % (funcs[a][0], funcs[a][1]))
    print('wrote', out, ': %d functions (%s), %d of them _lifted copies, %d stubs' % (
        len(order), ' '.join(a[4:] for a in order), sum(1 for a in order if funcs[a][2]), len(refs - set(names))))


if __name__ == '__main__':
    main()
