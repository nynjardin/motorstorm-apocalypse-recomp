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

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import spu_fuse                                    # scripts/spu_fuse.py: the 'fuse' kernels

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'port', 'spu')
INC = '#include "../../spu_native/spu_native.h" /* spu native (scripts/patch_spu_native.py) */\n'
INC_AFTER = '#include "../../runtime/spu/spu_helpers.h"\n'

# (module directory glob, function address, kernel name, kind)
#   kind 'native': a hand-written kernel, nk_<name>_begin/_end in spu_native.h
#   kind 'fuse'  : the fragments reachable from the function by SPU_DIRECT fused into one C function by scripts/spu_fuse.py (generated
#                  here, nothing to write); PORT_SPU_NATIVE=2 compares it with the lifted code (registers + whole LS)
KERNELS = [
    ('jobmod_3a4efdc828fc_e*', '00007BD8', 'pvs_cull', 'native'),   # pvsjob 1.06 (image 221): plane test of the culling pass
    ('jobmod_3a4efdc828fc_e*', '0000A4C0', 'pvs_occ', 'native'),    # pvsjob: the occlusion stage (objects x occluder volumes; hand-written 2026-12-08, was the fused 'pvs_pass')
    ('jobmod_3a4efdc828fc_e*', '00009A28', 'pvs_vol', 'native'),    # pvsjob: boxes (8 corners) x volumes, dropped when wholly inside one (hand-written 2026-12-09)
    ('jobmod_3a4efdc828fc_e*', '00009070', 'pvs_fr', 'native'),     # pvsjob: spheres x the 6 planes of the view + partition, as one stage (2026-12-09)
    ('jobmod_3a4efdc828fc_e*', '000091C0', 'pvs_sv', 'native'),     # pvsjob: spheres x volumes, a partition a volume (86 % of the pvs_cull calls on Vertigo)
    ('jobmod_3a4efdc828fc_e*', '000094D0', 'pvs_sw', 'native'),     # pvsjob: the same over the second set of volumes
    ('jobmod_3a4efdc828fc_e*', '00007D70', 'pvs_part', 'fuse'),     # pvsjob: partition by key (clean ABI, 57 lines)
    ('jobmod_3a4efdc828fc_e*', '0000ADD0', 'pvs_add0', 'fuse'),     # pvsjob: loop of 71 lines (2 fragments)
    ('jobmod_176fe5a90d56_e*', '0000AAA0', 'rj_aaa0', 'fuse'),      # renderablejob: one of the flat profile's top functions (~1 ms of lane)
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


def fuse_wrapper(fname, kname, fused_code):
    """The generated fused function + the wrapper, between a begin and an end marker (removed whole by --undo)."""
    return ('/* spu fused begin: %(k)s */\n' + fused_code +
            'static nkf_stats nkf_st_%(k)s;\n'
            'void %(f)s(spu_context* ctx) {\n'
            '        if (__builtin_expect(nk_mode() != 0, 0)) { nkf_run(ctx, %(f)s_lifted, %(f)s_fused, &nkf_st_%(k)s, "%(k)s"); return; }\n'
            '        %(f)s_lifted(ctx);\n'
            '}\n'
            '/* spu fused end: %(k)s */\n') % {'f': fname, 'k': kname}


def patch(text, addr, kname, undo, kind='native'):
    m = re.search(r'^(static )?void (\w+_spu_func_%s)(_lifted)?\(spu_context\* ctx\) \{\n' % addr, text, re.M)
    if not m:
        return None, 'function 0x%s not found' % addr
    fname = m.group(2)
    mk = marker(kname) if kind == 'native' else '/* spu fused begin: %s */' % kname
    wrapped = mk in text
    if undo:
        if not wrapped:
            return text, 'not patched'
        i = text.find(mk)
        if kind == 'native':
            j = text.find('\n}\n', i) + 3          # end of the wrapper
        else:
            e = '/* spu fused end: %s */\n' % kname
            j = text.find(e, i) + len(e)
        text = text[:i] + text[j:]
        text = text.replace('static void %s_lifted(spu_context* ctx) {\n' % fname, 'void %s(spu_context* ctx) {\n' % fname, 1)
        return text, 'undone'
    if wrapped:
        return text, 'already patched'
    end = text.find('\n}\n', m.end()) + 3
    if end < 3:
        return None, 'end of function 0x%s not found' % addr
    head = 'static void %s_lifted(spu_context* ctx) {\n' % fname
    if kind == 'native':
        extra = wrapper(fname, kname)
    else:
        code = spu_fuse.fuse(spu_fuse.parse_text(text), addr, fname + '_fused')[0]
        extra = fuse_wrapper(fname, kname, code)
    return text[:m.start()] + head + text[m.end():end] + extra + text[end:], 'patched'


def main():
    undo = '--undo' in sys.argv
    dry = '--dry-run' in sys.argv
    files = {}                                     # every kernel of a module in ONE pass (the include goes with the last --undo only)
    for pat, addr, kname, kind in KERNELS:
        for path in sorted(glob.glob(os.path.join(ROOT, pat, 'spu_recomp.c'))):
            files.setdefault(path, []).append((addr, kname, kind))
    for path, ks in files.items():
        with open(path, 'r', encoding='latin-1', newline='') as f:
            text = f.read()
        new, ok = text, True
        for addr, kname, kind in ks:
            new2, what = patch(new, addr, kname, undo, kind)
            print('%s [%s]: %s' % (path, kname, what))
            if new2 is None:
                ok = False
                break
            new = new2
        if not ok:
            continue
        if undo:
            new = new.replace(INC, '')
        elif INC not in new:
            if INC_AFTER not in new:
                print('%s: include anchor not found' % path)
                continue
            new = new.replace(INC_AFTER, INC_AFTER + INC, 1)
        if new != text and not dry:
            with open(path, 'w', encoding='latin-1', newline='') as f:
                f.write(new)


if __name__ == '__main__':
    main()
