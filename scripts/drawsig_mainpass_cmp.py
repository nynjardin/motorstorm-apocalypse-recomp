"""Compare the MAIN colour pass (largest render target) of two DRAW_SIG recordings, ignoring the target address.
   python mainpass_cmp.py a.bin atick b.bin btick [top]
Prints, by index count n of a draw, how many draws each run has (only the n where they differ), sorted by index volume."""
import sys, struct, collections
import numpy as np

def load(path, tick0, nfr=60):
    data = open(path, 'rb').read(); pos = 0; fr = []
    while pos + 16 <= len(data) and len(fr) < nfr:
        magic, fno, tick, nr = struct.unpack_from('<4I', data, pos); pos += 16
        if magic != 0x47495344 or pos + 24 * nr > len(data): break
        if ((tick - tick0) & 0xFFFFFFFF) <= 0x7FFFFFFF:
            fr.append(np.frombuffer(data, dtype='<u4', count=6 * nr, offset=pos).reshape(nr, 6))
        pos += 24 * nr
    return fr

def main_pass(path, tick):
    fr = load(path, int(tick) & 0xFFFFFFFF)
    mid = sorted(fr, key=len)[len(fr) // 2]
    rts = collections.Counter(mid[:, 0].tolist())
    rt = rts.most_common(1)[0][0]
    return mid[mid[:, 0] == rt]

a = main_pass(sys.argv[1], sys.argv[2]); b = main_pass(sys.argv[3], sys.argv[4]); top = int(sys.argv[5]) if len(sys.argv) > 5 else 40
ca = collections.Counter(a[:, 4].tolist()); cb = collections.Counter(b[:, 4].tolist())
print('A main pass: %d draws, %d indices ; B: %d draws, %d indices' % (len(a), int(a[:, 4].sum()), len(b), int(b[:, 4].sum())))
rows = []
for n in set(ca) | set(cb):
    d = ca.get(n, 0) - cb.get(n, 0)
    if d: rows.append((n, ca.get(n, 0), cb.get(n, 0), d))
rows.sort(key=lambda r: -abs(r[3]) * max(r[0], 1))
print('index count n: draws in A, draws in B, A-B  (sorted by |diff| * n)')
for r in rows[:top]:
    print('  n %6d : %4d %4d  %+d' % r)
small = sum(r[3] for r in rows if r[0] <= 12)
print('sum of A-B over draws with n <= 12 (sprites / lights / decals): %+d ; over n > 12: %+d' % (small, sum(r[3] for r in rows if r[0] > 12)))
