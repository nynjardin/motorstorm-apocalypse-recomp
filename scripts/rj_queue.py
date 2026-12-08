"""One heavy frame of a trace taken with PORT_JOB_TRACE=1 and PS3_FTRACE_JOBKEY=1: when each job set was built by
JobBatchHandler (kind 30) and when each job of a module started and ended, on which lane, in time order; and how many
lanes were busy when it started. Says whether a long job waited for a lane behind shorter ones.

    python rj_queue.py <trace> [--frame N] [--mod 227] [--min-227 65] [--min-ms 0.0]

Without --frame: the heavy frame whose length is the closest to the median heavy frame.
"""
import argparse
import bisect
import statistics as st

ap = argparse.ArgumentParser()
ap.add_argument('trace')
ap.add_argument('--frame', type=int, default=-1)
ap.add_argument('--mod', type=int, default=227)
ap.add_argument('--min-227', type=float, default=65.0)
ap.add_argument('--min-ms', type=float, default=0.0)
a = ap.parse_args()

req, jobs, sets = [], [], []
for line in open(a.trace):
    if line[0] in '#T':
        continue
    k, who, x, y, t0, t1 = line.split()
    if k == '9':
        req.append(float(t0) / 1e3)
    elif k == '16':
        jobs.append((float(t0) / 1e3, float(t1) / 1e3, int(x, 16), int(who), int(y, 16) & 0x7FFFFFFF))
    elif k == '30':
        sets.append((float(t0) / 1e3, float(t1) / 1e3, int(x, 16), int(y, 16)))
req.sort()
jobs.sort()
sets.sort()
jst = [j[0] for j in jobs]
frame = a.frame
if frame < 0:
    heavy = []
    for i in range(len(req) - 1):
        lo = bisect.bisect_left(jst, req[i])
        hi = bisect.bisect_left(jst, req[i + 1])
        if sum(j[1] - j[0] for j in jobs[lo:hi] if j[2] == 227) >= a.min_227:
            heavy.append((i, req[i + 1] - req[i]))
    m = st.median(h[1] for h in heavy)
    frame = min(heavy, key=lambda h: abs(h[1] - m))[0]
f0, f1 = req[frame], req[frame + 1]
print('frame %d: %.2f ms' % (frame, f1 - f0))
fr = [j for j in jobs if f0 <= j[0] < f1]
ev = []
for s in sets:
    if f0 <= s[0] < f1:
        ev.append((s[0], 'set   built %7.2f..%7.2f  kind %d  set %08X' % (s[0] - f0, s[1] - f0, s[2], s[3])))
for j in fr:
    if j[2] != a.mod or j[1] - j[0] < a.min_ms:
        continue
    busy = sum(1 for o in fr if o[0] < j[0] < o[1])
    ev.append((j[0], 'job   %7.2f..%7.2f  %5.2f ms  lane %-6d key %08X  other lanes busy at its start: %d'
               % (j[0] - f0, j[1] - f0, j[1] - j[0], j[3], j[4], busy)))
for _, s in sorted(ev):
    print(s)
