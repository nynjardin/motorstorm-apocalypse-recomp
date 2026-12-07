"""Critical path of the heavy frames of a PS3_FTRACE trace (frames with >= 65 ms of module 227).

    python heavy_path.py <trace.txt> [--min-227 65]

Per heavy frame: end of the pvsjob chain (221), start / length / end of the longest renderablejob (227), how many
lanes ran a job at its start, end of the last job, frame length. Prints medians and the index of a median frame
(for ftrace_timeline.py --frame).
"""
import argparse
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
        jobs.append((float(t0) / 1e3, float(t1) / 1e3, int(x, 16), int(who), int(y, 16)))
req.sort()
jobs.sort()
import bisect
st0 = [j[0] for j in jobs]
rows = []
for i in range(len(req) - 1):
    fa, fb = req[i], req[i + 1]
    lo = bisect.bisect_left(st0, fa)
    hi = bisect.bisect_left(st0, fb)
    js = [j for j in jobs[lo:hi] if j[1] <= fb]
    t227 = sum(j[1] - j[0] for j in js if j[2] == 227)
    if t227 < a.min_227:
        continue
    pv = [j for j in js if j[2] == 221]
    r = [j for j in js if j[2] == 227]
    g = max(r, key=lambda j: j[1] - j[0])
    last = max(js, key=lambda j: j[1])
    lpv = max(pv, key=lambda j: j[1] - j[0]) if pv else None
    busy = sum(1 for j in js if j[0] <= g[0] < j[1]) - 1
    r2 = sorted(r, key=lambda j: j[0] - j[1])
    rows.append(dict(i=i, frame=fb - fa, pvs0=min(j[0] for j in pv) - fa if pv else 0, pvs1=max(j[1] for j in pv) - fa if pv else 0,
                     lpv_s=lpv[0] - fa if lpv else 0, lpv_l=lpv[1] - lpv[0] if lpv else 0, pvs_sum=sum(j[1] - j[0] for j in pv),
                     g_s=g[0] - fa, g_l=g[1] - g[0], g_e=g[1] - fa, g_key=g[4], busy=busy, last=last[1] - fa, last_mod=last[2],
                     g2_l=r2[1][1] - r2[1][0] if len(r2) > 1 else 0, g2_e=r2[1][1] - fa if len(r2) > 1 else 0, t227=t227,
                     n227=len(r), lanes=len(set(j[3] for j in js))))
print('%d heavy frames' % len(rows))
if rows:
    for k in ('frame', 'pvs0', 'pvs1', 'lpv_s', 'lpv_l', 'pvs_sum', 'g_s', 'g_l', 'g_e', 'busy', 'g2_l', 'g2_e', 'last', 't227', 'n227', 'lanes'):
        v = sorted(r[k] for r in rows)
        print('  %-8s median %6.2f   p10 %6.2f   p90 %6.2f' % (k, st.median(v), v[len(v) // 10], v[len(v) * 9 // 10]))
    gap = sorted(r['g_s'] - r['pvs1'] for r in rows)
    print('  giant start - pvs end: median %.2f p10 %.2f p90 %.2f' % (st.median(gap), gap[len(gap) // 10], gap[len(gap) * 9 // 10]))
    tail = sorted(r['frame'] - r['last'] for r in rows)
    print('  frame - last job end: median %.2f' % st.median(tail))
    same = sum(1 for r in rows if abs(r['g_e'] - r['last']) < 0.01)
    print('  the longest 227 is the last job in %d / %d frames' % (same, len(rows)))
    keys = {}
    for r in rows:
        keys[r['g_key']] = keys.get(r['g_key'], 0) + 1
    print('  keys of the longest: ' + ', '.join('%08X x%d' % kv for kv in sorted(keys.items(), key=lambda kv: -kv[1])[:6]))
    med = st.median(r['frame'] for r in rows)
    m = min(rows, key=lambda r: abs(r['frame'] - med))
    print('  median frame index: %d (%.1f ms)' % (m['i'], m['frame']))
