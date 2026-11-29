"""Staggered start of the heavy renderablejobs (PS3_FTRACE traces, 1.06): what would starting them together save?

    python scripts/ftrace_heavy.py <trace.txt> [<trace2.txt> ...] [--min-ms 5]

Per frame (flip to flip): the renderablejobs (module 227) longer than --min-ms are "heavy". Reported, medians:
the number of heavy jobs, their start times after the flip (first / last), the end of the last SPU job (= the
frame's SPU end), the end of the last pvsjob (221), and `save` = last heavy start - first heavy start: what the
frame would lose if every heavy job started when the first one does (they only depend on the same inputs: this
is an UPPER BOUND, it assumes the later ones are not released late for a reason of their own, and that a lane
is free). Also the end of the frame if the last heavy job ran right after the end of pvsjob + the release gap
of the first heavy job.
Written 2026-11-29 after reading ftrace_timeline of a Therapie frame: heavy jobs start at +20.4, +21.5, +24.3 ms.
"""
import argparse
import bisect
import statistics

SPU_JOB, FLIP = 16, 9


def load(path):
    sp = []
    for line in open(path):
        if line[0] in '#T':
            continue
        k, who, a, b, t0, t1 = line.split()
        sp.append((int(k), int(who), int(a, 16), int(b, 16), float(t0), float(t1)))
    return sp


def med(x):
    return statistics.median(x) if x else float('nan')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('traces', nargs='+')
    ap.add_argument('--min-ms', type=float, default=5.0)
    a = ap.parse_args()
    print('%-16s %6s %5s %7s %7s %8s %8s %7s %9s' % ('trace', 'frame', 'nheavy', 'first', 'last', 'spu_end', 'pvs_end', 'save', 'frame-save'))
    for path in a.traces:
        sp = load(path)
        flips = sorted(s[4] for s in sp if s[0] == FLIP)
        jobs = sorted((s for s in sp if s[0] == SPU_JOB), key=lambda s: s[4])
        jt = [s[4] for s in jobs]
        F, N, FI, LA, SE, PE, SV = [], [], [], [], [], [], []
        for t0, t1 in zip(flips, flips[1:]):
            if (t1 - t0) / 1000.0 > 120:
                continue
            fj = jobs[bisect.bisect_left(jt, t0):bisect.bisect_left(jt, t1)]
            heavy = [s for s in fj if s[2] == 227 and (s[5] - s[4]) / 1000.0 >= a.min_ms]
            pj = [s for s in fj if s[2] == 221]
            if not heavy or not pj:
                continue
            st = sorted((s[4] - t0) / 1000.0 for s in heavy)
            F.append((t1 - t0) / 1000.0)
            N.append(len(heavy))
            FI.append(st[0])
            LA.append(st[-1])
            SE.append((max(s[5] for s in fj) - t0) / 1000.0)
            PE.append((max(s[5] for s in pj) - t0) / 1000.0)
            SV.append(st[-1] - st[0])
        print('%-16s %6.1f %5.1f %7.1f %7.1f %8.1f %8.1f %7.1f %9.1f' % (path.split('\\')[-1][:-4], med(F), med(N), med(FI), med(LA),
              med(SE), med(PE), med(SV), med(F) - med(SV)))


if __name__ == '__main__':
    main()
