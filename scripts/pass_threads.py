"""Who builds the job sets of one frame (PS3_FTRACE + PORT_JOB_TRACE=1): thread, time after the flip, records (kind 31).

    python pass_threads.py <trace.txt> <frame index>
"""
import sys

names, sp = {}, []
for line in open(sys.argv[1]):
    if line[0] == '#':
        continue
    if line[0] == 'T':
        _, tid, name = line.rstrip('\n').split(' ', 2)
        names[int(tid)] = name
        continue
    k, who, a, b, t0, t1 = line.split()
    k = int(k)
    if k in (9, 30, 31, 16):
        sp.append((k, int(who), int(a, 16), int(b, 16), float(t0) / 1e3, float(t1) / 1e3))
flips = sorted(s[4] for s in sp if s[0] == 9)
n = int(sys.argv[2])
f0, f1 = flips[n], flips[n + 1]
ev = sorted((s for s in sp if s[0] in (30, 31) and f0 <= s[4] < f1), key=lambda s: (s[4], s[0]))
jobs = [s for s in sp if s[0] == 16 and f0 <= s[4] < f1]
start = {}
for j in jobs:
    start.setdefault(j[3] & 0x7FFFFFFF, []).append((j[4] - f0, j[5] - j[4], j[2]))
cur = None
for s in ev:
    if s[0] == 30 and s[2] == 1:
        print('SET   +%6.2f..%6.2f  thread %d (%s)  this=%08X' % (s[4] - f0, s[5] - f0, s[1], names.get(s[1], '?'), s[3]))
    elif s[0] == 30 and s[2] == 3:
        print('  group +%6.2f  rec=%08X' % (s[4] - f0, s[3]))
    elif s[0] == 31:
        st = start.get(s[2], [])
        txt = ', '.join('starts +%.2f (%.2f ms, mod %d)' % x for x in st)
        print('      record key=%08X module=%08X  %s' % (s[2], s[3], txt))
