"""Per job module, when its jobs start and end inside a frame (PS3_FTRACE traces, 1.06 numbering of the lifter).

    python scripts/ftrace_phases.py <trace.txt> [<trace2.txt> ...]

One row per trace: frame median, then for modules 217 (ProcessEmitters), 231 (dxtblendjob), 207, 209, 220 (occjob),
221 (pvsjob), 234, 233, 227 (renderablejob): median start / end (ms after the flip) / number of jobs per frame.
Written 2026-11-29: it is how the two states of the Therapie shopping presentation were told apart (231 present =
34 jobs a frame, every phase after it shifted by ~6 ms, frame +3.5 ms; docs/journal/2026-11-29.md). Always look
at it before comparing two exes on that circuit: an A/B between a run with and a run without 231 measures nothing.
"""
import sys, bisect, statistics
SPU_JOB, FLIP, USLEEP, SYSCALL = 16, 9, 2, 1
def load(path):
    sp = []
    for line in open(path):
        if line[0] in '#T': continue
        k, who, a, b, t0, t1 = line.split()
        sp.append((int(k), int(who), int(a, 16), int(b, 16), float(t0), float(t1)))
    return sp
mods = [217, 231, 207, 209, 220, 221, 234, 233, 227]
print("%-12s %5s | " % ("trace", "frame") + " ".join("%11s" % ("m%d s/e/n" % m) for m in mods))
for path in sys.argv[1:]:
    sp = load(path)
    flips = sorted(s[4] for s in sp if s[0] == FLIP)
    jobs = sorted((s for s in sp if s[0] == SPU_JOB), key=lambda s: s[4]); jt = [s[4] for s in jobs]
    fr = [(a, b) for a, b in zip(flips, flips[1:]) if (b - a) / 1000 <= 120]
    acc = {m: ([], [], [], []) for m in mods}; F = []
    for a, b in fr:
        fj = jobs[bisect.bisect_left(jt, a):bisect.bisect_left(jt, b)]
        F.append((b - a) / 1000)
        for m in mods:
            mj = [s for s in fj if s[2] == m]
            if mj:
                acc[m][0].append((min(s[4] for s in mj) - a) / 1000); acc[m][1].append((max(s[5] for s in mj) - a) / 1000)
                acc[m][2].append(len(mj)); acc[m][3].append(sum(s[5] - s[4] for s in mj) / 1000)
    med = statistics.median
    row = []
    for m in mods:
        s, e, n, w = acc[m]
        row.append("%4.1f/%4.1f/%2d" % (med(s), med(e), med(n)) if s else "      -     ")
    print("%-12s %5.1f | " % (path.split('/')[-1][:-4], med(F)) + " ".join(row))
print("(start/end of the module's jobs in the frame, ms after the flip, median; n = jobs)")
