"""Lane profile analysis of a PS3_SAMPLE_RVAS file (PS3_SAMPLE_NAME=sp run).
usage: lane_prof.py <rvas> <map> [--from-block N] [--to-block M] [--thread-name 'spurs pm'] [--top 40] [--module <hash>]
Groups samples by thread name, then by module (jobmod_<hash>_e<entry>) / runtime symbol; --module lists the functions of one module."""
import argparse, bisect, re, sys
from collections import defaultdict

ap = argparse.ArgumentParser()
ap.add_argument("rvas"); ap.add_argument("map")
ap.add_argument("--from-block", type=int, default=0)
ap.add_argument("--to-block", type=int, default=10**9)
ap.add_argument("--thread-name", default="spurs pm")
ap.add_argument("--top", type=int, default=40)
ap.add_argument("--module", default="")
ap.add_argument("--blocks", action="store_true")
a = ap.parse_args()

base = 0x140000000; syms = []; pub = False
for line in open(a.map, "r", encoding="latin-1"):
    if "Preferred load address is" in line: base = int(line.split()[-1], 16)
    if "Publics by Value" in line: pub = True; continue
    if not pub: continue
    p = line.split()
    if len(p) < 3 or ":" not in p[0]: continue
    try: va = int(p[2], 16)
    except ValueError: continue
    if va >= base: syms.append((va - base, p[1]))
syms.sort(); rv = [s[0] for s in syms]; nm = [s[1] for s in syms]
def sym(r):
    if r == 0: return "<outside exe>"
    if (r & 0xFFFFFF00) == 0xFFFFFF00: return "<dll %d>" % (r & 0xFF)
    i = bisect.bisect_right(rv, r) - 1
    return nm[i] if i >= 0 else "?"

tn = {}; blocks = []; cur = []
for line in open(a.rvas, "r"):
    line = line.strip()
    if not line: continue
    if line.startswith("# mod "): continue
    if line.startswith("# tid "):
        p = line.split(" ", 3); tn[int(p[2])] = p[3]; continue
    if line.startswith("#"):
        blocks.append((int(line[1:].split()[0]), cur)); cur = []   # NB: samples FOLLOW their "# ms" line
    else:
        p = line.split(); cur.append((int(p[1]) if len(p) > 1 else 0, int(p[0], 16)))
blocks.append((0, cur))
# the samples of block k follow the k-th "# ms" line: shift
ts = [b[0] for b in blocks]; sm = [b[1] for b in blocks]
# blocks[i] = (ts of the "# ms" line i, samples BEFORE the line i) -> the samples after line i are in blocks[i+1][1]
blk = [(ts[i], sm[i + 1] if i + 1 < len(sm) else []) for i in range(len(ts) - 1)]
if a.blocks:
    t0 = blk[0][0]
    for i, (t, s) in enumerate(blk):
        c = defaultdict(int)
        for tid, r in s: c[tn.get(tid, "?")] += 1
        print(i, "t+%.1fs" % ((t - t0) / 1000), len(s), dict(c))
    sys.exit()
agg = defaultdict(int); tot = 0; wait = 0
bymod = defaultdict(int); fn_of_mod = defaultdict(int); runtime = defaultdict(int)
for i, (t, s) in enumerate(blk):
    if i < a.from_block or i > a.to_block: continue
    for tid, r in s:
        if tn.get(tid, "?") != a.thread_name: continue
        n = sym(r); tot += 1
        m = re.match(r"(jobmod_[0-9a-f]+_e[0-9A-F]+)_(spu_func_[0-9A-F]+)", n)
        if m:
            bymod[m.group(1)] += 1
            if a.module and a.module in m.group(1): fn_of_mod[m.group(2)] += 1
        else:
            runtime[n] += 1
print("samples (thread %r, blocks %d..%d): %d" % (a.thread_name, a.from_block, a.to_block, tot))
lifted = sum(bymod.values())
print("lifted job code: %d (%.1f%%), runtime / other: %d (%.1f%%)" % (lifted, 100 * lifted / max(tot, 1), tot - lifted, 100 * (tot - lifted) / max(tot, 1)))
print("--- by module")
for k, v in sorted(bymod.items(), key=lambda x: -x[1])[:15]: print("%5.1f%% %7d %s" % (100 * v / max(tot, 1), v, k))
print("--- runtime / non-lifted")
for k, v in sorted(runtime.items(), key=lambda x: -x[1])[:a.top]: print("%5.1f%% %7d %s" % (100 * v / max(tot, 1), v, k))
if a.module:
    mt = sum(fn_of_mod.values())
    print("--- functions of module %s (%d samples)" % (a.module, mt))
    for k, v in sorted(fn_of_mod.items(), key=lambda x: -x[1])[:a.top]: print("%5.1f%% %7d %s" % (100 * v / max(mt, 1), v, k))
