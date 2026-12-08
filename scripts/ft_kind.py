"""Spans of one kind of a PS3_FTRACE file, grouped by (thread, a): how many, total, mean, longest.

    python scripts/ft_kind.py <trace> <kind> [--by-b]

Kinds: ps3recomp/include/ps3emu/ps3_ftrace.h (12 = a wait for the GPU: a = 2 the handoff waits for the render worker,
1 the handoff waits for the GPU, 3 the latency wait of render_frame; 14 = the GPU's tail behind the recording).
"""
import sys
from collections import defaultdict

path, kind = sys.argv[1], int(sys.argv[2])
by_b = '--by-b' in sys.argv
names = {}
agg = defaultdict(lambda: [0, 0.0, 0.0])
t_lo, t_hi = None, None
for line in open(path):
    if line[0] == '#':
        continue
    if line[0] == 'T':
        p = line.split(' ', 2)
        names[int(p[1])] = p[2].strip()
        continue
    k, who, a, b, t0, t1 = line.split()
    t0 = float(t0); t1 = float(t1)
    if t_lo is None or t0 < t_lo:
        t_lo = t0
    if t_hi is None or t1 > t_hi:
        t_hi = t1
    if int(k) != kind:
        continue
    key = (int(who), int(a, 16), int(b, 16) if by_b else 0)
    g = agg[key]
    d = (t1 - t0) / 1e3
    g[0] += 1; g[1] += d; g[2] = max(g[2], d)
span = (t_hi - t_lo) / 1e6 if t_lo is not None else 0.0
print('trace of %.1f s' % span)
for key, g in sorted(agg.items(), key=lambda kv: -kv[1][1]):
    print('thread %-22s a=%-4X %s n %6d  total %9.1f ms (%5.1f ms per second)  mean %7.3f  max %7.1f' % (
        names.get(key[0], str(key[0])), key[1], ('b=%08X ' % key[2]) if by_b else '', g[0], g[1], g[1] / span if span else 0, g[1] / g[0], g[2]))
