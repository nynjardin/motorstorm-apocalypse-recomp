"""When is a heavy job's record CREATED, and when does it START?  (PS3_FTRACE + PS3_FTRACE_JOBKEY=1 + PORT_JOB_TRACE=1)

    python scripts/ftrace_release.py <trace.txt> [--min-ms 5] [--frame N]

kind-31 instants (port/job_order.cpp) give the creation time of each job record, keyed by its object block EA; the kind-16 job spans
(with the key in `b`, toolkit #78) give the start. Per frame and per heavy renderablejob: created (ms after the flip), started,
delay = started - created, and the number of OTHER job starts between the two (the jobs it queued behind). Medians by rank of
start; with --frame the rows of that frame (median frame by default with --list) plus the order of ALL record creations / starts.
"""
import argparse
import bisect
import statistics

SPU_JOB, FLIP, REC = 16, 9, 31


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
    ap.add_argument('--list', action='store_true', help='print the order of creations / starts of the median frame')
    a = ap.parse_args()
    sp = load(a.trace)
    flips = sorted(s[4] for s in sp if s[0] == FLIP)
    jobs = sorted((s for s in sp if s[0] == SPU_JOB), key=lambda s: s[4])
    jt = [s[4] for s in jobs]
    recs = sorted((s for s in sp if s[0] == REC), key=lambda s: s[4])
    rt = [s[4] for s in recs]
    if not recs:
        print('no kind-31 instants: run with PORT_JOB_TRACE=1 (and PORT_JOB_ORDER unset)')
        return
    rows = {}
    frames = [(t0, t1) for t0, t1 in zip(flips, flips[1:]) if (t1 - t0) / 1000.0 <= 120]
    for t0, t1 in frames:
        fj = jobs[bisect.bisect_left(jt, t0):bisect.bisect_left(jt, t1)]
        heavy = sorted((s for s in fj if s[2] == 227 and (s[5] - s[4]) / 1000.0 >= a.min_ms), key=lambda s: s[4])
        for rank, h in enumerate(heavy):
            # last creation of this key before the job's start (within this frame or just before it)
            i = bisect.bisect_right(rt, h[4]) - 1
            created = None
            while i >= 0 and rt[i] > t0 - 40000.0:
                if recs[i][2] == h[3]:
                    created = recs[i][4]
                    break
                i -= 1
            if created is None:
                continue
            ahead = sum(1 for s in fj if created < s[4] < h[4])
            rows.setdefault(rank, []).append(((created - t0) / 1000.0, (h[4] - t0) / 1000.0, (h[4] - created) / 1000.0, ahead))
    print('rank  frames  created  started  delay(ms)  jobs started in between')
    for r in sorted(rows):
        v = rows[r]
        print('%4d  %6d  %7.1f  %7.1f  %9.2f  %d' % (r + 1, len(v), statistics.median(x[0] for x in v), statistics.median(x[1] for x in v),
              statistics.median(x[2] for x in v), statistics.median(x[3] for x in v)))
    if a.list:
        order = sorted(range(len(frames)), key=lambda i: frames[i][1] - frames[i][0])
        t0, t1 = frames[order[len(order) // 2]]
        ev = []
        for s in recs:
            if t0 <= s[4] < t1:
                ev.append((s[4], 'created  key %08X module %08X' % (s[2], s[3])))
        for s in jobs:
            if t0 <= s[4] < t1 and s[2] in (221, 227):
                ev.append((s[4], 'START %s %5.1f ms  key %08X' % ('pvs' if s[2] == 221 else 'rnd', (s[5] - s[4]) / 1000.0, s[3])))
        for t, line in sorted(ev):
            print('  +%6.2f  %s' % ((t - t0) / 1000.0, line))


if __name__ == '__main__':
    main()
