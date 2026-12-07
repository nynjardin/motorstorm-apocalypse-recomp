"""Jobs of one module in one frame of a PS3_FTRACE trace (PS3_FTRACE_JOBKEY=1): start, length, key, lane; or, with
--stats, per key over the heavy frames: start and length medians.

    python mod_jobs.py <trace.txt> <module> --frame N
    python mod_jobs.py <trace.txt> <module> --stats [--min-227 65]
"""
import argparse
import bisect
import statistics as st

ap = argparse.ArgumentParser()
ap.add_argument('trace')
ap.add_argument('mod', type=int)
ap.add_argument('--frame', type=int, default=-1)
ap.add_argument('--stats', action='store_true')
ap.add_argument('--min-227', type=float, default=65.0)
a = ap.parse_args()
jobs, req = [], []
for line in open(a.trace):
    if line[0] in '#T':
        continue
    k, who, x, y, t0, t1 = line.split()
    if k == '9':
        req.append(float(t0) / 1e3)
    elif k == '16':
        jobs.append((float(t0) / 1e3, float(t1) / 1e3, int(x, 16), int(who), int(y, 16) & 0x7FFFFFFF))
req.sort()
jobs.sort()
st0 = [j[0] for j in jobs]
if a.frame >= 0:
    fa, fb = req[a.frame], req[a.frame + 1]
    for j in jobs[bisect.bisect_left(st0, fa):bisect.bisect_left(st0, fb)]:
        if j[2] == a.mod:
            print('+%6.2f  %5.2f ms  key %08X  lane %d' % (j[0] - fa, j[1] - j[0], j[4], j[3]))
if a.stats:
    per, n, first, longest_start, longest_len, longest_end, rank = {}, 0, [], [], [], [], []
    for i in range(len(req) - 1):
        fa, fb = req[i], req[i + 1]
        js = [j for j in jobs[bisect.bisect_left(st0, fa):bisect.bisect_left(st0, fb)] if j[1] <= fb]
        if sum(j[1] - j[0] for j in js if j[2] == 227) < a.min_227:
            continue
        m = [j for j in js if j[2] == a.mod]
        if not m:
            continue
        n += 1
        first.append(m[0][0] - fa)
        g = max(m, key=lambda j: j[1] - j[0])
        longest_start.append(g[0] - fa)
        longest_len.append(g[1] - g[0])
        longest_end.append(g[1] - fa)
        rank.append(sum(1 for j in m if j[0] < g[0]))
        for j in m:
            per.setdefault(j[4], []).append((j[1] - j[0], j[0] - fa))
    print('%d heavy frames; first job of the module +%.2f; the longest: starts +%.2f (%.2f ms after the first), %.2f ms, ends +%.2f; %d jobs start before it (median)'
          % (n, st.median(first), st.median(longest_start), st.median(b - c for b, c in zip(longest_start, first)), st.median(longest_len),
             st.median(longest_end), st.median(rank)))
    rows = sorted(per.items(), key=lambda kv: -st.median(x[0] for x in kv[1]))
    print('key        frames  length  start')
    for k, v in rows[:14]:
        print('%08X   %5d  %6.2f  %6.2f' % (k, len(v), st.median(x[0] for x in v), st.median(x[1] for x in v)))
