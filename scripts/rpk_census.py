"""Census of the shader objects (type 0x1D, "SHO") in every .rpk of a MotorStorm: Apocalypse archive, from the pack headers only.
usage: rpk_census.py <ms3.psarc> [name-regex] [--csv out.csv]

Reads the first blocks of each pack (the directory), then the 40 first bytes of each shader entry would need the whole data:
here only the directory is used (count, bytes, ids). Unique ids tell how many shaders are shared between packs."""
import sys, os, re, struct, zlib, collections
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import rpk_lib

# Psarc reader of scripts/psarc.py (that file runs its command line on import: not importable)
src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), 'psarc.py'), encoding='utf-8').read()
src = src.split("a = Psarc(sys.argv[1])")[0]
ns = {}
exec(compile(src, 'psarc_class', 'exec'), ns)
Psarc = ns['Psarc']

path = sys.argv[1]
rx = re.compile(sys.argv[2], re.I) if len(sys.argv) > 2 and not sys.argv[2].startswith('--') else re.compile(r'\.rpk$', re.I)
csv = sys.argv[sys.argv.index('--csv') + 1] if '--csv' in sys.argv else None
a = Psarc(path)
ids = collections.defaultdict(set)         # shader id -> packs
total = collections.Counter()
per_pack = []
n_packs = 0
bad = 0
for i, nm in enumerate(a.names[1:], 1):
    if i >= len(a.ent) or not rx.search(nm) or not nm.lower().endswith('.rpk'):
        continue
    size = a.ent[i][1]
    if size < 0x100:
        continue
    head = a.read(i, limit=0x10000)
    if head[:8] != b'EVOSBIG ':
        continue
    need = rpk_lib.header_extent(head)
    if need > len(head):
        head = a.read(i, limit=need)
    try:
        names, recs = rpk_lib.parse_head(head)
    except struct.error:
        bad += 1
        continue
    n_packs += 1
    sh = [r for r in recs if r[0] == 0x1D]
    for r in sh:
        ids[r[1]].add(nm)
    total['entries'] += len(recs); total['sho'] += len(sh); total['sho_bytes'] += sum(r[2] for r in sh)
    per_pack.append((len(sh), sum(r[2] for r in sh), nm, len(recs)))
print('packs read %d (unparsed %d); entries %d; shader objects %d (%.1f MB); unique shader ids %d' % (
    n_packs, bad, total['entries'], total['sho'], total['sho_bytes'] / 1048576.0, len(ids)))
shared = collections.Counter(len(v) for v in ids.values())
print('ids by number of packs holding them:', sorted(shared.items())[:8], '...')
per_pack.sort(reverse=True)
for n, b, nm, ne in per_pack[:12]:
    print('  %5d shaders %8d bytes  of %6d entries  %s' % (n, b, ne, nm))
if csv:
    with open(csv, 'w') as f:
        for n, b, nm, ne in per_pack:
            f.write('%s,%d,%d,%d\n' % (nm, n, b, ne))
