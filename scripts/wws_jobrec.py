"""Enumerate the WWS job records found in a region of the RUNNING 1.06 game's memory.

  python scripts/wws_jobrec.py [--lo 0x18300000] [--hi 0x18400000] [--show 60] [--raw <ea>]

A record (0x180 bytes apart in the ring of job records, around 0x18374A80-0x1838B700 on Therapie shopping)
holds the EA of its job module's image in its first DMA entry (the table of the 1.06 ELF at 0xF9B5D8 =
{name, image EA, size}, 39 entries). This lists every word of the region equal to one of those EAs with the
words around it: record base (= EA word - 0x0C), distance to the previous record, the input entries
(in1 = the object block of a renderablejob, in2 / in3 = shared blocks), the parameter words, the word at
+0x70 (pointer to the job's own 128-byte DMA-list line) and the three header words before the record.
The printed id is 200 + index in the ELF table, NOT the image id of jobmod_names.py / ftrace_jobs.py (227 =
renderablejob there). Layout and what is known: docs/spu.md "WWS job records and queue (1.06)".
Used with race_perf_106.ps1 -PresentationSeconds 200 (the presentation holds the scene still enough to read).
"""
import ctypes
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import guest_peek as gp  # noqa: E402

ELF = os.path.join(HERE, '..', 'game', 'BCES00484_106', 'EBOOT.elf')
TABLE = 0xF9B5D8


def module_table():
    d = open(ELF, 'rb').read()
    phoff, = struct.unpack_from('>Q', d, 0x20)
    phentsize, phnum = struct.unpack_from('>HH', d, 0x36)
    segs = []
    for i in range(phnum):
        p_type, _f, p_offset, p_vaddr, _pa, p_filesz, _ms, _al = struct.unpack_from('>IIQQQQQQ', d, phoff + i * phentsize)
        if p_type == 1 and p_filesz:
            segs.append((p_offset, p_vaddr, p_filesz))

    def off(v):
        for o, vv, s in segs:
            if vv <= v < vv + s:
                return o + v - vv

    def cstr(v):
        o = off(v)
        return d[o:d.find(b'\0', o)].decode('latin-1')
    out = {}
    p = off(TABLE)
    for k in range(39):
        n, img, size = struct.unpack_from('>III', d, p + 12 * k)
        out[img] = (cstr(n), size, 200 + k)
    return out


def main():
    a = sys.argv[1:]
    opt = {'--lo': 0x18300000, '--hi': 0x18400000, '--show': 60, '--raw': 0}
    i = 0
    while i < len(a):
        opt[a[i]] = int(a[i + 1], 0)
        i += 2
    k32 = ctypes.windll.kernel32
    h = k32.OpenProcess(gp.PROCESS_VM_READ | gp.PROCESS_QUERY_INFORMATION, False, gp.find_pid())
    base = gp.find_vm_base(h)
    lo, hi = opt['--lo'], opt['--hi']
    buf = (ctypes.c_ubyte * (hi - lo))()
    got = ctypes.c_size_t()
    k32.ReadProcessMemory(h, ctypes.c_void_p(base + lo), buf, hi - lo, ctypes.byref(got))
    data = bytes(buf[:got.value])
    mods = module_table()
    words = struct.unpack('>%dI' % (len(data) // 4), data[:len(data) // 4 * 4])
    hits = [(lo + 4 * i, w) for i, w in enumerate(words) if w in mods]
    print('read %d bytes, %d module-EA words' % (len(data), len(hits)))
    prev = None
    for ea, w in hits[:opt['--show']]:
        nm, size, ident = mods[w]
        rec = ea - 0x0C

        def W(o):
            i = (rec + o - lo) // 4
            return words[i] if 0 <= i < len(words) else 0
        print('rec 0x%08X %-4d %-18s | +0x%X | in1 %08X in2 %08X in3 %08X in4 %08X | f+58 %08X f+5C %08X f+60 %08X | +70 %08X | hdr %08X %08X %08X' % (
            rec, ident, nm[:18], rec - prev if prev else 0, W(0x1C), W(0x2C), W(0x3C), W(0x4C), W(0x58), W(0x5C), W(0x60), W(0x70),
            W(-0x20), W(-0x10), W(-0x8)))
        prev = rec
    if opt['--raw']:
        e = opt['--raw']
        i = (e - lo) // 4
        for k in range(0, 0x180 // 4, 4):
            print('0x%08X: %08X %08X %08X %08X' % (e + 4 * k, *words[i + k:i + k + 4]))


main()
