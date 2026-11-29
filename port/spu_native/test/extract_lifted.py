"""Extract one lifted SPU function from a module source into a standalone include for the kernel tests.

    python extract_lifted.py <spu_recomp.c> <function address, e.g. 00007BD8> <out.inc> <new name>

The function becomes `static void <new name>(spu_context* ctx)`; every OTHER lifted function it mentions (interrupt trampolines:
`g_spu_trampoline_fn = ..._spu_func_00007CD0`) gets an empty stub, so the include compiles alone. Works on the ORIGINAL module text
(the backup made before scripts/patch_spu_native.py, or after --undo), or on a patched one (the `_lifted` copy is taken).
"""
import re
import sys


def main():
    src, addr, out, name = sys.argv[1:5]
    text = open(src, 'r', encoding='latin-1', newline='').read()
    m = re.search(r'^(?:static )?void (\w+_spu_func_%s)(?:_lifted)?\(spu_context\* ctx\) \{\n' % addr, text, re.M)
    if not m:
        sys.exit('function not found')
    end = text.find('\n}\n', m.end()) + 3
    body = text[m.end():end]
    me = m.group(1)
    others = sorted(set(re.findall(r'\bjobmod_\w+_spu_func_[0-9A-Fa-f]{8}\b', body)) - {me})
    with open(out, 'w', encoding='latin-1', newline='') as f:
        for o in others:
            f.write('static void %s(spu_context* ctx) { (void)ctx; }\n' % o)
        f.write('static void %s(spu_context* ctx) {\n' % name)
        f.write(body)
    print('wrote', out, '(%d lines, stubs: %s)' % (body.count('\n'), ', '.join(others) or 'none'))


if __name__ == '__main__':
    main()
