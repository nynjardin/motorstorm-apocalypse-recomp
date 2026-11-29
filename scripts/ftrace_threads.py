"""PPU threads of one frame side by side (PS3_FTRACE trace): who runs while the main thread waits?

    python scripts/ftrace_threads.py <trace.txt> [--frame N] [--tids 1,3,16,18,...] [--step-us 250]

One row per PPU thread for the median frame (or --frame N): `.` = running (no wait span covers it), `s` = blocking
syscall (kind 1), `u` = usleep poll (kind 2), ` ` = nothing recorded for the thread there (parked). One row for
all SPU job spans (`#` = at least one job running). Time axis = ms after the flip request that starts the frame.
Then, for each wait of the main thread >= 0.3 ms (syscall site / usleep site), which other thread was RUNNING
(not in a wait span) during its last 0.3 ms: the thread the main thread most likely waits for.
Written 2026-11-29 (to look for a second PPU thread on the critical path at the start of the Therapie frame).
"""
import argparse
import bisect
import statistics

SYSCALL, USLEEP, SPU_JOB, FLIP = 1, 2, 16, 9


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
    ap.add_argument('--tids', default='1,3,16,18,23,24,28,33,34')
    ap.add_argument('--step-us', type=float, default=250.0)
    a = ap.parse_args()
    names, sp = load(a.trace)
    tids = [int(x) for x in a.tids.split(',')]
    flips = sorted(s[4] for s in sp if s[0] == FLIP)
    fr = list(zip(flips, flips[1:]))
    if a.frame >= 0:
        f0, f1 = fr[a.frame]
    else:
        order = sorted(range(len(fr)), key=lambda i: fr[i][1] - fr[i][0])
        f0, f1 = fr[order[len(order) // 2]]
    n = int((f1 - f0) / a.step_us) + 1
    print('frame %.1f ms; one column = %.2f ms' % ((f1 - f0) / 1000.0, a.step_us / 1000.0))
    print('      ' + ''.join(str(int(i * a.step_us / 1000.0) % 10) if i % int(1000 / a.step_us) == 0 else ' ' for i in range(n)))
    waits = {}
    for t in tids:
        w = sorted((s for s in sp if s[1] == t and s[0] in (SYSCALL, USLEEP) and s[5] >= f0 and s[4] <= f1), key=lambda s: s[4])
        waits[t] = w
        row = []
        for i in range(n):
            c0, c1 = f0 + i * a.step_us, f0 + (i + 1) * a.step_us
            cov = {SYSCALL: 0.0, USLEEP: 0.0}
            for s in w:
                ov = min(c1, s[5]) - max(c0, s[4])
                if ov > 0:
                    cov[s[0]] += ov
            tot = cov[SYSCALL] + cov[USLEEP]
            row.append('.' if tot < a.step_us * 0.3 else ('s' if cov[SYSCALL] >= cov[USLEEP] else 'u'))
        print('%5s %s %s' % (t, ''.join(row), names.get(t, '')))
    jobs = [s for s in sp if s[0] == SPU_JOB and s[5] >= f0 and s[4] <= f1]
    row = []
    for i in range(n):
        c0, c1 = f0 + i * a.step_us, f0 + (i + 1) * a.step_us
        row.append('#' if any(s[4] < c1 and s[5] > c0 for s in jobs) else ' ')
    print('  SPU %s' % ''.join(row))
    print()
    print('main-thread waits >= 0.3 ms: threads running (outside any wait span) in the last 0.4 ms of the wait')
    for s in waits.get(1, []):
        if s[5] - s[4] < 300.0:
            continue
        t_a = s[5] - 400.0
        run = []
        for t in tids:
            if t == 1:
                continue
            cov = sum(max(0.0, min(w[5], s[5]) - max(w[4], t_a)) for w in waits[t])
            if cov < 400.0 * 0.5:
                run.append('%d:%s' % (t, names.get(t, '?')))
        jobs_in = [j for j in jobs if j[4] < s[5] and j[5] > t_a]
        print('  +%5.2f..+%5.2f  %s@%08X  running: %s%s' % ((s[4] - f0) / 1000.0, (s[5] - f0) / 1000.0,
              'syscall' if s[0] == SYSCALL else 'usleep ', s[3], ' '.join(run) or '-', '  [+SPU jobs]' if jobs_in else ''))


if __name__ == '__main__':
    main()
