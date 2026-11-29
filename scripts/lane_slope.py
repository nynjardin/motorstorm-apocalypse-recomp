"""Per-frame lane work (kind 4 spans, summed over lanes) against frame length (flip to flip).
usage: lane_slope.py <trace> [<trace> ...]
Prints, per trace: median frame, median lane work per frame, the least-squares slope of frame length on
lane work across frames (ms of frame per ms of lane work) and the correlation."""
import sys, bisect, statistics

SPU_BUSY, FLIP = 4, 9

def load(path):
    spans = []
    with open(path) as f:
        for line in f:
            if line.startswith('#') or line.startswith('T '):
                continue
            k, who, a, b, t0, t1 = line.split()
            spans.append((int(k), int(who), int(a, 16), int(b, 16), float(t0), float(t1)))
    return spans

def fit(xs, ys):
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    sxy = sum((x - mx) * (y - my) for x, y in zip(xs, ys))
    syy = sum((y - my) ** 2 for y in ys)
    slope = sxy / sxx if sxx else 0.0
    r = sxy / (sxx * syy) ** 0.5 if sxx and syy else 0.0
    return slope, r

for path in sys.argv[1:]:
    spans = load(path)
    flips = sorted(s[4] for s in spans if s[0] == FLIP)
    if len(flips) < 6:
        print(path, 'not enough frames'); continue
    busy = sorted((s[4], s[5]) for s in spans if s[0] == SPU_BUSY)
    starts = [b[0] for b in busy]
    xs, ys = [], []
    for f0, f1 in zip(flips, flips[1:]):
        w = 0.0
        i = bisect.bisect_left(starts, f0 - 60000)
        while i < len(busy) and busy[i][0] < f1:
            t0, t1 = busy[i]
            w += max(0.0, min(t1, f1) - max(t0, f0))
            i += 1
        xs.append(w / 1e3); ys.append((f1 - f0) / 1e3)
    sl, r = fit(xs, ys)
    print('%-34s frames %3d | frame med %5.1f ms | lane work med %5.1f ms | slope %.2f ms/ms | r %.2f' % (
        path.replace('\\', '/').split('/')[-1], len(xs), statistics.median(ys), statistics.median(xs), sl, r))
