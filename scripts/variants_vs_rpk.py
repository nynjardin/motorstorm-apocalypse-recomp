"""Is the microcode recorded by RSX_VARIANT_LOG (variants.bin, toolkit #84) the microcode of a shader object ("SHO") of the .rpk packs?

usage: variants_vs_rpk.py <variants.bin> <pack.rpk> [<pack.rpk> ...] [--show N]

For every recorded fragment program (VFP1) and vertex program (VVP1) it looks for the first 32 bytes of the microcode inside the body of
every SHO object (type 0x1D) of the packs, under the byte orders a loader could have applied (none, 32-bit words reversed, 16-bit halves
reversed, both), and reports how many variants were found, at which offsets in the object, and how many bytes of the whole program differ
(constants the title patches into the program after loading it). Nothing is written. Game data stays on the disk it came from.
"""
import io
import contextlib
import runpy
import struct
import sys
import collections

sys.path.insert(0, r'I:\Projets\Recomp\MotorStorm\scripts')
import variants_list as vl


def swap(b, n):
    return b''.join(b[i:i + n][::-1] for i in range(0, len(b), n))


ORDERS = {'as is': lambda b: b, 'words32 reversed': lambda b: swap(b, 4), 'halves16 reversed': lambda b: swap(b, 2)}


def load_objects(packs):
    objs = []
    for pack in packs:
        sys.argv = ['rpk_entries.py', pack, '--none']
        with contextlib.redirect_stdout(io.StringIO()):
            g = runpy.run_path(r'I:\Projets\Recomp\MotorStorm\scripts\rpk_entries.py')
        recs, d = g['recs'], g['d']
        for r in recs:
            if r[0] == 0x1D:
                body = bytes(d[r[3]:r[3] + r[2]])
                if body[0x18:0x1B] == b'SHO':
                    objs.append((pack.split('\\')[-1], r[1], body))
    return objs


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    show = 5
    if '--show' in sys.argv:
        show = int(sys.argv[sys.argv.index('--show') + 1])
        args = [a for a in args if a != str(show)]
    var_path, packs = args[0], args[1:]
    objs = load_objects(packs)
    print('%d SHO objects in %d packs' % (len(objs), len(packs)))
    d = open(var_path, 'rb').read()
    p = 0
    progs = []
    while p + 16 <= len(d):
        magic, total, h = struct.unpack_from('<IIQ', d, p)
        if magic not in (vl.VAR_MAGIC_FP, vl.VAR_MAGIC_VP) or total < 16 or p + total > len(d):
            break
        body = d[p + 16:p + total]
        if magic == vl.VAR_MAGIC_VP:
            n = struct.unpack_from('<I', body, 0)[0]
            progs.append(('VP', body[4:4 + n]))
        else:
            vf = struct.unpack_from(vl.FP_FMT, body, 0)
            ucode_len, shadow_sz = vf[0], vf[9]
            progs.append(('FP', body[vl.FP_SZ + shadow_sz:vl.FP_SZ + shadow_sz + ucode_len]))
        p += total
    print('%d recorded programs (%d FP, %d VP)' % (len(progs), sum(1 for k, _ in progs if k == 'FP'), sum(1 for k, _ in progs if k == 'VP')))
    uniq = {}
    for k, m in progs:
        uniq.setdefault((k, m), 0)
        uniq[(k, m)] += 1
    print('%d distinct microcodes' % len(uniq))
    bodies = [(n, i, b) for n, i, b in objs]
    res = collections.Counter(); offs = collections.Counter(); shown = 0; diffs = []
    for (k, m), cnt in uniq.items():
        if len(m) < 32:
            res[(k, 'too short')] += 1
            continue
        found, best = None, None
        for oname, tf in ORDERS.items():
            probe = tf(m[:32]); whole0 = tf(m)
            for name, oid, b in bodies:
                j = b.find(probe)
                while j >= 0:                     # EVERY hit of the probe: a prologue shared by many programs is not the program
                    seg = b[j:j + len(whole0)]
                    nd = sum(1 for x, y in zip(whole0, seg) if x != y) + abs(len(whole0) - len(seg))
                    if best is None or nd < best:
                        best = nd; found = (oname, name, oid, j, b)
                    j = b.find(probe, j + 1)
        if found and best > len(m) // 2:
            found = None                          # the probe matches but the program does not: not this object
        if not found:
            res[(k, 'not found')] += 1
            continue
        oname, name, oid, j, b = found
        res[(k, 'found ' + oname)] += 1
        offs[(k, j)] += 1
        whole = ORDERS[oname](m)
        seg = b[j:j + len(whole)]
        nd = sum(1 for x, y in zip(whole, seg) if x != y) + abs(len(whole) - len(seg))
        diffs.append((k, len(m), nd))
        if shown < show:
            shown += 1
            print('  e.g. %s len %d found in %s id %s at +0x%X (%s), %d of %d bytes differ, object %d bytes' % (k, len(m), name, oid, j, oname, nd, len(whole), len(b)))
    for key, c in sorted(res.items()):
        print('%-4s %-24s %d' % (key[0], key[1], c))
    print('offsets of the match inside the object (top):', offs.most_common(6))
    if diffs:
        same = sum(1 for _, _, nd in diffs if nd == 0)
        print('whole program identical for %d of %d found; differing bytes (median of the others): %s' % (
            same, len(diffs), sorted(nd for _, _, nd in diffs if nd)[len([1 for _, _, nd in diffs if nd]) // 2:][:1]))


if __name__ == '__main__':
    main()
