"""Compare the runs of a heavy_ft.ps1 folder on the heavy shot only.

    python heavy_cmp.py <out dir> [--min-draws 12500] [--min-227 65]

Per run (log_<n>_<label>.log gives the list): from the per-second series of race_perf_106 (the newest
E:/ms_perf/race_perf_shots/*_hv_<n>_<label>_series.csv), the presentation seconds with at least --min-draws draws: how
many, FPS median / mean / min. From the frame trace ft_<n>_<label>.txt when there is one, the frames whose renderablejob
(module 227) time is at least --min-227 ms (the same scene whatever the speed): frame median, end of the FIFO drain,
end of the recording, end of the last job, the main thread's wait for the FIFO (7FB398), all in ms after the flip request.
"""
import argparse
import bisect
import csv
import glob
import os
import statistics as st


def series(label, min_draws):
    files = sorted(glob.glob('E:/ms_perf/race_perf_shots/*_hv_%s_series.csv' % label), key=os.path.getmtime)
    if not files:
        return None
    fps, alld = [], []
    for row in csv.DictReader(open(files[-1])):
        if row['phase'] != 'presentation':
            continue
        alld.append(float(row['fps']))
        if int(row['draws']) >= min_draws:
            fps.append(float(row['fps']))
    return fps, alld


def trace(path, min227):
    sp = []
    for line in open(path):
        if line[0] in '#T':
            continue
        k, who, a, b, t0, t1 = line.split()
        k = int(k)
        if k in (2, 7, 9, 11, 12, 14, 16):
            sp.append((k, int(who), int(a, 16), int(b, 16), float(t0) / 1e3, float(t1) / 1e3))
    req = sorted(s[4] for s in sp if s[0] == 9)
    by = {}
    for s in sp:
        by.setdefault(s[0], []).append(s)
    for k in by:
        by[k].sort(key=lambda s: s[4])
    starts = {k: [s[4] for s in v] for k, v in by.items()}

    def inframe(k, a, b):
        v = by.get(k, [])
        i = bisect.bisect_left(starts.get(k, []), a - 80.0)
        out = []
        while i < len(v) and v[i][4] < b:
            if v[i][5] > a:
                out.append(v[i])
            i += 1
        return out

    agg = {}
    for i in range(len(req) - 1):
        a, b = req[i], req[i + 1]
        jobs = [s for s in inframe(16, a, b) if s[4] >= a and s[5] <= b]
        t227 = sum(s[5] - s[4] for s in jobs if s[2] == 227)
        if t227 < min227:
            continue
        agg.setdefault('frame', []).append(b - a)
        agg.setdefault('227 ms', []).append(t227)
        dr = [s for s in inframe(7, a, b) if s[5] - s[4] > 1.0]
        if dr:
            agg.setdefault('drain end', []).append(dr[-1][5] - a)
            agg.setdefault('drain busy', []).append(sum(min(s[5], b) - max(s[4], a) for s in dr))
        e1 = [s for s in inframe(11, a, b) if s[2] == 1 and s[4] >= a]
        if e1:
            agg.setdefault('record end', []).append(e1[0][5] - a)
            agg.setdefault('record len', []).append(e1[0][5] - e1[0][4])
        if jobs:
            agg.setdefault('job end', []).append(max(s[5] for s in jobs) - a)
        w1 = [s for s in inframe(2, a, b) if s[1] == 1 and s[3] == 0x7FB398]
        agg.setdefault('fifo wait', []).append(sum(s[5] - s[4] for s in w1))
        # The handoff of the frame to the render worker (render_frame_dispatch, on the FIFO thread, inside its drain): it
        # waits for the worker to end the frame before (kind 12, a = 2), then for the GPU to end it too (a = 1). Kind 14 =
        # the GPU's tail behind the worker's recording.
        hw = [s for s in inframe(12, a, b) if s[2] == 2 and s[4] >= a]
        hg = [s for s in inframe(12, a, b) if s[2] == 1 and s[4] >= a]
        if hw:
            agg.setdefault('hand worker', []).append(sum(s[5] - s[4] for s in hw))
            agg.setdefault('hand at', []).append(hw[0][4] - a)
        if hg:
            agg.setdefault('hand gpu', []).append(sum(s[5] - s[4] for s in hg))
        gt = [s for s in inframe(14, a, b) if s[4] >= a]
        if gt:
            agg.setdefault('gpu tail', []).append(sum(s[5] - s[4] for s in gt))
            agg.setdefault('gpu end', []).append(gt[-1][5] - a)
    return agg


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('out')
    ap.add_argument('--min-draws', type=int, default=12500)
    ap.add_argument('--min-227', type=float, default=65.0)
    a = ap.parse_args()
    labels = sorted((f[4:-4] for f in os.listdir(a.out) if f.startswith('log_') and f.endswith('.log')),
                    key=lambda s: int(s.split('_')[0]))
    for lab in labels:
        s = series(lab, a.min_draws)
        line = '%-14s' % lab
        if s and s[0]:
            line += ' heavy s %2d  fps med %5.2f mean %5.2f min %5.2f | all pres med %5.2f' % (
                len(s[0]), st.median(s[0]), st.mean(s[0]), min(s[0]), st.median(s[1]))
        ft = os.path.join(a.out, 'ft_%s.txt' % lab)
        if os.path.exists(ft):
            g = trace(ft, a.min_227)
            if g.get('frame'):
                line += '\n               trace: %d heavy frames, median %.1f ms |' % (len(g['frame']), st.median(g['frame']))
                for k in ('227 ms', 'drain busy', 'drain end', 'record len', 'record end', 'job end', 'fifo wait'):
                    if g.get(k):
                        line += ' %s %.1f' % (k, st.median(g[k]))
                if g.get('hand worker'):
                    line += '\n               handoff:'
                    for k in ('hand at', 'hand worker', 'hand gpu', 'gpu tail', 'gpu end'):
                        if g.get(k):
                            line += ' %s %.1f' % (k, st.median(g[k]))
        print(line)


if __name__ == '__main__':
    main()
