"""Explore the directory of an EVOSBIG resource pack (.rpk) of MotorStorm: Apocalypse.
usage: rpk_dir.py <file.rpk> [--hdr]      header block, name table, then a dump of what follows the names

File layout found so far (particleeffectshaders.rpk, 2026-11-29; big-endian):
  0x00  "EVOSBIG " + u32 len + "Resource PacK file"
  0x1E  u32 header size (0x29B0C there)     0x22  u32 offset of the header block (0x26)
  0x26  header block: "EVOSBIG " + u16 version + 6 bytes + u16 + counts ..., then the NAME table (NUL separated)
"""
import sys, re, struct

path = sys.argv[1]
d = open(path, 'rb').read()
print('size', len(d))
hsize, hoff = struct.unpack_from('>II', d, 0x1E)
print('header size 0x%X at offset 0x%X -> block ends at 0x%X' % (hsize, hoff, hoff + hsize))
blk = d[hoff:hoff + hsize]

def hexdump(buf, base, n, w=16):
    for a in range(0, n, w):
        row = buf[a:a + w]
        print('  %08X  %s  %s' % (base + a, row.hex(' '), ''.join(chr(c) if 32 <= c < 127 else '.' for c in row)))

print('first 0x40 bytes of the block:')
hexdump(blk, hoff, 0x40)
# the name table: NUL-separated strings from the first name on; find where printable runs stop being dense
names_start = blk.index(b'\x00', 0x30)  # approximate
m = re.search(rb'[a-z_0-9]{3,}\.(dds|fx)\x00', blk)
names_start = m.start()
print('first name at block offset 0x%X' % names_start)
# walk strings
pos = names_start
count = 0
last_good = pos
while pos < len(blk):
    e = blk.find(b'\x00', pos)
    if e < 0: break
    s = blk[pos:e]
    if len(s) == 0 or not all(32 <= c < 127 for c in s):
        break
    count += 1; last_good = e + 1; pos = e + 1
print('%d NUL-separated names, table ends at block offset 0x%X (file 0x%X)' % (count, last_good, hoff + last_good))
print('what follows the names:')
hexdump(blk[last_good:], hoff + last_good, 0x100)
print('tail of the header block:')
hexdump(blk[-0x40:], hoff + hsize - 0x40, 0x40)
