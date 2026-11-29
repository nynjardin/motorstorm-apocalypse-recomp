"""Did a heavy job wait for a free SPU lane, or was it released late?  (PS3_FTRACE trace, PS3_FTRACE_JOBKEY=1 for keys)

    python scripts/ftrace_lanewait.py <trace.txt> [--min-ms 5]

Per frame and per heavy renderablejob (>= --min-ms, ordered by start): the gap between the end of the previous job on the lane that
ran it and its own start (gap ~0 = it took the lane the moment it was free: a LANE wait if other lanes were busy; gap >> 0 = the lane
sat idle before it: the job was released late), the number of lanes busy at its start, and how long the OTHER lanes had been idle at
that instant. Medians over the frames of the trace, by heavy-job rank (1st, 2nd, 3rd start).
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


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('trace')
    ap.add_argument('--min-ms', type=float, default=5.0)
    a = ap.parse_args()
    sp = load(a.trace)
    flips = sorted(s[4] for s in sp if s[0] == FLIP)
    jobs = sorted((s for s in sp if s[0] == SPU_JOB), key=lambda s: s[4])
    by_lane = {}
    for s in jobs:
        by_lane.setdefault(s[1], []).append(s)
    lanes = sorted(by_lane)
    starts = {l: [s[4] for s in by_lane[l]] for l in lanes}
    rows = {}
    for t0, t1 in zip(flips, flips[1:]):
        if (t1 - t0) / 1000.0 > 120:
            continue
        heavy = sorted((s for s in jobs if t0 <= s[4] < t1 and s[2] == 227 and (s[5] - s[4]) / 1000.0 >= a.min_ms), key=lambda s: s[4])
        for rank, h in enumerate(heavy):
            i = bisect.bisect_left(starts[h[1]], h[4]) - 1
            prev_end = by_lane[h[1]][i][5] if i >= 0 else h[4]
            gap = (h[4] - prev_end) / 1000.0
            busy, idle_for = 0, []
            for l in lanes:
                if l == h[1]:
                    continue
                j = bisect.bisect_right(starts[l], h[4]) - 1
                if j >= 0 and by_lane[l][j][5] > h[4]:
                    busy += 1
                elif j >= 0:
                    idle_for.append((h[4] - by_lane[l][j][5]) / 1000.0)
            rows.setdefault(rank, []).append(((h[4] - t0) / 1000.0, gap, busy, max(idle_for) if idle_for else 0.0, (h[5] - h[4]) / 1000.0))
    print('%d lanes: %s' % (len(lanes), lanes))
    print('rank  frames  start   dur   lane-gap(ms)  other-lanes-busy  longest-idle-lane(ms)')
    for r in sorted(rows):
        v = rows[r]
        print('%4d  %6d  %6.1f %5.1f  %12.2f  %16.1f  %20.2f' % (r + 1, len(v), statistics.median(x[0] for x in v), statistics.median(x[4] for x in v),
              statistics.median(x[1] for x in v), statistics.median(x[2] for x in v), statistics.median(x[3] for x in v)))


if __name__ == '__main__':
    main()
