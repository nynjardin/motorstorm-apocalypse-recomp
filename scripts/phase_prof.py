"""Host profile of one PHASE of the heavy frames: which functions a thread runs during one stage of the frame, or the
lanes during one job. Needs a run with BOTH a frame trace and a time-stamped sample file (toolkit #141):

    heavy_ft.ps1 -Configs 'x:SAMP=spurs pm|ppu main;PS3_SAMPLE_TS=1'      (trace + samples of the lanes and the main thread)
    python phase_prof.py <trace> <samples> <map> [--min-227 60] [--top 30] [--phase <name>] [--by-rva <symbol>]

Samples are "<rva> <tid> <t us>" (t on the trace's clock). Phases, per heavy frame (module 227 time >= --min-227 ms):
  lpv      the lanes inside the LONGEST pvsjob (221) of the frame (the sample's thread = the job's thread)
  j221     the lanes inside any pvsjob;      j227  inside any renderablejob;      lg  inside the longest renderablejob
  m_pre    the main thread from the flip request to the first pvsjob's start
  m_pvs    the main thread from the first pvsjob's start to the last pvsjob's end
  m_gap    the main thread from the last pvsjob's end to the start of the longest renderablejob
  m_post   the main thread from there to the next flip request
  idle     the lanes outside any job, from the first pvsjob's start to the last job's end
  other    any other sampled thread (SAMP=rsx render, drain...) over the whole heavy frame (ms = share x frame length)
Per phase: samples, median length of the phase in a frame, and the top symbols with their share and the milliseconds
that share is worth (share x phase length; for the job phases x the job time summed over the lanes).
--by-rva <symbol>: the samples of one symbol in the chosen phase by offset (for llvm-objdump).
"""
import argparse
import bisect
import os
import statistics as st
import sys
from collections import defaultdict

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from samp_resolve import load_map

ap = argparse.ArgumentParser()
ap.add_argument('trace'); ap.add_argument('samples'); ap.add_argument('map')
ap.add_argument('--min-227', type=float, default=60.0)
ap.add_argument('--top', type=int, default=30)
ap.add_argument('--phase', default='')
ap.add_argument('--by-rva', default='')
ap.add_argument('--main-name', default='ppu main')
ap.add_argument('--lane-name', default='spurs pm')
a = ap.parse_args()

req, jobs = [], []
for line in open(a.trace):
    if line[0] in '#T':
        continue
    k, who, x, y, t0, t1 = line.split()
    if k == '9':
        req.append(float(t0))
    elif k == '16':
        jobs.append((float(t0), float(t1), int(x, 16), int(who)))
req.sort(); jobs.sort()
st0 = [j[0] for j in jobs]

# heavy frames and their marks (microseconds)
frames = []          # (f0, f1, pvs0, pvs1, lpv (t0, t1, who), lg (t0, t1, who), last)
for i in range(len(req) - 1):
    f0, f1 = req[i], req[i + 1]
    lo = bisect.bisect_left(st0, f0); hi = bisect.bisect_left(st0, f1)
    fj = jobs[lo:hi]
    j227 = [j for j in fj if j[2] == 227]; j221 = [j for j in fj if j[2] == 221]
    if not j221 or sum(j[1] - j[0] for j in j227) < a.min_227 * 1e3:
        continue
    lpv = max(j221, key=lambda j: j[1] - j[0]); lg = max(j227, key=lambda j: j[1] - j[0])
    frames.append((f0, f1, min(j[0] for j in j221), max(j[1] for j in j221), lpv, lg, max(j[1] for j in fj)))
if not frames:
    sys.exit('no heavy frame')
fstart = [f[0] for f in frames]
# job spans by thread (who = host tid & 0xFFFF)
by_who = defaultdict(list)
for j in jobs:
    by_who[j[3]].append(j)
who_st = {w: [j[0] for j in l] for w, l in by_who.items()}

rvas, names = load_map(a.map)
def sym(rva):
    if rva == 0:
        return '<outside>'
    if rva >= 0xFFFFFF00:
        return '<dll %d>' % (rva & 0xFF)
    i = bisect.bisect_right(rvas, rva) - 1
    return names[i] if i >= 0 else '?'

tnames = {}
cnt = defaultdict(lambda: defaultdict(int))     # phase -> symbol -> samples
byrva = defaultdict(int)
nts = 0
for line in open(a.samples):
    if line[0] == '#':
        if line.startswith('# tid '):
            p = line.split(' ', 3)
            tnames[int(p[2])] = p[3].strip() if len(p) > 3 else '?'
        continue
    p = line.split()
    if len(p) < 3:
        continue
    rva, tid, t = int(p[0], 16), int(p[1]), float(p[2])
    nts += 1
    k = bisect.bisect_right(fstart, t) - 1
    if k < 0:
        continue
    f0, f1, pvs0, pvs1, lpv, lg, last = frames[k]
    if t >= f1:
        continue
    name = tnames.get(tid, '')
    phases = []
    if a.main_name in name:
        if t < pvs0: phases.append('m_pre')
        elif t < pvs1: phases.append('m_pvs')
        elif t < lg[0]: phases.append('m_gap')
        else: phases.append('m_post')
    elif a.lane_name in name:
        w = tid & 0xFFFF
        l = by_who.get(w)
        cur = None
        if l:
            q = bisect.bisect_right(who_st[w], t) - 1
            if q >= 0 and l[q][1] > t:
                cur = l[q]
        if cur is None:
            if pvs0 <= t < last: phases.append('idle')
        else:
            if cur[2] == 221:
                phases.append('j221')
                if cur[0] == lpv[0] and cur[3] == lpv[3]: phases.append('lpv')
            elif cur[2] == 227:
                phases.append('j227')
                if cur[0] == lg[0] and cur[3] == lg[3]: phases.append('lg')
            else:
                phases.append('jother')
    else:
        phases.append('other')
    s = sym(rva)
    for ph in phases:
        cnt[ph][s] += 1
        if a.by_rva and ph == a.phase and s == a.by_rva:
            byrva[rva] += 1

med = lambda f: st.median(f(x) for x in frames) / 1e3
def jsum(mod):
    v = []
    for f in frames:
        lo = bisect.bisect_left(st0, f[0]); hi = bisect.bisect_left(st0, f[1])
        v.append(sum(j[1] - j[0] for j in jobs[lo:hi] if j[2] == mod) / 1e3)
    return st.median(v)
length = {
    'lpv': med(lambda f: f[4][1] - f[4][0]), 'lg': med(lambda f: f[5][1] - f[5][0]),
    'j221': jsum(221), 'j227': jsum(227),
    'm_pre': med(lambda f: f[2] - f[0]), 'm_pvs': med(lambda f: f[3] - f[2]),
    'm_gap': med(lambda f: f[5][0] - f[3]), 'm_post': med(lambda f: f[1] - f[5][0]),
    'other': med(lambda f: f[1] - f[0]),
}
print('%d heavy frames, %d time-stamped samples; threads: %s' % (
    len(frames), nts, ', '.join(sorted(set(tnames.values())))))
if a.by_rva:
    tot = sum(byrva.values())
    print('%s in phase %s: %d samples' % (a.by_rva, a.phase, tot))
    for r, n in sorted(byrva.items(), key=lambda kv: -kv[1])[:a.top]:
        print('  %08X  %5d  %5.1f %%' % (r, n, 100.0 * n / max(tot, 1)))
    sys.exit(0)
for ph in ('m_pre', 'm_pvs', 'm_gap', 'm_post', 'lpv', 'j221', 'lg', 'j227', 'jother', 'idle', 'other'):
    if a.phase and ph != a.phase:
        continue
    c = cnt.get(ph)
    if not c:
        continue
    tot = sum(c.values()); L = length.get(ph)
    print('\n== %s: %d samples%s' % (ph, tot, (', %.2f ms a frame (median)' % L) if L else ''))
    for s, n in sorted(c.items(), key=lambda kv: -kv[1])[:a.top]:
        print('  %5.1f %%  %s%s' % (100.0 * n / tot, ('%5.2f ms  ' % (L * n / tot)) if L else '', s))
