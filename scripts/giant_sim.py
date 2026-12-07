"""What the end of the SPU jobs of a heavy frame would be if the second long renderablejob started with the first.

    python giant_sim.py <trace.txt> [--min-227 65]

Per heavy frame: the two longest jobs of module 227 (A = the one that starts first, B = the other); the real end of
the jobs of the frame; the end if B started when A started (other jobs unchanged); how many lanes were busy at A's
start (a seventh job would wait).
"""
import argparse
import bisect
import statistics as st

ap = argparse.ArgumentParser()
ap.add_argument('trace')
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
rows = []
for i in range(len(req) - 1):
    fa, fb = req[i], req[i + 1]
    js = [j for j in jobs[bisect.bisect_left(st0, fa):bisect.bisect_left(st0, fb)] if j[1] <= fb + 2.0]
    m = [j for j in js if j[2] == 227]
    if sum(j[1] - j[0] for j in m) < a.min_227 or len(m) < 2:
        continue
    m.sort(key=lambda j: j[0] - j[1])
    A, B = sorted(m[:2])
    end = max(j[1] for j in js)
    others = max([j[1] for j in js if j is not B] or [0])
    sim = max(others, A[0] + (B[1] - B[0]))
    busy = sum(1 for j in js if j[0] <= A[0] < j[1]) - 1
    rows.append((fb - fa, A[0] - fa, A[1] - A[0], B[0] - fa, B[1] - B[0], end - fa, sim - fa, busy, B[1] >= end - 0.01))
med = lambda k: st.median(r[k] for r in rows)
print('%d heavy frames, frame %.2f ms' % (len(rows), med(0)))
print('A (first long job): starts +%.2f, %.2f ms, ends +%.2f' % (med(1), med(2), st.median(r[1] + r[2] for r in rows)))
print('B (second long job): starts +%.2f (%.2f ms after A), %.2f ms, ends +%.2f; last job of the frame in %d %% of frames'
      % (med(3), st.median(r[3] - r[1] for r in rows), med(4), st.median(r[3] + r[4] for r in rows),
         100 * sum(1 for r in rows if r[8]) // len(rows)))
print('end of the jobs: real +%.2f, with B started with A +%.2f (gain %.2f ms median, p25 %.2f, p75 %.2f)'
      % (med(5), med(6), st.median(r[5] - r[6] for r in rows),
         st.quantiles([r[5] - r[6] for r in rows], n=4)[0], st.quantiles([r[5] - r[6] for r in rows], n=4)[2]))
print('frame minus end of the jobs: %.2f ms; other lanes busy at A start: median %d, >= 5 in %d %% of frames'
      % (st.median(r[0] - r[5] for r in rows), med(7), 100 * sum(1 for r in rows if r[7] >= 5) // len(rows)))
