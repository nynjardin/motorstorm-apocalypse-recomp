"""Put the native SPU kernels (port/spu_native/spu_native.h, PORT_SPU_NATIVE) into the lifted job modules.

    python scripts/patch_spu_native.py [--undo] [--dry-run]

For each kernel of KERNELS (one lifted function of one job module) the script
  - adds  #include "../../spu_native/spu_native.h"  after the spu_helpers.h include of the module's spu_recomp.c,
  - renames the lifted function  X  to  static X_lifted  and adds, right after it, a wrapper  X  that asks the kernel first:
        nk_<kernel>_begin(ctx): 1 = the kernel did the work (the wrapper returns like the lifted function), 0 = run the lifted
        function, 2 = (compare mode) run the lifted function, then nk_<kernel>_end(ctx) reports any difference.
With PORT_SPU_NATIVE unset the wrapper costs one call and one test per call of the function.
The module sources are LIFTED code that the regeneration chain (docs/spu.md) rewrites: REDO THIS SCRIPT after any job module
regeneration (idempotent: a marker comment per kernel). --undo restores the lifted text. Adding a kernel = a header section
`nk_<kernel>_begin/_end` in spu_native.h + one line in KERNELS.
"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'port', 'spu')
INC = '#include "../../spu_native/spu_native.h" /* spu native (scripts/patch_spu_native.py) */\n'
INC_AFTER = '#include "../../runtime/spu/spu_helpers.h"\n'

# (module directory glob, function address, kernel name)
KERNELS = [
    ('jobmod_3a4efdc828fc_e*', '00007BD8', 'pvs_cull'),   # pvsjob 1.06 (image 221): plane test of the culling pass
]


def marker(kname):
    return '/* spu native (scripts/patch_spu_native.py): %s */' % kname


def wrapper(fname, kname):
    return (marker(kname) + '\n'
            'void %(f)s(spu_context* ctx) {\n'
            '        if (__builtin_expect(nk_mode() != 0, 0)) {\n'
            '                const int h = nk_%(k)s_begin(ctx);\n'
            '                if (h == 1) { SPU_RET(ctx); }\n'
            '                %(f)s_lifted(ctx);\n'
            '                if (h == 2) nk_%(k)s_end(ctx);\n'
            '                return;\n'
            '        }\n'
            '        %(f)s_lifted(ctx);\n'
            '}\n') % {'f': fname, 'k': kname}


def patch(text, addr, kname, undo):
    m = re.search(r'^(static )?void (\w+_spu_func_%s)(_lifted)?\(spu_context\* ctx\) \{\n' % addr, text, re.M)
    if not m:
        return None, 'function 0x%s not found' % addr
    fname = m.group(2)
    mk = marker(kname)
    wrapped = mk in text
    if undo:
        if not wrapped:
            return text, 'not patched'
        i = text.find(mk)
        j = text.find('\n}\n', i) + 3          # end of the wrapper
        text = text[:i] + text[j:]
        text = text.replace('static void %s_lifted(spu_context* ctx) {\n' % fname, 'void %s(spu_context* ctx) {\n' % fname, 1)
        return text, 'undone'
    if wrapped:
        return text, 'already patched'
    end = text.find('\n}\n', m.end()) + 3
    if end < 3:
        return None, 'end of function 0x%s not found' % addr
    head = 'static void %s_lifted(spu_context* ctx) {\n' % fname
    return text[:m.start()] + head + text[m.end():end] + wrapper(fname, kname) + text[end:], 'patched'


def main():
    undo = '--undo' in sys.argv
    dry = '--dry-run' in sys.argv
    for pat, addr, kname in KERNELS:
        for path in sorted(glob.glob(os.path.join(ROOT, pat, 'spu_recomp.c'))):
            with open(path, 'r', encoding='latin-1', newline='') as f:
                text = f.read()
            new, what = patch(text, addr, kname, undo)
            if new is None:
                print('%s: %s' % (path, what))
                continue
            if undo:
                new = new.replace(INC, '')
            elif INC not in new:
                if INC_AFTER not in new:
                    print('%s: include anchor not found' % path)
                    continue
                new = new.replace(INC_AFTER, INC_AFTER + INC, 1)
            print('%s%s: %s' % ('would write ' if dry and new != text else '', path, what))
            if new != text and not dry:
                with open(path, 'w', encoding='latin-1', newline='') as f:
                    f.write(new)


if __name__ == '__main__':
    main()
