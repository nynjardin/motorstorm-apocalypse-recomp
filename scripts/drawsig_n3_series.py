"""Count of 3-index non-indexed draws (and all draws) per recorded frame, for two runs side by side.
   python n3_series.py a.bin b.bin [step=40]"""
import sys, struct, collections
import numpy as np

def series(path):
    data = open(path, 'rb').read(); pos = 0; out = []
    while pos + 16 <= len(data):
        magic, fno, tick, nr = struct.unpack_from('<4I', data, pos); pos += 16
        if magic != 0x47495344 or pos + 24 * nr > len(data): break
        r = np.frombuffer(data, dtype='<u4', count=6 * nr, offset=pos).reshape(nr, 6)
        pos += 24 * nr
        rt = collections.Counter(r[:, 0].tolist()).most_common(1)[0][0]
        m = r[r[:, 0] == rt]
        out.append((fno, tick, nr, int(((m[:, 4] == 3) & (m[:, 3] == 0)).sum()), len(m)))
    return out

a = series(sys.argv[1]); b = series(sys.argv[2]); step = int(sys.argv[3]) if len(sys.argv) > 3 else 40
print('blocks: A %d, B %d' % (len(a), len(b)))
print(' blk |  A: draws  main  n3  |  B: draws  main  n3')
for i in range(0, max(len(a), len(b)), step):
    ra = a[i] if i < len(a) else None; rb = b[i] if i < len(b) else None
    f = lambda r: '%6d %5d %4d' % (r[2], r[4], r[3]) if r else '     -     -    -'
    print('%4d |  %s  |  %s' % (i, f(ra), f(rb)))
