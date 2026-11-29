import re, glob, sys, collections
d = sys.argv[1]
setre = re.compile(r"^\s*\{ (\w+) a = .*?; (\w+) b = .*?; uint32_t cr_val = .*?ctx->cr = \(ctx->cr & ~\(0xFu << (\d+)\)\) \| \(cr_val << \d+\); \}\s*$")
brre = re.compile(r"^\s*if \((?:\()?(!)?\(\(ctx->cr >> (\d+)\) & 1\)\)?\) goto (loc_\w+);")
tot = adj = fwd = back = 0; kinds = collections.Counter()
for f in sorted(glob.glob(d + '/ppu_recomp_0*.cpp')):
    lines = open(f, encoding='latin-1').read().split('\n')
    for i, l in enumerate(lines):
        m = setre.match(l)
        if not m: continue
        tot += 1
        kinds[m.group(1)] += 1
        if i + 1 < len(lines):
            b = brre.match(lines[i + 1])
            if b and (int(b.group(2)) & ~3) == int(m.group(3)):
                adj += 1
print('compares:', tot, 'types:', dict(kinds))
print('immediately followed by a bit branch on the same field:', adj, '(%.1f%%)' % (100.0 * adj / max(tot, 1)))
