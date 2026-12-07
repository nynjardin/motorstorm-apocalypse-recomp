"""Put the dxtblendjob memo hooks (port/dxtblend_memo.cpp, PORT_DXT_MEMO) into the module's work function.

    python scripts/patch_dxtblend_skip.py [--undo] [--dry-run]

The 1.06 dxtblendjob module (image id 231, `port/spu/jobmod_<hash>_e11C0/spu_recomp.c`) is lifted code that the regeneration chain
(docs/spu.md) rewrites: REDO THIS SCRIPT after any job module regeneration (it is idempotent: it removes its own lines first).
The work function (`<module>_spu_func_00004A88`, called by the entry wrapper 0x51C0) has the shape
    h = P->begin()  [P+0x3C];  GET the 128-byte object line into the LS copy r84 (func_5478);  P->wait [P+0x30];
    GET each input part (loop 0x4CC0, [P+0x34]);
    0x4DFC: func_5308(r83, callback 0x4978, 1)   <- THE BLEND: 0x4978 -> 0x45A0 -> the kernels 0x4030 / 0x4250 / 0x4358;
    0x4E18: [P+0x48](0, 1, 0);
    0x4E50..0x4FB4: a loop over the parts;  PUT loop 0x502C..0x50C8;
    loc_000050DC: if halfword (+0x74 of the line, in the LS copy) & 4 -> P->end2 [P+0x44];   P->end(h) [P+0x40];  epilogue.

History:
- 2026-11-29, first version: jump to loc_000050DC right after P->begin(), BEFORE the GET of the line: the LS copy of the line
  was the prologue's, its flag bit was clear and P->end2, which posts the end of the job to its Fence, was never called -> the
  batch never finished and the game froze, 6 variants out of 6 (journal 2026-11-29 "le verrou").
- 2026-11-29, second version: one hook at loc_00004E50 of the work function. Never seen running until 2026-12-07, and then: it
  is not reached (the lifter also emits every block that can be entered from outside as its own function, and once the work
  function has left through one of them the rest of the job runs in those copies: 0x4E18 -> SPU_DIRECT(0x4E50) ->
  <module>_spu_func_00004E50), and once put in the copy too it skipped 92 % of the jobs without a freeze and saved NOTHING
  (34 jobs, 30 ms of lane time a frame as before): the blend is the callback given to func_5308 at 0x4DFC, before it.
- 2026-12-07, third version: skip = the call of func_5308 left out (0x4DFC straight to 0x4E18) and 0x4E50 to loc_000050DC:
  the game froze at the first skipped jobs (title FPS stuck). func_5308 is job-runtime code (not lifted with the module) and
  does part of the protocol: it must run.
- 2026-12-07, fourth version, three hooks (the first two in the work function AND in the standalone copy of their block):
    0x4DFC  port_dxtblend_skip(ls, 0) decides, nothing is skipped there;
    0x4978  (the callback, called by func_5308) port_dxtblend_skip(ls, 2): skip = its loop over 0x45A0 is left out (straight
            to its epilogue loc_00004A68);
    0x4E50  port_dxtblend_skip(ls, 1) asks again; skip = wait for the transfers and go to loc_000050DC (no loop, no PUT of an
            LS buffer the blend did not fill).
  The line copy, the input GETs, func_5308, [P+0x48], the tags and the end callbacks are all the real ones.
With PORT_DXT_MEMO unset the hooks return 0 (one compare each per job). --undo removes them.
"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'port', 'spu')
MARK = '/* dxtblend memo'          # every line this script adds starts with it (after the indent)
DECL = '{ extern int port_dxtblend_skip(const uint8_t*, uint32_t); '
A_4DFC = '        ctx->gpr[3] = spu_ori(ctx->gpr[83], 0);'
A_4DFC2 = '        ctx->gpr[4] = spu_ila(0x4978);'
A_4E50 = '        ctx->gpr[11] = spu_ls_read128(ctx, ctx->gpr[84]._u32[0] + 0x60);'
TAGS = ('spu_wrch(ctx, MFC_WrTagMask, spu_il(-1)); spu_wrch(ctx, MFC_WrTagUpdate, spu_il(2)); (void)spu_rdch(ctx, MFC_RdTagStat); '
        'ctx->int_enable = 1; ')


A_4978 = '        if (ctx->gpr[82]._u32[0] == 0) goto loc_00004A68;'


def hooks(mod):
    """(what, start marker of the search, anchor text the hook goes before, hook line, anchor must be the first line)"""
    pre = '        ' + MARK
    return [
        ('0x4DFC in the work function', 'loc_00004DFC:', A_4DFC,
         pre + ', decide (scripts/patch_dxtblend_skip.py) */ ' + DECL + '(void)port_dxtblend_skip(ctx->ls, 0); }', False),
        ('0x4E50 in the work function', 'loc_00004E50:', A_4E50,
         pre + ', leave (scripts/patch_dxtblend_skip.py) */ ' + DECL + 'if (port_dxtblend_skip(ctx->ls, 1)) { '
         + TAGS + 'goto loc_000050DC; } }', False),
        ('standalone 0x4DFC', 'void %s_spu_func_00004DFC(spu_context* ctx) {' % mod, A_4DFC,
         pre + ', decide, chunk copy (scripts/patch_dxtblend_skip.py) */ ' + DECL + '(void)port_dxtblend_skip(ctx->ls, 0); }', True),
        ('standalone 0x4E50', 'void %s_spu_func_00004E50(spu_context* ctx) {' % mod, A_4E50,
         pre + ', leave, chunk copy (scripts/patch_dxtblend_skip.py) */ ' + DECL + 'if (port_dxtblend_skip(ctx->ls, 1)) { '
         + TAGS + '{ SPU_DIRECT(ctx, 0x50DC, %s_spu_func_000050DC); } } }' % mod, True),
        ('blend callback 0x4978', 'void %s_spu_func_00004978(spu_context* ctx) {' % mod, A_4978,
         pre + ', no blend (scripts/patch_dxtblend_skip.py) */ ' + DECL + 'if (port_dxtblend_skip(ctx->ls, 2)) goto loc_00004A68; }',
         False),
    ]


def main():
    undo = '--undo' in sys.argv
    dry = '--dry-run' in sys.argv
    done = 0
    for path in sorted(glob.glob(os.path.join(ROOT, 'jobmod_*_e11C0', 'spu_recomp.c'))):
        with open(path, 'r', encoding='latin-1', newline='') as f:
            text = f.read()
        m = re.search(r'^void (\w+)_spu_func_00004A88\(spu_context\* ctx\) \{\r?\n', text, re.M)
        if not m:
            print('no work function 0x4A88 in', path)
            continue
        mod = m.group(1)
        eol = '\r\n' if '\r\n' in text else '\n'
        # our own lines out first (any version of this script)
        lines = text.split(eol)
        clean = eol.join(l for l in lines if not l.lstrip().startswith(MARK))
        new = clean
        ok = True
        if not undo:
            for what, start, anchor, hook, first in hooks(mod):
                if start.startswith('loc_'):
                    w = new.find('void %s_spu_func_00004A88(spu_context* ctx) {' % mod)
                    w_end = new.find(eol + 'void ', w + 10)
                    s = new.find(eol + start, w, w_end)
                else:
                    s = new.find(start)
                    w_end = new.find(eol + 'void ', s + 10) if s >= 0 else -1
                a = new.find(eol + anchor + eol, s, w_end) if s >= 0 else -1
                if a < 0 or (anchor == A_4DFC and not new.startswith(A_4DFC2, a + len(eol + anchor + eol))):
                    print('anchor not found (%s) in %s' % (what, path))
                    ok = False
                    break
                if first and a != s + len(start):      # a standalone copy: the anchor is its first line
                    print('not the known shape (%s) in %s' % (what, path))
                    ok = False
                    break
                new = new[:a + len(eol)] + hook + eol + new[a + len(eol):]
        if not ok:
            continue
        if new == text:
            print(('not patched: ' if undo else 'already patched: ') + path)
            continue
        print(('would write ' if dry else 'wrote ') + path)
        if not dry:
            with open(path, 'w', encoding='latin-1', newline='') as f:
                f.write(new)
        done += 1
    if not done:
        print('nothing changed')


main()
