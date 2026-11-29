"""The passes the JobBatchHandler thread builds, against the heavy renderablejobs they release (PS3_FTRACE + PORT_JOB_TRACE=1).

    python scripts/ftrace_passes.py <trace.txt> [--frame N] [--tid 3]

Needs the kind-30 spans of port/job_order.cpp (a = 1 func_0063A410 = one job set, 2 func_00636110 = its groups, 3 func_00639614
= one group; b = this / region / first record address). For the median frame (or --frame N): one row per job set (time after the
flip, duration, groups, records), the waits of the thread between them, the end of pvsjob, and the starts of the heavy renderablejobs
(>= 5 ms), so that "which pass releases which heavy job, and how long that pass took to build" can be read off.
Written 2026-11-29: the passes run on JobBatchHandler (tid 3), not on the main thread.
"""
import argparse

SYSCALL, USLEEP, SPU_JOB, FLIP, PASS = 1, 2, 16, 9, 30


def load(path):
    names, sp = {}, []
    for line in open(path):
        if line[0] == '#':
            continue
        if line[0] == 'T':
            _, tid, name = line.rstrip('\n').split(' ', 2)
            names[int(tid)] = name
            continue
        k, who, a, b, t0, t1 = line.split()
        sp.append((int(k), int(who), int(a, 16), int(b, 16), float(t0), float(t1)))
    return names, sp


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('trace')
    ap.add_argument('--frame', type=int, default=-1)
    ap.add_argument('--tid', type=int, default=3)
    a = ap.parse_args()
    names, sp = load(a.trace)
    flips = sorted(s[4] for s in sp if s[0] == FLIP)
    fr = list(zip(flips, flips[1:]))
    if a.frame >= 0:
        f0, f1 = fr[a.frame]
    else:
        order = sorted(range(len(fr)), key=lambda i: fr[i][1] - fr[i][0])
        f0, f1 = fr[order[len(order) // 2]]

    def rel(t):
        return (t - f0) / 1000.0

    print('frame %.1f ms (thread %d = %s)' % (rel(f1), a.tid, names.get(a.tid, '?')))
    jobs = [s for s in sp if s[0] == SPU_JOB and s[5] >= f0 and s[4] <= f1]
    pv = [s for s in jobs if s[2] == 221]
    if pv:
        print('pvsjob: first start +%.2f, last end +%.2f' % (rel(min(s[4] for s in pv)), rel(max(s[5] for s in pv))))
    heavy = sorted((s for s in jobs if s[2] == 227 and (s[5] - s[4]) >= 5000.0), key=lambda s: s[4])
    ps = sorted((s for s in sp if s[0] == PASS and s[1] == a.tid and s[5] >= f0 and s[4] <= f1), key=lambda s: s[4])
    waits = sorted((s for s in sp if s[0] in (SYSCALL, USLEEP) and s[1] == a.tid and s[5] >= f0 and s[4] <= f1
                    and s[5] - s[4] >= 200.0), key=lambda s: s[4])
    events = []
    for s in ps:
        if s[2] == 1:
            inside = [x for x in ps if x[4] >= s[4] and x[5] <= s[5]]
            g = sum(1 for x in inside if x[2] == 3)
            events.append((s[4], 'JOB SET %08X  +%.2f .. +%.2f  (%.2f ms)  %d groups'
                           % (s[3], rel(s[4]), rel(s[5]), (s[5] - s[4]) / 1000.0, g)))
            for x in [x for x in inside if x[2] == 2]:
                events.append((x[4] + 0.001, '    pass region %08X  +%.2f .. +%.2f  (%.2f ms)'
                               % (x[3], rel(x[4]), rel(x[5]), (x[5] - x[4]) / 1000.0)))
    for w in waits:
        events.append((w[4], '  wait %s@%08X  +%.2f .. +%.2f  (%.2f ms)'
                       % ('syscall' if w[0] == SYSCALL else 'usleep ', w[3], rel(w[4]), rel(w[5]), (w[5] - w[4]) / 1000.0)))
    for h in heavy:
        events.append((h[4], '  >>> heavy renderablejob STARTS +%.2f (%.1f ms, lane %d, key %08X)'
                       % (rel(h[4]), (h[5] - h[4]) / 1000.0, h[1], h[3])))
    for _, line in sorted(events):
        print(line)
    if not ps:
        print('no kind-30 spans for tid %d: run with PORT_JOB_TRACE=1 (and PORT_JOB_ORDER unset)' % a.tid)


if __name__ == '__main__':
    main()
