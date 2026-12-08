"""Cut a PS3_SAMPLE_RVAS dump to the heavy seconds of a held presentation (heavy_ft.ps1, SAMP=...).

    python heavy_samp.py <samp.txt> <tick.txt> <marks.txt> <series.csv> <out.txt> [--min-draws 12500] [--max-draws 0] [--tid-lines]

The dump is a list of blocks: a "# <host tick ms>" line FOLLOWED by the samples ("<rva>" or "<rva> <tid>") taken up to that
tick. The samples of a block are taken as evenly spread between the previous block's tick and its own. The series gives, for every second of the presentation,
the draws of the window title; the marks file gives the second (since the launch) at which the presentation began; the tick
file the host tick at the launch (GetTickCount64, the same clock as the dump's). Samples whose time falls in a second with
at least --min-draws draws (and at most --max-draws when given) are written to <out.txt> with the "# mod" / "# tid" lines,
ready for scripts/samp_resolve.py --rvas <out.txt> --map <map> [--by-thread].
"""
import argparse
import csv


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('samp'); ap.add_argument('tick'); ap.add_argument('marks'); ap.add_argument('series'); ap.add_argument('out')
    ap.add_argument('--min-draws', type=int, default=12500)
    ap.add_argument('--max-draws', type=int, default=0)
    a = ap.parse_args()
    launch = int(open(a.tick).read().strip())
    pres = None
    for line in open(a.marks):
        p = line.split(' ', 2)
        if len(p) == 3 and p[2].strip() == 'presentation begin':
            pres = float(p[1].rstrip('s').replace(',', '.').replace(' ', '').replace('\xa0', ''))
    if pres is None:
        raise SystemExit('no "presentation begin" mark')
    heavy = []          # (tick0, tick1) of the heavy seconds: sample i of the series covers [i-1, i] s after the mark
    for row in csv.DictReader(open(a.series)):
        if row['phase'] != 'presentation':
            continue
        d = int(row['draws'])
        if d >= a.min_draws and (not a.max_draws or d <= a.max_draws):
            s = int(row['second'])
            heavy.append((launch + (pres + s - 1) * 1000.0, launch + (pres + s) * 1000.0))
    print('presentation begins %.0f s after the launch; %d seconds kept' % (pres, len(heavy)))

    def is_heavy(t):
        for t0, t1 in heavy:
            if t0 <= t < t1:
                return True
        return False

    # The runtime writes "# <tick> ms" and THEN the samples taken up to that tick (samp_rva_flush, ppu_loader.cpp): the
    # samples that follow the line of tick T(k) were taken between T(k-1) and T(k). Until 2026-12-08 22 h this script read
    # the line as the END of the samples above it, so every sample was placed one block (10 s) late and the "heavy" cut
    # was the 10 s before each heavy shot (found with a trace of the same run: its per-second GPU waits match the
    # profile's wait_for_gpu share exactly, 10 s apart).
    kept, total = 0, 0
    block, prev_tick, tick = [], None, None

    def close_block():
        nonlocal kept, total
        if prev_tick is None or tick is None or not block:
            return
        n = len(block)
        for i, s in enumerate(block):
            total += 1
            if is_heavy(prev_tick + (tick - prev_tick) * (i + 0.5) / n):
                out.write(s + '\n'); kept += 1

    out = open(a.out, 'w')
    out.write('# 1 ms\n')       # lane_prof.py reads the samples AFTER a block line, samp_resolve.py the ones before
    for line in open(a.samp):
        line = line.rstrip('\n')
        if line.startswith('# mod') or line.startswith('# tid'):
            out.write(line + '\n')
            continue
        if line.startswith('# ') and line.endswith(' ms'):
            close_block()
            prev_tick, tick = tick, int(line.split()[1])
            block = []
            continue
        if line:
            block.append(line)
    close_block()
    out.write('# 2 ms\n')
    out.close()
    print('samples kept %d of %d' % (kept, total))


if __name__ == '__main__':
    main()
