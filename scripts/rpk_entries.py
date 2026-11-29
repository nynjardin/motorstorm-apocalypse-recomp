"""List the entries of an EVOSBIG resource pack (.rpk) of MotorStorm: Apocalypse (see rpk_dir.py for the layout).
usage: rpk_entries.py <file.rpk> [--types] [--type N [--first N]] [--names-like REGEX]

Entry (variable length, big-endian), table right after the NUL-separated name table of the header block, ending with 0x99999999:
   +0  u16 type      (0x05 = texture; the others are listed by --types)
   +2  6 bytes id    (48-bit hash)
   +8  u32 size      +12 u32 file offset of the data
  +16  u32 N, then N x u32 (name offset + 1 in the name table)     then u16 M, then M x u32 (second list, meaning not decoded)
"""
import sys, struct, collections, re

path = sys.argv[1]
args = sys.argv[2:]
d = open(path, 'rb').read()
hsize, hoff = struct.unpack_from('>II', d, 0x1E)
blk_end = hoff + hsize

names_start = hoff + 0x34
pos = names_start; ofs = {}
while True:
    e = d.find(b'\x00', pos)
    s = d[pos:e]
    if s and not all(32 <= c < 127 for c in s): break
    ofs[pos - names_start] = s.decode(); pos = e + 1
table_start = pos

def parse(p):
    t, = struct.unpack_from('>H', d, p)
    ident = d[p + 2:p + 8].hex()
    size, off = struct.unpack_from('>II', d, p + 8)
    if t > 0xFF or off > len(d) or size > len(d) - off: return None
    q = p + 16
    k, = struct.unpack_from('>H', d, q); q += 2
    if k > 20000: return None
    refs = [(struct.unpack_from('>H', d, q + 8 * i)[0], d[q + 8 * i + 2:q + 8 * i + 8].hex()) for i in range(k)]; q += 8 * k
    n, = struct.unpack_from('>H', d, q); q += 2
    if n > 4000: return None
    a = list(struct.unpack_from('>%dI' % n, d, q)); q += 4 * n
    m, = struct.unpack_from('>H', d, q); q += 2
    if m > 4000: return None
    b = list(struct.unpack_from('>%dI' % m, d, q)); q += 4 * m
    return (t, ident, size, off, a, b, refs), q

# first record: the table starts at the first position where parsing chains for a while
p0 = None
for p in range(table_start - 24, table_start + 64):
    q = p; ok = 0
    for _ in range(6):
        r = parse(q)
        if not r: break
        q = r[1]; ok += 1
    if ok == 6: p0 = p; break
recs = []
p = p0
while p + 20 < blk_end:
    r = parse(p)
    if not r: break
    recs.append(r[0]); p = r[1]
print('names: %d (0x%X-0x%X); %d entries from 0x%X, parsing stopped at 0x%X (block ends 0x%X, bytes there %s)' % (
    len(ofs), names_start, table_start, len(recs), p0, p, blk_end, d[p:p + 4].hex()))

def nm(v): return ofs.get(v - 1, '?')
if '--types' in args or len(args) == 0:
    c = collections.Counter(r[0] for r in recs); sz = collections.Counter()
    for r in recs: sz[r[0]] += r[2]
    for t, n in sorted(c.items()):
        ex = next(r for r in recs if r[0] == t)
        print('  type 0x%02X: %5d entries, %11d bytes; e.g. size %d, names %s, second %s' % (
            t, n, sz[t], ex[2], [nm(v)[:48] for v in ex[4]][:2], ex[5][:3]))
for i, a in enumerate(args):
    if a == '--type':
        want = int(args[i + 1], 0); first = int(args[args.index('--first') + 1]) if '--first' in args else 12
        k = 0
        for r in recs:
            if r[0] != want: continue
            print('  0x%02X %s size %8d at 0x%08X  %s | second %s' % (r[0], r[1], r[2], r[3], [nm(v)[:60] for v in r[4]], r[5][:4]))
            k += 1
            if k >= first: break
    if a == '--names-like':
        rx = re.compile(args[i + 1], re.I); k = 0
        for r in recs:
            lab = [nm(v) for v in r[4]]
            if any(rx.search(x) for x in lab):
                print('  0x%02X size %8d at 0x%08X  %s' % (r[0], r[2], r[3], lab[:2])); k += 1
                if k >= 20: break
