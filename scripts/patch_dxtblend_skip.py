"""Put the dxtblendjob memo hook (port/dxtblend_memo.cpp, PORT_DXT_MEMO) into the module's work function.

    python scripts/patch_dxtblend_skip.py [--undo] [--dry-run]

The 1.06 dxtblendjob module (image id 231, `port/spu/jobmod_<hash>_e11C0/spu_recomp.c`) is lifted code that the regeneration chain
(docs/spu.md) rewrites: REDO THIS SCRIPT after any job module regeneration (it is idempotent: a marker comment). The work function
(`<module>_spu_func_00004A88`, called by the entry wrapper 0x51C0) has the shape
    h = P->begin()  [P+0x3C];  GET the 128-byte object line into the LS copy r84 (func_5478);  P->wait [P+0x30];
    GET each input part (loop 0x4CC0, [P+0x34]);  func_5308 (wait for them);  [P+0x48];
    blend loop 0x4E50..0x4FB4;  PUT loop 0x502C..0x50C8;
    loc_000050DC: if halfword (+0x74 of the line, in the LS copy) & 4 -> P->end2 [P+0x44];   P->end(h) [P+0x40];  epilogue.
(2026-11-29: the first version of this hook jumped to loc_000050DC right after P->begin(), BEFORE the GET of the line: the LS copy
of the line was then the prologue's, its flag bit was clear and P->end2 [P+0x44], which posts the end of the job to its Fence, was
never called -> the batch never finished and the game froze, 6 variants out of 6. Journal 2026-11-29 "le verrou".)
So the hook now sits at loc_00004E50, after every input GET and wait: when port_dxtblend_skip() says the output is already what
the job would write, only the blend and the PUT are skipped (jump to loc_000050DC): the line copy, the tags and the end callbacks
are all the real ones.
With PORT_DXT_MEMO unset the hook returns 0 (one compare per job). --undo removes it.
"""
import glob
import os
import re
import sys

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'port', 'spu')
MARK = '/* dxtblend memo (scripts/patch_dxtblend_skip.py) */'
HOOK = ('        ' + MARK + ' { extern int port_dxtblend_skip(const uint8_t*, uint32_t); '
        'if (port_dxtblend_skip(ctx->ls, 0)) { '
        'spu_wrch(ctx, MFC_WrTagMask, spu_il(-1)); spu_wrch(ctx, MFC_WrTagUpdate, spu_il(2)); (void)spu_rdch(ctx, MFC_RdTagStat); '
        'ctx->int_enable = 1; goto loc_000050DC; } }\n')
LABEL = 'loc_00004E50:'
NEXT = '        ctx->gpr[11] = spu_ls_read128(ctx, ctx->gpr[84]._u32[0] + 0x60);'


def main():
    undo = '--undo' in sys.argv
    dry = '--dry-run' in sys.argv
    done = 0
    for path in sorted(glob.glob(os.path.join(ROOT, 'jobmod_*_e11C0', 'spu_recomp.c'))):
        with open(path, 'r', encoding='latin-1', newline='') as f:
            text = f.read()
        m = re.search(r'^void (\w+_spu_func_00004A88)\(spu_context\* ctx\) \{\r?\n', text, re.M)
        if not m:
            print('no work function 0x4A88 in', path)
            continue
        end = text.find('\nvoid ', m.end())
        end = len(text) if end < 0 else end
        body = text[m.start():end]
        eol = '\r\n' if '\r\n' in body else '\n'
        hook = HOOK.replace('\n', eol)
        # the hook line sits between the event check after the label and NEXT
        i = body.find(NEXT + eol)
        j = body.find(LABEL)
        if j < 0 or i < 0 or i < j:
            print('anchor (loc_00004E50 + gpr[11] read) not found in', path)
            continue
        already = body[i - len(hook):i] == hook
        if undo:
            if not already:
                print('not patched:', path)
                continue
            body2 = body[:i - len(hook)] + body[i:]
        else:
            if already:
                print('already patched:', path)
                continue
            if MARK in body:
                print('an OLD hook is in', path, '(run --undo with the old script, or restore the module)')
                continue
            body2 = body[:i] + hook + body[i:]
        new = text[:m.start()] + body2 + text[end:]
        print(('would write ' if dry else 'wrote ') + path)
        if not dry:
            with open(path, 'w', encoding='latin-1', newline='') as f:
                f.write(new)
        done += 1
    if not done:
        print('nothing changed')


main()
