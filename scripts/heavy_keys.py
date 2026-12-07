"""Per job key of module 227 on the heavy frames of a PS3_FTRACE trace (PS3_FTRACE_JOBKEY=1): how long, when.

    python heavy_keys.py <trace.txt> [--min-227 65] [--mod 227] [--top 16]
"""
import argparse
import bisect
import statistics as st

ap = argparse.ArgumentParser()
ap.add_argument('trace')
ap.add_argument('--min-227', type=float, default=65.0)
ap.add_argument('--mod', type=int, default=227)
ap.add_argument('--top', type=int, default=16)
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
per = {}
nheavy = 0
counts = []
for i in range(len(req) - 1):
    fa, fb = req[i], req[i + 1]
    lo = bisect.bisect_left(st0, fa)
    hi = bisect.bisect_left(st0, fb)
    js = [j for j in jobs[lo:hi] if j[1] <= fb]
    t227 = sum(j[1] - j[0] for j in js if j[2] == 227)
    if t227 < a.min_227:
        continue
    nheavy += 1
    r = [j for j in js if j[2] == a.mod]
    counts.append(len(r))
    for j in r:
        per.setdefault(j[4], []).append((j[1] - j[0], j[0] - fa, j[1] - fa))
print('%d heavy frames, %d jobs of module %d a frame (median), %d keys' % (nheavy, st.median(counts) if counts else 0, a.mod, len(per)))
rows = sorted(per.items(), key=lambda kv: -st.median(x[0] for x in kv[1]) * len(kv[1]))
tot = sum(st.median(x[0] for x in v) * len(v) / max(nheavy, 1) for v in per.values())
print('sum of the per-frame medians: %.1f ms' % tot)
print('key        frames  /frame  length  start    end')
for k, v in rows[:a.top]:
    print('%08X   %5d   %5.2f  %6.2f  %6.2f  %6.2f' % (k, len(v), len(v) / nheavy, st.median(x[0] for x in v),
                                                      st.median(x[1] for x in v), st.median(x[2] for x in v)))
