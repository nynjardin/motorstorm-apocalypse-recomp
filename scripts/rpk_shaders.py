"""Statistics of the shader objects ("SHO", resource type 0x1D) of EVOSBIG packs of MotorStorm: Apocalypse.
usage: rpk_shaders.py <pack.rpk> [<pack.rpk> ...]

Entry data of a type-0x1D resource (big-endian):
   0x00  "EVOSBIG " + u16 type + 6-byte id        (the resource echoes its own directory key)
   0x10  u16 1, u16 1, u32 payload size           (entry size = payload + 24)
   0x18  "SHO" + u8 version (8) + u32 flag        (flag 0 / 1: told apart by --stats)
   ...   parameter table, float constants, then the RSX microcode (16-byte instructions) up to the end
"""
import sys, collections, io, contextlib, runpy

for pack in sys.argv[1:]:
    sys.argv = ['rpk_entries.py', pack, '--none']
    with contextlib.redirect_stdout(io.StringIO()):
        g = runpy.run_path(r'I:\Projets\Recomp\MotorStorm\scripts\rpk_entries.py')
    recs, d = g['recs'], g['d']
    cnt = collections.Counter(); sizes = collections.defaultdict(list)
    for r in recs:
        if r[0] != 0x1D:
            continue
        body = d[r[3]:r[3] + r[2]]
        if body[0x18:0x1B] != b'SHO':
            cnt['not SHO'] += 1
            continue
        key = 'v%d flag %d' % (body[0x1B], body[0x1F])
        cnt[key] += 1
        sizes[key].append(r[2])
    print(pack.replace('\\', '/').split('/')[-1], dict(cnt))
    for k, v in sorted(sizes.items()):
        v.sort()
        print('   %-12s n %4d  size min %5d  median %5d  max %6d  total %8d' % (k, len(v), v[0], v[len(v) // 2], v[-1], sum(v)))
