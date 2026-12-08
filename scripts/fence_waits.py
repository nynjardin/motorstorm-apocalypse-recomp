"""Name the main thread's waits of the heavy frames (PS3_FTRACE + PORT_FENCE_FT=1, port/diag_hooks.cpp).

    python fence_waits.py <trace.txt> [--events] [--min-227 65] [--tid 1] [--frame N] [--min-ms 0.1]

Kind 32 = a fence Wait begins (a = fence, b = return address), kind 33 = the two return addresses above it, kind 34 = a
fence Signal (a = fence, b = return address). A wait's length = from its kind-32 instant to the end of the last usleep
span of the thread that begins before the thread's next fence Wait (0 when the fence was already signalled).
Prints, over the heavy frames (>= --min-227 ms of renderablejob), one row per call site (the three return addresses):
in how many frames, when the wait begins and ends after the flip request, how long it lasts, and which thread signals
the fence; then the frame's total. --frame N prints the waits of one frame instead.
--events: every Event Wait of the engine (kinds 35 / 36, signals = kind 37; a = the Event), fences or not: a wait that
is not on a job set shows only there.
"""
import argparse, bisect, statistics as st
from collections import defaultdict

ap = argparse.ArgumentParser()
ap.add_argument('trace'); ap.add_argument('--min-227', type=float, default=65.0)
ap.add_argument('--tid', type=int, default=1); ap.add_argument('--frame', type=int, default=-1)
ap.add_argument('--min-ms', type=float, default=0.1)
ap.add_argument('--events', action='store_true')
a = ap.parse_args()
KW, KC, KS = ('35', '36', '37') if a.events else ('32', '33', '34')
req = []; jobs = []; us = []; w32 = []; w33 = []; sig = defaultdict(list); names = {}
for line in open(a.trace):
    if line[0] == '#': continue
    if line[0] == 'T':
        p = line.rstrip('\n').split(' ', 2); names[int(p[1])] = p[2]; continue
    k, who, x, y, t0, t1 = line.split()
    if k == '9': req.append(float(t0) / 1e3)
    elif k == '16': jobs.append((float(t0) / 1e3, float(t1) / 1e3, int(x, 16)))
    # only the sleeps of the Event's own wait loop (func_00E9B97C, return address 00E9B9A4): the thread's other sleeps
    # (end-of-frame wait 0067DF90, the FIFO's 0085C42C...) are not part of a fence or Event wait
    elif k == '2' and int(who) == a.tid and int(y, 16) == 0xE9B9A4: us.append((float(t0) / 1e3, float(t1) / 1e3))
    elif k == KW and int(who) == a.tid: w32.append((float(t0) / 1e3, int(x, 16), int(y, 16)))
    elif k == KC and int(who) == a.tid: w33.append((float(t0) / 1e3, int(x, 16), int(y, 16)))
    elif k == KS: sig[int(x, 16)].append((float(t0) / 1e3, int(who), int(y, 16)))
req.sort(); jobs.sort(); us.sort()
order = sorted(range(len(w32)), key=lambda i: w32[i][0])
w32 = [w32[i] for i in order]; w33 = [w33[i] if i < len(w33) else (0, 0, 0) for i in order]
for f in sig: sig[f].sort()
jst = [j[0] for j in jobs]; ust = [u[0] for u in us]; wst = [w[0] for w in w32]

def waits_of(f0, f1):
    out = []
    lo = bisect.bisect_left(wst, f0); hi = bisect.bisect_left(wst, f1)
    for i in range(lo, hi):
        t, fence, lr0 = w32[i]; nxt = w32[i + 1][0] if i + 1 < len(w32) else f1
        u0 = bisect.bisect_left(ust, t - 0.005); end = t
        while u0 < len(us) and us[u0][0] < nxt:
            end = max(end, us[u0][1]); u0 += 1
        end = min(end, nxt)
        s = sig.get(fence, []); k = bisect.bisect_left(s, (t - 0.0005, 0, 0)); who = s[k][1] if k < len(s) and s[k][0] <= end + 0.05 else -1
        ts = s[k][0] if who >= 0 else 0.0
        out.append((t - f0, end - f0, end - t, fence, (lr0, w33[i][1], w33[i][2]), who, ts - f0 if who >= 0 else 0.0))
    return out

heavy = []
for i in range(len(req) - 1):
    lo = bisect.bisect_left(jst, req[i]); hi = bisect.bisect_left(jst, req[i + 1])
    if sum(j[1] - j[0] for j in jobs[lo:hi] if j[2] == 227 and j[1] <= req[i + 1]) >= a.min_227: heavy.append(i)
if a.frame >= 0:
    f0, f1 = req[a.frame], req[a.frame + 1]
    print('frame %d: %.2f ms' % (a.frame, f1 - f0))
    for b, e, l, fence, site, who, ts in waits_of(f0, f1):
        if l < a.min_ms: continue
        print('  +%6.2f .. +%6.2f  %5.2f ms  fence %08X  from %08X < %08X < %08X  signalled +%.2f by %s' %
              (b, e, l, fence, site[0], site[1], site[2], ts, names.get(who, str(who))))
    raise SystemExit
agg = defaultdict(lambda: defaultdict(list)); tot = []; fl = []
for i in heavy:
    f0, f1 = req[i], req[i + 1]; t = 0.0; per = defaultdict(lambda: [1e9, 0.0, 0.0, -1])
    for b, e, l, fence, site, who, ts in waits_of(f0, f1):
        p = per[site]; p[0] = min(p[0], b); p[1] = max(p[1], e); p[2] += l; p[3] = who if who >= 0 else p[3]; t += l
    for site, p in per.items():
        s = agg[site]; s['b'].append(p[0]); s['e'].append(p[1]); s['l'].append(p[2]); s['w'].append(p[3])
    tot.append(t); fl.append(f1 - f0)
print('%d heavy frames, frame median %.2f ms, waits of thread %d: median %.2f ms a frame' % (len(heavy), st.median(fl), a.tid, st.median(tot)))
print(' begin    end   wait  (ms, medians)  frames  site (return addresses)            signalled by')
for site in sorted(agg, key=lambda s: st.median(agg[s]['b'])):
    s = agg[site]
    if st.median(s['l']) < a.min_ms and sum(s['l']) / len(heavy) < a.min_ms: continue
    wc = defaultdict(int)
    for w in s['w']: wc[w] += 1
    w = max(wc, key=wc.get)
    print('%6.2f %6.2f %6.2f  %14s %5d  %08X < %08X < %08X  %s' % (st.median(s['b']), st.median(s['e']), st.median(s['l']), '',
          len(s['l']), site[0], site[1], site[2], names.get(w, str(w))))
if heavy:
    med = st.median(fl); print('median frame index: %d' % min(heavy, key=lambda i: abs(req[i + 1] - req[i] - med)))
