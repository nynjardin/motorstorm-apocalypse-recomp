"""Aggregate the [HITCH] lines of a RSX_HITCH log: where the long frames spend their time."""
import re, sys

pat = re.compile(r"\[HITCH\] t=([0-9.]+)s frame (\d+) ms \| render (\d+) \(gpu-wait (\d+) prepass (\d+) \[pso (\d+), (\d+) new, (\d+) warm, create (\d+)\] "
                 r"tex (\d+)/(\d+)/(\d+)KB\) \| fifo vtx (\d+) \| shaders (\d+) compiled (\d+) from disk (\d+) ms \| fs (\d+) opens (\d+) reads (\d+)KB (\d+) ms")
for path in sys.argv[1:]:
    rows = []
    for line in open(path, 'r', errors='replace'):
        m = pat.search(line)
        if m:
            rows.append([float(m.group(1))] + [int(x) for x in m.groups()[1:]])
    if not rows:
        print(path, 'no HITCH line parsed'); continue
    # columns: t, frame, render, gpuwait, prepass, pso_ms, new, warm, create, tex_a, tex_b, tex_kb, fifo, sh_compiled, sh_n, sh_disk_ms, fs_opens, fs_reads, fs_kb, fs_ms
    tot = lambda i: sum(r[i] for r in rows)
    print('%s: %d hitch frames, frame ms total %d (max %d)' % (path.replace('\\', '/').split('/')[-1], len(rows), tot(1), max(r[1] for r in rows)))
    print('   render %d ms (prepass %d: pso %d ms), shaders compiled count %d (%d ms from disk), pipelines new %d / warm %d / created %d, fs %d ms, other %d ms' % (
        tot(2), tot(4), tot(5), tot(13), tot(15), tot(6), tot(7), tot(8), tot(19), tot(1) - tot(2) - tot(19)))
    big = sorted(rows, key=lambda r: -r[1])[:6]
    for r in big:
        print('   frame %4d ms | render %4d prepass %4d pso %4d new %3d warm %3d create %3d | shaders compiled %d | fs %d ms' % (r[1], r[2], r[4], r[5], r[6], r[7], r[8], r[13], r[19]))
