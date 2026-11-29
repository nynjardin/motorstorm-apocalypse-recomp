"""Is the cost of a WWS job stable from one frame to the next? (trace made with PS3_FTRACE_JOBKEY=1, toolkit patch #78)

  python scripts/ftrace_jobkey.py <trace.txt> [--img 227] [--top 12]

With PS3_FTRACE_JOBKEY=1 the `b` field of every kind-16 span (one WWS job) is the EA of the job's object block (entry 1 of the
record body), not its entry pc: the same object keeps the same key from frame to frame. The script groups the spans of the
module `--img` by key and tells:

 1. how many keys, how many jobs per frame, how many frames each key appears in;
 2. the spread of each key's duration against its own median (a key whose duration jumps around cannot be scheduled by history);
 3. the predictive value of history: for every job, its duration against the median duration of the SAME key in the previous
    frames (correlation, and the saving of a "predicted longest first" order against the real order, by the list-schedule
    simulation of ftrace_sched.py: all jobs of a frame released together, same number of lanes).

Frame = between two flip requests (kind 9), as in ftrace_sched.py. Companion of scripts/ftrace_sched.py.
"""
import argparse
import bisect
import collections
import heapq
import statistics

SPU_JOB, FLIP_REQ = 16, 9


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


def makespan(order, lanes):
    """Jobs (start, dur) taken in `order` by the first free lane; returns the phase length."""
    h = [0.0] * lanes
    heapq.heapify(h)
    for d in order:
        t = heapq.heappop(h)
        heapq.heappush(h, t + d)
    return max(h)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('trace')
    ap.add_argument('--img', type=int, default=227)
    ap.add_argument('--lanes', type=int, default=4)
    ap.add_argument('--top', type=int, default=12)
    a = ap.parse_args()
    spans = load(a.trace)
    flips = sorted(s[5] for s in spans if s[0] == FLIP_REQ)
    jobs = [s for s in spans if s[0] == SPU_JOB and s[2] == a.img]
    if not jobs:
        print('no job spans for img', a.img)
        return
    frames = collections.defaultdict(list)
    for s in jobs:
        f = bisect.bisect_right(flips, s[4])
        frames[f].append((s[3] & 0x7FFFFFFF, (s[5] - s[4]) / 1000.0, s[4]))   # key, ms, start
    fr = sorted(frames)
    keys = collections.defaultdict(list)
    for f in fr:
        for key, d, _ in frames[f]:
            keys[key].append(d)
    print('%s: %d spans of img %d, %d frames, %d distinct keys (jobs per frame: median %d)' % (
        a.trace, len(jobs), a.img, len(fr), len(keys), statistics.median(len(frames[f]) for f in fr)))
    pres = collections.Counter()
    for f in fr:
        for key in {k for k, _, _ in frames[f]}:
            pres[key] += 1
    print(' keys seen in >= 50%% of the frames: %d ; in >= 10%%: %d ; in a single frame: %d' % (
        sum(1 for v in pres.values() if v >= len(fr) / 2), sum(1 for v in pres.values() if v >= len(fr) / 10),
        sum(1 for v in pres.values() if v == 1)))
    print(' the heaviest keys (median ms, p10-p90, frames):')
    rows = sorted(((statistics.median(v), key, v) for key, v in keys.items() if len(v) >= 5), reverse=True)
    for med, key, v in rows[:a.top]:
        v = sorted(v)
        print('   %08X  median %.2f  p10 %.2f  p90 %.2f  n=%d' % (key, med, v[len(v) // 10], v[len(v) * 9 // 10], len(v)))

    # history predictor: median of the same key over the previous frames (up to 8)
    hist = collections.defaultdict(list)
    xs, ys = [], []
    gain_real, gain_pred, gain_best, nfr = [], [], [], 0
    for f in fr:
        cur = frames[f]
        pred = []
        for key, d, _ in cur:
            h = hist.get(key)
            pred.append(statistics.median(h[-8:]) if h else None)
        known = [(p, d) for p, (k, d, _) in zip(pred, cur) if p is not None]
        for p, d in known:
            xs.append(p)
            ys.append(d)
        if len(known) == len(cur) and len(cur) >= 8:
            real = [d for _, d, _ in sorted(cur, key=lambda j: j[2])]          # real start order
            by_pred = [d for _, d in sorted(known, key=lambda t: -t[0])]       # predicted longest first
            best = sorted(real, reverse=True)
            gain_real.append(makespan(real, a.lanes))
            gain_pred.append(makespan(by_pred, a.lanes))
            gain_best.append(makespan(best, a.lanes))
            nfr += 1
        for key, d, _ in cur:
            hist[key].append(d)
    print(' predictor "median of the same key over the last 8 frames": %d jobs with a history, correlation with the real duration %.2f' % (
        len(xs), corr(xs, ys)))
    if nfr:
        print(' %d frames fully predictable; list-schedule on %d lanes, phase length (median): real order %.1f ms, predicted longest-first %.1f ms, perfect longest-first %.1f ms' % (
            nfr, a.lanes, statistics.median(gain_real), statistics.median(gain_pred), statistics.median(gain_best)))


if __name__ == '__main__':
    main()
