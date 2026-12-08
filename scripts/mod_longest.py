"""The jobs of one SPU job module on the heavy frames of a frame trace, longest first: is a stage of the frame
bounded by one long job or by the number of lanes?

    python mod_longest.py <trace> [--mod 221] [--min-227 65] [--top 8]

Per heavy frame (renderablejob time >= --min-227 ms) the jobs of --mod are sorted by length; the medians over the frames
of: the k-th longest job (length, start and end after the flip request), the total, the stage's span (first start to
last end), and "lanes": total / span = how many lanes the stage really used.
"""
import argparse
import bisect
import statistics as st

ap = argparse.ArgumentParser()
ap.add_argument('trace')
ap.add_argument('--mod', type=int, default=221)
ap.add_argument('--min-227', type=float, default=65.0)
ap.add_argument('--top', type=int, default=8)
a = ap.parse_args()

req, jobs = [], []
for line in open(a.trace):
    if line[0] in '#T':
        continue
    k, who, x, y, t0, t1 = line.split()
    if k == '9':
        req.append(float(t0) / 1e3)
    elif k == '16':
        jobs.append((float(t0) / 1e3, float(t1) / 1e3, int(x, 16), int(who)))
req.sort()
jobs.sort()
jst = [j[0] for j in jobs]
rows, tot, span, first, last, n = [], [], [], [], [], []
for i in range(len(req) - 1):
    lo = bisect.bisect_left(jst, req[i])
    hi = bisect.bisect_left(jst, req[i + 1])
    fr = jobs[lo:hi]
    if sum(j[1] - j[0] for j in fr if j[2] == 227) < a.min_227:
        continue
    js = sorted((j for j in fr if j[2] == a.mod), key=lambda j: j[0] - j[1])
    if not js:
        continue
    f0 = req[i]
    rows.append([(j[1] - j[0], j[0] - f0, j[1] - f0) for j in js[:a.top]])
    tot.append(sum(j[1] - j[0] for j in js))
    first.append(min(j[0] for j in js) - f0)
    last.append(max(j[1] for j in js) - f0)
    span.append(last[-1] - first[-1])
    n.append(len(js))
if not rows:
    raise SystemExit('no heavy frame with a job of module %d' % a.mod)
md = st.median
print('module %d on %d heavy frames: %d jobs, total %.1f ms, first start +%.2f, last end +%.2f, span %.2f ms, lanes used %.1f'
      % (a.mod, len(rows), md(n), md(tot), md(first), md(last), md(span), md(tot) / md(span)))
print(' rank  length   start     end   (ms, medians)')
for k in range(a.top):
    col = [r[k] for r in rows if len(r) > k]
    if not col:
        break
    print('  %2d   %6.2f  %6.2f  %6.2f' % (k + 1, md([c[0] for c in col]), md([c[1] for c in col]), md([c[2] for c in col])))
