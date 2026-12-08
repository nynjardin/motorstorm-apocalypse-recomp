"""Read a vtable of the 1.06 ELF: the guest function behind each slot (slot = OPD pointer -> function address).

    python vt_read.py <vtable address hex> [--slots 0x30,0x31 | --from 0 --to 0x40] [--title BCES00484_106]
"""
import argparse, os, struct

ap = argparse.ArgumentParser()
ap.add_argument('vt'); ap.add_argument('--slots', default=''); ap.add_argument('--from', dest='lo', default='0')
ap.add_argument('--to', default='0x40'); ap.add_argument('--title', default='BCES00484_106')
a = ap.parse_args()
here = os.path.dirname(os.path.abspath(__file__))
d = open(os.path.join(here, '..', 'game', a.title, 'EBOOT.elf'), 'rb').read()
phoff, = struct.unpack_from('>Q', d, 0x20); phentsize, phnum = struct.unpack_from('>HH', d, 0x36)
segs = []
for i in range(phnum):
    t, fl, off, va, pa, fs, ms, al = struct.unpack_from('>IIQQQQQQ', d, phoff + i * phentsize)
    if t == 1: segs.append((va, off, fs))
def r32(ea):
    for va, off, fs in segs:
        if va <= ea < va + fs: return struct.unpack_from('>I', d, off + ea - va)[0]
    return None
vt = int(a.vt, 16)
slots = [int(x, 16) for x in a.slots.split(',')] if a.slots else range(int(a.lo, 16), int(a.to, 16))
for s in slots:
    opd = r32(vt + 4 * s)
    fn = r32(opd) if opd else None
    print('slot 0x%02X (+0x%03X): opd %s -> %s' % (s, 4 * s, '%08X' % opd if opd is not None else '?', 'func_%08X' % fn if fn is not None else '?'))
