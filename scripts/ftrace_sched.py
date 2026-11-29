"""Scheduling view of a PS3_FTRACE trace: what bounds the frame, and would another job order help?

  python scripts/ftrace_sched.py <trace.txt> [--imgs 227,221] [--lanes 4] [--tid 1]

Needs the per-job spans (kind 16, toolkit patch #39). Frame = between two flip requests (kind 9).
Module ids: scripts/jobmod_names.py (227 renderablejob, 221 pvsjob, 231 dxtblendjob...). For each module of --imgs:

 1. Critical path: per frame the longest job of the module, the main thread's wait at the two 1.06 sites
    (usleep@0067DF90 = the tail, behind the last renderablejob; usleep@00E9B9A4 = the big job batch), and how
    the frame length follows them (correlation, slope).
 2. Dispatch order: jobs start in queue order (a lane takes the next one when it is free). Rank, by start time,
    of the longest job, and the median duration by rank: durations that grow with the rank = the heavy jobs
    are queued last, the worst order for the length of the phase.
 3. What-if: the real length of the module's phase (first job start to last job end) against a longest-first
    list schedule of the very same job durations on the same lanes, all jobs assumed released at the phase
    start. The difference is an UPPER bound of what a better order could save (in the game some jobs are
    released later: dependencies, which the simulation ignores).

First use (2026-11-28, Therapie shopping presentation against the bridge): docs/journal/2026-11-28.md.
Companions: ftrace_idle.py (who waits for whom), ftrace_jobs.py (jobs per module, `--site e9b9a4` on 1.06),
ftrace_timeline.py (one frame as text).
"""
import argparse
import bisect
import collections
import heapq
import statistics

SYSCALL, USLEEP, SPU_JOB, FLIP_REQ = 1, 2, 16, 9
SITE_TAIL, SITE_BATCH = 0x67DF90, 0xE9B9A4


def load(path):
    spans = []
    with open(path) as f:
        for line in f:
            if line[0] in '#T':
                continue
            k, who, a, b, t0, t1 = line.split()
            spans.append((int(k), int(who), int(a, 16), int(b, 16), float(t0), float(t1)))
    return spans


def corr(xs, ys):
    if len(xs) < 3:
        return float('nan')
    mx, my = statistics.mean(xs), statistics.mean(ys)
    sx = sum((x - mx) ** 2 for x in xs) ** 0.5
    sy = sum((y - my) ** 2 for y in ys) ** 0.5
    return sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / (sx * sy) if sx and sy else float('nan')


def lpt(durs, lanes):
    h = [0.0] * lanes
    heapq.heapify(h)
    for d in sorted(durs, reverse=True):
        t = heapq.heappop(h)
        heapq.heappush(h, t + d)
    return max(h)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('trace')
    ap.add_argument('--imgs', default='227,221')
    ap.add_argument('--lanes', type=int, default=4)
    ap.add_argument('--tid', type=int, default=1)
    args = ap.parse_args()
    sp = load(args.trace)
    flips = sorted(s[4] for s in sp if s[0] == FLIP_REQ)
    jobs = sorted((s for s in sp if s[0] == SPU_JOB), key=lambda s: s[4])
    jt = [s[4] for s in jobs]
    waits = sorted((s for s in sp if s[0] in (SYSCALL, USLEEP) and s[1] == args.tid), key=lambda s: s[4])
    wts = [s[4] for s in waits]
    frames = [(a, b) for a, b in zip(flips, flips[1:]) if (b - a) / 1000.0 <= 120]   # longer = a stall, not a frame
    print(args.trace.split('/')[-1], '|', len(frames), 'frames, median %.1f ms' % statistics.median((b - a) / 1000.0 for a, b in frames))

    def wait_at(a, b, site):
        lo, hi = bisect.bisect_left(wts, a), bisect.bisect_left(wts, b)
        return sum(min(s[5], b) - max(s[4], a) for s in waits[lo:hi] if s[3] == site and s[5] > a) / 1000.0

    # 1. critical path
    L = [(b - a) / 1000.0 for a, b in frames]
    w_tail = [wait_at(a, b, SITE_TAIL) for a, b in frames]
    w_batch = [wait_at(a, b, SITE_BATCH) for a, b in frames]
    print(' 1. main thread waits per frame: @0067DF90 (tail) median %.1f ms | @00E9B9A4 (batch) median %.1f ms | corr. with the frame length: %.2f / %.2f'
          % (statistics.median(w_tail), statistics.median(w_batch), corr(L, w_tail), corr(L, w_batch)))
    per_img = {}
    for img in [int(x) for x in args.imgs.split(',')]:
        longest, real, ideal, ranks, prof, late, framelen = [], [], [], collections.Counter(), collections.defaultdict(list), [], []
        for (a, b), fl in zip(frames, L):
            fj = sorted((s for s in jobs[bisect.bisect_left(jt, a):bisect.bisect_left(jt, b)] if s[2] == img), key=lambda s: s[4])
            if len(fj) < 3:
                continue
            durs = [(s[5] - s[4]) / 1000.0 for s in fj]
            k = max(range(len(durs)), key=lambda i: durs[i])
            longest.append(durs[k]); ranks[k] += 1; framelen.append(fl)
            for i, d in enumerate(durs):
                prof[i].append(d)
            t0, t1 = fj[0][4], max(s[5] for s in fj)
            real.append((t1 - t0) / 1000.0)
            ideal.append(lpt(durs, max(args.lanes, len({s[1] for s in fj}) and args.lanes)))
            late.append((fj[k][4] - t0) / 1000.0)
        per_img[img] = (longest, real, ideal, ranks, prof, late, framelen)
    for img, (longest, real, ideal, ranks, prof, late, framelen) in per_img.items():
        if not real:
            print(' module %d: no frame with >= 3 jobs' % img)
            continue
        n = len(real)
        slope = ''
        mx, my = statistics.mean(longest), statistics.mean(framelen)
        den = sum((x - mx) ** 2 for x in longest)
        if den:
            bs = sum((x - mx) * (y - my) for x, y in zip(longest, framelen)) / den
            slope = ', frame = %.1f + %.2f x longest' % (my - bs * mx, bs)
        print(' module %d | %d frames | longest job median %.1f ms (corr. with the frame length %.2f%s)'
              % (img, n, statistics.median(longest), corr(framelen, longest), slope))
        # 2. order
        top = ', '.join('rank %d: %d%%' % (r, 100 * c // n) for r, c in ranks.most_common(4))
        print(' 2. the longest job started at: %s ; +%.1f ms into the phase (median)' % (top, statistics.median(late)))
        print('    median duration by start rank (ms): ' + ' '.join('%d:%.1f' % (i, statistics.median(prof[i])) for i in sorted(prof) if len(prof[i]) > n // 3))
        # 3. what-if
        save = [max(0.0, r - i) for r, i in zip(real, ideal)]
        print(' 3. phase real %.1f ms, longest-first %.1f ms: upper bound of the saving median %.1f ms, mean %.1f, p90 %.1f (frame median %.1f ms)'
              % (statistics.median(real), statistics.median(ideal), statistics.median(save), statistics.mean(save),
                 sorted(save)[int(len(save) * 0.9)], statistics.median(framelen)))


main()
