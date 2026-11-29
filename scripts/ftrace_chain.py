"""The chain of a frame in a PS3_FTRACE trace: where it is long (1.06 lifter numbering, 221 pvsjob, 227 renderablejob).

    python scripts/ftrace_chain.py <trace.txt> [<trace2.txt> ...]

Per trace, medians in ms after the flip: first job, end of the last pvsjob, start of the heaviest renderablejob, end of the
last job, duration of the heaviest renderablejob. On Therapie shopping (2026-11-29) the frame length followed the end of
pvsjob (19.2 ms in the fast state, 20-24 in the slow one); the heavy renderablejob starts ~3.8 ms after it and lasts 9 ms.
"""
import sys, bisect, statistics
SPU_JOB, FLIP = 16, 9
def load(path):
    sp = []
    for line in open(path):
        if line[0] in '#T': continue
        k, who, a, b, t0, t1 = line.split()
        sp.append((int(k), int(who), int(a, 16), int(b, 16), float(t0), float(t1)))
    return sp
print("%-14s %7s %9s %9s %9s %9s %8s" % ("trace", "frame", "firstjob", "pvs_end", "heavyStart", "lastEnd", "heavyDur"))
for path in sys.argv[1:]:
    sp = load(path)
    flips = sorted(s[4] for s in sp if s[0] == FLIP)
    jobs = sorted((s for s in sp if s[0] == SPU_JOB), key=lambda s: s[4]); jt = [s[4] for s in jobs]
    fr = [(a, b) for a, b in zip(flips, flips[1:]) if (b - a) / 1000 <= 120]
    F, FJ, PE, HS, LE, HD = [], [], [], [], [], []
    for a, b in fr:
        fj = jobs[bisect.bisect_left(jt, a):bisect.bisect_left(jt, b)]
        rj = [s for s in fj if s[2] == 227]; pj = [s for s in fj if s[2] == 221]
        if len(rj) < 3 or not pj: continue
        h = max(rj, key=lambda s: s[5] - s[4])
        F.append((b - a) / 1000); FJ.append((fj[0][4] - a) / 1000); PE.append((max(s[5] for s in pj) - a) / 1000)
        HS.append((h[4] - a) / 1000); LE.append((max(s[5] for s in fj) - a) / 1000); HD.append((h[5] - h[4]) / 1000)
    m = statistics.median
    print("%-14s %7.1f %9.1f %9.1f %9.1f %9.1f %8.1f" % (path.split('/')[-1][:-4], m(F), m(FJ), m(PE), m(HS), m(LE), m(HD)))
