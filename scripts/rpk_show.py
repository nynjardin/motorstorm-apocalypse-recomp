"""Hexdump the data of the first entries of a type in an EVOSBIG pack (uses rpk_entries.py's parser by import-free copy).
usage: rpk_show.py <file.rpk> <type hex> [index=0] [bytes=192]"""
import sys, struct, runpy, io, contextlib

path, want = sys.argv[1], int(sys.argv[2], 16)
idx = int(sys.argv[3]) if len(sys.argv) > 3 else 0
nb = int(sys.argv[4]) if len(sys.argv) > 4 else 192
sys.argv = ['rpk_entries.py', path, '--none']
buf = io.StringIO()
with contextlib.redirect_stdout(buf):
    g = runpy.run_path(r'I:\Projets\Recomp\MotorStorm\scripts\rpk_entries.py')
recs, d = g['recs'], g['d']
sel = [r for r in recs if r[0] == want]
r = sel[idx]
print('type 0x%02X id %s size %d at 0x%X, refs %s, names %s, second %s' % (r[0], r[1], r[2], r[3], r[6][:6], r[4], r[5][:4]))
data = d[r[3]:r[3] + min(r[2], nb)]
for a in range(0, len(data), 16):
    row = data[a:a + 16]
    print('  %04X  %s  %s' % (a, row.hex(' '), ''.join(chr(c) if 32 <= c < 127 else '.' for c in row)))
