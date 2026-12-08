"""Read a PORT_DMA_REC file (probe of the SPU runtime's transfers: toolkit, spu_channels.c spu_dma_rec_note).

    python dma_rec.py <dma.bin> [--img <id>] [--sites 30] [--job <n>] [--tsc-ns 0.345]

File = 4 u64 (records, tsc at arming, ms clock at arming, tsc at the dump) then 48-byte records
(t0 tsc, dt tsc of the copy (0 = not measured: a transfer through mfc_do_transfer, cmd | 0x1000), host thread, pc, ea, lsa, r0, sp,
size, cmd, image id).
Prints: the totals per image; for --img (default: the image with the most transfers) the copy time by kind and by size class, the
share of the slow copies (cache misses), the call sites (r0 = the return address of the function that issues the transfer) with
their count, bytes and copy time; --job <n>: the transfers of the n-th longest uninterrupted run of one thread, one line each.
"""
import argparse
import struct
import sys
from collections import defaultdict

ap = argparse.ArgumentParser()
ap.add_argument('file')
ap.add_argument('--img', type=int, default=-1)
ap.add_argument('--sites', type=int, default=30)
ap.add_argument('--job', type=int, default=-1)
ap.add_argument('--tsc-ns', type=float, default=0.0)
a = ap.parse_args()

raw = open(a.file, 'rb').read()
n, tsc0, ms0, tsc1 = struct.unpack_from('<4Q', raw, 0)
REC = struct.Struct('<Q7I2Hi4x')
recs = [REC.unpack_from(raw, 32 + i * REC.size) for i in range(n)]
recs = [r for r in recs if r[0]]
recs.sort(key=lambda r: r[0])
span_tsc = recs[-1][0] - recs[0][0]
ns = a.tsc_ns or 1.0 / 2.904          # i7-10700F: TSC 2.904 GHz
print('%d records over %.1f ms (%.0f transfers a ms)' % (len(recs), span_tsc * ns / 1e6, len(recs) / (span_tsc * ns / 1e6)))

by_img = defaultdict(lambda: [0, 0, 0])
for t0, dt, tid, pc, ea, lsa, r0, sp, size, cmd, img in recs:
    b = by_img[img]; b[0] += 1; b[1] += size; b[2] += dt
print('image   transfers      bytes   copy ms   (share of the window x lanes)')
for img, b in sorted(by_img.items(), key=lambda kv: -kv[1][0]):
    print('  %4d  %9d  %9d  %8.2f' % (img, b[0], b[1], b[2] * ns / 1e6))
img = a.img if a.img >= 0 else max(by_img.items(), key=lambda kv: kv[1][0])[0]
R = [r for r in recs if r[10] == img]
print()
print('== image %d: %d transfers' % (img, len(R)))


def kind(cmd):
    c = cmd & 0xFFF
    k = 'GET' if c & 0x40 else 'PUT' if c & 0x20 else 'cmd%02X' % c
    if c & 4: k += 'L'
    if cmd & 0x1000: k += '(full)'
    return k


by_kind = defaultdict(lambda: [0, 0, 0])
for r in R:
    b = by_kind[kind(r[9])]; b[0] += 1; b[1] += r[8]; b[2] += r[1]
for k, b in sorted(by_kind.items(), key=lambda kv: -kv[1][0]):
    print('  %-10s %8d transfers  %9d bytes  mean %5.0f bytes  copy %7.2f ms  mean %5.0f ns' % (k, b[0], b[1], b[1] / b[0], b[2] * ns / 1e6, b[2] * ns / b[0]))

print()
print('copy time of the measured transfers, by duration class')
classes = [(0, 15), (15, 30), (30, 60), (60, 120), (120, 250), (250, 500), (500, 1000), (1000, 1e9)]
for k in ('GET', 'PUT'):
    M = [r for r in R if kind(r[9]) == k]
    if not M:
        continue
    tot = sum(r[1] for r in M) * ns
    print('  %s: %d transfers, %.2f ms' % (k, len(M), tot / 1e6))
    for lo, hi in classes:
        C = [r for r in M if lo <= r[1] * ns < hi]
        if C:
            t = sum(r[1] for r in C) * ns
            print('     %5d-%-6s ns  %7d (%4.1f %%)  %7.2f ms (%4.1f %%)  mean size %4.0f' % (lo, ('%d' % hi) if hi < 1e9 else '', len(C), 100.0 * len(C) / len(M), t / 1e6, 100.0 * t / tot, sum(r[8] for r in C) / len(C)))

print()
print('call sites (r0 = return address of the function issuing the transfer; pc as the context has it)')
sites = defaultdict(lambda: [0, 0, 0, 0, set()])
for r in R:
    s = sites[(r[6] & 0x3FFFC, kind(r[9]))]
    s[0] += 1; s[1] += r[8]; s[2] += r[1]; s[3] += 1 if r[1] * ns >= 60 else 0; s[4].add(r[3] & 0x3FFFC)
print('     r0      kind        count     bytes  mean   copy ms  mean ns  slow(>=60ns)  pcs')
for (r0, k), s in sorted(sites.items(), key=lambda kv: -kv[1][2])[:a.sites]:
    print('  %05X  %-10s %8d %9d %5.0f  %8.2f  %7.0f  %5.1f %%   %s' % (r0, k, s[0], s[1], s[1] / s[0], s[2] * ns / 1e6, s[2] * ns / s[0], 100.0 * s[3] / s[0], ' '.join('%05X' % p for p in sorted(s[4])[:4])))

if a.job >= 0:
    by_tid = defaultdict(list)
    for r in R:
        by_tid[r[2]].append(r)
    runs = []
    for tid, L in by_tid.items():
        cur = [L[0]]
        for r in L[1:]:
            if (r[0] - cur[-1][0]) * ns > 200000:      # 0.2 ms without a transfer = another job
                runs.append(cur); cur = []
            cur.append(r)
        runs.append(cur)
    runs.sort(key=lambda L: -(L[-1][0] - L[0][0]))
    L = runs[a.job]
    print()
    print('== run %d: thread %d, %d transfers over %.2f ms' % (a.job, L[0][2], len(L), (L[-1][0] - L[0][0]) * ns / 1e6))
    t00 = L[0][0]
    for r in L[:4000]:
        print('  +%9.1f us  %-10s ea %08X  size %5d  lsa %05X  copy %5.0f ns  r0 %05X  sp %05X  pc %05X' % ((r[0] - t00) * ns / 1e3, kind(r[9]), r[4], r[8], r[5], r[1] * ns, r[6] & 0x3FFFF, r[7] & 0x3FFFF, r[3] & 0x3FFFF))
