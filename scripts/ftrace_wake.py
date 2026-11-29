"""How late does the main thread wake up after the SPU job it waits for has ended?  (PS3_FTRACE trace)

    python scripts/ftrace_wake.py <trace.txt> [<trace2.txt> ...] [--tid 1]

For every wait of the main thread (merged usleep polls, kind 2, and blocking syscalls, kind 1) that ENDS
while SPU job spans (kind 16) exist, the latency = end of the wait - end of the last job span that finished
before it (inside or just before the wait). A wait that ends with no job finished in the previous 1.5 ms is
skipped (it waited for something else). Reported per wait site (guest lr): waits a frame, median / p90
latency, and the total a frame (the upper bound of what an immediate wake-up would save, if every such
wait were on the critical path, which they are not all).
Written 2026-11-29 to test whether the polling granularity of the engine's usleep loops (@00E9B9A4: the
job batches, @0067DF90: the tail) costs frame time.
"""
import argparse
import bisect
import collections
import statistics

SYSCALL, USLEEP, SPU_JOB, FLIP = 1, 2, 16, 9


def load(path):
    spans = []
    for line in open(path):
        if line[0] in '#T':
            continue
        k, who, a, b, t0, t1 = line.split()
        spans.append((int(k), int(who), int(a, 16), int(b, 16), float(t0), float(t1)))
    return spans


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('traces', nargs='+')
    ap.add_argument('--tid', type=int, default=1)
    ap.add_argument('--window-us', type=float, default=1500.0)
    a = ap.parse_args()
    for path in a.traces:
        sp = load(path)
        flips = sorted(s[4] for s in sp if s[0] == FLIP)
        nfr = max(1, len(flips) - 1)
        ends = sorted(s[5] for s in sp if s[0] == SPU_JOB)
        waits = [s for s in sp if s[1] == a.tid and s[0] in (SYSCALL, USLEEP) and s[5] - s[4] >= 100.0]
        lat = collections.defaultdict(list)
        skipped = 0
        for w in waits:
            i = bisect.bisect_right(ends, w[5]) - 1      # last job end <= wait end
            if i < 0 or w[5] - ends[i] > a.window_us or ends[i] < w[4] - 100.0:
                skipped += 1
                continue
            lat[(w[0], w[3])].append((w[5] - ends[i]) / 1000.0)
        tot = sum(sum(v) for v in lat.values()) / nfr
        print('%s: %d frames, %d waits (>= 0.1 ms), %d not ended by a job, wake latency total %.2f ms a frame'
              % (path.split('\\')[-1], nfr, len(waits), skipped, tot))
        for key, v in sorted(lat.items(), key=lambda kv: -sum(kv[1])):
            v.sort()
            print('   %s@%08X  %5.2f waits/frame  latency median %.2f  p90 %.2f  max %.2f ms  total %.2f ms/frame'
                  % ('usleep ' if key[0] == USLEEP else 'syscall', key[1], len(v) / nfr, statistics.median(v),
                     v[int(len(v) * 0.9)], v[-1], sum(v) / nfr))


if __name__ == '__main__':
    main()
