"""Find the 32-bit big-endian words of the RUNNING game's memory whose value lies in a range (who points there).

  python scripts/guest_ptrscan.py --lo 0x18377000 --hi 0x18384000 [--skip-lo A --skip-hi B] [--vmask 0x7F]
                                  [--scan-lo 0x1280000] [--scan-hi 0xE0000000] [--max 60] [--ctx 16]

Words located inside [skip-lo, skip-hi) are ignored (e.g. the ring itself); --vmask 0x7F keeps only values that
are multiples of 0x80 (record bases / lock lines); start --scan-lo at 0x1280000 to skip the EBOOT's code, whose
opcodes look like pointers. What is left are the structures that point INTO the range from outside. Needs numpy.
Companion of guest_find.py (exact bytes) and guest_peek.py (dump). 2026-11-28: on the WWS job-record ring it only
found the main thread's stack (0xD00218B4..), the builder's current record pointers.
"""
import ctypes
import os
import sys

import numpy as np

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import guest_peek as gp  # noqa: E402


def main():
    a = sys.argv[1:]
    opt = {'--lo': 0, '--hi': 0, '--skip-lo': 0, '--skip-hi': 0, '--max': 60, '--ctx': 16, '--scan-lo': 0x10000, '--scan-hi': 0xE0000000, '--vmask': 0}
    i = 0
    while i < len(a):
        opt[a[i]] = int(a[i + 1], 0)
        i += 2
    lo, hi, slo, shi, mx, ctx = opt['--lo'], opt['--hi'], opt['--skip-lo'], opt['--skip-hi'], opt['--max'], opt['--ctx']
    k32 = ctypes.windll.kernel32
    k32.VirtualQueryEx.restype = ctypes.c_size_t
    h = k32.OpenProcess(gp.PROCESS_VM_READ | gp.PROCESS_QUERY_INFORMATION, False, gp.find_pid())
    base = gp.find_vm_base(h)
    mbi = gp.MBI()
    ea = opt['--scan-lo']
    got = ctypes.c_size_t()
    found = 0
    while ea < opt['--scan-hi'] and found < mx:
        if not k32.VirtualQueryEx(h, ctypes.c_void_p(base + ea), ctypes.byref(mbi), ctypes.sizeof(mbi)):
            break
        end = (mbi.BaseAddress or 0) + mbi.RegionSize - base
        if mbi.State == 0x1000 and not (mbi.Protect & 0x101):
            pos = ea
            while pos < min(end, opt['--scan-hi']) and found < mx:
                n = min(16 << 20, min(end, opt['--scan-hi']) - pos) & ~3
                if n <= 0:
                    break
                buf = (ctypes.c_ubyte * n)()
                if k32.ReadProcessMemory(h, ctypes.c_void_p(base + pos), buf, n, ctypes.byref(got)) or got.value:
                    arr = np.frombuffer(bytes(buf[:got.value & ~3]), dtype='>u4')
                    m = (arr >= lo) & (arr < hi)
                    if opt['--vmask']:
                        m &= (arr & opt['--vmask']) == 0
                    for idx in np.nonzero(m)[0]:
                        at = pos + int(idx) * 4
                        if slo <= at < shi:
                            continue
                        found += 1
                        c0 = max(0, int(idx) - ctx // 4)
                        seg = arr[c0:int(idx) + ctx // 4 + 1]
                        print('0x%08X = %08X  [0x%08X] %s' % (at, int(arr[idx]), pos + c0 * 4, ' '.join('%08X' % int(x) for x in seg)))
                        if found >= mx:
                            break
                pos += n
        ea = max(end, ea + 0x1000)
    print('%d word(s) in range' % found)


main()
