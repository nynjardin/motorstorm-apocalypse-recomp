"""Summary of a val_ab2.ps1 folder: python val_ab2_sum.py <out dir>

Per run, from its per-second series (E:/ms_perf/race_perf_shots/*_v2_<n>_<who>_<track>_series.csv): presentation and drive,
FPS median / mean / min, seconds under 28.5 FPS, median draws. Then the same per (who, track), all its runs together.
Also greps each log for the lines that must not be there ([stall], [CRASH], HOTREAD, BLOCKED).
"""
import csv
import glob
import os
import re
import statistics as st
import sys

out = sys.argv[1]
runs = []
for f in os.listdir(out):
    m = re.match(r'run_(\d+)_([A-Za-z0-9]+)_(\w+)\.txt$', f)
    if m:
        runs.append((int(m.group(1)), m.group(2), m.group(3)))
runs.sort()
pool = {}


def fmt(v, d):
    if not v:
        return 'none'
    return 'med %5.2f mean %5.2f min %5.2f, %2d of %2d s under 28.5, draws %5d' % (
        st.median(v), st.mean(v), min(v), sum(1 for x in v if x < 28.5), len(v), st.median(d))


for n, who, track in runs:
    files = sorted(glob.glob('E:/ms_perf/race_perf_shots/*_v2_%d_%s_%s_series.csv' % (n, who, track)), key=os.path.getmtime)
    bad = 0
    log = os.path.join(out, 'log_%d_%s_%s.log' % (n, who, track))
    if os.path.exists(log):
        for line in open(log, errors='replace'):
            if line.startswith('[stall]') or '[CRASH]' in line or 'HOTREAD' in line or 'BLOCKED' in line:
                bad += 1
    if not files:
        print('%2d %s %-9s no series' % (n, who, track))
        continue
    ph = {}
    for row in csv.DictReader(open(files[-1])):
        ph.setdefault(row['phase'], ([], []))
        ph[row['phase']][0].append(float(row['fps']))
        ph[row['phase']][1].append(int(row['draws']))
    for p in ('presentation', 'drive'):
        if p in ph:
            print('%2d %s %-9s %-12s %s%s' % (n, who, track, p, fmt(*ph[p]), ('  TROUBLE LINES %d' % bad) if bad else ''))
            k = (track, p, who)
            pool.setdefault(k, ([], []))
            pool[k][0].extend(ph[p][0]); pool[k][1].extend(ph[p][1])
print('--- all runs together')
for k in sorted(pool):
    print('%-9s %-12s %s  %s' % (k[0], k[1], k[2], fmt(*pool[k])))
